/* =============================================================================
 * core/game_mode.h: the ways to play
 *
 * The engine owns the modes: its launch screen offers them, its save
 * file stores the one chosen, and it keeps one high-score table per mode
 * and difficulty. What a mode MEANS is the game's (its world reads
 * World.mode), and so are the words: each game lists a name and one line
 * about each mode in its game/modes.def:
 *
 *     GAME_MODE(CLASSIC, "CLASSIC", "THE SAME WAVES EVERY GAME")
 *     GAME_MODE(ENDLESS, "ENDLESS", "NEW WAVES EVERY GAME")
 *     GAME_MODE(DAILY,   "DAILY",   "THE DAILY RUN: THE SAME WAVES FOR EVERYONE")
 *
 * (All three, in any order; the vector font's characters only.)
 *
 * A FOURTH, optional (engine 0.17): MODE_CAMPAIGN, a chain of missions the
 * game makes by hand. Only a game whose list has a CAMPAIGN line offers it
 *
 *     GAME_MODE(CAMPAIGN, "CAMPAIGN", "TEN MISSIONS ACROSS THE FIVE WORLDS")
 *
 * and what a mission is, how it is chosen and what is kept of it are the
 * game's (its world.c; what the player has done reaches it through the
 * GAME_READ_STATS hook, game/game_info.h). A mode the list leaves out is
 * never offered: the launch and score screens step over it.
 * The engine keeps one high-score table per mode and difficulty; MODE_DAILY's
 * is "the best of today".
 *
 * Pure functions of their argument and the game's list (compiled in as a
 * static table): no state, nothing to free; the strings returned are
 * literals.
 *
 * Example (from src/core/app_front.c, app_game_setup):
 *     GameMode mode = (GameMode)app->save.settings.mode;
 *     if (!game_mode_offered(mode)) mode = MODE_CLASSIC;
 *     .seed = (mode == MODE_DAILY) ? game_mode_daily_seed(app_today())
 *                                  : SDL_GetTicksNS() ^ (Uint64)SDL_GetPerformanceCounter(),
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint64 */
#include <SDL3/SDL_time.h>     /* SDL_Time: nanoseconds since 1970-01-01 UTC */

/* Each mode decides where the game's stages come from (the game's world.c). */
typedef enum GameMode {
    MODE_CLASSIC,   /* the same waves every game */
    MODE_ENDLESS,   /* a new seed every game */
    MODE_DAILY,     /* the seed is today's date, so everyone gets the same run */
    MODE_CAMPAIGN,  /* (engine 0.17, optional) the game's own missions, one after another */
    MODE_COUNT
} GameMode;

/* The game's name for the mode (for menus); for a mode its list leaves out,
 * the engine's ("CAMPAIGN"); "?" if out of range. */
const char *game_mode_name(GameMode mode);

/* True if the game offers 'mode': its game/modes.def has a line for it.
 * MODE_CLASSIC is always offered (the fallback for a mode that is not). */
bool game_mode_offered(GameMode mode);

/* The next mode the game offers after 'mode' (delta +1) or before it
 * (delta -1), wrapping round; the launch and score screens step with it.
 * 'mode' itself may be one not offered (an old save): the step starts from
 * where it would be. */
GameMode game_mode_step(GameMode mode, int delta);

/* The game's one line about the mode, for the launch screen; Classic's
 * if out of range or not in the list, and "" if even Classic has none. */
const char *game_mode_about(GameMode mode);

/* The Daily run's seed for the date 'date' (yyyymmdd, app_today): the same for
 * everyone that day, and nothing like the day before's. A game may name
 * its own GAME_DAILY_SEED(date) in game/game_info.h; otherwise a fixed
 * integer hash (splitmix64's mixing) is used. */
Uint64 game_mode_daily_seed(int date);

/* Whether the Daily run's day is the player's own date (true: the game's
 * game/game_info.h defines GAME_DAILY_LOCAL_DAY, as a game that shipped
 * with local days keeps them) or UTC's (false, the default: the day turns
 * over for everyone at the same moment, so "the same run for everyone"
 * holds across time zones). The screens say "UTC" beside the date only then. */
bool game_mode_daily_local(void);

/* The day of the time 'now' as yyyymmdd: in UTC, or in the time zone the
 * system gives when 'local' is true. 20260101 if SDL cannot turn the time
 * into a date (logged). A pure function of its arguments (and, for a local
 * day, of the system's time zone): app_today hands it the clock. */
int game_mode_daily_date(SDL_Time now, bool local);
