/* =============================================================================
 * states/settings.c: the settings screen (from the title or the pause menu)

 * Every change is applied straight away (app_apply_settings), so the
 * player sees and hears it; the file is written when leaving the screen.
 * The game's own settings (game/settings.def) have their rows after RENDER,
 * in the game's words. A game turns off the picture rows that mean nothing
 * to it with GAME_SETTINGS_NO_GRAPHICS, GAME_SETTINGS_NO_BACKGROUND,
 * GAME_SETTINGS_NO_BLOOM and GAME_SETTINGS_NO_CRT in game/game_info.h (no function): the menu then
 * shows the others, in the same order (settings_rows), and the setting of
 * a row left out is held at its default (save_settings_hold).
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * settings_layout_default, states/screen_tables.h): the backdrop, the
 * heading, the menu and the hint.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* settings_layout_default */

#include "core/app.h"
#include "core/config.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "core/pacing.h"   /* the FRAME RATE choices */
#include "core/words.h"    /* every word this screen prints (GAME_WORD_*), and the game's row switches (GAME_SETTINGS_NO_*) */

/* The engine's rows, then the game's settings (GAME_SETTING_COUNT rows from
 * ITEM_GAME), then ACCESSIBILITY, CONTROLS and BACK. */
enum {
    ITEM_GRAPHICS, ITEM_BACKGROUND, ITEM_BLOOM, ITEM_CRT,
    ITEM_MASTER_VOLUME, ITEM_MUSIC_VOLUME, ITEM_FULLSCREEN, ITEM_RENDER,
    ITEM_FRAME_RATE, ITEM_VSYNC, ITEM_PERF,   /* engine 0.32: core/pacing.h, ui/perf_overlay.h */
    ITEM_GAME,
    ITEM_ACCESS = ITEM_GAME + GAME_SETTING_COUNT, ITEM_CONTROLS, ITEM_BACK, ITEM_COUNT
};

/* (int): constants of two different enums, compared as plain ints (GCC's -Wenum-compare). */
_Static_assert((int)ITEM_COUNT <= (int)SETTINGS_ROWS_MAX, "settings_rows' callers size their arrays by SETTINGS_ROWS_MAX");
_Static_assert((int)ITEM_GAME == (int)SETTINGS_ROW_GAME, "the rows' numbers in states/screen_tables.h are this enum's");

static bool is_game_row(int item)
{
    /* At most GAME_SETTING_COUNT: never past Settings.game[], whatever save_game_settings() says. */
    const int shown = save_game_settings();   /* once: SDL_min would call it twice */
    return item >= ITEM_GAME && item - ITEM_GAME < SDL_min(shown, GAME_SETTING_COUNT);
}

int settings_rows(int rows[])
{
    int n = 0;
    for (int item = 0; item < ITEM_COUNT; item++) {
#ifdef GAME_SETTINGS_NO_GRAPHICS
        if (item == ITEM_GRAPHICS) continue;     /* a game with no pictures to switch to (no art files) */
#endif
#ifdef GAME_SETTINGS_NO_BACKGROUND
        if (item == ITEM_BACKGROUND) continue;   /* a game with no backdrop picture */
#endif
#ifdef GAME_SETTINGS_NO_BLOOM
        if (item == ITEM_BLOOM) continue;        /* a game with no glow to switch */
#endif
#ifdef GAME_SETTINGS_NO_CRT
        if (item == ITEM_CRT) continue;          /* a game the arcade tube's look does not suit */
#endif
        rows[n++] = item;
    }
    return n;
}

/* The row's item on menu row 'row' (ITEM_BACK for one past the rows: never asked). */
static int item_at(int row)
{
    int rows[ITEM_COUNT];
    const int n = settings_rows(rows);
    return (row >= 0 && row < n) ? rows[row] : ITEM_BACK;
}

