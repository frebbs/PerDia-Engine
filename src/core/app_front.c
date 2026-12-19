/* =============================================================================
 * core/app_front.c: the App's side of the front end: the title's rows,
 * the game's answer to a choice, and the start of a game
 *
 * The title screen (states/title.c) asks these, and they ask the game's
 * optional hooks (game/game_info.h; the table and the routes are
 * ui/front_menu.h):
 *   app_front_flags    the GAME_FRONT_NO_* switches (and no_scores for a
 *                      game without the GAME_SCORE_RUN hook; a world's and a
 *                      campaign's, core/project.h), as a FrontFlags
 *   app_front_menu     the title's rows: the arcade ones, then the game's
 *                      GAME_FRONT_MENU hook (if it names one)
 *   app_front_chosen   a game's own row chosen: its GAME_FRONT_CHOSEN hook
 *   app_title_numbers  the title's tuned places and sizes, as a TitleNumbers
 *   app_screen_layout  a screen's parts: the default table (every screen's
 *                      is known here), then the game's GAME_SCREEN_LAYOUT
 *                      hook (if it names one)
 *   app_screen_draw_part  a GAME part: the game's GAME_SCREEN_DRAW hook
 *   app_screen_draw_row   a menu row's words: the game's GAME_SCREEN_ROW_DRAW
 *                      hook (if it names one)
 *   app_screen_tick    a tick of a screen on top: the game's GAME_SCREEN_TICK
 *                      hook (if it names one) and the sounds it asks for
 *   app_game_setup     the GameSetup PLAY starts a game with
 *   app_start_setup    starts a game from a GameSetup
 * Declared in core/app.h; apart from app.c, which holds the window, the
 * loop and the other services.
 * ============================================================================= */

#include "core/app.h"

#include "core/config.h"      /* GAME_TICK_DT: the length of a tick, handed to GAME_SCREEN_TICK */
#include "core/game_mode.h"   /* game_mode_offered, game_mode_daily_seed */
#include "core/project.h"     /* project_kind: a world and a campaign turn the arcade parts off */
#include "game/ship.h"        /* SHIP_COUNT: a world with one craft has no launch screen */
#include "core/tuning.h"      /* tune.title_*: the title's numbers */
#include "game/game_info.h"   /* the hooks, if the game names them */
#include "states/screen_tables.h"   /* every other screen's default table */
#include "systems/save.h"     /* save_speed_percent */
#include "systems/scores.h"   /* scores_set_today, scores_best */

FrontFlags app_front_flags(void)
{
    /* Each flag is a macro the game may define (no function): its presence
     * is the answer. A struct filled field by field: every field named. */
    FrontFlags f;
    SDL_memset(&f, 0, sizeof f);
#ifdef GAME_FRONT_NO_LAUNCH
    f.no_launch = true;
#endif
#ifndef GAME_SCORE_RUN
    f.no_scores = true;   /* a game that keeps no score (no GAME_SCORE_RUN hook): no tables, no name entry */
#endif
#ifdef GAME_FRONT_NO_DEMO
    f.no_demo = true;
#endif
    if (project_kind() != PROJECT_GAME) {
        /* A world and a campaign (core/project.h): no score to beat, no
         * demo, and a launch screen only when there is a craft to choose. */
        f.no_scores = true;
        f.no_demo = true;
        if (SHIP_COUNT <= 1) f.no_launch = true;
    }
    if (project_is_world()) {
        /* A world alone: ENTER and LEAVE, and no achievements unless it asks. */
        f.world = true;
#ifndef GAME_WORLD_ACHIEVEMENTS
        f.no_achievements = true;
#endif
    }
    return f;
}

void app_front_menu(FrontMenu *menu)
{
    const FrontFlags flags = app_front_flags();
    front_menu_default(menu, &flags);   /* the arcade rows: all a game without the hook has */
#ifdef GAME_FRONT_MENU
    /* The game's rows (optional hook): it may keep, add to or clear what it
     * is handed. Called each time the title opens, so a row can follow the
     * game's files (CONTINUE once there is a save). */
    GAME_FRONT_MENU(menu, &flags);
    if (menu->count <= 0) front_menu_default(menu, &flags);   /* a title with no rows could never be left: the arcade ones */
#endif
}

FrontRoute app_front_chosen(int action, GameSetup *setup)
{
#ifdef GAME_FRONT_CHOSEN
    /* The game's answer for one of its own rows; for FRONT_ROUTE_PLAY it
     * changes 'setup' (filled as PLAY would start: its own fields too). */
    return GAME_FRONT_CHOSEN(action, setup);
#else
    (void)action;   /* a game with no rows of its own has no answer to give */
    (void)setup;
    return FRONT_ROUTE_NONE;
#endif
}

bool app_front_ask(int action, FrontQuestion *question)
{
#ifdef GAME_FRONT_ASK
    SDL_memset(question, 0, sizeof *question);   /* a hook that fills nothing asks nothing */
    GAME_FRONT_ASK(action, question);
    return question->line[0] != '\0';
#else
    (void)action;   /* a game with no questions has none to ask */
    (void)question;
    return false;
#endif
}

