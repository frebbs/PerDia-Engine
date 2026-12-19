/* =============================================================================
 * states/title.c: the title screen (play, high scores, achievements,
 * settings, quit)
 *
 * Shown at start-up and after leaving a game. It plays the menu music and
 * shows the saved hi-score for the last chosen mode and difficulty.
 * The title only has the big choices; PLAY opens the launch screen
 * (states/launch.c), where mode and difficulty are picked. Left alone for
 * tune.title_idle_seconds it starts the attract-mode demo (states/demo.c).
 * HOW TO PLAY (states/howto.c, M13) explains the controls and the field.
 *
 * Its rows are a table (ui/front_menu.h), made each time it opens by
 * app_front_menu: the arcade rows above, unless the game's GAME_FRONT_MENU
 * hook chooses others (a story's NEW GAME, CONTINUE, LOAD). A choice goes
 * through front_route, which says what to do: start play, open one of the
 * engine's screens, quit or nothing. The GAME_FRONT_NO_* switches turn off
 * the launch screen, the high scores and the demo.
 *
 * What it shows is a table too (ui/screen_layout.h, ui/title_layout.h): the
 * backdrop, the logo, its line and sweep, the tagline, the menu, the
 * hi-score line and the hint are PARTS with a place, a size and a way of
 * drawing their words, made each time it opens by app_screen_layout: today's
 * centred title, unless the game's GAME_SCREEN_LAYOUT hook moves, restyles,
 * removes or adds parts (one it draws itself: GAME_SCREEN_DRAW).
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"   /* what the screens share: the table's opening, the callbacks */
#include "ui/title_layout.h"   /* the title's parts: a table the game may change */
#include "ui/theme.h"          /* title_effects, corner_label */

#include <stdio.h>   /* snprintf */
#include "core/app.h"
#include "game/game_info.h"   /* the logo and the line under it */
#include "core/config.h"
#include "core/project.h"   /* project_version_label: the corner label */
#include "core/words.h"     /* every word this screen prints (GAME_WORD_*) */
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */

/* When the title first appeared (the App's tick count then): the logo's
 * glow-up counts from here. In ticks, not in App.ui_time, which starts
 * again from 0 now and then (app_ui_time). 'static' at file level:
 * variables that live for the whole program but are only visible in this
 * file. 'title_shown' false = not yet. */
static Uint64 title_shown_tick = 0;
static bool   title_shown = false;

static void title_enter(App *app)
{
    /* Only the first time (start-up): coming back from a game the logo is
     * simply lit (a glow-up on every return was jarring). */
    if (!title_shown) {
        title_shown_tick = app->ui_ticks;
        title_shown = true;
    }
    app->screens.title.idle = 0.0f;
    /* The rows, afresh: the game's may have changed (a save made since). */
    FrontMenu *rows = &app->screens.title.front;
    app_front_menu(rows);
    /* Keep the previous selection (a Menu starts zeroed = the first row). */
    menu_init(&app->screens.title.menu, rows->count, SDL_min(app->screens.title.menu.selected, rows->count - 1));
    /* The parts, afresh too: the default table, or the game's own
     * (GAME_SCREEN_LAYOUT); the menu is told where its part puts it. */
    screen_open(SCREEN_TITLE, &app->screens.title.layout, &app->screens.title.menu);
    /* A new day since the last look: today's Daily table starts empty (M14
     * review: after midnight the menus still showed yesterday's best). */
    if (scores_set_today(&app->scores, app_today())) app_record_progress(app);
    app_play_music(app, MUSIC_MENU);
}

/* Does what 'action' leads to (ui/front_menu.h, front_route). A game's
 * own action asks its GAME_FRONT_CHOSEN hook first, handing it the setup PLAY
 * would start with, for it to change. A row's action when it is chosen, and
 * a question's yes_action when YES is answered (title_do_action, below). */