void settings_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    /* A full screen of its own (not an overlay): the bright neon of the
     * title or game would shine through any dimming. */
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.settings_heading_y, tune.settings_heading_size)->words.lit = false;
    /* 14 rows (M11 added RENDER; 0.32 FRAME RATE, VSYNC, PERFORMANCE), fewer
     * units each when the game adds rows: the tuned spacing, or tighter when
     * the rows would not fit above the hint line (from 250 the last row then
     * ends clear of the hint at 1010), and smaller words to suit. */
    int rows[ITEM_COUNT];   /* only counted here: the rows this game shows */
    const float room = tune.settings_hint_y - tune.settings_menu_y - tune.settings_hint_size * 2.0f;
    const float row = SDL_min(tune.settings_row_height, room / (float)settings_rows(rows));
    ScreenPart *menu = screen_table_add(l, SCREEN_PART_MENU, 0, tune.settings_menu_y, SDL_min(tune.menu_text_size, row * 0.62f));
    menu->width = tune.settings_menu_width;
    menu->height = row;
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.settings_hint_y, tune.settings_hint_size);
}

static void settings_enter(App *app)
{
    int rows[ITEM_COUNT];
    menu_init(&app->screens.settings.menu, settings_rows(rows), 0);
    screen_open(SCREEN_SETTINGS, &app->screens.settings.layout, &app->screens.settings.menu);
}

/* Adds 'delta' to a stepped value and keeps it in 0..max. */
static void step(int *value, int delta, int max)
{
    *value = SDL_clamp(*value + delta, 0, max);
}

/* Changes the selected setting. 'delta' is -1 (left), +1 (right), or 0
 * (confirm: toggle a switch / go up one step, wrapping to 0 at the top). */
static void change(App *app, int item, int delta)
{
    Settings *s = &app->save.settings;
    if (is_game_row(item)) {   /* a game setting: left / right step (clamped), confirm goes round */
        const int g = item - ITEM_GAME;
        const int n = save_game_setting_count(g);
        s->game[g] = delta == 0 ? (s->game[g] + 1) % n : SDL_clamp(s->game[g] + delta, 0, n - 1);
        app_apply_settings(app);
        app_ui_sound(app, SFX_MENU_MOVE);
        return;
    }
    switch (item) {
    case ITEM_GRAPHICS:   s->sprites    = !s->sprites;    break;
    case ITEM_BACKGROUND: s->background = !s->background; break;
    case ITEM_BLOOM:      s->bloom      = !s->bloom;      break;
    case ITEM_CRT:        s->crt        = !s->crt;        break;
    case ITEM_FULLSCREEN: s->fullscreen = !s->fullscreen; break;
    case ITEM_RENDER:     s->render_native = !s->render_native; break;
    case ITEM_VSYNC:      s->vsync      = !s->vsync;      break;
    case ITEM_PERF:       s->show_perf  = !s->show_perf;  break;
    case ITEM_FRAME_RATE:   /* left / right step (clamped), confirm goes round */
        s->frame_cap = delta == 0 ? (s->frame_cap + 1) % PACE_CAP_COUNT : SDL_clamp(s->frame_cap + delta, 0, PACE_CAP_COUNT - 1);
        break;
    case ITEM_MASTER_VOLUME:
        if (delta == 0) s->master_volume = (s->master_volume + 1) % (SAVE_VOLUME_STEPS + 1);
        else            step(&s->master_volume, delta, SAVE_VOLUME_STEPS);
        break;
    case ITEM_MUSIC_VOLUME:
        if (delta == 0) s->music_volume = (s->music_volume + 1) % (SAVE_VOLUME_STEPS + 1);
        else            step(&s->music_volume, delta, SAVE_VOLUME_STEPS);
        break;
    default:
        return;
    }
    app_apply_settings(app);
    app_ui_sound(app, SFX_MENU_MOVE);   /* after the volume change, so it's heard at the new level */
}

static void leave(App *app)
{
    app_ui_sound(app, SFX_MENU_BACK);
    app_save(app);
    state_pop(app);
}

