/* =============================================================================
 * tests/test_screens_menus.c: the screens that are a menu (pause, settings,
 * accessibility, controls, launch) as tables of parts: THE DEFAULT IS
 * UNCHANGED
 *
 * Headless, for the game this test is built with. The method is
 * tests/screen_test.h's: each screen's drawing as it was written up to
 * engine 0.53, before the screen was a table (ui/screen_layout.h), is
 * copied below as the REFERENCE (its file-level names given a prefix:
 * PA_, SE_, AC_, CO_, LA_), and the state's draw must give the same
 * vertices bit for bit, in a handful of cases each (selections, values,
 * the controls' two pages and their "press a key" state, an open and a
 * locked craft), and the numbers recorded for the starter
 * (re-recorded 2026-12-04 for the lit starter; the table of a game that is
 * not listed is simply not compared). The old drawing copies are kept as they
 * were written: do not bring the references up to date with the engine.
 * ============================================================================= */

#include "screen_test.h"
#include "core/project.h"   /* project_is_world: a world's pause menu says LEAVE */

#include <stdio.h>
#include "core/pacing.h"
#include "core/tuning.h"
#include "core/words.h"
#include "render/font.h"
#include "render/neon.h"
#include "states/launch_lines.h"
#include "states/screen_tables.h"
#include "ui/theme.h"

enum { CASES = 8 };   /* cases a screen (some use fewer) */
static const Uint64 TICKS[CASES] = { 0, 37, 200, 512, 900, 3000, 4321, 70000 };

/* ---- Pause: the reference ------------------------------------------------------- */

enum { PA_ITEM_RESUME, PA_ITEM_SETTINGS, PA_ITEM_QUIT, PA_ITEM_COUNT };

#define PA_HEADING (ui_theme()->heading)

#define PA_FRAME   (ui_theme()->subtitle)

static void PA_pause_draw(App *app, float alpha)
{
    (void)alpha;
    Renderer *r = &app->renderer;
    const float cx = (float)GAME_WIDTH * 0.5f;

    /* Darken the frozen game a little, then put the menu on a dark panel
     * with a neon frame, so it reads clearly over the bright field. */
    const Color dim = { 0.0f, 0.0f, 0.0f, 0.5f };
    renderer_rect(r, vec2(cx, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH, (float)GAME_HEIGHT, dim);

    const float top = tune.pause_panel_top, bottom = tune.pause_panel_bottom, half_w = tune.pause_panel_half_width;
    neon_panel(r, vec2(cx, (top + bottom) * 0.5f), vec2(half_w * 2.0f, bottom - top), PA_FRAME, tune.pause_panel_fill_alpha);   /* M12: the shared panel */

    font_draw_text(r, "PAUSED", vec2(cx, tune.pause_heading_y), tune.pause_heading_size, FONT_ALIGN_CENTER, PA_HEADING);
    const MenuItemView items[PA_ITEM_COUNT] = {
        [PA_ITEM_RESUME]   = { .label = "RESUME" },
        [PA_ITEM_SETTINGS] = { .label = "SETTINGS" },
        [PA_ITEM_QUIT]     = { .label = project_is_world() ? GAME_WORD_LEAVE : "QUIT TO TITLE" },   /* (a world's word: core/project.h) */
    };
    menu_draw(&app->screens.pause.menu, r, items, tune.pause_menu_y, 0.0f, app->ui_time);
}

/* ---- Settings: the reference ---------------------------------------------------- */

/* The engine's rows, then the game's settings (GAME_SETTING_COUNT rows from
 * SE_ITEM_GAME), then ACCESSIBILITY, CONTROLS and BACK. */
enum {
    SE_ITEM_GRAPHICS, SE_ITEM_BACKGROUND, SE_ITEM_BLOOM, SE_ITEM_CRT,
    SE_ITEM_MASTER_VOLUME, SE_ITEM_MUSIC_VOLUME, SE_ITEM_FULLSCREEN, SE_ITEM_RENDER,
    SE_ITEM_FRAME_RATE, SE_ITEM_VSYNC, SE_ITEM_PERF,   /* engine 0.32: core/pacing.h, ui/perf_overlay.h */
    SE_ITEM_GAME,
    SE_ITEM_ACCESS = SE_ITEM_GAME + GAME_SETTING_COUNT, SE_ITEM_CONTROLS, SE_ITEM_BACK, SE_ITEM_COUNT
};

#define SE_HEADING    (ui_theme()->heading)

#define SE_HINT_COLOR (ui_theme()->hint)

/* The rows a game shows (its GAME_SETTINGS_NO_* switches take some out), in
 * order: worked out here on its own, not with the screen's settings_rows. */
static int SE_rows(int rows[SE_ITEM_COUNT])
{
    int n = 0;
    for (int item = 0; item < SE_ITEM_COUNT; item++) {
#ifdef GAME_SETTINGS_NO_GRAPHICS
        if (item == SE_ITEM_GRAPHICS) continue;
#endif
#ifdef GAME_SETTINGS_NO_BACKGROUND
        if (item == SE_ITEM_BACKGROUND) continue;
#endif
#ifdef GAME_SETTINGS_NO_BLOOM
        if (item == SE_ITEM_BLOOM) continue;
#endif
#ifdef GAME_SETTINGS_NO_CRT
        if (item == SE_ITEM_CRT) continue;
#endif
        rows[n++] = item;
    }
    return n;
}

static const char *SE_on_off(bool on)
{
    return on ? "ON" : "OFF";
}

static void SE_settings_draw(App *app, float alpha)
{
    (void)alpha;
    Renderer *r = &app->renderer;
    const Settings *s = &app->save.settings;
    const float cx = (float)GAME_WIDTH * 0.5f;

    /* A full screen of its own (not an overlay): the bright neon of the
     * title or game would shine through any dimming. */
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);

    font_draw_text(r, "SETTINGS", vec2(cx, tune.settings_heading_y), tune.settings_heading_size, FONT_ALIGN_CENTER, SE_HEADING);
    MenuItemView every[SE_ITEM_COUNT] = {
        [SE_ITEM_GRAPHICS]      = { "GRAPHICS",      s->sprites ? "SPRITES" : "VECTOR", 0, 0 },
        [SE_ITEM_BACKGROUND]    = { "BACKGROUND",    SE_on_off(s->background), 0, 0 },
        [SE_ITEM_BLOOM]         = { "GLOW",          SE_on_off(s->bloom), 0, 0 },
        [SE_ITEM_CRT]           = { "CRT EFFECT",    SE_on_off(s->crt), 0, 0 },
        [SE_ITEM_MASTER_VOLUME] = { "VOLUME",        NULL, s->master_volume, SAVE_VOLUME_STEPS },
        [SE_ITEM_MUSIC_VOLUME]  = { "MUSIC",         NULL, s->music_volume, SAVE_VOLUME_STEPS },
        [SE_ITEM_FULLSCREEN]    = { "FULLSCREEN",    SE_on_off(s->fullscreen), 0, 0 },
        [SE_ITEM_RENDER]        = { "RENDER",        s->render_native ? "NATIVE" : "1080P", 0, 0 },
        [SE_ITEM_FRAME_RATE]    = { "FRAME RATE",    pacing_cap_word(s->frame_cap), 0, 0 },
        [SE_ITEM_VSYNC]         = { "VSYNC",         SE_on_off(s->vsync), 0, 0 },
        [SE_ITEM_PERF]          = { "PERFORMANCE",   SE_on_off(s->show_perf), 0, 0 },
        [SE_ITEM_ACCESS]        = { "ACCESSIBILITY", NULL, 0, 0 },
        [SE_ITEM_CONTROLS]      = { "CONTROLS",      NULL, 0, 0 },
        [SE_ITEM_BACK]          = { "BACK",          NULL, 0, 0 },
    };
    /* The game's own settings: their words, or a bar. */
    static char words[SAVE_GAME_SETTINGS_MAX][32];   /* static: the views point at these */
    for (int item = SE_ITEM_GAME; item < SE_ITEM_ACCESS; item++) {   /* (no rows at all when the game lists none) */
        const int g = item - SE_ITEM_GAME, id = g;
        if (save_game_setting_word(id, s->game[g], words[g], sizeof words[g])) {
            every[SE_ITEM_GAME + g] = (MenuItemView){ save_game_setting_label(id), words[g], 0, 0 };
        } else {
            every[SE_ITEM_GAME + g] = (MenuItemView){ save_game_setting_label(id), NULL, s->game[g], save_game_setting_count(id) - 1 };
        }
    }
    /* (Since the rows became the game's to leave out: the ones it shows.) */
    int rows[SE_ITEM_COUNT];
    const int count = SE_rows(rows);
    MenuItemView items[SE_ITEM_COUNT];
    for (int i = 0; i < count; i++) items[i] = every[rows[i]];
    /* 14 rows (M11 added RENDER; 0.32 FRAME RATE, VSYNC, PERFORMANCE), fewer
     * units each when the game adds rows: from 250 the last row ends clear
     * of the hint line at 1010 (settings_enter). */
    menu_draw(&app->screens.settings.menu, r, items, tune.settings_menu_y, tune.settings_menu_width, app->ui_time);

    font_draw_text(r, "LEFT / RIGHT: CHANGE   ESC: BACK", vec2(cx, tune.settings_hint_y), tune.settings_hint_size,
                   FONT_ALIGN_CENTER, SE_HINT_COLOR);
}

