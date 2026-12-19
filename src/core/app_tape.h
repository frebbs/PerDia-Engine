/* =============================================================================
 * core/app_tape.h: a run in the window recorded to a tape file, or a tape
 * file played back in the window
 *
 * Two environment variables, read once at the start (in the style of
 * PERDIA_SCENE and PERDIA_SNAP, in every build):
 *
 *   PERDIA_TAPE=<file>    every run played is recorded, and the LAST run is
 *                         in <file> (written when the next run starts and
 *                         when the program ends): what each player was
 *                         handed, tick by tick, with the run's start and
 *                         fingerprint (input/tape_file.h);
 *   PERDIA_REPLAY=<file>  the program opens straight into the tape's run,
 *                         every player played by the tape: a person watches
 *                         what was recorded (a playtest's run too). At the
 *                         tape's last tick the fingerprint is compared with
 *                         the tape's and printed. A tape that does not fit
 *                         the program is refused with its reason, and the
 *                         program ends with the codes --replay gives:
 *                         TAPE_EXIT_REFUSED (4) for a tape that does not fit,
 *                         TAPE_EXIT_FILES (3) for one that cannot be read at
 *                         all (input/tape_file.h).
 *
 *     PERDIA_TAPE=/tmp/run.tape ./perdia_halls
 *     PERDIA_REPLAY=/tmp/run.tape ./perdia_halls
 *     ./perdia_halls --replay /tmp/run.tape      (the same, headless: core/playtest.h)
 *
 * A faithful tape: the run is marked unfaithful in its head (with the
 * reason) when a dev cheat was used (World.cheated turned true), the
 * tuning was reloaded (F7), or the game speed changed while it played.
 *
 * Ownership: the App's AppTape OWNS the recording's buffer (SDL_realloc'd as
 * the run grows: a doubling, rarely, between ticks) and the replay's tape
 * (TapeFile); app_tape_close frees both.
 *
 * Example (from src/states/play.c):
 *     world_update(&app->world, in, app->players.count, dt);
 *     app_tape_ticked(app);   // the run's fingerprint and its tape
 *     app_dispatch_events(app);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/tape_file.h"

struct App;

/* The App's tape: what is recorded, what is replayed. Zeroed by app_init. */
typedef struct AppTape {
    bool       asked;               /* PERDIA_TAPE was read */
    char       record_path[1024];   /* PERDIA_TAPE, or "" */
    bool       recording;           /* a run is being recorded */
    InputTick *buffer;              /* OWNED: the recording's ticks */
    int        capacity;            /* InputTicks in 'buffer' */
    InputTape  tape;                /* the recording (borrows 'buffer'); Players.record points at it */
    TapeInfo   info;                /* the recording's head */
    Uint64     print;               /* the run's fingerprint so far (recorded or replayed) */
    bool       start_cheated;       /* World.cheated when the run began */
    int        start_speed;         /* World.speed_percent then */
    TapeFile   replay;              /* PERDIA_REPLAY's tape (OWNS its ticks) */
    bool       replay_armed;        /* the next run started is the replay's */
    bool       replaying;           /* this run plays the tape */
    bool       replay_told;         /* its result was printed */
    int        replay_exit;         /* PERDIA_REPLAY's tape was not played: the exit code main returns (TAPE_EXIT_FILES or TAPE_EXIT_REFUSED), else 0 */
} AppTape;

/* At the end of app_init: reads PERDIA_TAPE and PERDIA_REPLAY; a replay
 * starts its run now (or is refused, and app->running turns false). */
void app_tape_open(struct App *app);

/* After app_start_setup has started the World: the last run's tape is
 * written and a new recording begins; the replay seats its tape. */
void app_tape_started(struct App *app);

/* After each World tick: the fingerprint moves on, the recording gets room
 * for the next tick and notes what makes it unfaithful, a replay's end is
 * compared and told. */
void app_tape_ticked(struct App *app);

/* At shutdown: the last run written, everything freed. */
void app_tape_close(struct App *app);
