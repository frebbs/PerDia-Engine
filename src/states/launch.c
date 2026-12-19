/* =============================================================================
 * states/launch.c: the launch screen (M12): choose how to play, then START
 *
 * Opened by PLAY on the title. Three choices, each changed with left/right:
 *   MODE        Classic, Endless or Daily (and Campaign, if the game offers it)
 *   DIFFICULTY  Easy .. Insane
 *   CRAFT       one of the game's craft (game/ship.h; the word is the
 *               game's GAME_WORD_CRAFT, core/words.h)
 * and START at the bottom, with the hi-score for the chosen mode and
 * difficulty underneath. On the right, the chosen craft: its picture, a
 * line about it and its lines of numbers (states/launch_lines.h: the
 * game's own, GAME_LAUNCH_LINES, or the engine's shot stats), or (still
 * locked) how to earn it. START refuses a locked craft. Esc goes back to
 * the title.
 *
 * The choices live in app->save.settings (mode, difficulty, ship), so they
 * are remembered between games and between runs of the game.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * launch_layout_default, states/screen_tables.h): the backdrop, the
 * heading and its line, the menu, the craft (a part of this screen's own
 * kind, LAUNCH_PART_CRAFT, drawn here in the part's box), three lines of
 * words and the hint.
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* launch_layout_default, LAUNCH_PART_CRAFT, the lines */
#include "ui/theme.h"   /* the colours by role (engine 0.28) */
#include "core/words.h"   /* the game's words for a wave and a craft */
#include "states/launch_lines.h"   /* the lines of numbers under the craft */

#include <stdio.h>   /* snprintf */
#include "core/app.h"
#include "core/config.h"
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */

enum { ITEM_MODE, ITEM_DIFFICULTY, ITEM_SHIP, ITEM_START, ITEM_COUNT };

#define SUB_COLOR  (ui_theme()->subtitle)
#define HINT_COLOR (ui_theme()->hint)

/* The craft's part as the default table has it: a column round the
 * picture, from above it to below its last line of numbers. The drawing
 * below is written for this box (its places are the tuned ones). */
static ScreenPart craft_part(void)
{
    const float size = tune.launch_ship_text_size, line = size * 1.9f;
    const float top = tune.launch_ship_y - tune.launch_ship_size * 0.75f;
    const float bottom = tune.launch_ship_y + tune.launch_ship_size * 0.75f + size * 1.8f + line * (0.6f + (float)(LAUNCH_LINES_MAX + 1));
    ScreenPart p = screen_part((ScreenPartKind)LAUNCH_PART_CRAFT, 0, HUD_TOP_LEFT, vec2(tune.launch_ship_x, (top + bottom) * 0.5f), 0.0f);
    /* As wide as the room between the craft and the nearer edge allows a line (fit_size, below). */
    p.width = 2.0f * (SDL_min(tune.launch_ship_x, (float)GAME_WIDTH - tune.launch_ship_x) - 24.0f);
    p.height = bottom - top;
    return p;
}

void launch_layout_default(ScreenLayout *l)
{
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    /* The heading a little brighter than the theme's colour (the content's light); its line is not. */
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.launch_heading_y, tune.launch_heading_size);
    ScreenPart *p = screen_table_add(l, SCREEN_PART_RULE, 0, tune.launch_heading_line_y, 0.0f);
    p->height = tune.launch_heading_line_width;
    p->words.lit = false;
    p = screen_table_add(l, SCREEN_PART_MENU, 0, tune.launch_menu_y, 0.0f);
    p->width = tune.launch_menu_width;
    p->height = tune.launch_row_height;
    const ScreenPart craft = craft_part();
    screen_layout_add(l, &craft);
    /* Three lines of words: the cheat's note under the hint (Debug builds),
     * the best score, and the game's line about the mode. */
    screen_table_add(l, SCREEN_PART_TEXT, LAUNCH_TEXT_DEV, tune.launch_hint_y + tune.launch_hint_size * 1.6f, tune.launch_hint_size * 0.8f)->words.role = SCREEN_ROLE_WARNING;
    screen_table_add(l, SCREEN_PART_TEXT, LAUNCH_TEXT_HISCORE, tune.launch_hiscore_y, tune.launch_hiscore_size);
    screen_table_add(l, SCREEN_PART_TEXT, LAUNCH_TEXT_ABOUT, tune.launch_mode_about_y, tune.launch_mode_about_size)->words.role = SCREEN_ROLE_HINT;
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.launch_hint_y, tune.launch_hint_size);
}

