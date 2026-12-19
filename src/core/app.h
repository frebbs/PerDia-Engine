/* =============================================================================
 * core/app.h: the application object (window, GPU device, main loop)
 *
 * A ".h" header file is the PUBLIC face of a module. It declares what exists
 * (types and function signatures) so other .c files can use them. The actual
 * code lives in app.c. Anything not declared here stays private to app.c.
 *
 * Every game on the engine runs inside ONE App: main.c makes it as a STATIC
 * variable (in the program's data, alive for the whole run: the App holds
 * the game's World, which can be bigger than a stack),
 * app_init fills it, app_run loops until 'running' turns false, and
 * app_shutdown releases what app_init made, in reverse order. The App OWNS
 * its window, GPU device, renderer, audio, World and the rest; the screens in
 * states/ borrow it through 'App *' and call the services declared below. A
 * game never makes an App itself: it supplies the headers included below
 * (game/world.h and friends) and the engine builds the App around them.
 *
 * Example (from src/main.c):
 *     static App app;
 *     if (!app_init(&app, GAME_WINDOW_NAME)) {
 *         return startup_report();
 *     }
 *     app_run(&app);
 *     app_shutdown(&app);
 * ============================================================================= */

/* An "include guard". If two files both #include "app.h", the compiler would
 * otherwise see these declarations twice and complain. #pragma once tells it
 * to read this file only once per .c file. */
#pragma once

#include <stdbool.h>   /* gives us the 'bool' type with 'true' and 'false' */
#include <SDL3/SDL.h>

#include "input/input.h"
#include "core/players.h"   /* Players: who plays each player, their inputs each tick */
#include "core/app_tape.h"  /* AppTape: PERDIA_TAPE and PERDIA_REPLAY */
#include "render/renderer.h"
/* The headers the GAME supplies to the App (the engine finds them in the
 * game's folder, one of PERDIA_GAMES in CMakeLists.txt): */
#include "game/world.h"      /* the play session: its rules and drawing */
#include "render/art.h"      /* the game's images, listed in its game/art.def */
#include "game/backdrop.h"   /* the menus' moving backdrop */
#include "game/demo_bot.h"   /* the scripted player of the attract mode */
#include "states/play_back.h" /* GameBack: who gets "back" in play (app_wants_back) */
#include "systems/save.h"
#include "states/state.h"
#include "ui/menu.h"
#include "ui/front_menu.h"   /* the title's rows and their routes (FrontMenu, FrontRoute) */
#include "ui/title_layout.h" /* the screens' parts (ScreenLayout) and the title's numbers (TitleNumbers) */
#include "audio/audio.h"
#include "audio/music_list.h"     /* MusicId: every music track */
#include "core/events.h"
#include "core/snap.h"
#include "core/bench.h"
#include "core/budget.h"
#include "core/pacing.h"      /* Pacer: the frame-rate cap */
#include "ui/perf_overlay.h"  /* PerfOverlay: F12 */
#include "systems/achievements.h"
#include "systems/stats.h"
#include "ui/toast.h"
#include "states/screens.h"
#include "systems/scores.h"

/* A 'struct' groups related variables into one type.
 *
 * Notice that 'window' and 'gpu' are POINTERS (the '*'). SDL creates those
 * objects internally and only hands us their address. We never see inside
 * them. We just pass the pointer back to SDL functions. This is called an
 * "opaque handle", and it's a very common C pattern.
 *
 * 'renderer', 'input' and 'world' are NOT pointers. They are whole structs
 * embedded inside App, so App's memory contains them directly. */
