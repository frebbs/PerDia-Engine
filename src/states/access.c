/* =============================================================================
 * states/access.c: the accessibility screen (Settings > ACCESSIBILITY, M10)
 *
 * Five options that make the game easier to see or to play:
 *   REDUCE FLASHING  softer hit flashes and explosion glows, no fast blinking
 *   COLOUR AID       enemy shots, bombs and danger marks told apart by SHAPE
 *   GAME SPEED       100 / 85 / 70 %: the whole game runs slower (no hi-score)
 *   AUTO-FIRE        FIRE is held for you while playing
 *   HUD SIZE         a bigger in-game HUD
 *   SCREEN SHAKE     how hard the screen shakes (moved here from Settings)
 *
 * Like the settings screen, every change is applied at once
 * (app_apply_settings) and the file is written when leaving. A line under
 * the menu explains the selected option, since the names alone are short:
 * its words are the game's (GAME_ACCESS_NOTE_*, core/words.h, with
 * defaults in an arcade game's words). A game turns off the rows that mean
 * nothing to it with GAME_ACCESS_NO_AUTOFIRE, GAME_ACCESS_NO_COLOUR_AID and
 * GAME_ACCESS_NO_HUD_SIZE in game/game_info.h (no function): the menu then
 * shows the others, in the same order (access_rows).
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * access_layout_default, states/screen_tables.h): the backdrop, the
 * heading, the menu, the line about the selected option (a TEXT part,
 * ACCESS_TEXT_INFO) and the hint.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* access_layout_default, ACCESS_TEXT_INFO */

#include <stdio.h>   /* snprintf */
#include "core/app.h"
#include "core/config.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "core/words.h"    /* every word this screen prints (GAME_WORD_*, GAME_ACCESS_NOTE_*) and the game's row switches */

enum { ITEM_FLASHING, ITEM_COLOUR, ITEM_SPEED, ITEM_AUTOFIRE, ITEM_HUD, ITEM_SHAKE, ITEM_BACK, ITEM_COUNT };
/* (int): the two are constants of two different enums; compared as plain ints, as GCC asks. */
_Static_assert((int)ITEM_COUNT == (int)ACCESS_ROWS_MAX, "access_rows' callers size their arrays by ACCESS_ROWS_MAX");

/* What each option does, shown under the menu for the selected row: the
 * game's words, or the defaults (core/words.h). */
static const char *const INFO[ITEM_COUNT] = {
    [ITEM_FLASHING] = GAME_ACCESS_NOTE_FLASHING,
    [ITEM_COLOUR]   = GAME_ACCESS_NOTE_COLOUR_AID,
    [ITEM_SPEED]    = GAME_ACCESS_NOTE_SPEED,
    [ITEM_AUTOFIRE] = GAME_ACCESS_NOTE_AUTOFIRE,
    [ITEM_HUD]      = GAME_ACCESS_NOTE_HUD_SIZE,
    [ITEM_SHAKE]    = GAME_ACCESS_NOTE_SHAKE,
    [ITEM_BACK]     = "",
};

int access_rows(int rows[])
{
    int n = 0;
    for (int item = 0; item < ITEM_COUNT; item++) {
#ifdef GAME_ACCESS_NO_AUTOFIRE
        if (item == ITEM_AUTOFIRE) continue;   /* a game with nothing to hold down for the player */
#endif
#ifdef GAME_ACCESS_NO_COLOUR_AID
        if (item == ITEM_COLOUR) continue;     /* a game with no dangers told apart by colour */
#endif
#ifdef GAME_ACCESS_NO_HUD_SIZE
        if (item == ITEM_HUD) continue;        /* a game whose HUD has no size to choose */
#endif
        rows[n++] = item;
    }
    return n;
}

/* The option on menu row 'row' (ITEM_BACK for one past the rows: never asked). */
static int item_at(int row)
{
    int rows[ITEM_COUNT];
    const int n = access_rows(rows);
    return (row >= 0 && row < n) ? rows[row] : ITEM_BACK;
}

void access_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.access_heading_y, tune.access_heading_size)->words.lit = false;
    screen_table_add(l, SCREEN_PART_MENU, 0, tune.access_menu_y, 0.0f)->width = tune.access_menu_width;   /* the standard rows */
    /* What the selected option does, in the menu rows' colour. */
    screen_table_add(l, SCREEN_PART_TEXT, ACCESS_TEXT_INFO, tune.access_info_y, tune.access_info_size)->words.role = SCREEN_ROLE_ITEM;
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.access_hint_y, tune.access_hint_size);
}

static void access_enter(App *app)
{
    int rows[ITEM_COUNT];
    menu_init(&app->screens.access.menu, access_rows(rows), 0);
    screen_open(SCREEN_ACCESS, &app->screens.access.layout, &app->screens.access.menu);
}

