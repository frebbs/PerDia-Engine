/* =============================================================================
 * core/app_tape.c: tapes in the window: PERDIA_TAPE records, PERDIA_REPLAY
 * plays back (see app_tape.h)
 *
 * The recording is the Players' own (core/players.h: Players.record gets
 * every tick's inputs as the World was handed them); this file gives it
 * room, keeps the run's fingerprint beside it, and writes the file. The
 * replay seats a tape agent for each player (players_tape) in place of the
 * person, so the World is played by the tape and nothing else.
 * ============================================================================= */

#include "core/app_tape.h"

#include <stdio.h>   /* printf: the replay's verdict, for the terminal it was started from */
#include <SDL3/SDL.h>
#include "core/app.h"
#include "core/config.h"
#include "core/playtest.h"
#include "core/players.h"
#include "game/game_info.h"   /* GAME_PLAYTEST, if the game has one */
#include "states/state.h"

enum { FIRST_ROOM = GAME_TICK_RATE * 60, TUNING_EVERY = GAME_TICK_RATE };   /* a minute of ticks first; the tuning looked at once a second */

/* ---- Recording ----------------------------------------------------------------------- */

/* The finished run to its file (nothing when no tick was recorded). */
static void write_run(AppTape *t)
{
    if (!t->recording || t->tape.count == 0) return;
    t->info.ticks = t->tape.count;   /* info.print was kept at the tape's last tick (app_tape_ticked) */
    if (tape_write(t->record_path, &t->info, &t->tape)) SDL_Log("Tape: %d ticks written to %s", t->tape.count, t->record_path);
    t->recording = false;
}

/* Room for at least 'ticks' ticks of the run; false when there is no memory (the recording stops). */
static bool make_room(AppTape *t, int ticks)
{
    const int need = ticks * SDL_max(t->tape.players, 1);
    if (need <= t->capacity) return true;
    const int capacity = SDL_max(need, t->capacity * 2);
    InputTick *grown = SDL_realloc(t->buffer, (size_t)capacity * sizeof *grown);   /* between ticks, rarely: a doubling */
    if (grown == NULL) return false;
    t->buffer = grown;
    t->capacity = capacity;
    t->tape.ticks = grown;
    t->tape.capacity = capacity;
    return true;
}

/* Marks the recording unfaithful, once, with the first reason. */
static void unfaithful(AppTape *t, const char *why)
{
    if (!t->info.faithful) return;
    t->info.faithful = false;
    SDL_strlcpy(t->info.note, why, sizeof t->info.note);
    SDL_Log("Tape: this run is no longer faithful: %s", why);
}

static void begin_recording(App *app)
{
    AppTape *t = &app->tape;
    write_run(t);   /* the run before, if any */
    tape_info_here(&t->info, app->players.count, &app->world.setup);
    input_tape_init(&t->tape, t->buffer, t->capacity, app->players.count);
    if (!make_room(t, FIRST_ROOM)) return;
    t->recording = true;
    t->start_cheated = app->world.cheated;
    t->start_speed = app->world.speed_percent;
    if (t->replaying) {   /* a recording of a replay starts where the replayed run did: its level */
        SDL_strlcpy(t->info.level, t->replay.info.level, sizeof t->info.level);
        SDL_strlcpy(t->info.goal, t->replay.info.goal, sizeof t->info.goal);
        SDL_strlcpy(t->info.agent, "tape", sizeof t->info.agent);
    }
    app->players.record = &t->tape;
}

/* ---- Replaying ------------------------------------------------------------------------ */

/* The level a playtest's tape began in, started over the World app_start_setup made. */
static void start_level(App *app, const GameSetup *setup)
{
    const TapeInfo *i = &app->tape.replay.info;
    if (i->level[0] == '\0') return;
#ifdef GAME_PLAYTEST
    const PlaytestGame *g = GAME_PLAYTEST();
    const int level = playtest_find_level(g, i->level);
    if (level >= 0) {
        g->levels[level].start(&app->world, setup);
        app_dispatch_events(app);
    }
#else
    (void)app;
    (void)setup;
#endif
}

