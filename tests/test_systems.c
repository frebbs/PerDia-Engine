/* =============================================================================
 * tests/test_systems.c: save file format and menu navigation (no window)
 *
 * The save code is tested on strings in memory (save_parse / save_format),
 * plus one real write + read in a temporary file next to the test binary,
 * so the tests never touch the player's own save file.
 * ============================================================================= */

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "systems/save.h"
#include "systems/rack.h"
#include "systems/worldchanges.h"   /* TD-013 */
#include <limits.h>                 /* INT_MIN, LONG_MIN, UINT_MAX */
#include "systems/scores.h"   /* M13 */
#include "systems/stats.h"    /* engine 0.17: records */
#include "ui/menu.h"
#include "ui/theme.h"    /* engine 0.28 */
#include "core/app.h"    /* app_pauses_on_focus_loss, app_started_up */
#include "core/game_mode.h"   /* the Daily's day (TD-015) */
#include "core/paths.h"
#include "core/tuning.h"
#include "core/bench.h"
#include "systems/kvfile.h"
#include "test_common.h"

#include "game/game_info.h"
/* The key binding tests below check the details of the engine's DEFAULT
 * action list, so they run for a game that uses it (PERDIA_DEFAULT_ACTIONS,
 * set by src/defaults/game/actions.def); test_game_actions checks every
 * game's own list. The default keys depend on one thing a game may say
 * about itself (GAME_NO_JUMP in its game_info.h: SPACE fires and there is
 * no jump). */
#ifdef GAME_NO_JUMP
#define DEFAULT_FIRE_KEY SDL_SCANCODE_SPACE
#define DEFAULT_JUMP_KEY SDL_SCANCODE_UNKNOWN
#define DEFAULT_FIRE_PAD SDL_GAMEPAD_BUTTON_SOUTH
#define DEFAULT_JUMP_PAD SDL_GAMEPAD_BUTTON_INVALID
#else
#define DEFAULT_FIRE_KEY SDL_SCANCODE_LCTRL
#define DEFAULT_JUMP_KEY SDL_SCANCODE_SPACE
#define DEFAULT_FIRE_PAD SDL_GAMEPAD_BUTTON_WEST
#define DEFAULT_JUMP_PAD SDL_GAMEPAD_BUTTON_SOUTH
#endif



/* Two SaveData are equal if every field is. (memcmp would also compare
 * padding bytes between fields, which may hold anything.) */
static bool saves_equal(const SaveData *a, const SaveData *b)
{
    const Settings *x = &a->settings, *y = &b->settings;
    if (x->difficulty != y->difficulty || x->mode != y->mode || x->sprites != y->sprites ||
        x->background != y->background || x->bloom != y->bloom || x->crt != y->crt ||
        x->fullscreen != y->fullscreen || x->shake != y->shake ||
        x->master_volume != y->master_volume || x->music_volume != y->music_volume ||
        x->reduce_flashing != y->reduce_flashing || x->colour_aid != y->colour_aid ||
        x->game_speed != y->game_speed || x->autofire != y->autofire || x->hud_large != y->hud_large ||
        x->render_native != y->render_native || x->frame_cap != y->frame_cap || x->vsync != y->vsync || x->show_perf != y->show_perf) {
        return false;
    }
    return true;
}

static void test_save_round_trip(void)
{
    SaveData a, b;
    save_defaults(&a);
    a.settings.difficulty    = DIFFICULTY_INSANE;
    a.settings.sprites       = false;
    a.settings.crt           = true;
    a.settings.shake         = 1;
    a.settings.music_volume  = 0;
    a.settings.mode          = MODE_ENDLESS;
    a.settings.reduce_flashing = true;   /* M10 accessibility */
    a.settings.colour_aid    = true;
    a.settings.game_speed    = 2;
    a.settings.autofire      = true;
    a.settings.hud_large     = true;
    a.settings.render_native = true;   /* M11 */

    static char text[SAVE_TEXT_MAX];   /* as long as a save may grow (systems/save.h) */
    size_t len = save_format(&a, text, sizeof text);
    CHECK(len > 0 && len == strlen(text));

    save_defaults(&b);
    save_parse(&b, text);
    CHECK(saves_equal(&a, &b));
    /* Hi-scores live in scores.cfg (the tables), never in the settings file. */
    CHECK(strstr(text, "hiscore") == NULL);

    /* A buffer that's too small fails cleanly instead of overflowing. */
    char tiny[16];
    CHECK(save_format(&a, tiny, sizeof tiny) == 0);
}

static void test_save_tolerant(void)
{
    SaveData d, defaults;
    save_defaults(&defaults);
    save_defaults(&d);

    /* Garbage, unknown keys, junk values, missing '=', Windows line ends:
     * none of it may change anything or crash. */
    save_parse(&d, "rubbish\n=\n = 5\nunknown_key = 3\nbloom = maybe\nmusic_volume = 7x\n"
                   "# music_volume = 1\n\n\r\n");
    CHECK(saves_equal(&d, &defaults));

    /* Out-of-range values are clamped; spaces and CRLF are fine. */
    save_parse(&d, "  master_volume   =   99  \r\nshake=-3\ndifficulty = 42\n"
                   "hiscore_normal = 77\nsprites = 5\n"   /* an old-style key: ignored */
                   "mode = 9\n");
    CHECK(d.settings.master_volume == SAVE_VOLUME_STEPS);
    CHECK(d.settings.shake == 0);
    CHECK(d.settings.difficulty == DIFFICULTY_COUNT - 1);
    CHECK(d.settings.mode == MODE_COUNT - 1);
    CHECK(d.settings.sprites == true);
    /* A last line without '\n' is still read. */
    save_parse(&d, "crt = 1");
    CHECK(d.settings.crt == true);

    /* RENDER starts on NATIVE only when the game says GAME_RENDER_NATIVE 1 (game_info.h); a default, not a rule. */
#if defined(GAME_RENDER_NATIVE) && GAME_RENDER_NATIVE
    CHECK(defaults.settings.render_native);
#else
    CHECK(!defaults.settings.render_native);
#endif

    /* Accessibility (M10): off by default, the speed step clamped. */
    CHECK(!defaults.settings.reduce_flashing && !defaults.settings.colour_aid && !defaults.settings.autofire &&
          !defaults.settings.hud_large && defaults.settings.game_speed == 0);
    save_parse(&d, "game_speed = 9\nautofire = 1\n");
    CHECK(d.settings.game_speed == SAVE_SPEED_STEPS - 1);
    CHECK(d.settings.autofire);
    save_parse(&d, "game_speed = -1\n");
    CHECK(d.settings.game_speed == 0);
    CHECK(save_speed_percent(0) == 100 && save_speed_percent(1) == 85 && save_speed_percent(2) == 70);
    CHECK(save_speed_percent(99) == 70 && save_speed_percent(-5) == 100);   /* clamped, never out of the table */
}

static void test_save_file(void)
{
    char path[1024];
    if (!asset_path(path, sizeof path, "test_save.cfg")) {   /* no usable path: stop this test cleanly */
        CHECK(false);
        return;
    }
    SDL_RemovePath(path);   /* left over from an earlier run? */

    SaveData loaded;
    CHECK(!save_read_file(&loaded, path));   /* missing file = defaults, returns false */
    SaveData defaults;
    save_defaults(&defaults);
    CHECK(saves_equal(&loaded, &defaults));

    SaveData a;
    save_defaults(&a);
    a.settings.fullscreen = true;
    CHECK(save_write_file(&a, path));
    CHECK(save_read_file(&loaded, path));
    CHECK(saves_equal(&a, &loaded));

    SDL_RemovePath(path);
}

/* Fakes one tick of menu input. */
static void menu_input(Input *in, float move_y, Action press)
{
    memset(in, 0, sizeof *in);
    in->menu_y = move_y;
    if (press != ACTION_COUNT) {
        in->pressed[press] = true;
        in->down[press]    = true;
    }
}

static void test_menu(void)
{
    const float dt = 1.0f / 60.0f;
    Menu m = {0};   /* menu_init sets only the selection: a Menu starts zeroed (ui/menu.h) */
    Input in;
    menu_init(&m, 3, 0);

    /* Up from the first item wraps to the last. */
    menu_input(&in, -1.0f, ACTION_COUNT);
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_MOVED);
    CHECK(m.selected == 2);

    /* Holding: no repeat before the delay (0.35 s), then repeats. */
    int moves = 0;
    for (int t = 0; t < 18; t++) {   /* 0.3 s */
        if (menu_update(&m, &in, dt) == MENU_EVENT_MOVED) moves++;
    }
    CHECK(moves == 0);
    for (int t = 0; t < 30; t++) {   /* another 0.5 s: ~5 repeats at 0.09 s */
        if (menu_update(&m, &in, dt) == MENU_EVENT_MOVED) moves++;
    }
    CHECK(moves >= 4 && moves <= 7);

    /* Release, then down: wraps forward too. */
    menu_init(&m, 3, 2);
    menu_input(&in, 0.0f, ACTION_COUNT);
    menu_update(&m, &in, dt);
    menu_input(&in, 1.0f, ACTION_COUNT);
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_MOVED);
    CHECK(m.selected == 0);

    /* Confirm (Enter, or the game's confirming actions: FIRE and JUMP by default) and back (Esc / Start). */
    menu_input(&in, 0.0f, ACTION_CONFIRM);
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_CONFIRM);
#ifdef PERDIA_DEFAULT_ACTIONS
    menu_input(&in, 0.0f, ACTION_FIRE);
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_CONFIRM);
#ifndef GAME_NO_JUMP
    menu_input(&in, 0.0f, ACTION_JUMP);            /* the jump button (Space by default) confirms too */
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_CONFIRM);
#endif
#endif
    menu_input(&in, 0.0f, ACTION_MENU);
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_BACK);

    /* Left / right report events without moving the selection. */
    menu_input(&in, 0.0f, ACTION_COUNT);
    menu_update(&m, &in, dt);
    in.menu_x = 1.0f;   /* menus read the fixed menu keys (M10), not the rebindable move keys */
    CHECK(menu_update(&m, &in, dt) == MENU_EVENT_RIGHT);
    CHECK(m.selected == 0);
}