/* ---- Accessibility: the reference ----------------------------------------------- */

enum { AC_ITEM_FLASHING, AC_ITEM_COLOUR, AC_ITEM_SPEED, AC_ITEM_AUTOFIRE, AC_ITEM_HUD, AC_ITEM_SHAKE, AC_ITEM_BACK, AC_ITEM_COUNT };

#define AC_HEADING    (ui_theme()->heading)

#define AC_HINT_COLOR (ui_theme()->hint)

#define AC_INFO_COLOR (ui_theme()->item)

/* What each option does, shown under the menu for the selected row: the
 * game's words since the notes became the game's (core/words.h; their
 * defaults are the words this screen had). */
static const char *const AC_INFO[AC_ITEM_COUNT] = {
    [AC_ITEM_FLASHING] = GAME_ACCESS_NOTE_FLASHING,
    [AC_ITEM_COLOUR]   = GAME_ACCESS_NOTE_COLOUR_AID,
    [AC_ITEM_SPEED]    = GAME_ACCESS_NOTE_SPEED,
    [AC_ITEM_AUTOFIRE] = GAME_ACCESS_NOTE_AUTOFIRE,
    [AC_ITEM_HUD]      = GAME_ACCESS_NOTE_HUD_SIZE,
    [AC_ITEM_SHAKE]    = GAME_ACCESS_NOTE_SHAKE,
    [AC_ITEM_BACK]     = "",
};

/* The rows a game shows (its GAME_ACCESS_NO_* switches take some out), in
 * order: worked out here on its own, not with the screen's access_rows. */
static int AC_rows(int rows[AC_ITEM_COUNT])
{
    int n = 0;
    for (int item = 0; item < AC_ITEM_COUNT; item++) {
#ifdef GAME_ACCESS_NO_AUTOFIRE
        if (item == AC_ITEM_AUTOFIRE) continue;
#endif
#ifdef GAME_ACCESS_NO_COLOUR_AID
        if (item == AC_ITEM_COLOUR) continue;
#endif
#ifdef GAME_ACCESS_NO_HUD_SIZE
        if (item == AC_ITEM_HUD) continue;
#endif
        rows[n++] = item;
    }
    return n;
}

static const char *AC_on_off(bool on)
{
    return on ? "ON" : "OFF";
}