static void launch_enter(App *app)
{
    /* Open on START: most of the time the last choices are what you want. */
    menu_init(&app->screens.launch.menu, ITEM_COUNT, ITEM_START);
    screen_open(SCREEN_LAUNCH, &app->screens.launch.layout, &app->screens.launch.menu);
    if (!game_mode_offered((GameMode)app->save.settings.mode)) app->save.settings.mode = MODE_CLASSIC;   /* a save from a build that offered more */
    if (scores_set_today(&app->scores, app_today())) app_record_progress(app);   /* see title_enter */
}

/* Steps one of the settings by 'delta' (+1 or -1), wrapping round 'count'.
 * 'value' points at the setting inside app->save.settings, so one helper
 * serves both (a pointer lets a function change the caller's variable). */
static void step(App *app, int *value, int count, int delta)
{
    *value = (*value + delta + count) % count;
    app_ui_sound(app, SFX_MENU_MOVE);
}

static void change(App *app, int item, int delta)
{
    Settings *s = &app->save.settings;
    if (item == ITEM_MODE) {   /* only the modes the game offers (core/game_mode.h) */
        s->mode = (int)game_mode_step((GameMode)s->mode, delta);
        app_ui_sound(app, SFX_MENU_MOVE);
    }
    if (item == ITEM_DIFFICULTY) step(app, &s->difficulty, DIFFICULTY_COUNT, delta);
    if (item == ITEM_SHIP)       step(app, &s->ship, SHIP_COUNT, delta);
}

static void launch_update(App *app, float dt)
{
    Menu *m = &app->screens.launch.menu;

#ifdef PERDIA_DEV_CHEATS
    /* F8 (Debug builds only): every craft
     * open for this session, for testing. Nothing is saved, and a game in an
     * unearned craft is marked cheated. */
    if (input_pressed(&app->input, ACTION_DEV_UNLOCK)) {
        app->dev_unlock_all = !app->dev_unlock_all;
        app_ui_sound(app, SFX_MENU_SELECT);
        SDL_Log("Dev cheat: every craft unlocked %s", app->dev_unlock_all ? "ON" : "OFF");
    }
#endif

    screen_layout_place_menu(&app->screens.launch.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
    switch (menu_update(m, &app->input, dt)) {
    case MENU_EVENT_MOVED:
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_LEFT:
        change(app, m->selected, -1);
        break;
    case MENU_EVENT_RIGHT:
        change(app, m->selected, +1);
        break;
    case MENU_EVENT_CONFIRM:
        if (m->selected != ITEM_START) {
            change(app, m->selected, +1);   /* OK on a choice steps it on */
            break;
        }
        if (!app_ship_unlocked(app, (ShipType)app->save.settings.ship)) {
            app_ui_sound(app, SFX_DENIED);   /* that craft is still locked */
            m->selected = ITEM_SHIP;          /* show why */
            break;
        }
        app_ui_sound(app, SFX_MENU_SELECT);
        app_save(app);   /* remember the choices */
        app_start_game(app);
        state_reset(app, STATE_PLAY);
        return;
    case MENU_EVENT_BACK:
        app_ui_sound(app, SFX_MENU_BACK);
        app_save(app);
        state_pop(app);   /* back to the title */
        return;
    case MENU_EVENT_NONE:
        break;
    }
}

/* The size at which 'text', centred on 'x', stays on the screen: 'size',
 * or smaller for a line too long for the room between 'x' and the nearer
 * edge (less a margin). The craft's panel sits off the middle, so a long
 * line of numbers would otherwise run off the right edge. */
static float fit_size(const char *text, float x, float size)
{
    enum { EDGE = 24 };   /* game units kept clear at the screen's edge */
    const float room = 2.0f * (SDL_min(x, (float)GAME_WIDTH - x) - (float)EDGE);
    const float width = screen_text_width(text, size);
    return (width > room && room > 0.0f) ? size * room / width : size;
}

/* The chosen craft on the right: its picture, a line about it and its
 * numbers; or, still locked, a dim outline and how to earn it. */
static void draw_ship_preview(Renderer *r, const App *app, ShipType ship)
{
    const ShipDef *def = ship_def(ship);
    const bool open = app_ship_unlocked(app, ship);
    const float x = tune.launch_ship_x, y = tune.launch_ship_y, size = tune.launch_ship_text_size, line = size * 1.9f;
    float below = y + tune.launch_ship_size * 0.75f;
    /* A locked craft is drawn dim and without art (NULL: its vector outline). */
    ship_draw(r, open ? &app->art : NULL, ship, vec2(x, y), tune.launch_ship_size, 0.0f, open ? 1.0f : tune.launch_locked_alpha);
    screen_text(r, def->name, vec2(x, below), fit_size(def->name, x, size * 1.8f), FONT_ALIGN_CENTER, open ? def->color : HINT_COLOR);
    below += size * 1.8f + line * 0.6f;
    if (!open) {
        screen_text(r, GAME_WORD_LOCKED, vec2(x, below), size * 1.3f, FONT_ALIGN_CENTER, HINT_COLOR);
        screen_text(r, def->unlock_text, vec2(x, below + line * 1.2f), fit_size(def->unlock_text, x, size), FONT_ALIGN_CENTER, SUB_COLOR);
        return;
    }
    screen_text(r, def->about, vec2(x, below), fit_size(def->about, x, size), FONT_ALIGN_CENTER, SUB_COLOR);
    /* Its lines of numbers: the game's own (GAME_LAUNCH_LINES) or the
     * engine's one line of shot stats (states/launch_lines.h); none at all is
     * fine. A local array: it lives until this function returns. */
    char lines[LAUNCH_LINES_MAX][LAUNCH_LINE_LEN];
    const int count = launch_lines_for((int)ship, lines, LAUNCH_LINES_MAX);
    for (int i = 0; i < count; i++) {
        screen_text(r, lines[i], vec2(x, below + line * (float)(i + 1)), fit_size(lines[i], x, size), FONT_ALIGN_CENTER, HINT_COLOR);
    }
}

/* LAUNCH_PART_CRAFT: the preview, written for the default box and shown in the part's. */
static void launch_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    const ScreenDraw *d = user;
    if ((int)part->kind != LAUNCH_PART_CRAFT) return;
    const ScreenPart made = craft_part();
    const ScreenFit fit = screen_fit_begin(r, screen_part_box(&made), box);
    draw_ship_preview(r, d->app, (ShipType)d->app->save.settings.ship);
    screen_fit_end(r, &fit);
}