/* M10 key rebinding: the rules, the save round trip, and a real key event. */
#ifdef PERDIA_DEFAULT_ACTIONS
static void test_key_bindings(void)
{
    Input in;
    input_init(&in);
    CHECK(in.keys[ACTION_FIRE][0] == DEFAULT_FIRE_KEY && in.keys[ACTION_DASH][1] == SDL_SCANCODE_X);
    CHECK(in.keys[ACTION_JUMP][0] == DEFAULT_JUMP_KEY && input_action_rebindable(ACTION_JUMP));   /* the defaults: Ctrl fires, Space jumps */

    /* X moves from USE to FIRE: a key does one thing. */
    CHECK(input_bind_key(&in, ACTION_FIRE, 1, SDL_SCANCODE_X));
    CHECK(in.keys[ACTION_FIRE][1] == SDL_SCANCODE_X && in.keys[ACTION_DASH][1] == SDL_SCANCODE_UNKNOWN);
    /* Menu keys can't be bound, and menu actions can't be rebound. */
    CHECK(!input_bind_key(&in, ACTION_FIRE, 0, SDL_SCANCODE_ESCAPE));
    CHECK(!input_bind_key(&in, ACTION_FIRE, 0, SDL_SCANCODE_RETURN));
    CHECK(!input_bind_key(&in, ACTION_UP, 0, SDL_SCANCODE_J));
    CHECK(!input_bind_key(&in, ACTION_FIRE, 2, SDL_SCANCODE_J));   /* no third slot */
    CHECK(in.keys[ACTION_FIRE][0] == DEFAULT_FIRE_KEY);
    /* Rebinding move never touches the menu keys (arrows stay menu left/right). */
    CHECK(input_bind_key(&in, ACTION_MOVE_LEFT, 0, SDL_SCANCODE_J));
    CHECK(input_action_rebindable(ACTION_MOVE_UP) && input_action_rebindable(ACTION_MOVE_DOWN) && input_action_rebindable(ACTION_DASH));
    CHECK(input_bind_key(&in, ACTION_MOVE_UP, 0, SDL_SCANCODE_I) && in.keys[ACTION_MOVE_UP][0] == SDL_SCANCODE_I);
    CHECK(in.keys[ACTION_UP][0] == SDL_SCANCODE_UP);   /* the menu's own Up is untouched */
    CHECK(in.keys[ACTION_MENU_LEFT][0] == SDL_SCANCODE_LEFT);
    /* 0 empties a slot. */
    CHECK(input_bind_key(&in, ACTION_MOVE_LEFT, 1, SDL_SCANCODE_UNKNOWN) && in.keys[ACTION_MOVE_LEFT][1] == 0);

    /* A real key-down event: J now means MOVE LEFT, the old Left arrow doesn't. */
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.scancode = SDL_SCANCODE_J;
    input_handle_event(&in, &ev);
    CHECK(in.latched[ACTION_MOVE_LEFT] && in.last_key == SDL_SCANCODE_J);
    /* Two CHECKs, not one '&&': the same call twice in one expression looks
     * like a slip to clang-tidy, though each call takes a key. */
    CHECK(input_take_key(&in) == SDL_SCANCODE_J);
    CHECK(input_take_key(&in) == SDL_SCANCODE_UNKNOWN);   /* the key was taken once */
    SDL_zero(in.latched);
    ev.key.scancode = SDL_SCANCODE_LEFT;
    input_handle_event(&in, &ev);
    CHECK(!in.latched[ACTION_MOVE_LEFT] && in.latched[ACTION_MENU_LEFT]);

    /* Mouse-look: motion events add up until the next tick takes them (input_update). */
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.xrel = 3.0f;
    ev.motion.yrel = -2.0f;
    input_handle_event(&in, &ev);
    input_handle_event(&in, &ev);
    CHECK(in.mouse_dx_pending == 6.0f && in.mouse_dy_pending == -4.0f && in.mouse_dx == 0.0f);

    input_reset_keys(&in);
    CHECK(in.keys[ACTION_MOVE_LEFT][0] == SDL_SCANCODE_LEFT && in.keys[ACTION_DASH][1] == SDL_SCANCODE_X);

    /* Saved and loaded: defaults, a change, an empty slot, a bad value. */
    SaveData a, b;
    save_defaults(&a);
    CHECK(a.settings.keys[ACTION_FIRE][0] == DEFAULT_FIRE_KEY);
    a.settings.keys[ACTION_FIRE][0] = SDL_SCANCODE_J;
    a.settings.keys[ACTION_DASH][1]  = 0;
    static char text[SAVE_TEXT_MAX];   /* as long as a save may grow (systems/save.h) */
    CHECK(save_format(&a, text, sizeof text) > 0);
    CHECK(SDL_strstr(text, "key_fire_1 = 13") != NULL);   /* SDL_SCANCODE_J is 13 */
    save_defaults(&b);
    save_parse(&b, text);
    CHECK(b.settings.keys[ACTION_FIRE][0] == SDL_SCANCODE_J && b.settings.keys[ACTION_DASH][1] == 0);
    CHECK(b.settings.keys[ACTION_MOVE_RIGHT][0] == SDL_SCANCODE_RIGHT);
    save_defaults(&b);
    save_parse(&b, "key_fire_1 = 41\nkey_fire_2 = 99999\nkey_up_1 = 13\n");   /* Esc, nonsense, not rebindable */
    CHECK(b.settings.keys[ACTION_FIRE][0] == DEFAULT_FIRE_KEY && b.settings.keys[ACTION_FIRE][1] == SDL_SCANCODE_Z);
    CHECK(b.settings.keys[ACTION_UP][0] == SDL_SCANCODE_UP);
}