/* Changes the selected option. 'delta' is -1 (left), +1 (right) or 0
 * (confirm: toggle a switch, or the next speed, wrapping round). */
static void change(App *app, int item, int delta)
{
    Settings *s = &app->save.settings;
    switch (item) {
    case ITEM_FLASHING: s->reduce_flashing = !s->reduce_flashing; break;
    case ITEM_COLOUR:   s->colour_aid      = !s->colour_aid;      break;
    case ITEM_AUTOFIRE: s->autofire        = !s->autofire;        break;
    case ITEM_HUD:      s->hud_large       = !s->hud_large;       break;
    case ITEM_SPEED:
        /* Right = faster, left = slower (as a volume bar: right is more). The steps go 100, 85,
         * 70 %, so a step UP is a lower speed: hence '- delta'. Confirm wraps round. */
        if (delta == 0) s->game_speed = (s->game_speed + 1) % SAVE_SPEED_STEPS;
        else            s->game_speed = SDL_clamp(s->game_speed - delta, 0, SAVE_SPEED_STEPS - 1);
        break;
    case ITEM_SHAKE:
        if (delta == 0) s->shake = (s->shake + 1) % (SAVE_SHAKE_STEPS + 1);
        else            s->shake = SDL_clamp(s->shake + delta, 0, SAVE_SHAKE_STEPS);
        break;
    default:
        return;
    }
    app_apply_settings(app);
    app_ui_sound(app, SFX_MENU_MOVE);
}

static void leave(App *app)
{
    app_ui_sound(app, SFX_MENU_BACK);
    app_save(app);
    state_pop(app);
}

static void access_update(App *app, float dt)
{
    Menu *m = &app->screens.access.menu;
    screen_layout_place_menu(&app->screens.access.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
    switch (menu_update(m, &app->input, dt)) {
    case MENU_EVENT_MOVED:
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_LEFT:
        change(app, item_at(m->selected), -1);
        break;
    case MENU_EVENT_RIGHT:
        change(app, item_at(m->selected), +1);
        break;
    case MENU_EVENT_CONFIRM:
        if (item_at(m->selected) == ITEM_BACK) {
            leave(app);
            return;
        }
        change(app, item_at(m->selected), 0);
        break;
    case MENU_EVENT_BACK:
        leave(app);
        return;
    case MENU_EVENT_NONE:
        break;
    }
}

static const char *on_off(bool on)
{
    return on ? GAME_WORD_ON : GAME_WORD_OFF;
}

static void access_draw(App *app, float alpha)
{
    const Settings *s = &app->save.settings;
    char speed[16];
    snprintf(speed, sizeof speed, "< %d%% >", save_speed_percent(s->game_speed));
    const MenuItemView every[ITEM_COUNT] = {
        [ITEM_FLASHING] = { GAME_WORD_ACCESS_FLASHING,   on_off(s->reduce_flashing), 0, 0 },
        [ITEM_COLOUR]   = { GAME_WORD_ACCESS_COLOUR_AID, on_off(s->colour_aid), 0, 0 },
        [ITEM_SPEED]    = { GAME_WORD_ACCESS_SPEED,      speed, 0, 0 },
        [ITEM_AUTOFIRE] = { GAME_WORD_ACCESS_AUTOFIRE,   on_off(s->autofire), 0, 0 },
        [ITEM_HUD]      = { GAME_WORD_ACCESS_HUD_SIZE,   s->hud_large ? GAME_WORD_ACCESS_HUD_LARGE : GAME_WORD_ACCESS_HUD_NORMAL, 0, 0 },
        [ITEM_SHAKE]    = { GAME_WORD_ACCESS_SHAKE,      NULL, s->shake, SAVE_SHAKE_STEPS },
        [ITEM_BACK]     = { GAME_WORD_BACK,              NULL, 0, 0 },
    };
    /* The rows this game shows, in order: a copy of each from 'every'. */
    int rows[ITEM_COUNT];
    const int count = access_rows(rows);
    MenuItemView items[ITEM_COUNT];
    for (int i = 0; i < count; i++) items[i] = every[rows[i]];
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_ACCESS };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_ACCESS,
        .hint    = GAME_WORD_HINT_ACCESS,
        .words   = { [ACCESS_TEXT_INFO] = INFO[item_at(app->screens.access.menu.selected)] },
        .menu    = &app->screens.access.menu,
        .items   = items,
        .light   = 1.0f,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_lights,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &app->screens.access.layout, &content);
}

const StateDef STATE_DEF_ACCESS = {
    .name    = "accessibility",
    .overlay = false,
    .enter   = access_enter,
    .update  = access_update,
    .draw    = access_draw,
};