bool app_slots_open(int action, SlotList *list)
{
#ifdef GAME_SLOTS_OPEN
    GAME_SLOTS_OPEN(action, list);   /* the game's rows (optional hook) */
    return true;
#else
    (void)action;   /* a game with no slots has no rows to give */
    (void)list;
    return false;
#endif
}

void app_slots_chosen(int action, int number, bool overwrite, GameSetup *setup)
{
#ifdef GAME_SLOTS_CHOSEN
    GAME_SLOTS_CHOSEN(action, number, overwrite, setup);
#else
    (void)action; (void)number; (void)overwrite; (void)setup;
#endif
}

void app_title_numbers(TitleNumbers *n)
{
    /* One tuned number to each field (ui/title_layout.h): the pure layout
     * code never reads the tuning itself. */
    n->logo_y          = tune.title_logo_y;
    n->logo_size       = tune.title_logo_size;
    n->logo_margin     = tune.title_logo_margin;
    n->logo_line_y     = tune.title_logo_line_y;
    n->logo_line_width = tune.title_logo_line_width;
    n->logo_line_dim   = tune.title_logo_line_dim;
    n->sweep_y         = tune.title_sweep_y;
    n->sweep_width     = tune.title_sweep_width;
    n->sweep_height    = tune.title_sweep_height;
    n->sweep_angle     = tune.title_sweep_angle;
    n->sweep_margin    = tune.title_sweep_margin;
    n->subtitle_y      = tune.title_subtitle_y;
    n->subtitle_size   = tune.title_subtitle_size;
    n->menu_y          = tune.title_menu_y;
    n->menu_width      = tune.title_menu_width;
    n->row_height      = tune.title_row_height;
    n->hiscore_y       = tune.title_hiscore_y;
    n->hiscore_size    = tune.title_hiscore_size;
    n->hint_y          = tune.title_hint_y;
    n->hint_size       = tune.title_hint_size;
}

/* A screen's table as the engine makes it. THE ONE PLACE that knows every
 * screen's default: the title's is ui/title_layout.h's, from the tuned
 * numbers; the others are states/screen_tables.h's. */
static void screen_layout_default(ScreenId screen, ScreenLayout *layout)
{
    screen_layout_clear(layout);
    switch (screen) {
    case SCREEN_TITLE: {
        TitleNumbers n;   /* filled by app_title_numbers, read by title_layout_default, gone after */
        app_title_numbers(&n);
        title_layout_default(layout, &n);
        break;
    }
    case SCREEN_LAUNCH:       launch_layout_default(layout); break;
    case SCREEN_PAUSE:        pause_layout_default(layout); break;
    case SCREEN_SETTINGS:     settings_layout_default(layout); break;
    case SCREEN_ACCESS:       access_layout_default(layout); break;
    case SCREEN_CONTROLS:     controls_layout_default(layout); break;
    case SCREEN_HOWTO:        howto_layout_default(layout); break;
    case SCREEN_HISCORES:     hiscores_layout_default(layout); break;
    case SCREEN_ACHIEVEMENTS: achievements_layout_default(layout); break;
    case SCREEN_NAME_ENTRY:   name_entry_layout_default(layout); break;
    case SCREEN_SLOTS:        slots_layout_default(layout); break;
    case SCREEN_COUNT:        break;   /* not a screen: an empty table */
    }
}

#ifdef GAME_SCREEN_LAYOUT
/* True for the screens that are worked through their menu: without a MENU
 * part its rows would not be drawn and the pointer could not reach them.
 * (The others only read the keys: a game may strip them to a backdrop.) */
static bool screen_needs_menu(ScreenId screen)
{
    return screen == SCREEN_TITLE || screen == SCREEN_LAUNCH || screen == SCREEN_PAUSE || screen == SCREEN_SETTINGS
        || screen == SCREEN_ACCESS || screen == SCREEN_CONTROLS;
}
#endif

void app_screen_layout(ScreenId screen, ScreenLayout *layout)
{
    screen_layout_default(screen, layout);
#ifdef GAME_SCREEN_LAYOUT
    /* The game's say (optional hook): it moves, restyles, removes and adds
     * parts. Called each time the screen opens. */
    GAME_SCREEN_LAYOUT(screen, layout);
    if (screen_needs_menu(screen) && screen_layout_find(layout, SCREEN_PART_MENU, -1) < 0) {
        screen_layout_default(screen, layout);   /* a menu screen with no menu could never be left: the default */
    }
#endif
}

void app_screen_draw_part(const App *app, Renderer *r, ScreenId screen, int part_id, ScreenBox box, float time)
{
#ifdef GAME_SCREEN_DRAW
    GAME_SCREEN_DRAW(r, &app->art, screen, part_id, &box, time);   /* the box by address: the game's header only names the type */
#else
    (void)app; (void)r; (void)screen; (void)part_id; (void)box; (void)time;   /* no hook: a GAME part draws nothing */
#endif
}