static void launch_draw(App *app, float alpha)
{
    const Difficulty d = (Difficulty)app->save.settings.difficulty;
    const GameMode mode = (GameMode)app->save.settings.mode;
    const ShipType ship = (ShipType)app->save.settings.ship;
    char mode_text[32], diff_text[32], ship_text[40];
    snprintf(ship_text, sizeof ship_text, "< %s >", ship_def(ship)->name);
    snprintf(mode_text, sizeof mode_text, "< %s >", game_mode_name(mode));
    snprintf(diff_text, sizeof diff_text, "< %s >", difficulty_profile(d)->name);

    const MenuItemView items[ITEM_COUNT] = {
        [ITEM_MODE]       = { .label = GAME_WORD_LAUNCH_MODE, .value = mode_text },
        [ITEM_DIFFICULTY] = { .label = GAME_WORD_LAUNCH_DIFFICULTY, .value = diff_text },
        [ITEM_SHIP]       = { .label = GAME_WORD_CRAFT, .value = ship_text },
        [ITEM_START]      = { .label = GAME_WORD_LAUNCH_START },
    };

    /* The best of this mode and difficulty (Daily: today's), and whose. */
    const ScoreTable *t = scores_table(&app->scores, mode, d);
    char hi_text[80];
    snprintf(hi_text, sizeof hi_text, "%s  %s %07d", mode == MODE_DAILY ? GAME_WORD_LAUNCH_BEST_TODAY : GAME_WORD_HI_SCORE,
             t->count > 0 ? t->entries[0].initials : "...", t->count > 0 ? t->entries[0].score : 0);
    char about_text[96];
    snprintf(about_text, sizeof about_text, "%s", game_mode_about(mode));   /* the game's own line about the mode */
    if (mode == MODE_DAILY) {   /* which day's run it is (UTC, so the same day for everyone, unless the game keeps local days) */
        const int date = app_today();
        snprintf(about_text, sizeof about_text, "%s   %04d-%02d-%02d%s", game_mode_about(MODE_DAILY), date / 10000, (date / 100) % 100, date % 100,
                 game_mode_daily_local() ? "" : " " GAME_WORD_UTC);
    }

    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_LAUNCH };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_LAUNCH,
        .hint    = GAME_WORD_HINT_LAUNCH,
        .words   = { [LAUNCH_TEXT_HISCORE] = app_front_flags().no_scores ? NULL : hi_text,   /* none in a project that keeps no score */
                     [LAUNCH_TEXT_ABOUT]   = about_text,
                     [LAUNCH_TEXT_DEV]     = app->dev_unlock_all ? GAME_WORD_LAUNCH_DEV : NULL },
        .menu    = &app->screens.launch.menu,
        .items   = items,
        .light   = tune.launch_heading_brightness,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_title_loop,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = launch_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &app->screens.launch.layout, &content);
}

const StateDef STATE_DEF_LAUNCH = {
    .name    = "launch",
    .overlay = false,
    .enter   = launch_enter,
    .update  = launch_update,
    .draw    = launch_draw,
};