static void title_choose_action(App *app, int action)
{
    const FrontFlags flags = app_front_flags();
    GameSetup setup;   /* filled here, maybe changed by the game, copied by world_start */
    app_game_setup(app, &setup);
    const FrontRoute answer = action >= FRONT_ACTION_GAME ? app_front_chosen(action, &setup) : FRONT_ROUTE_NONE;
    const FrontRoute route = front_route(action, &flags, answer);
    if (route != FRONT_ROUTE_QUIT) app_ui_sound(app, route == FRONT_ROUTE_NONE ? SFX_DENIED : SFX_MENU_SELECT);
    switch (route) {
    case FRONT_ROUTE_PLAY:
        app_save(app);   /* remember the settings, as the launch screen does */
        app_start_setup(app, &setup);
        state_reset(app, STATE_PLAY);
        return;
    case FRONT_ROUTE_LAUNCH:       state_push(app, STATE_LAUNCH); return;   /* pick mode and difficulty */
    case FRONT_ROUTE_HOWTO:        state_push(app, STATE_HOWTO); return;
    case FRONT_ROUTE_SETTINGS:     state_push(app, STATE_SETTINGS); return;
    case FRONT_ROUTE_ACHIEVEMENTS: state_push(app, STATE_ACHIEVEMENTS); return;
    case FRONT_ROUTE_SCORES: {
        /* M13: open on the table for the last mode and difficulty played. */
        ScoresScreen *s = &app->screens.scores;
        s->mode       = (GameMode)app->save.settings.mode;
        s->difficulty = (Difficulty)app->save.settings.difficulty;
        s->after_game = false;
        state_push(app, STATE_HISCORES);
        return;
    }
    case FRONT_ROUTE_SLOTS: {
        SlotsScreen *s = &app->screens.slots;
        s->action = action;
        if (!app_slots_open(action, &s->list)) {   /* no GAME_SLOTS_OPEN: nothing to show */
            app_ui_sound(app, SFX_DENIED);
            return;
        }
        state_push(app, STATE_SLOTS);
        return;
    }
    case FRONT_ROUTE_ASK: {
        SlotsScreen *s = &app->screens.slots;
        s->action = action;
        if (!app_front_ask(action, &s->ask)) {   /* no GAME_FRONT_ASK, or no question: nothing to show */
            app_ui_sound(app, SFX_DENIED);
            return;
        }
        slot_list_ask(&s->list, s->ask.line, s->ask.note);
        state_push(app, STATE_SLOTS);
        return;
    }
    case FRONT_ROUTE_QUIT:
        app_quit(app);
        return;
    case FRONT_ROUTE_TITLE:        return;   /* already here */
    case FRONT_ROUTE_NONE:
    case FRONT_ROUTE_COUNT:
        return;
    }
}

static void title_choose(App *app, int row)
{
    title_choose_action(app, front_menu_action(&app->screens.title.front, row));
}

void title_do_action(App *app, int action)
{
    title_choose_action(app, action);
}