typedef struct App {
    SDL_Window    *window;   /* the OS window; we must destroy it         */
    SDL_GPUDevice *gpu;      /* the GPU device (Vulkan underneath)        */
    Renderer       renderer;
    Input          input;    /* the devices: keyboard, mouse, gamepads (the menus read it; a person's agent copies its tick) */
    Players        players;  /* the run's players: each one's agent and input, handed to world_update (core/players.h) */
    AppTape        tape;     /* PERDIA_TAPE records the runs, PERDIA_REPLAY plays one back (core/app_tape.h) */
    World          world;
    Art            art;      /* generated sprites/background (GPU textures) */
    Audio          audio;    /* sound mixer; silent if no audio device */
    bool           running;  /* the main loop keeps going while this is true */
    bool           play_left_told;   /* the game's GAME_PLAY_LEFT hook has been called for this play (app_play_left); reset when play starts */

    /* Settings and hi-scores, loaded at start-up and written when they
     * change. save_path is empty if SDL has no pref path (nothing is saved). */
    SaveData       save;
    char           save_path[1024];
    bool           fullscreen_applied;   /* the fullscreen state the window is in */
    SDL_DisplayID  display;              /* monitor chosen with PERDIA_DISPLAY, 0 = the desktop's choice */
    bool           dev_immortal;         /* F9 dev cheat (Debug builds only); survives new games */
    int            dev_speed;            /* F4: index into the cheat speeds (0 = normal) */
    int            dev_tick_carry;       /* half-ticks owed by the speed cheat */
    bool           dev_help;             /* F1: the cheat list is showing */
    bool           dev_unlock_all;       /* F8 on the launch screen: every craft open for this session (a game in an unearned one is cheated) */
    bool           hidden;               /* a hidden run (core/host.h, HIDDEN RUNS): no window on any screen, frames drawn offscreen; every snapshot run unless PERDIA_HIDDEN=0, any run with PERDIA_HIDDEN=1. Also unattended */
    bool           unattended;           /* a snapshot run (PERDIA_SNAP with PERDIA_SNAP_AT or PERDIA_SNAP_REC, in a build with the scenes), a benchmark (PERDIA_BENCH), a budget run (PERDIA_BUDGET) or a --check: it plays by itself, so it reads no keyboard or gamepad and writes no player files */
    bool           mouse_captured;       /* the pointer is captured for mouse-look (GAME_MOUSE_LOOK, GAME_MOUSE_LOOK_ON) */
    Snap           snap;                 /* PERDIA_SNAP still frames (Debug builds; core/snap.h) */
    Bench          bench;                /* PERDIA_BENCH=1: the benchmark mode (core/bench.h) */
    Budget         budget;               /* PERDIA_BUDGET=<ticks>: the budget run (core/budget.h) */
    Pacer          pacer;                /* the frame-rate cap and vsync (core/pacing.h); off in an unattended run */
    PerfOverlay    perf;                 /* the performance overlay (ui/perf_overlay.h) */

    /* The event bus: after every tick the World's events go to these
     * listeners (sounds, achievements). It holds BORROWED pointers to
     * app->audio and app->achievements, which live as long as App does. */
    EventBus       bus;
    Achievements   achievements;              /* definitions + progress */
    char           achievements_path[1024];   /* progress file; empty = not saved */
    Toast          toast;                     /* "ACHIEVEMENT UNLOCKED" popup */
    Stats          stats;                     /* M10: lifetime statistics (a bus listener too) */
    char           stats_path[1024];          /* stats.cfg; empty = not saved */
    Scores         scores;                    /* M13: the top-10 tables (scores.cfg) */
    char           scores_path[1024];         /* empty = not saved */
    Uint64         progress_retry_ns;         /* M14: after a failed write, don't try again before this (SDL_GetTicksNS) */

    /* Screens. The stack of what's showing, and each screen's own data
     * (states/screens.h, M13: was loose fields here, TD-019). The data lives
     * here, not in the screen, so a screen keeps its selection when it's
     * covered and uncovered again. */
    StateStack     states;
    Screens        screens;
    Uint64         ui_ticks;  /* ticks since start: the menus' clock, and the menu backdrop's */
    float          ui_time;   /* seconds for the menus' pulses, made from ui_ticks every tick; it starts again from 0 every UI_TIME_WRAP_SECONDS (app_ui_time) */

    /* Frame-rate counter, shown in the window title. */
    Uint64 fps_timer_ns;
    int    fps_frames;
} App;