bool app_screen_draw_row(const App *app, Renderer *r, ScreenId screen, const MenuRow *row, float time)
{
#ifdef GAME_SCREEN_ROW_DRAW
    return GAME_SCREEN_ROW_DRAW(r, &app->art, screen, row, time);
#else
    (void)app; (void)r; (void)screen; (void)row; (void)time;   /* no hook: the engine draws every row */
    return false;
#endif
}

#ifdef GAME_SCREEN_TICK
/* The game's hook as a function with the engine's types: the game's header
 * names its function with an int for the screen. */
static void screen_tick_game(ScreenId screen, float time, float dt, ScreenSounds *sounds)
{
    GAME_SCREEN_TICK(screen, time, dt, sounds);
}
static ScreenTickHook screen_tick_hook = screen_tick_game;
#else
static ScreenTickHook screen_tick_hook = NULL;   /* no hook: the screens play only their own sounds */
#endif

ScreenTickHook app_screen_tick_hook_set(ScreenTickHook hook)
{
    const ScreenTickHook before = screen_tick_hook;
    screen_tick_hook = hook;
    return before;
}

void app_screen_tick(App *app, ScreenId screen)
{
    if (screen_tick_hook == NULL) return;
    ScreenSounds sounds;   /* on the stack for this tick: filled by the hook, read below, gone after */
    SDL_memset(&sounds, 0, sizeof sounds);
    screen_tick_hook(screen, app->ui_time, GAME_TICK_DT, &sounds);
    /* The hook may have written 'count' itself: only the entries the array holds are read. */
    const int n = SDL_clamp(sounds.count, 0, SCREEN_SOUNDS_MAX);
    for (int i = 0; i < n; i++) {
        const ScreenSound *s = &sounds.sound[i];
        audio_play(&app->audio, s->id, SDL_clamp(s->volume, 0.0f, 1.0f), s->pan);   /* audio_play refuses a bad id and clamps the pan */
    }
}

void app_game_setup(const App *app, GameSetup *setup)
{
    Difficulty d    = (Difficulty)app->save.settings.difficulty;
    GameMode   mode = (GameMode)app->save.settings.mode;
    if (!game_mode_offered(mode)) mode = MODE_CLASSIC;   /* a mode this game does not list (core/game_mode.h) */
    /* A compound literal: every field not named (a game's own fields too)
     * starts at zero. */
    *setup = (GameSetup){
        .mode       = mode,
        .difficulty = d,
        /* A new seed every game, from the clock (Daily: from the date). A
         * fixed seed would replay the same game (the tests rely on that). */
        .seed       = (mode == MODE_DAILY) ? game_mode_daily_seed(app_today())
                                           : SDL_GetTicksNS() ^ (Uint64)SDL_GetPerformanceCounter(),
        .speed_percent  = save_speed_percent(app->save.settings.game_speed),
    };
#ifndef GAME_FRONT_NO_LAUNCH
    /* The craft chosen on the launch screen. A game without one
     * (GAME_FRONT_NO_LAUNCH) chooses none: its GameSetup needs no such fields. */
    ShipType ship = (ShipType)app->save.settings.ship;
    if (!app_ship_unlocked(app, ship)) ship = (ShipType)0;   /* the launch screen never starts a locked craft; belt and braces */
    setup->ship       = ship;
    setup->cheat_ship = !app_ship_earned(app, ship);   /* flown only thanks to the F8 cheat: the game counts as cheated */
#endif
}

void app_start_setup(App *app, const GameSetup *setup)
{
    if (setup->mode == MODE_DAILY) scores_set_today(&app->scores, app_today());   /* a new day: a fresh Daily table */
    /* The person at the devices plays player 0. One set of devices for
     * now: in a game of more players the others are seated by the game's
     * own code (a bot, a peer), or play nobody (nothing held); a second
     * local person would need devices split between seats. */
    players_start(&app->players, GAME_PLAYERS);
    players_seat(&app->players, 0, players_person(&app->players));
    world_start(&app->world, setup);
    app->play_left_told = false;   /* a new play: GAME_PLAY_LEFT may be called once more */
#ifdef GAME_READ_STATS
    /* The game's hook (game/game_info.h): what the player has done in every
     * game before, read-only, for rules that depend on it (a campaign's open
     * missions). Not for the demo, which plays the same for everyone. */
    GAME_READ_STATS(&app->world, &app->stats);
#endif
    app_tape_started(app);     /* PERDIA_TAPE records the run; PERDIA_REPLAY's tape plays it (core/app_tape.h) */
    app_show_best(app);        /* the table's best, for the game's HUD (GAME_SCORE_BEST) */
    app_apply_settings(app);   /* world_init reset shake_strength */
    app_dispatch_events(app);  /* world_init emitted "game started" and "wave 1" */
}

void app_start_game(App *app)
{
    GameSetup setup;   /* filled by app_game_setup; lives until world_start has copied what it needs */
    app_game_setup(app, &setup);
    app_start_setup(app, &setup);
}