static void settings_update(App *app, float dt)
{
    Menu *m = &app->screens.settings.menu;
    screen_layout_place_menu(&app->screens.settings.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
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
        if (item_at(m->selected) == ITEM_ACCESS) {
            app_ui_sound(app, SFX_MENU_SELECT);
            state_push(app, STATE_ACCESS);
            return;
        }
        if (item_at(m->selected) == ITEM_CONTROLS) {
            app_ui_sound(app, SFX_MENU_SELECT);
            state_push(app, STATE_CONTROLS);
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

static void settings_draw(App *app, float alpha)
{
    const Settings *s = &app->save.settings;
    MenuItemView every[ITEM_COUNT] = {
        [ITEM_GRAPHICS]      = { GAME_WORD_SET_GRAPHICS,   s->sprites ? GAME_WORD_SET_SPRITES : GAME_WORD_SET_VECTOR, 0, 0 },
        [ITEM_BACKGROUND]    = { GAME_WORD_SET_BACKGROUND, on_off(s->background), 0, 0 },
        [ITEM_BLOOM]         = { GAME_WORD_SET_GLOW,       on_off(s->bloom), 0, 0 },
        [ITEM_CRT]           = { GAME_WORD_SET_CRT,        on_off(s->crt), 0, 0 },
        [ITEM_MASTER_VOLUME] = { GAME_WORD_SET_VOLUME,     NULL, s->master_volume, SAVE_VOLUME_STEPS },
        [ITEM_MUSIC_VOLUME]  = { GAME_WORD_SET_MUSIC,      NULL, s->music_volume, SAVE_VOLUME_STEPS },
        [ITEM_FULLSCREEN]    = { GAME_WORD_SET_FULLSCREEN, on_off(s->fullscreen), 0, 0 },
        [ITEM_RENDER]        = { GAME_WORD_SET_RENDER,     s->render_native ? GAME_WORD_SET_NATIVE : GAME_WORD_SET_1080P, 0, 0 },
        [ITEM_FRAME_RATE]    = { GAME_WORD_SET_FRAME_RATE, pacing_cap_word(s->frame_cap), 0, 0 },
        [ITEM_VSYNC]         = { GAME_WORD_SET_VSYNC,      on_off(s->vsync), 0, 0 },
        [ITEM_PERF]          = { GAME_WORD_SET_PERF,       on_off(s->show_perf), 0, 0 },
        [ITEM_ACCESS]        = { GAME_WORD_ROW_ACCESS,     NULL, 0, 0 },
        [ITEM_CONTROLS]      = { GAME_WORD_ROW_CONTROLS,   NULL, 0, 0 },
        [ITEM_BACK]          = { GAME_WORD_BACK,           NULL, 0, 0 },
    };
    /* The game's own settings: their words, or a bar. */
    static char words[SAVE_GAME_SETTINGS_MAX][32];   /* static: the views point at these */
    for (int item = ITEM_GAME; item < ITEM_ACCESS; item++) {   /* (no rows at all when the game lists none) */
        const int g = item - ITEM_GAME, id = g;
        if (save_game_setting_word(id, s->game[g], words[g], sizeof words[g])) {
            every[ITEM_GAME + g] = (MenuItemView){ save_game_setting_label(id), words[g], 0, 0 };
        } else {
            every[ITEM_GAME + g] = (MenuItemView){ save_game_setting_label(id), NULL, s->game[g], save_game_setting_count(id) - 1 };
        }
    }
    /* The rows this game shows, in order: a copy of each from 'every'. */
    int rows[ITEM_COUNT];
    const int count = settings_rows(rows);
    MenuItemView items[ITEM_COUNT];
    for (int i = 0; i < count; i++) items[i] = every[rows[i]];
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_SETTINGS };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_SETTINGS,
        .hint    = GAME_WORD_HINT_SETTINGS,
        .menu    = &app->screens.settings.menu,
        .items   = items,
        .light   = 1.0f,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_lights,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &app->screens.settings.layout, &content);
}

const StateDef STATE_DEF_SETTINGS = {
    .name    = "settings",
    .overlay = false,
    .enter   = settings_enter,
    .update  = settings_update,
    .draw    = settings_draw,
};