static void AC_access_draw(App *app, float alpha)
{
    (void)alpha;
    Renderer *r = &app->renderer;
    const Settings *s = &app->save.settings;
    const float cx = (float)GAME_WIDTH * 0.5f;

    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);
    font_draw_text(r, "ACCESSIBILITY", vec2(cx, tune.access_heading_y), tune.access_heading_size, FONT_ALIGN_CENTER, AC_HEADING);

    char speed[16];
    snprintf(speed, sizeof speed, "< %d%% >", save_speed_percent(s->game_speed));
    const MenuItemView every[AC_ITEM_COUNT] = {
        [AC_ITEM_FLASHING] = { "REDUCE FLASHING", AC_on_off(s->reduce_flashing), 0, 0 },
        [AC_ITEM_COLOUR]   = { "COLOUR AID",      AC_on_off(s->colour_aid), 0, 0 },
        [AC_ITEM_SPEED]    = { "GAME SPEED",      speed, 0, 0 },
        [AC_ITEM_AUTOFIRE] = { "AUTO-FIRE",       AC_on_off(s->autofire), 0, 0 },
        [AC_ITEM_HUD]      = { "HUD SIZE",        s->hud_large ? "LARGE" : "NORMAL", 0, 0 },
        [AC_ITEM_SHAKE]    = { "SCREEN SHAKE",    NULL, s->shake, SAVE_SHAKE_STEPS },
        [AC_ITEM_BACK]     = { "BACK",            NULL, 0, 0 },
    };
    int rows[AC_ITEM_COUNT];
    const int count = AC_rows(rows);
    MenuItemView items[AC_ITEM_COUNT];
    for (int i = 0; i < count; i++) items[i] = every[rows[i]];
    menu_draw(&app->screens.access.menu, r, items, tune.access_menu_y, tune.access_menu_width, app->ui_time);

    font_draw_text(r, AC_INFO[rows[app->screens.access.menu.selected]], vec2(cx, tune.access_info_y), tune.access_info_size, FONT_ALIGN_CENTER, AC_INFO_COLOR);
    font_draw_text(r, "LEFT / RIGHT: CHANGE   ESC: BACK", vec2(cx, tune.access_hint_y), tune.access_hint_size,
                   FONT_ALIGN_CENTER, AC_HINT_COLOR);
}

/* ---- Controls: the reference ---------------------------------------------------- */

/* The CO_rows: the game's rebindable actions in its list's order, then PAUSE,
 * then two buttons. Worked out from the list once (CO_rows_count == 0 until then). */
static Action CO_rows[ACTION_COUNT];

static int CO_rows_count;

static void CO_build_rows(void)
{
    CO_rows_count = 0;
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        if (input_action_rebindable((Action)a) && !(input_action_flags((Action)a) & INPUT_ACTION_HIDDEN)) CO_rows[CO_rows_count++] = (Action)a;
    }
    CO_rows[CO_rows_count++] = ACTION_MENU;
}

/* Row 0 picks the device (keyboard and mouse, or gamepad); the action CO_rows follow. */
enum { CO_ITEM_DEVICE = 0, CO_FIRST_ACTION = 1 };

static int CO_item_reset(void) { return CO_FIRST_ACTION + CO_rows_count; }

static int CO_item_back(void)  { return CO_item_reset() + 1; }

/* The slots of a row: two keys and a mouse button on the keyboard page
 * (PAUSE takes no mouse button), two pad buttons on the gamepad page. */
enum { CO_MOUSE_SLOT = INPUT_KEYS_PER_ACTION };

static int CO_slot_count(const App *app, Action action)
{
    return (app->screens.controls.pad || action == ACTION_MENU) ? INPUT_KEYS_PER_ACTION : INPUT_KEYS_PER_ACTION + 1;
}

static bool CO_is_action_row(int item)
{
    return item >= CO_FIRST_ACTION && item < CO_item_reset();
}

#define CO_HEADING    (ui_theme()->heading)

#define CO_HINT_COLOR (ui_theme()->hint)

#define CO_LISTEN     (ui_theme()->warning)

#define CO_SELECTED   (ui_theme()->selected)   /* the selected row's words (as the menus' selected item) */

#define CO_VALUE      (ui_theme()->slot)   /* the selected slot */

#define CO_ITEM       (ui_theme()->value)

/* "Space" or "-" for an empty slot. SDL knows each key's name (CO_slot_text
 * writes it in capitals). */
static const char *CO_key_name(SDL_Scancode key)
{
    if (key == SDL_SCANCODE_UNKNOWN) return "-";
    const char *name = SDL_GetScancodeName(key);
    return (name != NULL && name[0] != '\0') ? name : "?";
}

/* One slot's text: the binding, in < > when it is the selected slot of
 * the selected row, or what to press while listening for it. */
static void CO_slot_text(const App *app, int row, int b, char *out, size_t size)
{
    const Action act = CO_rows[row];
    const bool pad = app->screens.controls.pad;
    const char *name = b == CO_MOUSE_SLOT ? input_mouse_name(input_mouse_binding(&app->input, act))
                     : pad ? input_button_name(app->input.pads[act][b]) : CO_key_name(app->input.keys[act][b]);
    const bool here = CO_FIRST_ACTION + row == app->screens.controls.menu.selected && b == app->screens.controls.slot;
    if (here && app->screens.controls.listening) snprintf(out, size, "%s", pad ? "< PRESS >" : b == CO_MOUSE_SLOT ? "< CLICK >" : "< PRESS >");
    else if (here)                               snprintf(out, size, "< %s >", name);
    else                                         snprintf(out, size, "%s", name);
    /* SDL's key names are mixed case ("Left Shift"); the screen shows them
     * in capitals, as every word of the engine's screens. */
    for (char *p = out; *p != '\0'; p++) *p = (char)SDL_toupper((unsigned char)*p);
}

