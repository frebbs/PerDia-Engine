/* =============================================================================
 * core/app_dev.c: Debug builds only: open the game straight into a scene
 *
 * Environment variables, read once at start-up (app_init calls
 * app_dev_scene), so a scene can be looked at by eye or saved with
 * PERDIA_SNAP (core/snap.h) without driving the menus:
 *
 *   PERDIA_SCENE=play      straight into a game (the saved mode, difficulty, craft)
 *   PERDIA_SCENE=bot       the attract-mode demo: the bot plays
 *   PERDIA_SCENE=launch    the launch screen
 *   PERDIA_SCENE=achievements   the achievements (PERDIA_STATS=1: the stats page)
 *   PERDIA_SCENE=howto     HOW TO PLAY
 *   PERDIA_SCENE=scores    the high-score tables (PERDIA_MODE picks which mode's)
 *   PERDIA_SCENE=controls  the controls screen (PERDIA_CONTROLS_PAD=1: the gamepad page)
 *   PERDIA_SCENE=settings  the settings screen (with the game's own settings)
 *   PERDIA_SCENE=access    the accessibility screen
 *   PERDIA_SCENE=pause     a game, paused: the pause menu over it
 *   PERDIA_SCENE=name      the name entry, as after a game that made the table
 *   PERDIA_MODE=endless    (with play or bot) that mode: classic, endless or daily
 *   PERDIA_WAVE=5          (with a scene) start at that wave
 *   PERDIA_VECTORS=1, PERDIA_CRT=1, PERDIA_COLOUR_AID=1   (with PERDIA_SNAP) the picture with GRAPHICS = VECTOR, the CRT
 *                        filter, the colour aid: for pictures of each, whatever the saved settings say
 *
 * The game's own variables come through its GAME_DEV_SCENE(world, stage)
 * hook (game/game_info.h), called with stage 0 before the PERDIA_WAVE jump
 * and 1 after it: only when PERDIA_SCENE is set, unless the game also defines
 * GAME_DEV_SCENE_ALWAYS, when it is called whatever PERDIA_SCENE says (the
 * World is then the title's, if no scene started a game; the hook can read
 * PERDIA_SCENE itself). A game that defines GAME_SNAP_READY(world) holds a
 * snapshot run until its moment has come (core/snap.h, snap_wait).
 *
 * Everything here is a cheat, so such a run never counts. The whole file is
 * empty in a Release build (NDEBUG), unless it is configured with
 * -DPERDIA_MEDIA=ON to record media (PERDIA_DEV_SCENES, core/app.h).
 * ============================================================================= */

#include "core/app.h"
#include "game/game_info.h"   /* the game's optional hooks (GAME_...) are named there */

#ifdef PERDIA_DEV_SCENES

#include <SDL3/SDL.h>
#include "core/config.h"
#include "states/state.h"

#ifdef GAME_DEV_SCENE
#ifdef GAME_DEV_SCENE_ALWAYS
#define DEV_GAME_SCENE(scene) true              /* the game's variables are read with or without a scene */
#else
#define DEV_GAME_SCENE(scene) ((scene) != NULL) /* only with PERDIA_SCENE (the default) */
#endif
#endif

#ifdef GAME_SNAP_READY
/* The game's moment (GAME_SNAP_READY), in the form snap_wait asks it:
 * 'world' is the App's World, handed over as a const void pointer. */
static bool game_snap_ready(const void *world)
{
    return GAME_SNAP_READY((const World *)world);
}
#endif

/* PERDIA_MODE: the game or demo that has just been started, started again in
 * that mode (the settings are left alone, so nothing is saved). */
static void dev_scene_mode(App *app)
{
    const char *want = SDL_getenv("PERDIA_MODE");
    if (want == NULL) return;
    for (int m = 0; m < MODE_COUNT; m++) {
        if (!game_mode_offered((GameMode)m) || SDL_strcasecmp(want, game_mode_name((GameMode)m)) != 0) continue;
        GameSetup setup = app->world.setup;   /* a copy: world_start wipes the World it is in */
        setup.mode = (GameMode)m;
        if (m == MODE_DAILY) setup.seed = game_mode_daily_seed(app_today());
        world_start(&app->world, &setup);
#ifdef GAME_READ_STATS
        if (!setup.demo) GAME_READ_STATS(&app->world, &app->stats);   /* as app_start_game does */
#endif
        app_show_best(app);
        app_apply_settings(app);
        app_dispatch_events(app);
        return;
    }
    SDL_Log("PERDIA_MODE=%s: not a mode (classic, endless, daily, campaign)", want);
}

/* The picture options of a snapshot run, over the saved settings. Only for
 * an unattended run: it saves nothing, so they never become the player's. */
static void dev_scene_picture(App *app)
{
    if (!app->unattended) return;
    Settings *s = &app->save.settings;
    if (SDL_getenv("PERDIA_VECTORS") != NULL) s->sprites = false;
    if (SDL_getenv("PERDIA_CRT") != NULL) s->crt = true;
    if (SDL_getenv("PERDIA_COLOUR_AID") != NULL) s->colour_aid = true;
    app_apply_settings(app);
}

