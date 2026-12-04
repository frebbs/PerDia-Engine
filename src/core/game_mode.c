/* =============================================================================
 * core/game_mode.c: the modes' words (from the game's list), the Daily's day and seed
 * ============================================================================= */

#include "core/game_mode.h"

#include <stddef.h>   /* NULL */
#include <SDL3/SDL_log.h>   /* SDL_Log */
#include <SDL3/SDL_error.h> /* SDL_GetError */
#include "game/game_info.h"   /* GAME_DAILY_SEED, if the game has one */

/* The game's words, one row per mode. '[MODE_##id] =' puts each line of the
 * list in its mode's own slot whatever order the list is in ('##' glues
 * MODE_ and the id into one name). A mode the list leaves out stays NULL. */
typedef struct ModeWords { const char *name, *about; } ModeWords;
static const ModeWords WORDS[MODE_COUNT] = {
#define GAME_MODE(id, name_, about_) [MODE_##id] = { (name_), (about_) },
#include "game/modes.def"
#undef GAME_MODE
};

/* The engine's own name for a mode the list leaves out (it is not offered,
 * but a screen or a test that names every mode still gets drawable words). */
static const char *const DEFAULT_NAMES[MODE_COUNT] = { "CLASSIC", "ENDLESS", "DAILY", "CAMPAIGN" };

const char *game_mode_name(GameMode mode)
{
    if (mode < 0 || mode >= MODE_COUNT) return "?";
    return WORDS[mode].name != NULL ? WORDS[mode].name : DEFAULT_NAMES[mode];
}

bool game_mode_offered(GameMode mode)
{
    if (mode == MODE_CLASSIC) return true;
    return mode >= 0 && mode < MODE_COUNT && WORDS[mode].name != NULL;
}

GameMode game_mode_step(GameMode mode, int delta)
{
    const int step = delta < 0 ? -1 : 1;
    int m = (mode >= 0 && mode < MODE_COUNT) ? (int)mode : 0;
    /* At most MODE_COUNT steps: MODE_CLASSIC is always offered, so one is found. */
    for (int k = 0; k < MODE_COUNT; k++) {
        m = (m + step + MODE_COUNT) % MODE_COUNT;
        if (game_mode_offered((GameMode)m)) return (GameMode)m;
    }
    return MODE_CLASSIC;
}

const char *game_mode_about(GameMode mode)
{
    if (mode < 0 || mode >= MODE_COUNT || WORDS[mode].about == NULL) mode = MODE_CLASSIC;
    return WORDS[mode].about != NULL ? WORDS[mode].about : "";
}

Uint64 game_mode_daily_seed(int date)
{
#ifdef GAME_DAILY_SEED
    /* A game that shipped with its own way of turning the date into a seed
     * keeps it (named in game/game_info.h), so its daily run stays the same. */
    return GAME_DAILY_SEED(date);
#else
    /* An integer hash ("splitmix64"'s mixing steps): multiply and fold the
     * high bits down a few times, so 20261128 and 20261129 give seeds with
     * nothing in common. */
    Uint64 x = (Uint64)(Uint32)date * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 29;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 32;
    return x;
#endif
}

bool game_mode_daily_local(void)
{
#ifdef GAME_DAILY_LOCAL_DAY
    return true;    /* the game's choice (game/game_info.h): the player's own date */
#else
    return false;   /* UTC: the same day for everyone */
#endif
}

int game_mode_daily_date(SDL_Time now, bool local)
{
    /* SDL_TimeToDateTime splits the time into a calendar date; its last
     * argument picks the system's time zone (true) or UTC (false). 'dt' is
     * an OUT parameter: SDL writes the fields through the pointer. */
    SDL_DateTime dt;
    if (!SDL_TimeToDateTime(now, &dt, local)) {
        SDL_Log("Daily: can't turn the time into a date (%s)", SDL_GetError());
        return 20260101;
    }
    return dt.year * 10000 + dt.month * 100 + dt.day;
}