static bool open_replay(App *app, const char *path)
{
    AppTape *t = &app->tape;
    char why[256];
    const bool loaded = tape_load(path, &t->replay, why, sizeof why);
    /* As --replay: a tape that cannot be read at all is TAPE_EXIT_FILES; one that
     * is read but does not fit this program (or the parse found another shape) is refused. */
    int code = (loaded || t->replay.refused) ? TAPE_EXIT_REFUSED : TAPE_EXIT_FILES;
    bool ok = loaded && tape_fits(&t->replay.info, why, sizeof why);
#ifndef GAME_PLAYTEST
    if (ok && t->replay.info.level[0] != '\0') {
        SDL_snprintf(why, sizeof why, "the tape is a playtest of level %s, and this program offers no playtest", t->replay.info.level);
        ok = false;
    }
#endif
    if (!ok) {
        const char *verdict = code == TAPE_EXIT_REFUSED ? "refused: " : "";
        printf("PERDIA_REPLAY: %s%s\n", verdict, why);
        SDL_Log("PERDIA_REPLAY: %s%s", verdict, why);
        tape_free(&t->replay);
        t->replay_exit = code;
        return false;
    }
    if (!t->replay.info.faithful) printf("PERDIA_REPLAY: the tape was not recorded faithfully (%s)\n", t->replay.info.note);
    GameSetup setup;
    tape_setup_to(&t->replay.info, &setup);
    t->replay_armed = true;
    app_start_setup(app, &setup);   /* seats the tape (app_tape_started) */
    start_level(app, &setup);
    t->print = players_print(PLAYERS_PRINT_START, NULL, &app->world);
    state_reset(app, STATE_PLAY);
    return true;
}

/* ---- The App's calls ---------------------------------------------------------------------- */

/* PERDIA_TAPE, read once: at the first run started (a dev scene may start
 * one before app_tape_open) or at app_tape_open, whichever comes first. */
static void read_record_path(AppTape *t)
{
    if (t->asked) return;
    t->asked = true;
    const char *record = SDL_getenv("PERDIA_TAPE");   /* borrowed: owned by the environment */
    if (record != NULL && record[0] != '\0') SDL_strlcpy(t->record_path, record, sizeof t->record_path);
}

void app_tape_open(App *app)
{
    read_record_path(&app->tape);
    const char *replay = SDL_getenv("PERDIA_REPLAY");   /* borrowed: owned by the environment */
    if (replay != NULL && replay[0] != '\0' && !open_replay(app, replay)) app->running = false;
}

void app_tape_started(App *app)
{
    AppTape *t = &app->tape;
    t->replaying = t->replay_armed;
    t->replay_armed = false;
    t->replay_told = false;
    if (t->replaying) {
        for (int i = 0; i < app->players.count; i++) players_seat(&app->players, i, players_tape(&app->players, i, &t->replay.tape));
    }
    t->print = players_print(PLAYERS_PRINT_START, NULL, &app->world);
    read_record_path(t);
    if (t->record_path[0] != '\0') begin_recording(app);
}

void app_tape_ticked(App *app)
{
    AppTape *t = &app->tape;
    t->print = players_print(t->print, &app->players, &app->world);
    if (t->recording) {
        if (!make_room(t, t->tape.count + 1)) unfaithful(t, "no memory for the rest of the run: the tape ends early");
        if (app->world.cheated && !t->start_cheated) unfaithful(t, "a dev cheat was used during the run");
        if (app->world.speed_percent != t->start_speed) unfaithful(t, "the game speed changed during the run");
        if (app->players.tick % TUNING_EVERY == 0 && tape_tuning_key() != t->info.tuning) unfaithful(t, "the tuning was reloaded during the run");
        t->info.ticks = t->tape.count;
        if ((Uint64)t->tape.count == app->players.tick) t->info.print = t->print;   /* the print at the tape's last tick, if it ends early */
    }
    if (t->replaying && !t->replay_told && app->players.tick >= (Uint64)t->replay.info.ticks) {
        t->replay_told = true;
        const bool same = t->print == t->replay.info.print;
        printf("PERDIA_REPLAY: %d ticks played, print %016llX; the tape's %016llX: %s\n", t->replay.info.ticks, (unsigned long long)t->print,
               (unsigned long long)t->replay.info.print, same ? "the same World" : "ANOTHER World");
        SDL_Log("PERDIA_REPLAY: the tape's end: %s", same ? "the same World" : "another World");
    }
}

void app_tape_close(App *app)
{
    AppTape *t = &app->tape;
    if (t->recording && (Uint64)t->tape.count < app->players.tick) unfaithful(t, "the tape is shorter than the run");
    write_run(t);
    SDL_free(t->buffer);
    tape_free(&t->replay);
    SDL_zerop(t);
}