/* M10 gamepad rebinding: the rules, the triggers as buttons, the file. */
static void test_pad_bindings(void)
{
    Input in;
    input_init(&in);
    CHECK(in.pads[ACTION_FIRE][0] == DEFAULT_FIRE_PAD && in.pads[ACTION_FIRE][1] == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(in.pads[ACTION_JUMP][0] == DEFAULT_JUMP_PAD);   /* the defaults: X fires, A jumps */
    /* RT for fire; RB moves from fire's slot 2 to USE when bound there. */
    CHECK(input_bind_button(&in, ACTION_FIRE, 1, INPUT_PAD_RT) && in.pads[ACTION_FIRE][1] == INPUT_PAD_RT);
    CHECK(input_bind_button(&in, ACTION_DASH, 0, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER));
    CHECK(input_bind_button(&in, ACTION_DASH, 1, SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(in.pads[ACTION_JUMP][0] == INPUT_PAD_NONE);   /* A was jump's: taken away */
    /* B, Start and Guide stay with the menus; menu actions can't be rebound. */
    CHECK(!input_bind_button(&in, ACTION_FIRE, 0, SDL_GAMEPAD_BUTTON_EAST));
    CHECK(!input_bind_button(&in, ACTION_FIRE, 0, SDL_GAMEPAD_BUTTON_START));
    CHECK(!input_bind_button(&in, ACTION_FIRE, 0, SDL_GAMEPAD_BUTTON_GUIDE));
    CHECK(!input_bind_button(&in, ACTION_CONFIRM, 0, SDL_GAMEPAD_BUTTON_NORTH));
    CHECK(SDL_strcmp(input_button_name(INPUT_PAD_RT), "RT") == 0 && SDL_strcmp(input_button_name(INPUT_PAD_NONE), "-") == 0);

    /* A trigger pulled past half way is one fresh press; held, no more. */
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    ev.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    ev.gaxis.value = 30000;
    input_handle_event(&in, &ev);
    CHECK(in.latched[ACTION_FIRE] && input_take_button(&in) == INPUT_PAD_RT);
    SDL_zero(in.latched);
    ev.gaxis.value = 31000;                      /* still held */
    input_handle_event(&in, &ev);
    CHECK(!in.latched[ACTION_FIRE] && input_take_button(&in) == INPUT_PAD_NONE);
    ev.gaxis.value = 0;                          /* released... */
    input_handle_event(&in, &ev);
    ev.gaxis.value = 30000;                      /* ...and pulled again */
    input_handle_event(&in, &ev);
    CHECK(in.latched[ACTION_FIRE]);
    /* A plain button event. */
    SDL_zero(in.latched);
    SDL_zero(ev);
    ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    input_handle_event(&in, &ev);
    CHECK(in.latched[ACTION_DASH] && !in.latched[ACTION_FIRE] && in.latched[ACTION_CONFIRM]);   /* A still confirms in menus */

    input_reset_buttons(&in);
    CHECK(in.pads[ACTION_FIRE][0] == DEFAULT_FIRE_PAD && in.pads[ACTION_JUMP][0] == DEFAULT_JUMP_PAD);

    /* Saved and loaded, -1 = empty, reserved buttons refused. */
    SaveData a, b;
    save_defaults(&a);
    a.settings.pads[ACTION_FIRE][1] = INPUT_PAD_RT;
    a.settings.pads[ACTION_DASH][1]  = INPUT_PAD_NONE;
    static char text[SAVE_TEXT_MAX];   /* as long as a save may grow (systems/save.h) */
    CHECK(save_format(&a, text, sizeof text) > 0);
    save_defaults(&b);
    save_parse(&b, text);
    CHECK(b.settings.pads[ACTION_FIRE][1] == INPUT_PAD_RT && b.settings.pads[ACTION_DASH][1] == INPUT_PAD_NONE);
    save_defaults(&b);
    char bad[64];
    SDL_snprintf(bad, sizeof bad, "pad_fire_1 = %d\npad_fire_2 = 999\n", (int)SDL_GAMEPAD_BUTTON_START);
    save_parse(&b, bad);
    CHECK(b.settings.pads[ACTION_FIRE][0] == DEFAULT_FIRE_PAD && b.settings.pads[ACTION_FIRE][1] == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
}
#endif /* PERDIA_DEFAULT_ACTIONS */

/* M13: the top-10 tables. */
static ScoreEntry entry(int score, int wave, const char *initials)
{
    ScoreEntry e = { .score = score, .wave = wave, .ship = 1 };
    SDL_snprintf(e.initials, sizeof e.initials, "%s", initials);
    return e;
}

static bool tables_equal(const Scores *a, const Scores *b)
{
    if (a->daily_date != b->daily_date || strcmp(a->last_initials, b->last_initials) != 0) return false;
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int d = 0; d < DIFFICULTY_COUNT; d++) {
            const ScoreTable *x = &a->tables[m][d], *y = &b->tables[m][d];
            if (x->count != y->count) return false;
            for (int i = 0; i < x->count; i++) {
                const ScoreEntry *p = &x->entries[i], *q = &y->entries[i];
                if (p->score != q->score || p->wave != q->wave || p->ship != q->ship || p->mark != q->mark ||
                    strcmp(p->initials, q->initials) != 0) return false;
            }
        }
    }
    return true;
}

/* Every game's own list: words and save names for every action, distinct
 * save names, bindable defaults, mouse bindings that do one thing each, a
 * confirm that ignores the mouse, and axes made of real actions. */
/* systems/rack.h: slots with ammo and levels; the empty one gives way to the fallback. */
static void test_rack(void)
{
    Rack r;
    rack_init(&r, 4, 3, 0);
    r.unlimited[0] = true;
    for (int s = 1; s < 4; s++) r.capacity[s] = 10;
    CHECK(r.count == 4 && r.selected == 0 && rack_ready(&r, 0) && !rack_ready(&r, 1) && !rack_ready(&r, 4));
    CHECK(!rack_select(&r, 2) && r.selected == 0);
    CHECK(rack_add(&r, 2, 25) == 10 && r.ammo[2] == 10);    /* up to its capacity */
    CHECK(rack_add(&r, 0, 5) == 0);                          /* an unlimited slot takes none */
    rack_cycle(&r, +1);
    CHECK(r.selected == 2);                                  /* past the empty slot 1 */
    rack_cycle(&r, +1);
    CHECK(r.selected == 0);                                  /* round again, past 3 */
    rack_cycle(&r, -1);
    CHECK(r.selected == 2);
    r.ammo[2] = 2;
    CHECK(!rack_spend(&r) && r.ammo[2] == 1);
    CHECK(rack_spend(&r) && r.ammo[2] == 0 && r.selected == 0);   /* emptied: the fallback */
    CHECK(!rack_spend(&r));                                  /* the unlimited one never runs out */
    CHECK(rack_upgrade(&r, 1) && rack_upgrade(&r, 1) && !rack_upgrade(&r, 1) && r.level[1] == 3);
    rack_init(&r, 99, 0, 99);
    CHECK(r.count == RACK_MAX && r.max_level == 1 && r.fallback == 0);
}

/* The mouse wheel (0.14): a notch presses what is bound to it; it is saved like a button. */
static void test_mouse_wheel(void)
{
    Input in;
    SDL_memset(&in, 0, sizeof in);
    Action first = ACTION_COUNT;
    for (int a = 0; a < ACTION_GAME_COUNT && first == ACTION_COUNT; a++) {
        if (input_action_rebindable((Action)a)) first = (Action)a;
    }
    if (first == ACTION_COUNT) return;   /* a game with nothing to bind */
    CHECK(input_bind_mouse(&in, first, INPUT_MOUSE_WHEEL_DOWN) && input_mouse_binding(&in, first) == INPUT_MOUSE_WHEEL_DOWN);
    CHECK(SDL_strcmp(input_mouse_name(INPUT_MOUSE_WHEEL_DOWN), "WHEEL DOWN") == 0 && SDL_strcmp(input_mouse_name(INPUT_MOUSE_WHEEL_UP), "WHEEL UP") == 0);
    CHECK(!input_bind_mouse(&in, first, INPUT_MOUSE_BINDINGS));
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_WHEEL;
    ev.wheel.y = -1.0f;                       /* a notch down */
    input_handle_event(&in, &ev);
    CHECK(in.latched[first] && in.wheel_pending == -1.0f && input_take_mouse(&in) == INPUT_MOUSE_WHEEL_DOWN);
    SDL_zero(in.latched);
    ev.wheel.y = 1.0f;                        /* up: not bound to it */
    input_handle_event(&in, &ev);
    CHECK(!in.latched[first] && in.wheel_pending == 0.0f && input_take_mouse(&in) == INPUT_MOUSE_WHEEL_UP);
    ev.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;   /* "natural" scrolling: up on the device is a notch down */
    input_handle_event(&in, &ev);
    CHECK(in.latched[first]);
    /* Never held: the mouse's buttons up, the action is not down through the wheel. */
    SDL_zero(in.latched);
    input_set_mouse(&in, 10.0f, 10.0f, false, false, false);
    CHECK(!in.down[first]);
    /* Saved and read back. */
    SaveData a, b;
    save_defaults(&a);
    a.settings.mice[first] = INPUT_MOUSE_WHEEL_DOWN;
    static char text[SAVE_TEXT_MAX];   /* as long as a save may grow (systems/save.h) */
    CHECK(save_format(&a, text, sizeof text) > 0);
    save_defaults(&b);
    save_parse(&b, text);
    CHECK(b.settings.mice[first] == INPUT_MOUSE_WHEEL_DOWN);
}

static void test_game_actions(void)
{
    static Input in;   /* static: zeroed, then input_init */
    input_init(&in);
    int some = -1, confirming = -1;
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        const Action act = (Action)a;
        CHECK(input_action_label(act) != NULL && input_action_label(act)[0] != '\0');
        if (!input_action_rebindable(act)) {
            CHECK(input_action_save_name(act) == NULL);
            continue;
        }
        const char *name = input_action_save_name(act);
        CHECK(name != NULL && name[0] != '\0');
        for (int c = 0; c < a; c++) {
            const char *other = input_action_save_name((Action)c);
            CHECK(other == NULL || SDL_strcmp(other, name) != 0);
        }
        for (int b = 0; b < INPUT_KEYS_PER_ACTION; b++) {
            const SDL_Scancode k = input_default_key(act, b);
            CHECK(k == SDL_SCANCODE_UNKNOWN || input_key_bindable(k));
            const int p = input_default_button(act, b);
            CHECK(p == INPUT_PAD_NONE || input_button_bindable(p));
        }
        CHECK(input_mouse_binding(&in, act) == input_default_mouse(act));
        if (some < 0) some = a;
        if (confirming < 0 && (input_action_flags(act) & INPUT_ACTION_CONFIRMS)) confirming = a;
    }
    CHECK(input_action_rebindable(ACTION_MENU) && SDL_strcmp(input_action_save_name(ACTION_MENU), "pause") == 0);
    CHECK(!input_action_rebindable(ACTION_CONFIRM) && input_action_save_name(ACTION_UP) == NULL);
    CHECK(input_action_flags(ACTION_MENU) == 0 && input_mouse_binding(&in, ACTION_MENU) == INPUT_MOUSE_NONE);
    /* A zeroed Input binds no mouse button (tests and bots make them). */
    static Input zero;
    for (int a = 0; a < ACTION_COUNT; a++) CHECK(input_mouse_binding(&zero, (Action)a) == INPUT_MOUSE_NONE);
    /* Mouse buttons: one action each; pause takes none. */
    if (some >= 0) {
        CHECK(input_bind_mouse(&in, (Action)some, INPUT_MOUSE_MIDDLE) && input_mouse_binding(&in, (Action)some) == INPUT_MOUSE_MIDDLE);
        for (int a = 0; a < ACTION_COUNT; a++) CHECK(a == some || input_mouse_binding(&in, (Action)a) != INPUT_MOUSE_MIDDLE);
        CHECK(input_bind_mouse(&in, (Action)some, INPUT_MOUSE_NONE) && input_mouse_binding(&in, (Action)some) == INPUT_MOUSE_NONE);
        /* Held by its mouse button: down and pressed, but a menu does not count it as confirm. */
        input_bind_mouse(&in, (Action)some, INPUT_MOUSE_RIGHT);
        input_set_mouse(&in, 10.0f, 10.0f, false, true, false);
        CHECK(in.down[some] && in.pressed[some] && in.from_mouse[some] && !input_confirm_pressed(&in));
        input_set_mouse(&in, 10.0f, 10.0f, false, false, false);
    }
    CHECK(!input_bind_mouse(&in, ACTION_MENU, INPUT_MOUSE_LEFT) && !input_bind_mouse(&in, ACTION_CONFIRM, INPUT_MOUSE_LEFT));
    /* Confirm: Enter / pad A, or a confirming action pressed by a key. */
    static Input c;
    c.pressed[ACTION_CONFIRM] = true;
    CHECK(input_confirm_pressed(&c));
    c.pressed[ACTION_CONFIRM] = false;
    CHECK(!input_confirm_pressed(&c));
    if (confirming >= 0) {
        c.pressed[confirming] = true;
        CHECK(input_confirm_pressed(&c));
        c.from_mouse[confirming] = true;
        CHECK(!input_confirm_pressed(&c));
    }
    /* The axes: two of the game's own actions each, and a known stick. */
    for (int x = 0; x < AXIS_COUNT; x++) {
        Action neg, pos;
        InputStick stick;
        CHECK(input_axis_parts((Axis)x, &neg, &pos, &stick));
        CHECK(neg >= 0 && neg < ACTION_GAME_COUNT && pos >= 0 && pos < ACTION_GAME_COUNT && neg != pos);
        CHECK(stick >= INPUT_STICK_NONE && stick <= INPUT_STICK_RIGHT_Y);
    }
    Action n0, p0;
    InputStick s0;
    CHECK(!input_axis_parts(AXIS_COUNT, &n0, &p0, &s0));
    input_shutdown(&in);
}

/* The game's own settings: defaults in range, words or a bar, saved and read back. */
/* input_amount: how far an action is pulled. */
static void test_input_amount(void)
{
    Input in;
    SDL_memset(&in, 0, sizeof in);
    CHECK(input_amount(&in, (Action)0) == 0.0f);
    in.down[0] = true;                       /* set by hand (a bot): all of it */
    CHECK(input_amount(&in, (Action)0) == 1.0f);
    in.amount[0] = 0.4f;                     /* a trigger pulled part way */
    CHECK(input_amount(&in, (Action)0) == 0.4f);
    in.down[0] = false;                      /* below half way: not down, still pulled */
    CHECK(input_amount(&in, (Action)0) == 0.4f && !input_down(&in, (Action)0));
    CHECK(input_amount(&in, ACTION_COUNT) == 0.0f);
}

static void test_game_settings(void)
{
    SaveData a, b;
    save_defaults(&a);
    CHECK(save_game_settings() == GAME_SETTING_COUNT);
    for (int g = 0; g < GAME_SETTING_COUNT; g++) {
        const int id = g;
        CHECK(save_game_setting_name(id) != NULL && save_game_setting_label(id)[0] != '\0');
        CHECK(a.settings.game[g] == save_game_setting_default(id) && a.settings.game[g] >= 0 && a.settings.game[g] < save_game_setting_count(id));
        a.settings.game[g] = save_game_setting_count(id) - 1;   /* the last value */
        char word[32];
        if (save_game_setting_word(id, 0, word, sizeof word)) CHECK(word[0] != '\0' && SDL_strchr(word, '|') == NULL);
    }
    static char text[SAVE_TEXT_MAX];   /* as long as a save may grow (systems/save.h) */
    CHECK(save_format(&a, text, sizeof text) > 0);
    save_defaults(&b);
    save_parse(&b, text);
    for (int g = 0; g < GAME_SETTING_COUNT; g++) CHECK(b.settings.game[g] == a.settings.game[g]);
    /* Out of range in the file: clamped. */
    for (int g = 0; g < GAME_SETTING_COUNT; g++) {
        char line[96];
        SDL_snprintf(line, sizeof line, "game_%s = 999\n", save_game_setting_name(g));
        save_parse(&b, line);
        CHECK(b.settings.game[g] == save_game_setting_count(g) - 1);
    }
    CHECK(save_game_setting_name(GAME_SETTING_COUNT) == NULL);
}

static void test_scores(void)
{
    static Scores s;   /* static: ~2 KB, kept off the stack like the other big test structs */
    scores_clear(&s);
    CHECK(strcmp(s.last_initials, "AAA") == 0);
    CHECK(scores_best(&s, MODE_CLASSIC, DIFFICULTY_NORMAL) == 0);
    CHECK(scores_rank(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, 10) == 0);   /* an empty table takes anything... */
    CHECK(scores_rank(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, 0) == -1);   /* ...but not nothing */

    /* Twelve scores in a jumbled order: the table keeps the best ten, sorted. */
    const int order[12] = { 500, 1200, 300, 900, 50, 2000, 700, 1100, 400, 800, 1500, 100 };
    for (int i = 0; i < 12; i++) {
        ScoreEntry e = entry(order[i], i + 1, "abc");
        scores_insert(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, &e);
    }
    const ScoreTable *t = scores_table(&s, MODE_CLASSIC, DIFFICULTY_NORMAL);
    CHECK(t->count == SCORES_TOP);
    CHECK(t->entries[0].score == 2000 && t->entries[SCORES_TOP - 1].score == 300);
    for (int i = 1; i < t->count; i++) CHECK(t->entries[i - 1].score >= t->entries[i].score);
    CHECK(strcmp(t->entries[0].initials, "ABC") == 0);   /* cleaned to upper case */
    CHECK(t->entries[0].wave == 6 && t->entries[0].ship == 1);
    CHECK(scores_rank(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, 300) == -1);   /* a tie with the last doesn't get in */
    CHECK(scores_rank(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, 301) == 9);
    CHECK(scores_rank(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, 99999) == 0);
    /* A tie goes BELOW the score already there. */
    ScoreEntry tie = entry(1200, 3, "NEW");
    CHECK(scores_insert(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, &tie) == 3);   /* 2000, 1500, 1200 (old), then this */
    CHECK(strcmp(t->entries[2].initials, "ABC") == 0 && strcmp(t->entries[3].initials, "NEW") == 0);
    CHECK(t->entries[SCORES_TOP - 1].score == 400);   /* 300 fell off the end */
    ScoreEntry low = entry(10, 1, "LOW");
    CHECK(scores_insert(&s, MODE_CLASSIC, DIFFICULTY_NORMAL, &low) == -1);
    /* Other tables are untouched. */
    CHECK(scores_table(&s, MODE_CLASSIC, DIFFICULTY_HARD)->count == 0);
    CHECK(scores_table(&s, MODE_ENDLESS, DIFFICULTY_NORMAL)->count == 0);

    /* Initials are always three valid letters. */
    char name[SCORES_INITIALS + 1] = "a";
    scores_clean_initials(name);
    CHECK(strcmp(name, "A..") == 0);
    char bad[SCORES_INITIALS + 1] = { 'x', '$', '7', '\0' };
    scores_clean_initials(bad);
    CHECK(strcmp(bad, "X.7") == 0);

    /* A new day empties only the Daily tables. */
    ScoreEntry daily = entry(4242, 9, "DAY");
    scores_set_today(&s, scores_date(2026, 11, 26));
    scores_insert(&s, MODE_DAILY, DIFFICULTY_HARD, &daily);
    CHECK(!scores_set_today(&s, 20261126));   /* same day: kept */
    CHECK(scores_best(&s, MODE_DAILY, DIFFICULTY_HARD) == 4242);
    CHECK(scores_set_today(&s, 20261127));
    CHECK(scores_table(&s, MODE_DAILY, DIFFICULTY_HARD)->count == 0);
    CHECK(scores_best(&s, MODE_CLASSIC, DIFFICULTY_NORMAL) == 2000);
    scores_insert(&s, MODE_DAILY, DIFFICULTY_HARD, &daily);
    SDL_snprintf(s.last_initials, sizeof s.last_initials, "ZED");

    /* Round trip through text. */
    char text[8192];
    size_t len = scores_format(&s, text, sizeof text);
    CHECK(len > 0 && len == strlen(text));
    static Scores b;
    scores_clear(&b);
    scores_parse(&b, text);
    CHECK(tables_equal(&s, &b));
    char tiny[32];
    CHECK(scores_format(&s, tiny, sizeof tiny) == 0);   /* too small: fails cleanly */

    /* Tolerant: junk is skipped, an unsorted file is sorted, at most ten a
     * table, bad initials cleaned, unknown tables ignored. */
    scores_clear(&b);
    scores_parse(&b, "rubbish\nclassic_easy_1 = 100 2 AAA 0\nclassic_easy_2 = 900 5 b@b 1\n"
                     "classic_easy_3 = -5 1 NEG 0\nclassic_easy_4 = notanumber\nbonus_easy_1 = 5 5 BON 0\n"
                     "endless_insane_1 = 77\ninitials = q\ndaily_date = 20261126\n");
    const ScoreTable *e = scores_table(&b, MODE_CLASSIC, DIFFICULTY_EASY);
    CHECK(e->count == 2 && e->entries[0].score == 900 && strcmp(e->entries[0].initials, "B.B") == 0);
    CHECK(scores_table(&b, MODE_ENDLESS, DIFFICULTY_INSANE)->count == 0);   /* no wave: not a full entry */
    CHECK(strcmp(b.last_initials, "Q..") == 0 && b.daily_date == 20261126);
    scores_clear(&b);
    char many[2048] = "";
    for (int i = 0; i < 15; i++) {
        char line[64];
        SDL_snprintf(line, sizeof line, "endless_hard_%d = %d 3 ABC 0\n", i + 1, 100 + i);
        SDL_strlcat(many, line, sizeof many);
    }
    scores_parse(&b, many);
    CHECK(scores_table(&b, MODE_ENDLESS, DIFFICULTY_HARD)->count == SCORES_TOP);

    /* 0.18: the game's mark. Kept through the file; a line without one
     * (written before 0.18) reads as 0; out-of-range numbers are clamped. */
    scores_clear(&b);
    ScoreEntry marked = entry(5000, 4, "MRK");
    marked.mark = 2;
    scores_insert(&b, MODE_ENDLESS, DIFFICULTY_EASY, &marked);
    len = scores_format(&b, text, sizeof text);
    CHECK(len > 0 && strstr(text, "endless_easy_1 = 5000 4 MRK 1 2\n") != NULL);
    static Scores c;
    scores_clear(&c);
    scores_parse(&c, text);
    CHECK(tables_equal(&b, &c) && scores_table(&c, MODE_ENDLESS, DIFFICULTY_EASY)->entries[0].mark == 2);
    scores_clear(&c);
    scores_parse(&c, "classic_hard_1 = 700 3 OLD 1\nclassic_hard_2 = 600 3 BIG 1 500\nclassic_hard_3 = 500 3 NEG 1 -4\n");
    const ScoreTable *h = scores_table(&c, MODE_CLASSIC, DIFFICULTY_HARD);
    CHECK(h->count == 3 && h->entries[0].mark == 0 && h->entries[1].mark == 99 && h->entries[2].mark == 0);

    /* A real file, next to the test binary (never the player's). */
    char path[1024];
    if (!asset_path(path, sizeof path, "test_scores.cfg")) {
        CHECK(false);
        return;
    }
    SDL_RemovePath(path);
    CHECK(!scores_read_file(&b, path));   /* missing: empty tables */
    CHECK(scores_table(&b, MODE_CLASSIC, DIFFICULTY_NORMAL)->count == 0);
    s.dirty = true;
    CHECK(scores_write_file(&s, path) && !s.dirty);
    CHECK(scores_read_file(&b, path));
    CHECK(tables_equal(&s, &b));
    SDL_RemovePath(path);
}

/* Engine 0.16: the modes a game offers (its game/modes.def; CAMPAIGN is
 * optional), stepping over the rest; a campaign table in the score file;
 * a game's records (stats labelled "") kept but not shown. */
static void test_modes(void)
{
    CHECK(game_mode_offered(MODE_CLASSIC));
    /* NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): a value outside the enum, on purpose: the test is that it is refused */
    CHECK(!game_mode_offered((GameMode)-1) && !game_mode_offered(MODE_COUNT));
    int offered = 0;
    for (int m = 0; m < MODE_COUNT; m++) {
        CHECK(strcmp(game_mode_name((GameMode)m), "?") != 0);   /* listed or not, a mode has words */
        offered += game_mode_offered((GameMode)m) ? 1 : 0;
    }
    CHECK(strcmp(game_mode_name(MODE_COUNT), "?") == 0);
    /* Stepping visits every offered mode once a round, and never another. */
    GameMode m = MODE_CLASSIC;
    for (int k = 0; k < offered; k++) {
        m = game_mode_step(m, +1);
        CHECK(game_mode_offered(m));
    }
    CHECK(m == MODE_CLASSIC);
    CHECK(game_mode_step(game_mode_step(MODE_CLASSIC, -1), +1) == MODE_CLASSIC);
    CHECK(game_mode_offered(game_mode_step(MODE_CAMPAIGN, +1)) && game_mode_offered(game_mode_step((GameMode)99, -1)));

    /* The campaign's own table, kept apart from the others and read back. */
    static Scores s, b;
    scores_clear(&s);
    const ScoreEntry e = { .score = 4321, .wave = 3, .ship = 0, .initials = "CMP" };
    CHECK(scores_insert(&s, MODE_CAMPAIGN, DIFFICULTY_NORMAL, &e) == 0);
    CHECK(scores_best(&s, MODE_CAMPAIGN, DIFFICULTY_NORMAL) == 4321 && scores_best(&s, MODE_DAILY, DIFFICULTY_NORMAL) == 0);
    char text[1024];
    CHECK(scores_format(&s, text, sizeof text) > 0 && strstr(text, "campaign_normal_1") != NULL);
    scores_clear(&b);
    scores_parse(&b, text);
    CHECK(tables_equal(&s, &b));

    /* Records: a stat is shown unless its label is "". */
    for (int i = 0; i < STAT_COUNT; i++) CHECK(stats_shown((StatId)i) == (stats_label((StatId)i)[0] != '\0'));
    CHECK(!stats_shown((StatId)-1));
}

/* M14 review fixes: (1) FIRE, USE, the slots and PAUSE can't take a key or
 * button the menu's directions use (FIRE on Up would confirm instead of
 * moving); MOVE may share them (the arrows move both). (2) The score file
 * keeps the BEST 10 lines in any order, and out-of-range numbers are safe. */
static void test_review_fixes(void)
{
#ifdef PERDIA_DEFAULT_ACTIONS
    Input in;
    input_init(&in);
    CHECK(!input_bind_key(&in, ACTION_FIRE, 1, SDL_SCANCODE_UP));
    CHECK(!input_bind_key(&in, ACTION_MENU, 1, SDL_SCANCODE_S));
    CHECK(!input_bind_button(&in, ACTION_DASH, 1, SDL_GAMEPAD_BUTTON_DPAD_UP));
    CHECK(input_bind_key(&in, ACTION_MOVE_LEFT, 1, SDL_SCANCODE_UP));
    CHECK(input_bind_key(&in, ACTION_FIRE, 1, SDL_SCANCODE_K));
    CHECK(input_bind_button(&in, ACTION_DASH, 1, SDL_GAMEPAD_BUTTON_SOUTH));   /* sharing CONFIRM's button is fine */
    input_shutdown(&in);
#endif

    static Scores s;
    scores_clear(&s);
    char text[2048] = "";
    for (int k = 1; k <= 12; k++) {   /* 12 lines, worst first: only the best 10 survive */
        char line[96];
        SDL_snprintf(line, sizeof line, "classic_normal_%d = %d %d ABC 0\n", k, k * 100, k);
        SDL_strlcat(text, line, sizeof text);
    }
    SDL_strlcat(text, "endless_hard_1 = 99999999999999999999 -5 ZZZZZZ 7\n", sizeof text);
    SDL_strlcat(text, "endless_hard_2 = nonsense\n", sizeof text);
    scores_parse(&s, text);
    const ScoreTable *t = scores_table(&s, MODE_CLASSIC, DIFFICULTY_NORMAL);
    CHECK(t->count == SCORES_TOP && t->entries[0].score == 1200 && t->entries[SCORES_TOP - 1].score == 300);
    const ScoreTable *h = scores_table(&s, MODE_ENDLESS, DIFFICULTY_HARD);
    CHECK(h->count == 1 && h->entries[0].score == 999999999 && h->entries[0].wave == 0);
}

/* M15: the tuning table. Every number has a unique name, a range that
 * holds its baked value, and starts at that value; the file reader sets,
 * clamps and ignores as documented, and tuning_reset puts it all back. */
static void test_tuning(void)
{
    int numbers = 0;
    for (int k = 0; k < tuning_count(); k++) {
        const TuneInfo *i = tuning_info(k);
        REQUIRE(i != NULL && i->key != NULL);   /* both read below */
        if (i->type == TUNE_SECTION) continue;
        numbers++;
        CHECK(i->doc != NULL && i->doc[0] != '\0');   /* every number says what it means */
        CHECK(i->lo <= i->hi);
        CHECK(i->count >= 1 && i->count <= TUNING_MAX_COLS);
        for (int c = 0; c < i->count; c++) {   /* M16: per-type entries have a value per column */
            double v = (i->type == TUNE_FLOAT) ? (double)((const float *)((const char *)&tune + i->offset))[c]
                                               : (double)((const int *)((const char *)&tune + i->offset))[c];
            CHECK(v >= i->lo && v <= i->hi);
        }
        for (int j = k + 1; j < tuning_count(); j++) CHECK(SDL_strcmp(i->key, tuning_info(j)->key) != 0);
    }
    CHECK(numbers > 100 && tuning_is_baked(&tune));

    static Tuning t;
    tuning_reset(&t);
    /* Three numbers to write to, whatever the game calls them (the list is
     * the engine's and the game's together, and no game has to have a
     * number of any particular name): the first single int, to push past
     * its range, and the first two single decimal numbers, one to set and
     * one to give a word instead of a number. */
    const TuneInfo *whole = NULL, *real = NULL, *other = NULL;
    for (int k = 0; k < tuning_count(); k++) {
        const TuneInfo *i = tuning_info(k);
        if (i->count != 1) continue;
        if (i->type == TUNE_INT && whole == NULL) whole = i;
        else if (i->type == TUNE_FLOAT && real == NULL) real = i;
        else if (i->type == TUNE_FLOAT && other == NULL) other = i;
    }
    CHECK(whole != NULL && real != NULL && other != NULL);
    if (whole == NULL || real == NULL || other == NULL) return;
    /* A value inside the first one's range that is not the one it has:
     * its lowest or its highest allowed. */
    const float *baked = (const float *)((const char *)&tune + real->offset);
    const float fresh = (*baked == (float)real->lo) ? (float)real->hi : (float)real->lo;
    char text[256];
    SDL_snprintf(text, sizeof text, "%s = %.9g\nno_such_number = 5\n%s = 999999\n%s = fast\n", real->key, (double)fresh, whole->key, other->key);
    int set = tuning_parse(&t, text);
    /* Each number sits 'offset' bytes into the struct: step there as bytes
     * (char *), then read it as what it is. */
    CHECK(set == 2 && *(const float *)((const char *)&t + real->offset) == fresh && !tuning_is_baked(&t));
    CHECK(*(const int *)((const char *)&t + whole->offset) == (int)whole->hi);   /* clamped to its max */
    CHECK(*(const float *)((const char *)&t + other->offset) == *(const float *)((const char *)&tune + other->offset));   /* not a number: unchanged */
    tuning_reset(&t);
    CHECK(tuning_is_baked(&t));
}

/* The benchmark's arithmetic (core/bench.h): frames go into a histogram of
 * 0.02 ms bins, the percentiles come out of it, and the sums and peaks add
 * up. And every scene of the list a benchmark of this game would run (the
 * game's own, or the default one) can be shown: it has a name, a mode and a
 * difficulty that exist. */
static void test_bench(void)
{
    static BenchStats s;   /* static: the histogram is 10 KB; zeroed at start */
    /* 99 frames of 2 ms and one of 30 ms: the median is a 2 ms frame, the
     * worst one is in the last hundredth. */
    for (int i = 0; i < 100; i++) {
        const BenchFrame f = { .frame_ms = (i == 50) ? 30.0 : 2.0, .update_ms = 0.5, .draw_ms = 0.25, .submit_ms = 1.0, .ticks = i % 2 };
        bench_stats_add(&s, &f, (Uint32)(1000 + i), (Uint32)(i % 7));
    }
    CHECK(s.frames == 100 && s.ticks == 50 && s.frame_max == 30.0);
    CHECK(s.frame_sum > 227.9 && s.frame_sum < 228.1 && s.update_sum > 49.9 && s.update_sum < 50.1);
    CHECK(s.draw_max == 0.25 && s.submit_max == 1.0 && s.max_vertices == 1099 && s.max_runs == 6);
    const double p50 = bench_stats_percentile(&s, 50), p95 = bench_stats_percentile(&s, 95), p99 = bench_stats_percentile(&s, 99);
    CHECK(p50 > 1.98 && p50 < 2.04 && p95 > 1.98 && p95 < 2.04);   /* the middle of the 2 ms bin, give or take a bin */
    CHECK(p99 > 29.9 && p99 < 30.1);
    /* A frame slower than the histogram reaches lands in its last bin. */
    const BenchFrame slow = { .frame_ms = 500.0 };
    static BenchStats one;
    bench_stats_add(&one, &slow, 0, 0);
    CHECK(one.hist[BENCH_BINS - 1] == 1 && one.frame_max == 500.0);
    static BenchStats none;
    CHECK(bench_stats_percentile(&none, 50) > 0.0);   /* no frames: no crash, a number */
    CHECK(bench_bound_by(&none, true) == BENCH_BOUND_UNKNOWN && bench_cpu_ms(&none) == 0.0);

    int count = 0;
    const BenchScene *scenes = bench_scenes(&count);
    CHECK(scenes != NULL && count >= 1);
    for (int i = 0; i < count; i++) {
        CHECK(scenes[i].name != NULL && scenes[i].name[0] != '\0');
        CHECK(scenes[i].mode >= 0 && scenes[i].mode < MODE_COUNT);
        CHECK(scenes[i].difficulty >= 0 && scenes[i].difficulty < DIFFICULTY_COUNT && scenes[i].wave >= 0);
    }
}

/* The craft earned are saved by position; the keys before engine 0.28
 * (named after the sample's craft) are no longer read (0.32). */
static void test_save_ship_keys(void)
{
    SaveData a, b;
    save_defaults(&a);
    for (int s = 1; s < SHIP_COUNT; s++) a.settings.ship_unlocked[s] = (s % 2) == 1;
    static char text[SAVE_TEXT_MAX];
    CHECK(save_format(&a, text, sizeof text) > 0);
    CHECK(SDL_strstr(text, "ship_fast_unlocked") == NULL && SDL_strstr(text, "ship_heavy_unlocked") == NULL);
    CHECK(SDL_strstr(text, "ship_1_unlocked") == NULL);   /* the first craft is always open */
    if (SHIP_COUNT > 1) CHECK(SDL_strstr(text, "ship_2_unlocked = 1") != NULL);
    if (SHIP_COUNT > 2) CHECK(SDL_strstr(text, "ship_3_unlocked = 0") != NULL);
    save_defaults(&b);
    save_parse(&b, text);
    for (int s = 1; s < SHIP_COUNT; s++) CHECK(b.settings.ship_unlocked[s] == a.settings.ship_unlocked[s]);

    /* A save written before 0.28: its old names are ignored (the craft must be earned again). */
    save_defaults(&b);
    save_parse(&b, "ship_fast_unlocked = 1\nship_heavy_unlocked = 1\n");
    if (SHIP_COUNT > 1) CHECK(!b.settings.ship_unlocked[1]);
    if (SHIP_COUNT > 2) CHECK(!b.settings.ship_unlocked[2]);
    save_parse(&b, "ship_2_unlocked = 1\nship_99_unlocked = 1\n");   /* a craft the game lacks: ignored */
    if (SHIP_COUNT > 1) CHECK(b.settings.ship_unlocked[1]);
}

/* Engine 0.28: GAME_CONTROLS_VERSION. Bindings saved under an older version
 * of the game's controls give way to the defaults; the same or a newer one
 * keeps them. */
static void test_controls_version(void)
{
    const int v = save_controls_version();
    CHECK(v >= 0);
    Action first = ACTION_COUNT;   /* the game's first action a player can bind */
    for (int a = 0; a < ACTION_GAME_COUNT && first == ACTION_COUNT; a++) {
        if (input_action_rebindable((Action)a)) first = (Action)a;
    }
    if (first == ACTION_COUNT) return;   /* a game with nothing to bind */
    SaveData a, b;
    save_defaults(&a);
    CHECK(a.settings.controls_version == v);
    const int changed = input_default_key(first, 0) == SDL_SCANCODE_J ? (int)SDL_SCANCODE_K : (int)SDL_SCANCODE_J;
    a.settings.keys[first][0] = changed;
    a.settings.mice[first]    = INPUT_MOUSE_MIDDLE;
    static char text[SAVE_TEXT_MAX];
    CHECK(save_format(&a, text, sizeof text) > 0);
    char line[48];
    SDL_snprintf(line, sizeof line, "controls_version = %d\n", v);
    CHECK(SDL_strstr(text, line) != NULL);
    save_defaults(&b);
    save_parse(&b, text);   /* the game's own version: the player's keys stay */
    CHECK(b.settings.keys[first][0] == changed && b.settings.mice[first] == INPUT_MOUSE_MIDDLE);

    /* The game moves its controls on (a version above the saved one). */
    Settings s = b.settings;
    s.difficulty = DIFFICULTY_HARD;
    CHECK(save_controls_upgrade(&s, v + 1) && s.controls_version == v + 1);
    CHECK(s.keys[first][0] == (int)input_default_key(first, 0));
    CHECK(s.mice[first] == input_default_mouse(first));
    CHECK(s.difficulty == DIFFICULTY_HARD);   /* only the bindings go back */
    s.keys[first][0] = changed;
    CHECK(!save_controls_upgrade(&s, v + 1) && s.keys[first][0] == changed);   /* the same version: kept */
    CHECK(!save_controls_upgrade(&s, v) && s.keys[first][0] == changed);       /* an older game reading a newer save */
    if (v == 0) {   /* a save from before 0.28 has no version line: version 0, kept */
        save_defaults(&b);
        char old[64];
        SDL_snprintf(old, sizeof old, "key_%s_1 = %d\n", input_action_save_name(first), changed);
        save_parse(&b, old);
        CHECK(b.settings.keys[first][0] == changed && b.settings.controls_version == 0);
    }
}

/* Engine 0.28: the screens' colours by role (ui/theme.h). The defaults are
 * the colours the screens always had; a theme set in their place is what a
 * menu draws with. */
static bool colour_is(Color c, float r, float g, float b, float a)
{
    return SDL_fabsf(c.r - r) < 1e-6f && SDL_fabsf(c.g - g) < 1e-6f && SDL_fabsf(c.b - b) < 1e-6f && SDL_fabsf(c.a - a) < 1e-6f;
}

/* How many collected vertices are pure green or pure blue (the test theme's
 * selected and item colours, at any brightness). */
static void count_test_colours(const Renderer *r, int *green, int *blue)
{
    Uint32 count = 0;
    const Vertex *v = renderer_collected(r, &count);
    *green = *blue = 0;
    for (Uint32 i = 0; v != NULL && i < count; i++) {
        if (v[i].r == 0.0f && v[i].b == 0.0f && v[i].g > 0.0f) (*green)++;
        if (v[i].r == 0.0f && v[i].g == 0.0f && v[i].b > 0.0f) (*blue)++;
    }
}

static void test_ui_theme(void)
{
    UiTheme d;
    ui_theme_defaults(&d);
    /* The holographic HUD: near-white with a cyan tint, dim cool labels, a pale amber accent, no magenta. */
    CHECK(colour_is(d.text, 0.82f, 0.93f, 1.0f, 1.0f) && colour_is(d.hint, 0.45f, 0.6f, 0.7f, 0.85f));
    CHECK(colour_is(d.best, 1.0f, 0.86f, 0.6f, 1.0f) && colour_is(d.warning, 1.0f, 0.5f, 0.32f, 1.0f));
    CHECK(colour_is(d.line, 0.6f, 0.85f, 0.95f, 0.75f) && colour_is(d.line_dim, 0.45f, 0.6f, 0.7f, 0.55f));
    CHECK(d.heading.b >= d.heading.r && d.selected.b >= d.selected.r && d.selected.g >= d.selected.r);   /* cool, not magenta */
    CHECK(d.face == MENU_FACE_REAL && d.heading_face == MENU_FACE_REAL_BOLD && d.layer == RENDER_LAYER_UI);
    CHECK(d.selector == UI_SELECT_HOLO && d.frame == UI_FRAME_FACETED && d.frame_chamfer > 0.0f && d.line_width > 0.0f);
    CHECK(d.row_numbers && !d.title_effects && d.heading_strokes && d.corner_label);
    /* The neon preset: exactly the look every game had before. */
    UiTheme n;
    SDL_memset(&n, 0xff, sizeof n);   /* rubbish first: every field must be written */
    ui_theme_neon(&n);
    CHECK(colour_is(n.heading, 1.0f, 0.25f, 0.8f, 1.0f) && colour_is(n.selected, 1.0f, 0.3f, 0.85f, 1.0f));
    CHECK(colour_is(n.item, 0.35f, 0.75f, 0.9f, 1.0f) && colour_is(n.hint, 0.3f, 0.6f, 0.8f, 0.7f));
    CHECK(colour_is(n.panel, 0.02f, 0.01f, 0.06f, 0.95f) && colour_is(n.best, 1.0f, 0.82f, 0.3f, 1.0f));
    CHECK(n.face == MENU_FACE_DISPLAY && n.heading_face == MENU_FACE_DISPLAY && n.layer == RENDER_LAYER_SCENE);
    CHECK(n.selector == UI_SELECT_CHEVRONS && n.frame == UI_FRAME_NONE && !n.row_numbers);
    CHECK(n.title_effects && !n.heading_strokes && !n.corner_label);
    UiTheme n2;
    ui_theme_neon(&n2);
    CHECK(same_bytes(&n, &n2, sizeof n));   /* no padding: alike byte for byte */
#ifndef GAME_UI_THEME
    CHECK(same_bytes(ui_theme(), &d, sizeof d));   /* a game without the hook: the defaults */
#endif
    static Renderer r;
    static Vertex buffer[8192];
    /* Zeroed, as ui/menu.h asks: menu_init leaves the look (text_size, row_height, gap) alone,
     * and a stack Menu left uninitialised draws its words at whatever size the stack held. */
    Menu m = {0};
    menu_init(&m, 2, 0);
    const MenuItemView items[2] = { { "PLAY", NULL, 0, 0 }, { "QUIT", NULL, 0, 0 } };
    int green = 0, blue = 0;
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    menu_draw(&m, &r, items, 300.0f, 0.0f, 0.0f);
    count_test_colours(&r, &green, &blue);
    CHECK(renderer_stats(&r).vertices > 0 && green == 0 && blue == 0);

    UiTheme mine = d;
    mine.selected = (Color){ 0.0f, 1.0f, 0.0f, 1.0f };
    mine.item     = (Color){ 0.0f, 0.0f, 1.0f, 1.0f };
    ui_theme_set(&mine);
    CHECK(colour_is(ui_theme()->selected, 0.0f, 1.0f, 0.0f, 1.0f));
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    menu_draw(&m, &r, items, 300.0f, 0.0f, 0.0f);
    count_test_colours(&r, &green, &blue);
    CHECK(renderer_stats(&r).dropped == 0 && green > 0 && blue > 0);   /* PLAY selected (green), QUIT an item (blue) */
    ui_theme_set(NULL);   /* back to the defaults and the game's hook */
#ifndef GAME_UI_THEME
    CHECK(same_bytes(ui_theme(), &d, sizeof d));
#endif
}

/* Engine 0.28: a snapshot run (or a benchmark) never pauses when its
 * window has no focus; a player's game in play does. */
static void test_focus_pause(void)
{
    CHECK(app_pauses_on_focus_loss(false, STATE_PLAY));
    CHECK(!app_pauses_on_focus_loss(true, STATE_PLAY));
    CHECK(!app_pauses_on_focus_loss(false, STATE_TITLE) && !app_pauses_on_focus_loss(false, STATE_PAUSE));
}

/* systems/worldchanges.h: changes by chunk, kept sorted, forgotten by an
 * explicit policy when full. */
static void test_worldchanges(void)
{
    static WorldChanges c;   /* static: 96 KB, kept out of the stack frame */
    worldchanges_init(&c, WORLDCHANGES_FORGET_FARTHEST);
    int state = -1, n = -1;
    CHECK(!worldchanges_get(&c, 5, 0, &state) && state == -1 && worldchanges_of_chunk(&c, 5, &n) == NULL && n == 0);
    CHECK(worldchanges_set(&c, 5, 2, 7) && worldchanges_set(&c, -3, 0, 1) && worldchanges_set(&c, 5, 0, 9) && worldchanges_set(&c, 5, 2, 8));
    CHECK(c.count == 3 && worldchanges_get(&c, 5, 2, &state) && state == 8 && worldchanges_get(&c, -3, 0, NULL));
    CHECK(!worldchanges_get(&c, 5, 1, NULL) && !worldchanges_get(&c, 4, 0, NULL));
    const WorldChange *run = worldchanges_of_chunk(&c, 5, &n);   /* the chunk's changes side by side, by index */
    CHECK(run != NULL && n == 2 && run[0].index == 0 && run[0].state == 9 && run[1].index == 2);
    CHECK(worldchanges_unset(&c, 5, 0) && !worldchanges_unset(&c, 5, 0) && !worldchanges_get(&c, 5, 0, NULL) && c.count == 2);
    for (int i = 1; i < c.count; i++) CHECK(c.items[i - 1].chunk <= c.items[i].chunk);
    CHECK(worldchanges_set(&c, LONG_MIN, 0, 1) && worldchanges_set(&c, LONG_MAX, INT_MIN, 2) && worldchanges_get(&c, LONG_MAX, INT_MIN, &state) && state == 2);

    /* Full, FARTHEST: the change farthest from the new one's chunk goes,
     * the oldest of those if two are as far (chunks 0 and 2000 from 1000). */
    worldchanges_clear(&c);
    for (int i = 0; i < WORLDCHANGES_MAX - 2; i++) CHECK(worldchanges_set(&c, 500 + i % 1000, i / 1000, 1));
    CHECK(worldchanges_set(&c, 2000, 0, 1) && worldchanges_set(&c, 0, 0, 1) && c.count == WORLDCHANGES_MAX);
    CHECK(worldchanges_set(&c, 1000, 9, 1) && !worldchanges_get(&c, 2000, 0, NULL) && worldchanges_get(&c, 0, 0, NULL));
    CHECK(worldchanges_set(&c, 1000, 9, 2) && c.forgotten == 1);   /* known already: no room needed, nothing forgotten */
    CHECK(worldchanges_set(&c, 1000, 10, 1) && !worldchanges_get(&c, 0, 0, NULL) && c.count == WORLDCHANGES_MAX && c.forgotten == 2);
    for (int i = 1; i < c.count; i++) {
        const WorldChange *a = &c.items[i - 1], *b = &c.items[i];
        CHECK(a->chunk < b->chunk || (a->chunk == b->chunk && a->index < b->index));
    }

    /* OLDEST: the first written goes, even if it was near; rewriting a
     * change makes it new again. The stamps may wrap round. */
    worldchanges_init(&c, WORLDCHANGES_FORGET_OLDEST);
    c.next_stamp = UINT_MAX - 10u;
    for (int i = 0; i < WORLDCHANGES_MAX; i++) CHECK(worldchanges_set(&c, i, 0, 1));
    CHECK(worldchanges_set(&c, 0, 0, 3));                                    /* chunk 0 rewritten: chunk 1 is the oldest now */
    CHECK(worldchanges_set(&c, -1, 0, 1) && worldchanges_get(&c, 0, 0, &state) && state == 3 && !worldchanges_get(&c, 1, 0, NULL));

    /* NOTHING: full, a new change is refused and counted; known ones still change. */
    worldchanges_init(&c, WORLDCHANGES_FORGET_NOTHING);
    for (int i = 0; i < WORLDCHANGES_MAX; i++) CHECK(worldchanges_set(&c, 0, i, 1));
    CHECK(!worldchanges_set(&c, 1, 0, 1) && !worldchanges_get(&c, 1, 0, NULL) && c.forgotten == 1);
    CHECK(worldchanges_set(&c, 0, 17, 5) && worldchanges_get(&c, 0, 17, &state) && state == 5);
    CHECK(worldchanges_of_chunk(&c, 0, &n) == &c.items[0] && n == WORLDCHANGES_MAX);
}

/* TD-015: what the hooks are told. A stack made by hand (state_view only
 * reads it), the way the screens push them. */
static ScreenView view_of(int count, const StateId *ids)
{
    StateStack s = { .count = count };
    for (int i = 0; i < count; i++) s.items[i] = ids[i];
    return state_view(&s);
}

static void test_screen_view(void)
{
    const ScreenView none = view_of(0, NULL);
    CHECK(none.top == STATE_COUNT && none.shown == STATE_COUNT && !none.game_shown && !none.backdrop_shown && !none.game_waiting);

    const ScreenView title = view_of(1, (const StateId[]){ STATE_TITLE });
    CHECK(title.shown == STATE_TITLE && title.backdrop_shown && title.title_loop_shown && !title.game_shown && !title.game_waiting);
    const ScreenView title_settings = view_of(2, (const StateId[]){ STATE_TITLE, STATE_SETTINGS });
    CHECK(title_settings.shown == STATE_SETTINGS && title_settings.backdrop_shown && !title_settings.title_loop_shown);
    CHECK(title_settings.bottom == STATE_TITLE && !title_settings.game_waiting);

    const ScreenView paused = view_of(2, (const StateId[]){ STATE_PLAY, STATE_PAUSE });
    CHECK(paused.top == STATE_PAUSE && paused.shown == STATE_PLAY && paused.game_shown && paused.game_waiting && !paused.backdrop_shown);
    /* SETTINGS over a paused game: the backdrop is drawn, but the game waits
     * underneath, so a game keeps its pictures (TD-015). */
    const ScreenView paused_settings = view_of(3, (const StateId[]){ STATE_PLAY, STATE_PAUSE, STATE_SETTINGS });
    CHECK(paused_settings.shown == STATE_SETTINGS && !paused_settings.game_shown && paused_settings.game_waiting);
    CHECK(paused_settings.backdrop_shown && paused_settings.bottom == STATE_PLAY);
    const ScreenView demo = view_of(1, (const StateId[]){ STATE_DEMO });
    CHECK(demo.game_shown && demo.game_waiting && !demo.title_loop_shown);
    const ScreenView name = view_of(2, (const StateId[]){ STATE_PLAY, STATE_NAME_ENTRY });
    CHECK(!name.game_shown && name.game_waiting && name.backdrop_shown);

    /* 'in_menus' as GAME_ART_WANTED was always given it: one of six screens on top. */
    for (int id = 0; id < STATE_COUNT; id++) {
        const bool in_menus = id == STATE_TITLE || id == STATE_LAUNCH || id == STATE_ACHIEVEMENTS || id == STATE_HISCORES || id == STATE_HOWTO || id == STATE_SLOTS;
        const ScreenView v = view_of(2, (const StateId[]){ STATE_TITLE, (StateId)id });
        if (id != STATE_PAUSE) CHECK(v.title_loop_shown == in_menus);   /* (pause is only ever opened over a game) */
    }
}

/* TD-015: the Daily's day, in UTC unless the game keeps local days. */
static void test_daily_day(void)
{
    CHECK(game_mode_daily_date(0, false) == 19700101);
    SDL_DateTime late = { .year = 2026, .month = 11, .day = 29, .hour = 23, .minute = 30 };
    SDL_Time t = 0;
    CHECK(SDL_DateTimeToTime(&late, &t));
    CHECK(game_mode_daily_date(t, false) == 20261129);
    CHECK(game_mode_daily_date(t + 3600 * SDL_NS_PER_SECOND, false) == 20261130);   /* an hour later: past midnight */
    SDL_DateTime here;
    CHECK(SDL_TimeToDateTime(t, &here, true));   /* the system's own time zone */
    CHECK(game_mode_daily_date(t, true) == here.year * 10000 + here.month * 100 + here.day);
#ifdef GAME_DAILY_LOCAL_DAY
    CHECK(game_mode_daily_local());
#else
    CHECK(!game_mode_daily_local());   /* the default: unchanged, UTC */
#endif
    app_started_up(true);   /* unattended: a hook is handed NULL, and no folder is touched */
}

/* The folder GAME_STARTED_UP is handed (core/app_hooks.c, app_started_up_folder): an attended run
 * gets the save folder and may write; an unattended one gets nothing, unless it was given a
 * throwaway profile (PERDIA_SAVE_DIR): then that profile's folder, not writable. */
static void test_started_up_folder(void)
{
    const char *base = "test_systems_profile";   /* made in the working folder, removed again below */
    char folder[1024];
    bool writable = true;
    CHECK(SDL_setenv_unsafe("PERDIA_SAVE_DIR", base, 1) == 0);
    CHECK(app_started_up_folder(true, folder, sizeof folder, &writable) == folder && !writable);
    CHECK(strstr(folder, base) != NULL && folder[strlen(folder) - 1] == '/');   /* inside the profile */
    CHECK(SDL_GetPathInfo(folder, NULL));                                        /* the folder is there to read from */
    writable = false;
    CHECK(app_started_up_folder(false, folder, sizeof folder, &writable) == folder && writable);   /* attended: the same folder, writable */
    CHECK(SDL_unsetenv_unsafe("PERDIA_SAVE_DIR") == 0);
    CHECK(SDL_setenv_unsafe("PERDIA_SAVE_DIR", "", 1) == 0);   /* set but empty: no profile */
    writable = true;
    CHECK(app_started_up_folder(true, folder, sizeof folder, &writable) == NULL && !writable);   /* unattended and no profile: nothing */
    CHECK(SDL_unsetenv_unsafe("PERDIA_SAVE_DIR") == 0);
    /* Tidy up: the empty folders, innermost first (SDL_RemovePath removes only empty ones). */
    char path[1100];
    SDL_snprintf(path, sizeof path, "%s/%s/%s", base, GAME_SAVE_ORG, GAME_SAVE_APP);
    (void)SDL_RemovePath(path);
    SDL_snprintf(path, sizeof path, "%s/%s", base, GAME_SAVE_ORG);
    (void)SDL_RemovePath(path);
    (void)SDL_RemovePath(base);
}

int main(void)
{
    printf("test_systems\n");
    test_started_up_folder();
    test_bench();
    test_save_round_trip();
#ifdef PERDIA_DEFAULT_ACTIONS
    test_key_bindings();
    test_pad_bindings();
#endif
    test_game_actions();
    test_mouse_wheel();
    test_rack();
    test_worldchanges();
    test_game_settings();
    test_input_amount();
    test_save_tolerant();
    test_save_ship_keys();
    test_controls_version();
    test_ui_theme();
    test_focus_pause();
    test_screen_view();
    test_daily_day();
    test_save_file();
    test_menu();
    test_scores();
    test_modes();

    test_review_fixes();
    test_tuning();
    return test_finish();
}