/* Function declarations ("prototypes").
 *
 * Every function takes 'App *app': a pointer to an App that the CALLER owns.
 * Passing a pointer (8 bytes) instead of the whole struct means:
 *   1. no copy is made, and
 *   2. the function can MODIFY the caller's App (e.g. set app->running = false).
 * If we passed 'App app' by value, the function would get a private copy and
 * its changes would vanish when it returned.
 *
 * app_init: opens the window and GPU, loads the save, art, sounds and the
 * World, and pushes the first screen; 'title' (borrowed) is the window's
 * title. Returns false on failure, with the reason recorded for
 * startup_report (core/startup.h). app_run: the main loop, returns once
 * app->running is false. app_shutdown: saves what changed and frees
 * everything app_init made. */
bool app_init(App *app, const char *title);
void app_run(App *app);
void app_shutdown(App *app);

/* ---- Services for the screens in states/ ----------------------------- */

/* Pushes app->save.settings into the renderer, art, audio, world and
 * window. Call after changing a setting. */
void app_apply_settings(App *app);

/* Writes app->save to disk (does nothing without a save path). */
void app_save(App *app);

/* Starts a new game in app->world with the mode, difficulty and craft in
 * app->save.settings (a mode the game does not offer falls back to Classic,
 * a locked craft to the first). Daily games are seeded from today's date,
 * the others from the clock. Dispatches the World's first events. */
void app_start_game(App *app);

/* The two halves of app_start_game (core/app_front.c). app_game_setup fills
 * 'setup' (an OUT parameter the caller owns) as PLAY would start: the
 * settings' mode, difficulty and craft (the craft only for a game with a
 * launch screen: not with GAME_FRONT_NO_LAUNCH), a fresh seed, every other field
 * zero. app_start_setup seats the person at the devices as player 0
 * (app->players, core/players.h), starts the World from it, reads the stats to the
 * game's GAME_READ_STATS hook and dispatches the first events. The title
 * hands a game's GAME_FRONT_CHOSEN hook the setup in between. */
void app_game_setup(const App *app, GameSetup *setup);
void app_start_setup(App *app, const GameSetup *setup);

/* The front end (ui/front_menu.h; core/app_front.c). app_front_flags: the
 * game's GAME_FRONT_NO_LAUNCH / _NO_DEMO switches (false without them) and
 * no_scores, true for a game without the GAME_SCORE_RUN hook. app_front_menu: the title's rows, the arcade ones and
 * then the game's GAME_FRONT_MENU hook. app_front_chosen: the game's
 * GAME_FRONT_CHOSEN answer for one of its own actions (it may change
 * 'setup' for FRONT_ROUTE_PLAY); FRONT_ROUTE_NONE without the hook. */
FrontFlags app_front_flags(void);
void app_front_menu(FrontMenu *menu);
FrontRoute app_front_chosen(int action, GameSetup *setup);
/* app_front_ask: the game's GAME_FRONT_ASK fills '*question' for the game's
 * action that answered FRONT_ROUTE_ASK (cleared first); false (nothing to
 * show) without the hook or when it left the question's line empty. */
bool app_front_ask(int action, FrontQuestion *question);

/* The list of save slots (ui/slot_list.h; states/slots.c; core/app_front.c).
 * app_slots_open: the game's GAME_SLOTS_OPEN fills '*list' for the game's
 * own 'action' (slot_list_open with its rows); false, the list untouched,
 * for a game without the hook (the title then plays the "denied" sound).
 * app_slots_chosen: the game's GAME_SLOTS_CHOSEN changes 'setup' (filled
 * as PLAY would start) for the row of slot 'number' chosen; 'overwrite' is
 * true when that slot held something and the question was answered YES. */
bool app_slots_open(int action, SlotList *list);
void app_slots_chosen(int action, int number, bool overwrite, GameSetup *setup);

/* The screens' parts (ui/screen_layout.h; core/app_front.c).
 * app_title_numbers fills '*n' (out: every field written) with the title's
 * tuned places and sizes (tune.title_*). app_screen_layout fills '*layout'
 * with 'screen's default table (the title's: title_layout_default with
 * those numbers; the others': states/screen_tables.h), then hands it to the
 * game's GAME_SCREEN_LAYOUT hook, if it names one; a screen worked through
 * its menu (title, launch, pause, settings, accessibility, controls) that
 * is left without a MENU part gets its default back. app_screen_draw_part draws a GAME
 * part through the game's GAME_SCREEN_DRAW hook (nothing without it),
 * handing it the App's art. app_screen_draw_row hands one menu row to the
 * game's GAME_SCREEN_ROW_DRAW hook: true when the game drew its words
 * (false without the hook: the engine draws them). */