static void title_update(App *app, float dt)
{
    Menu *m = &app->screens.title.menu;

    /* Nobody touching anything? After a while, show the demo (unless the
     * game has none: GAME_FRONT_NO_DEMO). Any input (even a key bound to
     * nothing) restarts the count. */
    bool key = input_take_key(&app->input) != SDL_SCANCODE_UNKNOWN;
    bool button = input_take_button(&app->input) != INPUT_PAD_NONE;
    if (input_any_activity(&app->input) || key || button) {
        app->screens.title.idle = 0.0f;
    } else {
        app->screens.title.idle += dt;
    }
    if (app->screens.title.idle >= tune.title_idle_seconds && !app_front_flags().no_demo) {
        app_start_demo(app);
        state_reset(app, STATE_DEMO);
        return;
    }

    screen_layout_place_menu(&app->screens.title.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
    const int quit_row = front_menu_find(&app->screens.title.front, FRONT_ACTION_QUIT);
    switch (menu_update(m, &app->input, dt)) {
    case MENU_EVENT_MOVED:
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_LEFT:
    case MENU_EVENT_RIGHT:
        break;   /* nothing on the title has a value to change */
    case MENU_EVENT_CONFIRM:
        title_choose(app, m->selected);
        return;
    case MENU_EVENT_BACK:
        /* Back jumps to QUIT; back again (or confirm) quits. A menu with
         * no QUIT row ignores it. */
        if (quit_row < 0) break;
        if (m->selected == quit_row) {
            app_quit(app);
        } else {
            m->selected = quit_row;
            app_ui_sound(app, SFX_MENU_MOVE);
        }
        break;
    case MENU_EVENT_NONE:
        break;
    }
}

/* The words of the line under the menu: the best score for the last mode
 * and difficulty played, and whose. Written into 'text' ('size' bytes). */
static void hiscore_text(const App *app, char *text, size_t size)
{
    const Difficulty d = (Difficulty)app->save.settings.difficulty;
    const GameMode mode = (GameMode)app->save.settings.mode;
    const ScoreTable *t = scores_table(&app->scores, mode, d);
    snprintf(text, size, GAME_WORD_HI_SCORE " %s %s  %s %07d", game_mode_name(mode), difficulty_profile(d)->name,
             t->count > 0 ? t->entries[0].initials : "...", t->count > 0 ? t->entries[0].score : 0);
}

/* The light on the logo now. M12: at start-up it glows up smoothly over
 * 1.3 s (no flicker), then glows with a slow pulse; a theme without
 * title_effects (the holographic look) keeps it steady at 1. 'on' is the
 * seconds since the title first appeared. */
static float logo_light(const App *app, float on)
{
    if (!ui_theme()->title_effects) return 1.0f;   /* the holographic look: steady, no glow-up, no pulse */
    float pulse = tune.title_pulse_base + tune.title_pulse_amp * SDL_sinf(app->ui_time * tune.title_pulse_speed);
    float lit = pulse;
    if (on < tune.title_glow_in_time) {
        float k = on / tune.title_glow_in_time;
        k = smoothstepf(k);   /* eases in and out, no sudden change (core/math.h) */
        lit = pulse * k;
    }
    return lit;
}

/* The title is its table of parts (app->screens.title.layout, made in
 * title_enter: the default, or the game's own through GAME_SCREEN_LAYOUT).
 * This fills in what the parts show this frame and has the table drawn
 * (ui/screen_layout.h). */
static void title_draw(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_TITLE };   /* what the table's callbacks are handed (states/screen_draw.h) */
    float on = (float)(app->ui_ticks - title_shown_tick) * GAME_TICK_DT;   /* seconds since the title first appeared */

    char ach_text[24];
    snprintf(ach_text, sizeof ach_text, "%d/%d", achievements_unlocked_count(&app->achievements),
             app->achievements.count);

    /* The rows' views BORROW their words (they live in
     * app->screens.title.front); the ACHIEVEMENTS row shows the count
     * unless the game gave it a value. */
    const FrontMenu *rows = &app->screens.title.front;
    MenuItemView items[FRONT_MENU_MAX];
    SDL_memset(items, 0, sizeof items);
    for (int i = 0; i < rows->count; i++) {
        const FrontItem *row = &rows->items[i];
        items[i].label = row->words;
        if (row->value[0] != '\0') items[i].value = row->value;
        else if (row->action == FRONT_ACTION_ACHIEVEMENTS) items[i].value = ach_text;
    }

    /* The best score for the last mode and difficulty played, and whose
     * (none for a game that keeps no score: no GAME_SCORE_RUN). */
    char hi_text[80];
    hiscore_text(app, hi_text, sizeof hi_text);

    /* Every 8 s, once the logo is lit, a soft light sweeps across it for a
     * second: 'sweep' is how far across it is (-1: not now). */
    const float sweep = SDL_fmodf(app->ui_time, tune.title_sweep_period);
    const ScreenContent content = {
        .heading = GAME_NAME,
        .hint    = GAME_WORD_HINT_TITLE,
        .words   = { [TITLE_TEXT_TAGLINE] = GAME_TAGLINE,
                     [TITLE_TEXT_HISCORE] = app_front_flags().no_scores ? NULL : hi_text },
        .menu    = &app->screens.title.menu,
        .items   = items,
        .light   = logo_light(app, on),
        .sweep   = on > tune.title_glow_in_time && ui_theme()->title_effects ? sweep : -1.0f,
        .dot     = art_dot(&app->art),
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_title_loop,   /* the game's title loop under its lights */
        .draw_game     = screen_draw_game_part,    /* the game's GAME_SCREEN_DRAW hook */
        .draw_row      = screen_row_hook(),
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(r, &app->screens.title.layout, &content);
    if (ui_theme()->corner_label) {
        /* A small technical label in the top-right corner: the version (a
         * world's says WORLD, a game's VER: core/project.h). */
        const float m = tune.holo_corner_margin;
        screen_text(r, project_version_label(), vec2((float)GAME_WIDTH - m, m), tune.holo_corner_size, FONT_ALIGN_RIGHT,
                    ui_theme()->line_dim);
    }
}

/* The state's definition: its name, and pointers to its three functions.
 * Writing a function's name without () gives its address. */
const StateDef STATE_DEF_TITLE = {
    .name    = "title",
    .overlay = false,
    .enter   = title_enter,
    .update  = title_update,
    .draw    = title_draw,
};