static void CO_controls_draw(App *app, float alpha)
{
    (void)alpha;
    Renderer *r = &app->renderer;
    const float cx = (float)GAME_WIDTH * 0.5f;
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);
    font_draw_text(r, "CONTROLS", vec2(cx, tune.controls_heading_y), tune.controls_heading_size, FONT_ALIGN_CENTER, CO_HEADING);

    /* A table: the game's words for each action on the left, then one
     * column per slot, each under its heading. The menu (menu_draw) draws
     * the CO_rows without values: it keeps the selection's chevrons and the
     * CO_rows' places, where the mouse points. */
    const Menu *m = &app->screens.controls.menu;
    const bool pad = app->screens.controls.pad;
    const float row = m->row_height, top = tune.controls_menu_y, width = tune.controls_menu_width;
    /* The table is wider than the menu's own CO_rows: the words, then three columns. */
    const float table = SDL_min((float)GAME_WIDTH - 160.0f, width * 1.45f), left = cx - table * 0.5f;
    const float size = SDL_min(tune.menu_text_size, row * 0.6f), head = SDL_max(size * 0.55f, 13.0f);
    const float col[3] = { left + table * 0.42f, left + table * 0.63f, left + table * 0.84f };
    const char *heads[3] = { pad ? "BUTTON 1" : "KEY 1", pad ? "BUTTON 2" : "KEY 2", "MOUSE" };
    const int columns = pad ? 2 : 3;
    for (int c = 0; c < columns; c++) {
        font_draw_text(r, heads[c], vec2(col[c], menu_row_y(m, top, CO_FIRST_ACTION) - head - row * 0.25f), head, FONT_ALIGN_CENTER, CO_HINT_COLOR);
    }
    static MenuItemView items[ACTION_COUNT + 4];   /* static: big enough for every action, kept off the stack */
    items[CO_ITEM_DEVICE] = (MenuItemView){ .label = "DEVICE", .value = pad ? "< GAMEPAD >" : "< KEYBOARD AND MOUSE >" };
    for (int i = 0; i < CO_rows_count; i++) items[CO_FIRST_ACTION + i] = (MenuItemView){ .label = "" };
    items[CO_item_reset()] = (MenuItemView){ .label = "RESET DEFAULTS" };
    items[CO_item_back()]  = (MenuItemView){ .label = "BACK" };
    /* On an action row the chevrons go round the whole table, not the menu's narrower width. */
    Menu shown = *m;
    if (CO_is_action_row(m->selected)) shown.selected = -1;
    menu_draw(&shown, r, items, top, width, app->ui_time);
    if (CO_is_action_row(m->selected)) {
        const float ym = menu_row_y(m, top, m->selected) + size * 0.5f, k = head;
        const float lx = left - 24.0f, rx = left + table + 24.0f;
        neon_line(r, vec2(lx - k, ym - k), vec2(lx, ym), tune.menu_chevron_width, CO_SELECTED);
        neon_line(r, vec2(lx - k, ym + k), vec2(lx, ym), tune.menu_chevron_width, CO_SELECTED);
        neon_line(r, vec2(rx + k, ym - k), vec2(rx, ym), tune.menu_chevron_width, CO_SELECTED);
        neon_line(r, vec2(rx + k, ym + k), vec2(rx, ym), tune.menu_chevron_width, CO_SELECTED);
    }
    for (int i = 0; i < CO_rows_count; i++) {
        const bool sel = CO_FIRST_ACTION + i == m->selected;
        const float y = menu_row_y(m, top, CO_FIRST_ACTION + i);
        font_draw_text(r, input_action_label(CO_rows[i]), vec2(left, y), size, FONT_ALIGN_LEFT, sel ? CO_SELECTED : CO_ITEM);
        for (int b = 0; b < CO_slot_count(app, CO_rows[i]); b++) {
            char text[48];
            CO_slot_text(app, i, b, text, sizeof text);
            const bool here = sel && b == app->screens.controls.slot;
            font_draw_text(r, text, vec2(col[b], y), size, FONT_ALIGN_CENTER, here ? (app->screens.controls.listening ? CO_LISTEN : CO_VALUE) : CO_ITEM);
        }
    }

    const char *hint;
    if (app->screens.controls.listening && pad) hint = "PRESS THE NEW BUTTON   B: CANCEL   BACK: EMPTY";
    else if (app->screens.controls.listening && app->screens.controls.slot == CO_MOUSE_SLOT) hint = "CLICK  SCROLL OR PINCH   ESC: CANCEL   BACKSPACE: EMPTY";
    else if (app->screens.controls.listening) hint = "PRESS THE NEW KEY   ESC: CANCEL   BACKSPACE: EMPTY";
    else hint = "UP / DOWN: ACTION   LEFT / RIGHT: SLOT   ENTER: CHANGE   ESC: BACK";
    font_draw_text(r, hint, vec2(cx, tune.controls_hint_y), tune.controls_hint_size, FONT_ALIGN_CENTER, app->screens.controls.listening ? CO_LISTEN : CO_HINT_COLOR);
    font_draw_text(r, pad ? "B START AND GUIDE ALWAYS WORK THE MENUS   THE STICK ALWAYS MOVES"
                          : "MENU KEYS ARROWS ENTER ESC ALWAYS WORK",
                   vec2(cx, tune.controls_note_y), tune.controls_note_size, FONT_ALIGN_CENTER, CO_HINT_COLOR);
}

/* ---- Launch: the reference ------------------------------------------------------ */

enum { LA_ITEM_MODE, LA_ITEM_DIFFICULTY, LA_ITEM_SHIP, LA_ITEM_START, LA_ITEM_COUNT };

#define LA_HEAD_COLOR (ui_theme()->heading)

#define LA_SUB_COLOR  (ui_theme()->subtitle)

#define LA_HINT_COLOR (ui_theme()->hint)

/* The size at which 'text', centred on 'x', stays on the screen: 'size',
 * or smaller for a line too long for the room between 'x' and the nearer
 * edge (less a margin). The craft's panel sits off the middle, so a long
 * line of numbers would otherwise run off the right edge. */