void app_dev_scene(App *app)
{
    const char *scene = SDL_getenv("PERDIA_SCENE");   /* borrowed: owned by the environment */
    dev_scene_picture(app);   /* before a game is started: starting one applies the settings again */
    if (scene != NULL && SDL_strcmp(scene, "play") == 0) {
        app_start_game(app);
        state_reset(app, STATE_PLAY);
        dev_scene_mode(app);
    } else if (scene != NULL && SDL_strcmp(scene, "launch") == 0) {
        state_push(app, STATE_LAUNCH);  /* the launch screen (mode, difficulty, craft), over the title */
    } else if (scene != NULL && SDL_strcmp(scene, "achievements") == 0) {
        state_push(app, STATE_ACHIEVEMENTS);   /* the achievements, or the STATS page with PERDIA_STATS=1 */
        app->screens.achievements.show_stats = SDL_getenv("PERDIA_STATS") != NULL;
    } else if (scene != NULL && SDL_strcmp(scene, "howto") == 0) {
        state_push(app, STATE_HOWTO);   /* HOW TO PLAY, over the title (PERDIA_HOWTO_PAGE=3 opens page 4) */
        const char *pg = SDL_getenv("PERDIA_HOWTO_PAGE");
        if (pg != NULL) app->screens.howto.page = SDL_clamp(SDL_atoi(pg), 0, howto_page_count() - 1);
    } else if (scene != NULL && SDL_strcmp(scene, "controls") == 0) {
        state_push(app, STATE_CONTROLS);   /* the controls screen, over the title */
        app->screens.controls.pad = SDL_getenv("PERDIA_CONTROLS_PAD") != NULL;
    } else if (scene != NULL && SDL_strcmp(scene, "settings") == 0) {
        state_push(app, STATE_SETTINGS);   /* the settings screen, over the title */
    } else if (scene != NULL && SDL_strcmp(scene, "access") == 0) {
        state_push(app, STATE_ACCESS);   /* the accessibility screen, over the title */
    } else if (scene != NULL && SDL_strcmp(scene, "pause") == 0) {
        app_start_game(app);             /* a game, and the pause menu over it at once */
        state_reset(app, STATE_PLAY);
        dev_scene_mode(app);
        state_push(app, STATE_PAUSE);
    } else if (scene != NULL && SDL_strcmp(scene, "name") == 0) {
        state_push(app, STATE_NAME_ENTRY);   /* the name entry, over the title (the World's score is the title's: 0) */
    } else if (scene != NULL && SDL_strcmp(scene, "scores") == 0) {
        app->screens.scores.highlight = -1;
        app->screens.scores.mode = (GameMode)app->save.settings.mode;                 /* as the title opens it: the tables last played */
        app->screens.scores.difficulty = (Difficulty)app->save.settings.difficulty;
        for (int m = 0; m < MODE_COUNT; m++) {       /* PERDIA_MODE picks the table shown */
            const char *want = SDL_getenv("PERDIA_MODE");
            if (want != NULL && SDL_strcasecmp(want, game_mode_name((GameMode)m)) == 0) app->screens.scores.mode = (GameMode)m;
        }
        state_push(app, STATE_HISCORES);
    } else if (scene != NULL && SDL_strcmp(scene, "slots") == 0) {
        /* The list of save slots, over the title: PERDIA_SLOTS_ACTION=<n> is the game's own action that opens it
         * (FRONT_ACTION_GAME + n; 0 if unset), PERDIA_SLOTS_CONFIRM=1 opens the question on the row under the cursor,
         * PERDIA_SLOTS_ASK=1 shows the plain question instead (GAME_FRONT_ASK for that action). */
        const char *which = SDL_getenv("PERDIA_SLOTS_ACTION");
        SlotsScreen *slots = &app->screens.slots;
        slots->action = FRONT_ACTION_GAME + (which != NULL ? SDL_atoi(which) : 0);
        if (SDL_getenv("PERDIA_SLOTS_ASK") != NULL) {   /* the question FRONT_ROUTE_ASK shows, for that action */
            if (app_front_ask(slots->action, &slots->ask)) {
                slot_list_ask(&slots->list, slots->ask.line, slots->ask.note);
                state_push(app, STATE_SLOTS);
            }
        } else if (app_slots_open(slots->action, &slots->list)) {
            slots->list.confirm = SDL_getenv("PERDIA_SLOTS_CONFIRM") != NULL && slots->list.count > 0;
            state_push(app, STATE_SLOTS);
        }
    } else if (scene != NULL && SDL_strcmp(scene, "bot") == 0) {
        app_start_demo(app);            /* straight into the attract-mode demo */
        state_reset(app, STATE_DEMO);
        dev_scene_mode(app);
    }
#ifdef GAME_DEV_SCENE
    if (DEV_GAME_SCENE(scene)) GAME_DEV_SCENE(&app->world, 0);   /* the game's own PERDIA_ variables (optional hook): before the wave jump... */
#endif
    /* PERDIA_WAVE=5: jump the game to that wave. A
     * skipped wave is a cheat, so the run never counts. A game with no
     * waves to skip to stays where it is (app_skip_to_wave gives up). */
    const char *wave = SDL_getenv("PERDIA_WAVE");
    if (scene != NULL && wave != NULL && !app_skip_to_wave(&app->world, SDL_atoi(wave))) {
        SDL_Log("PERDIA_WAVE=%s: the game did not get there (it has no such wave)", wave);
    }
#ifdef GAME_DEV_SCENE
    if (DEV_GAME_SCENE(scene)) GAME_DEV_SCENE(&app->world, 1);   /* ...and after it */
#endif
    snap_start(&app->snap, &app->renderer);   /* PERDIA_SNAP: still frames for checking (core/snap.h) */
#ifdef GAME_SNAP_READY
    snap_wait(&app->snap, game_snap_ready, &app->world);   /* held until the game's moment */
#endif
}

#else
/* A Release build: nothing. (A .c file must declare something: ISO C
 * forbids an empty translation unit.) */
typedef int app_dev_unused;
#endif
