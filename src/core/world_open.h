/* =============================================================================
 * core/world_open.h: the game's World laid open: dumps of it and the "why"
 * of its decisions, asked for from the command line, the environment or a
 * test
 *
 * A game that DESCRIBES its World (core/describe.h) names the description in
 * its game/game_info.h:
 *
 *     struct DescType;
 *     extern const struct DescType halls_world_desc;
 *     #define GAME_WORLD_DESC (&halls_world_desc)
 *
 * and gains, with no other code of its own: dumps of its World at any tick
 * (core/dump.h), a run's fingerprint made from every field of it
 * (core/players.h), and the ways in below. A game that describes nothing
 * keeps them all but the dumps (world_open_desc answers NULL). The engine's
 * contract types a World holds are described here (the events), in core
 * (core/describe.h: Rng, Shake) and in systems/describe3d.h (the 3D world
 * toolset's pools); a game describes only its own structs.
 *
 * THE WAYS IN (each headless, each only reading the World):
 *
 *   A HEADLESS RUN, from the game's own program (no window, no GPU, no sound;
 *   the game's bot plays every player from a fixed seed, as the attract mode
 *   does; main() hands the command line here before the App is made, when
 *   startup_parse_args answers STARTUP_WORLD_OPEN):
 *       ./perdia_halls --dump /tmp/run --at 600,1200
 *     writes, for each tick T of --at, /tmp/run/world-T.txt (the dump),
 *     /tmp/run/world-T.json (the same as JSON) and /tmp/run/why-T.txt (the
 *     decisions the ring still holds at T, oldest first), and prints the
 *     run's fingerprint ("PRINT 0123456789abcdef") when the last tick is
 *     played. More words:
 *       --ticks N        play N ticks (default: the last of --at)
 *       --seed S         the setup's seed (default WORLD_OPEN_SEED)
 *       --part PATH      dump that part only ("walkers.items[7]")
 *       --all            free slots, setup parts and caches too
 *       --why RULE WHO TICK   print the newest decision of RULE ("mind",
 *                        "path", "reach", or "any") for WHO (a walker's
 *                        slot) at or before TICK, e.g. --why mind 7 1200
 *   --ticks N alone plays and prints the fingerprint, nothing written.
 *   And, with no run at all:
 *       ./perdia_halls --diff A.txt B.txt
 *     prints the difference of two dumps (core/dump.h, dump_diff) and exits
 *     0 when they hold the same values, 1 when not.
 *
 *   ANY RUN OF THE APP (a window, a hidden snapshot run, the demo), in the
 *   style of PERDIA_SNAP:
 *       PERDIA_DUMP=/tmp/run PERDIA_DUMP_AT=600,1200 ./perdia_halls
 *     the same files at those ticks of the run's own clock (core/players.h:
 *     the players' tick); PERDIA_DUMP_PART and PERDIA_DUMP_ALL as --part
 *     and --all. A why log is attached from the start while PERDIA_DUMP is
 *     set. (App: app_between_ticks hands each tick here.)
 *
 *   A TEST calls dump_write, dump_hash and why_find itself (core/dump.h,
 *   core/why.h) with world_open_desc().
 *
 * Determinism: nothing here is ever read by a World. A headless run plays
 * the World exactly as core/players.h's players_play does (the same calls in
 * the same order), with the dumps and the notes in between.
 *
 * Ownership: the files are opened, written and closed within a call. The
 * App's dump settings and its why log are this file's own statics (one App a
 * process). Paths are BORROWED from the command line or the environment.
 *
 * Example (from src/main.c; core/startup.c's startup_parse_args answers
 * STARTUP_WORLD_OPEN at the first of --dump, --why, --diff and --ticks):
 *     if (command == STARTUP_WORLD_OPEN) return world_open_main(argc, argv);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/describe.h"
#include "core/dump.h"   /* DumpOptions */
#include "core/why.h"    /* WhyLog */
#include "game/world.h"   /* World: the game's */

#define WORLD_OPEN_SEED 2027u   /* a headless run's seed when --seed is not given (the attract mode's first) */

/* The game's description of its World (GAME_WORLD_DESC), or NULL. */
const DescType *world_open_desc(void);

/* The engine's events (core/events.h), for a game's description of its
 * World: one event, and the queue (its live events counted). */
extern const DescType desc_game_event;
extern const DescType desc_event_queue;

/* The headless run or the diff (see above). Returns the program's exit
 * code: 0 done, 1 the diff found differences, 2 a word not understood, 3 a
 * file that could not be written or read, 4 the game describes no World. */
int world_open_main(int argc, char **argv);

/* Writes the files of tick 'tick' (world-T.txt, world-T.json, why-T.txt)
 * into 'folder' (made when it is not there), the dump as 'o' says (NULL:
 * the defaults), the decisions from 'log' (NULL: a line saying none was
 * kept). For another tool that plays the World itself: a playtest writes
 * the World where its run ended (core/playtest.h, --dumps). False when the
 * game describes no World or a file could not be written. Only reads 'w'. */
bool world_open_write(const char *folder, const World *w, Uint64 tick, const DumpOptions *o, const WhyLog *log);

/* The App's way in (see above): called once a tick after the World's
 * update, with the run's tick ('tick': core/players.h's). Writes the
 * dumps PERDIA_DUMP asks for at this tick; does nothing (one test) when it
 * is not set. Only reads 'w'. */
void world_open_tick(const World *w, Uint64 tick);