static float LA_fit_size(const char *text, float x, float size)
{
    enum { EDGE = 24 };   /* game units kept clear at the screen's edge */
    const float room = 2.0f * (SDL_min(x, (float)GAME_WIDTH - x) - (float)EDGE);
    const float width = font_text_width(text, size);
    return (width > room && room > 0.0f) ? size * room / width : size;
}

/* The chosen craft on the right: its picture, a line about it and its
 * numbers; or, still locked, a dim outline and how to earn it. */
static void LA_draw_ship_preview(App *app, ShipType ship)
{
    Renderer *r = &app->renderer;
    const ShipDef *def = ship_def(ship);
    const bool open = app_ship_unlocked(app, ship);
    const float x = tune.launch_ship_x, y = tune.launch_ship_y, size = tune.launch_ship_text_size, line = size * 1.9f;
    float below = y + tune.launch_ship_size * 0.75f;
    /* A locked craft is drawn dim and without art (NULL: its vector outline). */
    ship_draw(r, open ? &app->art : NULL, ship, vec2(x, y), tune.launch_ship_size, 0.0f, open ? 1.0f : tune.launch_locked_alpha);
    font_draw_text(r, def->name, vec2(x, below), LA_fit_size(def->name, x, size * 1.8f), FONT_ALIGN_CENTER, open ? def->color : LA_HINT_COLOR);
    below += size * 1.8f + line * 0.6f;
    if (!open) {
        font_draw_text(r, "LOCKED", vec2(x, below), size * 1.3f, FONT_ALIGN_CENTER, LA_HINT_COLOR);
        font_draw_text(r, def->unlock_text, vec2(x, below + line * 1.2f), LA_fit_size(def->unlock_text, x, size), FONT_ALIGN_CENTER, LA_SUB_COLOR);
        return;
    }
    font_draw_text(r, def->about, vec2(x, below), LA_fit_size(def->about, x, size), FONT_ALIGN_CENTER, LA_SUB_COLOR);
    /* Its lines of numbers: the game's own (GAME_LAUNCH_LINES) or the
     * engine's one line of shot stats (states/launch_lines.h); none at all is
     * fine. A local array: it lives until this function returns. */
    char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
    const int count = launch_lines_for((int)ship, lines, LAUNCH_LINES_MAX);
    for (int i = 0; i < count; i++) {
        font_draw_text(r, lines[i], vec2(x, below + line * (float)(i + 1)), LA_fit_size(lines[i], x, size), FONT_ALIGN_CENTER, LA_HINT_COLOR);
    }
}

static void LA_launch_draw(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    const float cx = (float)GAME_WIDTH * 0.5f;
    backdrop_draw_title(r, &app->art, app->ui_ticks, alpha);   /* the title loop under the lights */
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);

    font_draw_text(r, "LAUNCH", vec2(cx, tune.launch_heading_y), tune.launch_heading_size, FONT_ALIGN_CENTER, color_scale(LA_HEAD_COLOR, tune.launch_heading_brightness));
    float w = font_text_width("LAUNCH", tune.launch_heading_size) * 0.5f;
    neon_line(r, vec2(cx - w, tune.launch_heading_line_y), vec2(cx + w, tune.launch_heading_line_y), tune.launch_heading_line_width, LA_HEAD_COLOR);

    const Difficulty d = (Difficulty)app->save.settings.difficulty;
    const GameMode mode = (GameMode)app->save.settings.mode;
    const ShipType ship = (ShipType)app->save.settings.ship;
    char mode_text[32], diff_text[32], ship_text[40];
    snprintf(ship_text, sizeof ship_text, "< %s >", ship_def(ship)->name);
    snprintf(mode_text, sizeof mode_text, "< %s >", game_mode_name(mode));
    snprintf(diff_text, sizeof diff_text, "< %s >", difficulty_profile(d)->name);

    const MenuItemView items[LA_ITEM_COUNT] = {
        [LA_ITEM_MODE]       = { .label = "MODE", .value = mode_text },
        [LA_ITEM_DIFFICULTY] = { .label = "DIFFICULTY", .value = diff_text },
        [LA_ITEM_SHIP]       = { .label = GAME_WORD_CRAFT, .value = ship_text },
        [LA_ITEM_START]      = { .label = "START" },
    };
    menu_draw(&app->screens.launch.menu, r, items, tune.launch_menu_y, tune.launch_menu_width, app->ui_time);
    LA_draw_ship_preview(app, ship);
    if (app->dev_unlock_all) {
        font_draw_text(r, "DEV: EVERY " GAME_WORD_CRAFT " UNLOCKED", vec2(cx, tune.launch_hint_y + tune.launch_hint_size * 1.6f), tune.launch_hint_size * 0.8f,
                       FONT_ALIGN_CENTER, ui_theme()->warning);
    }


    /* The best of this mode and difficulty (Daily: today's), and whose. */
    const ScoreTable *t = scores_table(&app->scores, mode, d);
    char hi_text[80];
    snprintf(hi_text, sizeof hi_text, "%s  %s %07d", mode == MODE_DAILY ? "BEST TODAY" : "HI SCORE",
             t->count > 0 ? t->entries[0].initials : "...", t->count > 0 ? t->entries[0].score : 0);
    if (!app_front_flags().no_scores) {   /* (since the holographic look: none in a project that keeps no score) */
        font_draw_text(r, hi_text, vec2(cx, tune.launch_hiscore_y), tune.launch_hiscore_size, FONT_ALIGN_CENTER, LA_SUB_COLOR);
    }
    char about_text[96];
    snprintf(about_text, sizeof about_text, "%s", game_mode_about(mode));   /* the game's own line about the mode */
    if (mode == MODE_DAILY) {   /* which day's run it is (UTC, so the same day for everyone, unless the game keeps local days) */
        const int date = app_today();
        snprintf(about_text, sizeof about_text, "%s   %04d-%02d-%02d%s", game_mode_about(MODE_DAILY), date / 10000, (date / 100) % 100, date % 100,
                 game_mode_daily_local() ? "" : " UTC");
    }
    font_draw_text(r, about_text, vec2(cx, tune.launch_mode_about_y), tune.launch_mode_about_size, FONT_ALIGN_CENTER, LA_HINT_COLOR);

    font_draw_text(r, "UP / DOWN: CHOOSE   LEFT / RIGHT: CHANGE   ENTER: START   ESC: BACK", vec2(cx, tune.launch_hint_y), tune.launch_hint_size,
                   FONT_ALIGN_CENTER, LA_HINT_COLOR);
}