void app_title_numbers(TitleNumbers *n);
void app_screen_layout(ScreenId screen, ScreenLayout *layout);
/* app_screen_tick: one tick of 'screen' on top (states/state.c calls it
 * after the top screen's update, for every screen but a game and the
 * demo): the game's GAME_SCREEN_TICK hook is handed the menus' clock
 * (app->ui_time), the tick's length and an emptied ScreenSounds, and each
 * sound it adds is started with audio_play, as app_ui_sound starts the
 * menus' own (the settings' volume; nothing without a sound device).
 * Nothing at all without the hook. */
void app_screen_tick(App *app, ScreenId screen);
/* The function app_screen_tick asks: the game's GAME_SCREEN_TICK, or NULL
 * for a game without one. app_screen_tick_hook_set puts 'hook' in its place
 * (NULL: none) and returns the one before, for a test or a lab that plays
 * a hook of its own; put the one before back when done. */
typedef void (*ScreenTickHook)(ScreenId screen, float time, float dt, ScreenSounds *sounds);
ScreenTickHook app_screen_tick_hook_set(ScreenTickHook hook);
void app_screen_draw_part(const App *app, Renderer *r, ScreenId screen, int part_id, ScreenBox box, float time);
bool app_screen_draw_row(const App *app, Renderer *r, ScreenId screen, const MenuRow *row, float time);

/* Whether craft 'ship' may be flown: earned (in the save file, or through
 * the game's GAME_SHIP_ACHIEVEMENT hook), or opened for this session by the
 * F8 dev cheat. app_ship_earned asks only the first. The first craft
 * (ShipType 0) is always earned; an out-of-range one never is. */
bool app_ship_unlocked(const App *app, ShipType ship);
bool app_ship_earned(const App *app, ShipType ship);

/* The track a game in this state should play ('w' is only read): the
 * first the game's GAME_MUSIC_WANTED hook lists (the rest of its list is
 * not used: tracks are streamed as they play, nothing is loaded ahead), or
 * MUSIC_GAME without one. A track whose file is missing is skipped:
 * app_play_music keeps the one before. */
MusicId app_music_for_world(const World *w);

/* Starts a demo game (attract mode) in app->world for the scripted player:
 * Endless on Normal, the next of a few fixed seeds, nothing saved. The
 * game's bot (players_bot, core/players.h) is seated as every player. */
void app_start_demo(App *app);

/* Writes the score tables, achievement progress and stats if they changed.
 * Cheap and safe to call every tick: it only writes files when something
 * changed. */
void app_record_progress(App *app);

/* Today's date as yyyymmdd: the Daily's day. In UTC, the same for
 * everyone, unless the game defines GAME_DAILY_LOCAL_DAY (then the player's
 * own date: core/game_mode.h). Defined in core/app_hooks.c. */
int app_today(void);

/* FOR TESTS ONLY: pins app_today() to 'date' (yyyymmdd), so a screen that
 * draws the Daily's date gives the same picture every day; 0 gives the
 * clock back. A game never calls it, so a shipped game always reads the
 * clock. Defined in core/app_hooks.c. */
void app_today_set_fixed(int date);

/* Calls the game's GAME_STARTED_UP(folder, writable) hook, if it names one,
 * with its save folder (a path ending in '/', borrowed for the call) and
 * whether it may write there. An UNATTENDED run (a snapshot run, a
 * benchmark, a --check: no player file is written) hands NULL and false,
 * unless it was given a throwaway profile (the environment variable
 * PERDIA_SAVE_DIR, systems/kvfile.h: a HOME folder, the save folder being
 * <PERDIA_SAVE_DIR>/<org>/<app>/): then that folder with
 * 'writable' false, so a game can read the saves a test put there (to
 * picture its title with a CONTINUE row) and still write nothing. The folder
 * is NULL too when SDL gives none. app_init calls it once, after the window
 * and before any save, score, stats or achievement file is read, so files the
 * game brings over are read as its own. Does nothing without the hook.
 * Defined in core/app_hooks.c. */
