/* =============================================================================
 * core/app_hooks.c: the App's services that hand a question on to the game
 *
 * Each function here asks one of the game's optional hooks (named in
 * game/game_info.h) and has the engine's own answer when the game names
 * none: today's day for the Daily run (GAME_DAILY_LOCAL_DAY), the music a
 * World wants (GAME_MUSIC_WANTED), the one call at start-up
 * (GAME_STARTED_UP), the call between ticks (GAME_BETWEEN_TICKS), the one when play is left (GAME_PLAY_LEFT), whether the pointer is captured for mouse-look
 * (GAME_MOUSE_LOOK, GAME_MOUSE_LOOK_ON), who gets "back" in play
 * (GAME_WANTS_BACK) and where the World is heard from (GAME_AUDIO_SCENE). Declared in core/app.h; split from app.c, which holds
 * the window, the loop and the screens' services.
 * ============================================================================= */

#include "core/app.h"

#include "audio/audio3d.h"    /* audio_set_scene: the World's listener, walls and rooms */
#include "core/game_mode.h"   /* game_mode_daily_date / _local */
#include "core/world_open.h"  /* world_open_tick: PERDIA_DUMP */
#include "game/game_info.h"   /* the hooks, if the game names them */
#include "systems/kvfile.h"   /* kv_pref_path: the save folder */
#include "systems/scores.h"   /* scores_date */

static int g_fixed_today = 0;   /* 0: read the clock; else a test's pinned yyyymmdd */

void app_today_set_fixed(int date)
{
    g_fixed_today = date;
}

int app_today(void)
{
    if (g_fixed_today != 0) return g_fixed_today;   /* a test pinned the day */
    /* The clock now, turned into the Daily's day by the game's choice of
     * UTC (the default) or the player's own date (core/game_mode.h). */
    SDL_Time now;
    if (!SDL_GetCurrentTime(&now)) {
        SDL_Log("Daily: can't read the clock (%s)", SDL_GetError());
        return scores_date(2026, 1, 1);
    }
    return game_mode_daily_date(now, game_mode_daily_local());
}

const char *app_started_up_folder(bool unattended, char *out, size_t size, bool *writable)
{
    /* A throwaway profile is one the person named in PERDIA_SAVE_DIR (a
     * borrowed string: owned by the environment, read, never freed). */
    const char *profile = SDL_getenv("PERDIA_SAVE_DIR");
    const bool throwaway = profile != NULL && profile[0] != '\0';
    *writable = !unattended;
    if (unattended && !throwaway) return NULL;   /* nobody's files may be looked at */
    return kv_pref_path("", out, size) ? out : NULL;
}

void app_started_up(bool unattended)
{
#ifdef GAME_STARTED_UP
    /* The game's one look at its save folder before the engine reads it
     * (game/game_info.h): files to bring over from an older version, a save
     * list to read. An unattended run writes no player files: it hands NULL,
     * or, when it was given a throwaway profile, that folder marked not
     * writable. */
    char folder[1024];
    bool writable;
    const char *have = app_started_up_folder(unattended, folder, sizeof folder, &writable);
    GAME_STARTED_UP(have, writable);
#else
    (void)unattended;   /* (no hook: nothing to do) */
#endif
}

void app_between_ticks(App *app)
{
    world_open_tick(&app->world, app->players.tick);   /* PERDIA_DUMP: the World's dumps at the ticks asked for (core/world_open.h) */
#ifdef GAME_BETWEEN_TICKS
    GAME_BETWEEN_TICKS(&app->world);   /* the game's files (a save written, a level watched) */
#endif
}

void app_play_left(App *app, GamePlayLeft why)
{
    if (app->play_left_told) return;   /* once per play */
    app->play_left_told = true;
#ifdef GAME_PLAY_LEFT
    GAME_PLAY_LEFT(&app->world, why);   /* the game's last turn: its files written before the World goes */
#else
    (void)why;
#endif
}

void app_close_play(App *app)
{
    for (int i = 0; i < app->states.count; i++) {
        if (app->states.items[i] == STATE_PLAY) {
            app_play_left(app, GAME_PLAY_LEFT_QUIT);
            return;
        }
    }
}

MusicId app_music_for_world(const World *w)
{
#ifdef GAME_MUSIC_WANTED
    MusicId want[5];
    return GAME_MUSIC_WANTED(w, want) > 0 ? want[0] : MUSIC_MENU;   /* the first one the game lists is the one to play */
#else
    (void)w;             /* a game with no list of its own has one track for play, whatever happens in it */
    return MUSIC_GAME;
#endif
}

bool app_mouse_look_wanted(bool unattended, StateId top, bool game_wants)
{
    return game_wants && !unattended && top == STATE_PLAY;
}

/* Whether the game wants mouse-look this tick. A game that names a
 * GAME_MOUSE_LOOK_ON hook in game/game_info.h is ASKED (its const World:
 * it may switch while it runs, a menu choice or a key of its own); one that
 * defines GAME_MOUSE_LOOK always wants it; any other never does. */
static bool game_wants_mouse_look(const App *app)
{
#ifdef GAME_MOUSE_LOOK_ON
    return GAME_MOUSE_LOOK_ON(&app->world);
#elif defined(GAME_MOUSE_LOOK)
    (void)app;
    return true;
#else
    (void)app;
    return false;
#endif
}

void app_update_mouse_look(App *app)
{
    const bool want = app_mouse_look_wanted(app->unattended, state_top(&app->states), game_wants_mouse_look(app));
    if (want != app->mouse_captured && app->window != NULL) {
        SDL_SetWindowRelativeMouseMode(app->window, want);
        app->mouse_captured = want;
    }
}

GameBack app_wants_back(const World *w)
{
#ifdef GAME_WANTS_BACK
    /* The game's own answer (optional: named in game/game_info.h): a screen
     * it draws inside play takes BACK (and maybe MENU) while it is open. */
    return GAME_WANTS_BACK(w);
#else
    (void)w;   /* no hook: the play screen pauses on both, as it always has */
    return GAME_BACK_PAUSES;
#endif
}

void app_hear_world(App *app)
{
#ifdef GAME_AUDIO_SCENE
    /* Zeroed first: a hook that fills only the listener has no occluder,
     * no zones and a dry outside. */
    AudioScene scene = { 0 };
    if (GAME_AUDIO_SCENE(&app->world, &scene)) {
        audio_set_scene(&app->audio, &scene);
        return;
    }
#endif
    if (app->audio.has_listener) audio_clear_listener(&app->audio);
    audio_set_occluder(&app->audio, NULL, NULL);
}