/* ---- RECORDED from the old code (tests/screen_test.h says how; as sums since 2026-12-04) */

static const StRecorded PAUSE_STARTER[] = {   /* a world: LEAVE for QUIT TO TITLE (core/project.h) */
    { 696, 1, { 1006907.2205, 517441.4712, 66796.4619, 66796.4619, 87244.7937, 69266.0003, 114816.1122, 64121.4164 } },
    { 696, 1, { 1006969.4706, 520047.6642, 66796.4619, 66796.4619, 90237.4318, 67194.1739, 114585.9095, 64121.4164 } },
    { 696, 1, { 1007085.2592, 522787.3825, 66796.4619, 66796.4619, 81242.9641, 73421.1129, 115277.7910, 64121.4164 } },
    { 696, 1, { 1006902.3806, 517441.4712, 66796.4619, 66796.4619, 87244.7937, 69266.0003, 114816.1122, 64121.4164 } },
    { 696, 1, { 1006969.4463, 520047.6642, 66796.4619, 66796.4619, 90237.4318, 67194.1739, 114585.9095, 64121.4164 } },
    { 696, 1, { 1007073.8186, 522787.3825, 66796.4619, 66796.4619, 81242.9641, 73421.1129, 115277.7910, 64121.4164 } },
};
static const StGame PAUSE_GAMES[] = {
    { "PERDIA STARTER", PAUSE_STARTER, (int)SDL_arraysize(PAUSE_STARTER) },
};

static const StRecorded SETTINGS_STARTER[] = {
    { 4152, 1, { 5568040.3477, 3869389.4182, 398593.0557, 398593.0557, 315271.0447, 534793.8542, 686079.5262, 383033.1355 } },
    { 4014, 1, { 5296549.3486, 3726608.3131, 385340.1553, 385340.1553, 297663.3908, 521492.0534, 663817.9065, 369778.1744 } },
    { 4044, 1, { 5366182.2191, 3769104.7110, 388187.9785, 388187.9785, 299664.0097, 529209.0171, 672085.7854, 372642.3063 } },
    { 4038, 1, { 5348686.7936, 3746251.3839, 387612.1143, 387612.1143, 313912.9654, 522608.9271, 673876.0366, 372055.5000 } },
    { 4008, 1, { 5293953.7709, 3755595.6976, 384780.0410, 384780.0410, 321379.2658, 504663.2337, 661598.6583, 369207.1186 } },
    { 4074, 1, { 5420267.6830, 3788316.1925, 391050.5596, 391050.5596, 326647.4402, 517166.3587, 676191.9270, 375501.9964 } },
    { 4038, 1, { 5352944.7329, 3775451.7699, 387612.1143, 387612.1143, 307851.7771, 526822.8787, 674432.6159, 372055.5000 } },
    { 4038, 1, { 5342936.6848, 3767312.7965, 387612.1143, 387612.1143, 303371.9575, 533431.7788, 677979.0515, 372055.5000 } },
};
static const StGame SETTINGS_GAMES[] = {
    { "PERDIA STARTER", SETTINGS_STARTER, (int)SDL_arraysize(SETTINGS_STARTER) },
};

static const StRecorded ACCESS_STARTER[] = {
    { 3822, 1, { 5217657.0912, 3667076.8201, 366879.8652, 366879.8652, 331184.4679, 474084.7812, 638358.7904, 351332.5483 } },
    { 4086, 1, { 5499383.2813, 4057835.1774, 392217.6436, 392217.6436, 335077.3802, 522166.9639, 685511.4213, 376671.7639 } },
    { 3312, 1, { 4477890.3171, 3042128.0196, 317901.6152, 317901.6152, 287494.8932, 409469.4316, 553012.3938, 302365.0497 } },
    { 3414, 1, { 4609511.2969, 3178014.6588, 327706.7891, 327706.7891, 286631.9087, 429447.9549, 571259.8617, 312164.2329 } },
    { 3678, 1, { 4932218.4739, 3521709.2622, 353065.2529, 353065.2529, 301460.7824, 472242.0160, 619476.2873, 337524.1343 } },
    { 3720, 1, { 5037777.0787, 3595393.6494, 357132.1387, 357132.1387, 317660.5574, 462852.2879, 620301.0126, 341571.6121 } },
    { 2844, 1, { 3802369.6820, 2434086.1106, 272985.9961, 272985.9961, 241600.9567, 349355.1845, 470929.9073, 257421.5736 } },
};
static const StGame ACCESS_GAMES[] = {
    { "PERDIA STARTER", ACCESS_STARTER, (int)SDL_arraysize(ACCESS_STARTER) },
};

static const StRecorded CONTROLS_STARTER[] = {
    { 5976, 1, { 7317567.0596, 5800859.3813, 573640.3467, 573640.3467, 391819.7828, 862128.0602, 1048680.2388, 514027.9721 } },
    { 6000, 1, { 7358275.7233, 5816702.8867, 575975.3047, 575975.3047, 398982.0485, 853436.6364, 1037373.5977, 516342.2413 } },
    { 5976, 1, { 7317811.5278, 5822785.6226, 573640.3467, 573640.3467, 417243.9345, 834164.9432, 1038089.7152, 514027.9721 } },
    { 5976, 1, { 7235489.5605, 5664918.1733, 573640.3467, 573640.3467, 533058.5395, 837884.5974, 896111.4446, 543409.8514 } },
    { 5808, 1, { 6997209.5924, 5627885.0908, 557529.3789, 557529.3789, 521741.7618, 809680.7255, 865991.7046, 527284.2692 } },
    { 5682, 1, { 6358292.5599, 6034109.1278, 545412.5859, 545412.5859, 390313.0387, 765994.3429, 960991.0314, 471804.0390 } },
    { 5592, 1, { 6110782.4836, 5792212.6724, 536812.8867, 536812.8867, 501356.7088, 754296.5043, 817796.8852, 492581.8931 } },
    { 5976, 1, { 7318082.9511, 5824521.0767, 573640.3467, 573640.3467, 395510.2042, 849211.3713, 1039761.5390, 514027.9721 } },
};
static const StGame CONTROLS_GAMES[] = {
    { "PERDIA STARTER", CONTROLS_STARTER, (int)SDL_arraysize(CONTROLS_STARTER) },
};