void app_started_up(bool unattended);

/* The rule behind app_started_up, for a test or a game's own tool: the
 * folder the hook is handed, written to 'out' (size 'size') and returned, or
 * NULL; '*writable' says whether the hook may write there (true only when
 * not 'unattended'). Reads PERDIA_SAVE_DIR; creates the folder it names.
 * PERDIA_SAVE_DIR names a HOME folder, not the save folder itself: the save
 * folder is <PERDIA_SAVE_DIR>/<org>/<app>/ (kv_pref_path, systems/kvfile.h).
 * Defined in core/app_hooks.c. */
const char *app_started_up_folder(bool unattended, char *out, size_t size, bool *writable);

/* Calls the game's GAME_BETWEEN_TICKS(world) hook, if it names one, with the
 * App's World (not const: the hook may answer in it, a note for the HUD).
 * The play screen and the attract demo call it after the World's ticks of
 * each App tick (the fixed step, drawn frame or not), so a game's files are
 * written at a steady point: a save the rules asked for, a level watched.
 * Leaving play has a hook of its own (app_play_left). It is no place for rules:
 * the World's tick is over. Does nothing without the hook, but for the
 * dumps PERDIA_DUMP asks for (core/world_open.h, world_open_tick).
 * Defined in core/app_hooks.c. */
void app_between_ticks(App *app);

/* Calls the game's GAME_PLAY_LEFT(world, why) hook, if it names one, when play
 * ends: GAME_PLAY_LEFT_TITLE from the pause menu's QUIT TO TITLE and the
 * game-over screen's way out, GAME_PLAY_LEFT_QUIT from app_close_play when
 * the program closes. At most once per play (app->play_left_told, cleared
 * when play starts): a later call does nothing. It is where a game writes the
 * last state before the World is thrown away; the World's tick is over, so
 * no rules here. Does nothing without the hook.
 * Defined in core/app_hooks.c. */
void app_play_left(App *app, GamePlayLeft why);

/* The program is closing: calls app_play_left(GAME_PLAY_LEFT_QUIT) when the
 * state stack holds the play screen (play alone, or its pause menu or other
 * screens over it), so a window closed or app_quit in play loses nothing.
 * app_shutdown calls it before the World and the App are torn down.
 * Defined in core/app_hooks.c. */
void app_close_play(App *app);

/* The game's answer to "who gets back now?" ('w' is only read): its
 * GAME_WANTS_BACK hook's, or GAME_BACK_PAUSES for a game that names none
 * (states/play_back.h). The play screen asks it once a tick, before the
 * World's tick. Defined in core/app_hooks.c. */
GameBack app_wants_back(const World *w);

/* PERDIA_DEV_SCENES: the scenes below are compiled in. Every Debug build has
 * them (NDEBUG is not defined); a Release build only when it is configured
 * with -DPERDIA_MEDIA=ON, to record a game's media at full speed
 * (tools/capture_media.py). A build for players never has them. */
#if !defined(NDEBUG) || defined(PERDIA_MEDIA)
#define PERDIA_DEV_SCENES 1
#endif

#ifdef PERDIA_DEV_SCENES
/* Debug builds (core/app_dev.c): the PERDIA_SCENE / PERDIA_WAVE / PERDIA_MODE
 * environment variables open the game straight into a scene, for checking
 * by eye or by PERDIA_SNAP. Called once by app_init. */
void app_dev_scene(App *app);
#endif

/* M13: the place (0 = first) the game that just ended takes in its top-10
 * table, or -1 if it doesn't make it, doesn't count (the game's
 * GAME_SCORE_RUN hook said so: cheats, slowed speed, the demo) or the game
 * keeps no score (no hook). Fills 'run' (an OUT parameter the caller owns)
 * with the run's entry as the hook gave it (score, wave, craft, mark; no
 * initials), zeroed when there is none: what app_submit_score files. */
int app_score_rank(const App *app, ScoreEntry *run);

/* M13: files 'run' (from app_score_rank; only read) into the table of the
 * World's mode and difficulty under 'initials' and saves the tables.
 * Returns its place, or -1. */