static const StRecorded LAUNCH_STARTER[] = {   /* a world: no hi-score line (core/project.h) */
    { 3204, 1, { 5249087.6083, 3466893.2244, 307563.3076, 307563.3076, 228032.5485, 381012.9389, 514503.4300, 243799.0328 } },
    { 3240, 1, { 5305584.1534, 3493134.3872, 311011.1982, 311011.1982, 240420.3331, 378875.7869, 519604.5383, 247251.1308 } },
    { 3216, 1, { 5271624.7468, 3480575.0909, 308712.8027, 308712.8027, 230456.2023, 378139.9237, 513550.5080, 244949.9304 } },
    { 6144, 54, { 8949038.3221, 5824341.6890, 589565.0352, 589463.5801, 469112.2129, 611067.3841, 658731.4410, 291537.3545 } },
    { 3672, 1, { 5925896.3310, 4206590.7060, 352502.3574, 352502.3574, 317905.6401, 430446.2524, 523496.2481, 288737.0095 } },
    { 3708, 1, { 5982602.4165, 4232612.1941, 355926.9912, 355926.9912, 330336.5110, 428277.1179, 528503.1050, 292185.0506 } },
    { 6588, 54, { 9507328.1860, 6576671.4089, 632210.0791, 632108.6240, 556462.7790, 658203.3426, 664143.9882, 328343.8825 } },
    { 4248, 1, { 6751661.1827, 4995209.8263, 407785.8301, 407785.8301, 353666.4910, 490810.7818, 608251.6533, 327270.6544 } },
};
static const StGame LAUNCH_GAMES[] = {
    { "PERDIA STARTER", LAUNCH_STARTER, (int)SDL_arraysize(LAUNCH_STARTER) },
};

/* ---- The cases -------------------------------------------------------------------- */

/* Each xx_case(k) puts the App in case k of that screen (after its 'enter'). */

static void pause_case(int k)
{
    st_app.screens.pause.menu.selected = k % 3;
}

static void settings_case(int k)
{
    Settings *s = &st_app.save.settings;
    Menu *m = &st_app.screens.settings.menu;
    static const int ROWS[CASES] = { 0, 4, 5, 8, 11, 0, 0, 0 };   /* the last three are set below */
    m->selected = k == 5 ? m->count - 3 : k == 6 ? m->count - 2 : k == 7 ? m->count - 1 : SDL_min(ROWS[k], m->count - 1);
    s->sprites = s->bloom = s->vsync = (k % 2) == 1;
    s->background = s->render_native = (k % 3) == 1;
    s->master_volume = k % (SAVE_VOLUME_STEPS + 1);
    s->music_volume = (k * 3) % (SAVE_VOLUME_STEPS + 1);
    s->frame_cap = k % PACE_CAP_COUNT;
    for (int g = 0; g < save_game_settings(); g++) s->game[g] = k % save_game_setting_count(g);
}

static void access_case(int k)
{
    Settings *s = &st_app.save.settings;
    st_app.screens.access.menu.selected = k % st_app.screens.access.menu.count;
    s->reduce_flashing = s->autofire = (k % 2) == 1;
    s->colour_aid = s->hud_large = (k % 3) == 1;
    s->game_speed = k % SAVE_SPEED_STEPS;
    s->shake = k % (SAVE_SHAKE_STEPS + 1);
}

static void controls_case(int k)
{
    ControlsScreen *c = &st_app.screens.controls;
    const int last = c->menu.count - 1;
    /*                              the device row, a key, the mouse slot, listening for a key, for a click, the pad's page, for a button, BACK */
    static const int  ROW[CASES]    = { 0, 1, 2, 1, 1, 2, 1, -1 };
    static const int  SLOT[CASES]   = { 0, 1, 2, 0, 2, 1, 0, 0 };
    static const bool LISTEN_[CASES] = { false, false, false, true, true, false, true, false };
    static const bool PAD[CASES]    = { false, false, false, false, false, true, true, false };
    c->menu.selected = ROW[k] < 0 ? last : SDL_min(ROW[k], last);
    c->slot = SLOT[k];
    c->listening = LISTEN_[k];
    c->pad = PAD[k];
    if (k == 2) c->menu.selected = last - 1;   /* RESET DEFAULTS */
}

static void launch_case(int k)
{
    Settings *s = &st_app.save.settings;
    st_app.screens.launch.menu.selected = k % 4;
    s->ship = k % SHIP_COUNT;
    s->difficulty = k % DIFFICULTY_COUNT;
    s->mode = k == 7 ? (int)MODE_DAILY : (int)MODE_CLASSIC;   /* (the Daily case draws the date: pinned to 2026-12-04, as recorded) */
    st_app.dev_unlock_all = k >= 4;
    st_art(k == 3 || k == 6);
}

/* One screen: its state entered, the table checked (tests/screen_test.h),
 * then each case compared with the reference if the table is the default. */
static void run_screen(const StScreen *sc, int cases, void (*set)(int), void (*old)(App *, float), const StGame *games, int game_count)
{
    sc->def->enter(&st_app);
    set(0);
    const bool is_default = st_table_checks(sc);
    for (int k = 0; k < cases; k++) {
        set(k);
        if (is_default) {
            CHECK(st_same(sc->name, k, TICKS[k], old, sc->def->draw, st_recorded(games, game_count, k)) > 100);
        } else {   /* the game's own table: it draws, and loses nothing */
            st_clock(TICKS[k]);
            sc->def->draw(&st_app, 0.0f);
            CHECK(renderer_stats(&st_app.renderer).vertices > 100 && renderer_stats(&st_app.renderer).dropped == 0);
        }
    }
    st_art(false);
}

/* The accessibility screen's rows: every option but those the game's
 * GAME_ACCESS_NO_* switches turn off, in order, BACK last; its menu has
 * exactly those rows. */
static void test_access_rows(void)
{
    int want = ACCESS_ROWS_MAX;
#ifdef GAME_ACCESS_NO_AUTOFIRE
    want--;
#endif
#ifdef GAME_ACCESS_NO_COLOUR_AID
    want--;
#endif
#ifdef GAME_ACCESS_NO_HUD_SIZE
    want--;
#endif
    int rows[ACCESS_ROWS_MAX] = { 0 }, again[ACCESS_ROWS_MAX] = { 0 };   /* zeroed: a failed count leaves rows unwritten */
    const int n = access_rows(rows);
    CHECK(n == want && n == AC_rows(again) && rows[n - 1] == AC_ITEM_BACK);
    for (int i = 0; i < n; i++) CHECK(rows[i] == again[i] && (i == 0 || rows[i] > rows[i - 1]));
    STATE_DEF_ACCESS.enter(&st_app);
    CHECK(st_app.screens.access.menu.count == n);
}

/* The settings screen's rows: every row but those the game's
 * GAME_SETTINGS_NO_* switches turn off, in order, BACK last; its menu has
 * exactly those rows, and the setting behind a row left out is held at its
 * default however it was set (a file from before the switch). */
static void test_settings_rows(void)
{
    int want = SE_ITEM_COUNT, held = 0;
    Settings s = st_app.save.settings;   /* a copy: every picture option the wrong way round */
    s.sprites = false;
    s.background = false;
    s.crt = true;
    s.bloom = false;
    bool sprites = false, background = false, bloom = false, crt = true;   /* what save_settings_hold must leave */
#ifdef GAME_SETTINGS_NO_GRAPHICS
    want--; held++; sprites = true;
#endif
#ifdef GAME_SETTINGS_NO_BACKGROUND
    want--; held++; background = true;
#endif
#ifdef GAME_SETTINGS_NO_BLOOM
    want--; held++; bloom = true;
#endif
#ifdef GAME_SETTINGS_NO_CRT
    want--; held++; crt = false;
#endif
    int rows[SETTINGS_ROWS_MAX] = { 0 }, again[SE_ITEM_COUNT] = { 0 };   /* zeroed: a failed count leaves rows unwritten */
    const int n = settings_rows(rows);
    CHECK((int)SE_ITEM_COUNT <= (int)SETTINGS_ROWS_MAX && (int)SE_ITEM_GAME == (int)SETTINGS_ROW_GAME);
    CHECK(n == want && n == SE_rows(again) && rows[n - 1] == SE_ITEM_BACK);
    for (int i = 0; i < n; i++) CHECK(rows[i] == again[i] && (i == 0 || rows[i] > rows[i - 1]));
    STATE_DEF_SETTINGS.enter(&st_app);
    CHECK(st_app.screens.settings.menu.count == n);
    CHECK(save_settings_hold(&s) == held);
    CHECK(s.sprites == sprites && s.background == background && s.bloom == bloom && s.crt == crt);
}

int main(void)
{
    printf("test_screens_menus\n");
    /* The references and recorded drawings below are the neon arcade look
     * (every game's before the holographic HUD): checked in it, whatever
     * the game's own theme (ui/theme.h; test_screen_parts.c checks the
     * holographic look). */
    UiTheme neon;
    ui_theme_neon(&neon);
    ui_theme_set(&neon);
    app_today_set_fixed(20261204);   /* the day the tables were recorded (the Daily draws its date) */
    st_app.unattended = true;   /* no player file is written */
    save_defaults(&st_app.save);
    st_bindings();
    Screens *s = &st_app.screens;
    const StScreen pause    = { "pause", SCREEN_PAUSE, &STATE_DEF_PAUSE, &s->pause.layout, &s->pause.menu, pause_layout_default, false };
    const StScreen settings = { "settings", SCREEN_SETTINGS, &STATE_DEF_SETTINGS, &s->settings.layout, &s->settings.menu, settings_layout_default, false };
    const StScreen access   = { "access", SCREEN_ACCESS, &STATE_DEF_ACCESS, &s->access.layout, &s->access.menu, access_layout_default, false };
    const StScreen controls = { "controls", SCREEN_CONTROLS, &STATE_DEF_CONTROLS, &s->controls.layout, &s->controls.menu, controls_layout_default, true };
    const StScreen launch   = { "launch", SCREEN_LAUNCH, &STATE_DEF_LAUNCH, &s->launch.layout, &s->launch.menu, launch_layout_default, false };
    run_screen(&pause, 6, pause_case, PA_pause_draw, PAUSE_GAMES, (int)SDL_arraysize(PAUSE_GAMES));
    test_settings_rows();
    run_screen(&settings, 8, settings_case, SE_settings_draw, SETTINGS_GAMES, (int)SDL_arraysize(SETTINGS_GAMES));
    test_access_rows();
    run_screen(&access, 7, access_case, AC_access_draw, ACCESS_GAMES, (int)SDL_arraysize(ACCESS_GAMES));
    CO_build_rows();
    run_screen(&controls, 8, controls_case, CO_controls_draw, CONTROLS_GAMES, (int)SDL_arraysize(CONTROLS_GAMES));
    run_screen(&launch, 8, launch_case, LA_launch_draw, LAUNCH_GAMES, (int)SDL_arraysize(LAUNCH_GAMES));
    return test_finish();
}