int app_submit_score(App *app, const ScoreEntry *run, const char *initials);

/* Hands the table's best for the World's mode and difficulty to the game's
 * GAME_SCORE_BEST hook (the HUD's "HI"); nothing without the hook. Called
 * at the start of every game and demo. */
void app_show_best(App *app);

/* Hands the World's events from the last update to every listener on the
 * bus, then shows a toast (and saves) for each newly unlocked achievement.
 * Before that it hears the World (app_hear_world), so a sound placed in the
 * world is heard from where the camera is now. Call after every
 * world_update / world_init. */
void app_dispatch_events(App *app);

/* Asks the game's GAME_AUDIO_SCENE hook (game/game_info.h) where its
 * listener is, what blocks sound and which reverb zones its level has, and
 * hands the answer to the mixer (audio/audio3d.h: audio_set_scene). A game
 * without the hook, or whose hook returns false (no camera now), has no
 * listener: its sounds at world points play centred. Called by
 * app_dispatch_events, once a tick. */
void app_hear_world(App *app);

/* Plays a user-interface sound in the centre. */
void app_ui_sound(App *app, SfxId id);

/* Switches music (does nothing if that track is already playing). */
void app_play_music(App *app, MusicId id);

/* Asks the main loop to stop (app->running = false, and a log line): the
 * game quits after the current frame. Used by the title's QUIT and by the
 * benchmark when its last scene is done. */
void app_quit(App *app);

/* The menus' clock in seconds for tick number 'ticks' (App.ui_ticks): the
 * time within the current UI_TIME_WRAP_SECONDS, so it runs 0 .. just under
 * that and starts again. On purpose: a float that only ever grew would lose
 * its small steps (after about 73 hours a 1/60 s step no longer fits
 * between two neighbouring floats, and later none is added at all: every
 * pulse would freeze on a cabinet left running). Its readers are pulses and
 * sweeps (sines, remainders), which do not mind starting again; anything
 * that measures a length of time uses ui_ticks. A pure function. */
enum { UI_TIME_WRAP_SECONDS = 3600 };
float app_ui_time(Uint64 ticks);

/* Skips waves (world_cheat_skip_wave, the game's) from a game just started
 * (at its first wave, 1) until it is at 'wave'. True if it got there. A
 * game without waves answers 0 to every skip: the skipping is given up at
 * the first skip that raises nothing, and after a fixed number of skips
 * whatever they do (false; the World is left where the skips took it), so
 * it always ends. A game with GAME_DEV_NO_WAVES (game/game_info.h) is never asked
 * and has no such function: the answer is 'wave <= 1'. For the dev scenes (PERDIA_WAVE) and
 * the benchmark's scenes; a skipped wave is a cheat, so such a run never
 * counts. */
bool app_skip_to_wave(World *w, int wave);

/* Whether the window losing the focus pauses the game: only in play, and
 * never in an unattended run (a snapshot or a benchmark: its window never
 * takes the focus, and a pause would hide the scene). Engine 0.28. */
bool app_pauses_on_focus_loss(bool unattended, StateId top);

/* Whether the pointer is captured for mouse-look now: only in play, never
 * in an unattended run (a snapshot, a benchmark), and only when the game
 * wants it ('game_wants': its GAME_MOUSE_LOOK_ON hook's answer this tick,
 * or true for a game with GAME_MOUSE_LOOK, false for one with neither).
 * The App asks every tick and tells SDL only when the answer changes, so a
 * game may switch between mouse-look and a free pointer (a pointer stick,
 * input/pointer_stick.h) while it runs. Defined in core/app_hooks.c. */
bool app_mouse_look_wanted(bool unattended, StateId top, bool game_wants);

/* MOUSE-LOOK, once a tick before the screens' update: while the game is
 * played and wants it (app_mouse_look_wanted), the pointer is captured, so
 * moving the mouse turns and aims (Input.mouse_dx / mouse_dy) instead of
 * moving a pointer about the screen; in every menu, the pause screen and
 * the demo it is free. SDL is told only when the answer changes. Defined
 * in core/app_hooks.c. */
void app_update_mouse_look(App *app);
