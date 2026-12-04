/* =============================================================================
 * systems/stats.c: lifetime statistics (see stats.h)
 * ============================================================================= */

#include "systems/stats.h"

#include <SDL3/SDL.h>
#include "systems/kvfile.h"
#include "core/words.h"       /* the game's name and save folder; its word for a wave */

/* How an event changes a stat. */
typedef enum StatKind {
    STAT_ADD,    /* add up */
    STAT_BEST,   /* keep the highest seen */
} StatKind;

typedef struct StatInfo {
    const char *key;     /* name in stats.cfg */
    const char *label;   /* on the stats screen */
    StatKind    kind;
} StatInfo;

/* Every game stat's key must be shorter than KV_MAX_KEY: the file reader
 * cuts longer keys, so such a stat would never read back. _Static_assert
 * is checked by the compiler (C11): a key too long stops the build here. */
#define GAME_STAT(id, key, label, kind, event, amount) _Static_assert(sizeof(key) <= KV_MAX_KEY, "stat key too long: " key);
#define GAME_STAT_ALSO(id, event, amount)
#include "game/stats.def"
#undef GAME_STAT
#undef GAME_STAT_ALSO

/* The most text stats_write_file can need (see there). */
enum { STATS_TEXT_MAX = 64 + (int)sizeof GAME_WINDOW_NAME + STAT_COUNT * (KV_MAX_KEY + 32) };

static const StatInfo STAT_INFO[STAT_COUNT] = {
    [STAT_GAMES]          = { "games",          GAME_WORD_STAT_GAMES,          STAT_ADD },
    [STAT_GAMES_FINISHED] = { "games_finished", GAME_WORD_STAT_GAMES_FINISHED, STAT_ADD },
    [STAT_PLAY_SECONDS]   = { "play_seconds",   GAME_WORD_STAT_PLAY_TIME,      STAT_ADD },
    [STAT_TOTAL_SCORE]    = { "total_score",    GAME_WORD_STAT_TOTAL_SCORE,    STAT_ADD },
    [STAT_BEST_SCORE]     = { "best_score",     GAME_WORD_STAT_BEST_SCORE,     STAT_BEST },
    [STAT_WAVES_CLEARED]  = { "waves_cleared",  GAME_WORD_STAT_WAVES_CLEARED,  STAT_ADD },
    [STAT_BEST_WAVE]      = { "best_wave",      GAME_WORD_STAT_BEST_WAVE,      STAT_BEST },
    [STAT_SHOTS]          = { "shots",          GAME_WORD_STAT_SHOTS,          STAT_ADD },
    [STAT_MISSES]         = { "misses",         GAME_WORD_STAT_ACCURACY,       STAT_ADD },   /* shown as a % */
    [STAT_DEATHS]         = { "deaths",         GAME_WORD_STAT_DEATHS,         STAT_ADD },
    [STAT_BEST_COMBO]     = { "best_combo",     GAME_WORD_STAT_BEST_COMBO,     STAT_BEST },
    [STAT_EXTRA_LIVES]    = { "extra_lives",    GAME_WORD_STAT_EXTRA_LIVES,    STAT_ADD },
#define GAME_STAT(id, key, label, kind, event, amount) [STAT_##id] = { key, label, kind },
#define GAME_STAT_ALSO(id, event, amount)
#include "game/stats.def"
#undef GAME_STAT
#undef GAME_STAT_ALSO
};

void stats_init(Stats *s)
{
    SDL_memset(s, 0, sizeof *s);
}

/* Applies 'amount' to stat 'id' the way its kind says. A stat stays inside
 * 0 .. STATS_VALUE_MAX: a sum that would pass either end stops there
 * ("saturates"). Adding two signed numbers past what the type holds is
 * undefined behaviour in C, so the room left is checked BEFORE the add, with
 * subtractions that cannot overflow themselves (the value is already inside
 * the range, whatever the file held: on_entry clamps it). */
static void bump(Stats *s, StatId id, long long amount)
{
    long long *v = &s->value[id];
    *v = SDL_clamp(*v, 0LL, STATS_VALUE_MAX);   /* a Stats filled by hand (a test) is brought inside too */
    const long long before = *v;
    if (STAT_INFO[id].kind == STAT_ADD) {
        if (amount > STATS_VALUE_MAX - *v) *v = STATS_VALUE_MAX;
        else if (amount < -*v) *v = 0;
        else *v += amount;
    } else if (amount > *v) {
        *v = SDL_min(amount, STATS_VALUE_MAX);
    }
    if (*v != before) s->dirty = true;   /* not a new best, or already at the end: nothing changed */
}

void stats_on_event(Stats *s, const GameEvent *e)
{
    if (e->cheated) {
        return;   /* dev cheats never count (same rule as the achievements) */
    }
    switch (e->type) {
    case EVT_GAME_STARTED:      bump(s, STAT_GAMES, 1); break;
    case EVT_GAME_OVER:         bump(s, STAT_GAMES_FINISHED, 1); break;
    case EVT_SCORE_CHANGED:     bump(s, STAT_TOTAL_SCORE, e->value); bump(s, STAT_BEST_SCORE, e->score); break;
    case EVT_WAVE_CLEARED:      bump(s, STAT_WAVES_CLEARED, 1); bump(s, STAT_BEST_WAVE, e->wave); break;
    case EVT_SHOT_FIRED:        bump(s, STAT_SHOTS, 1); break;
    case EVT_SHOT_MISSED:       bump(s, STAT_MISSES, 1); break;
    case EVT_PLAYER_HIT:        bump(s, STAT_DEATHS, 1); break;
    case EVT_COMBO_CHANGED:     bump(s, STAT_BEST_COMBO, e->value); break;
    case EVT_EXTRA_LIFE:        bump(s, STAT_EXTRA_LIVES, 1); break;
    default: break;
    }
    /* The game's own stats: each GAME_STAT line becomes one 'if' here. */
    /* GAME_STAT_ALSO(ID, EVENT, amount): one more event that feeds a stat already listed. */
#define GAME_STAT(id, key, label, kind, event, amount) if (e->type == EVT_##event) bump(s, STAT_##id, (amount));
#define GAME_STAT_ALSO(id, event, amount) if (e->type == EVT_##event) bump(s, STAT_##id, (amount));
#include "game/stats.def"
#undef GAME_STAT
#undef GAME_STAT_ALSO
}

void stats_listener(void *ctx, const GameEvent *e)
{
    stats_on_event(ctx, e);   /* 'void *' converts to 'Stats *' by itself in C */
}

void stats_add_play_time(Stats *s, float seconds)
{
    /* Whole seconds go into the counter; the rest waits in play_fraction,
     * so 60 ticks of 1/60 s add exactly one second. */
    s->play_fraction += seconds;
    if (s->play_fraction >= 1.0f) {
        int whole = (int)s->play_fraction;
        s->play_fraction -= (float)whole;
        bump(s, STAT_PLAY_SECONDS, whole);
    }
}

const char *stats_label(StatId id)
{
    return (id >= 0 && id < STAT_COUNT) ? STAT_INFO[id].label : "";
}

bool stats_shown(StatId id)
{
    return stats_label(id)[0] != '\0';
}

int stats_accuracy(const Stats *s)
{
    long long shots = s->value[STAT_SHOTS];
    if (shots <= 0) return 0;
    long long hits = SDL_max(shots - s->value[STAT_MISSES], 0);
    return (int)(hits * 100 / shots);
}

void stats_value_text(const Stats *s, StatId id, char *out, size_t size)
{
    long long v = (id >= 0 && id < STAT_COUNT) ? s->value[id] : 0;
    switch (id) {
    case STAT_PLAY_SECONDS:
        SDL_snprintf(out, size, "%lld:%02lld:%02lld", v / 3600, (v / 60) % 60, v % 60);
        break;
    case STAT_MISSES:
        SDL_snprintf(out, size, "%d%%", stats_accuracy(s));   /* %% prints one % */
        break;
    case STAT_BEST_COMBO:
        SDL_snprintf(out, size, "X%lld", v);
        break;
    default:
        SDL_snprintf(out, size, "%lld", v);
        break;
    }
}

/* ---------------------------------------------------------------------------
 * File
 * --------------------------------------------------------------------------- */

static void on_entry(void *ctx, const char *section, const char *key, const char *value)
{
    (void)section;
    Stats *s = ctx;
    /* SDL_strtoll, not kv_parse_int: that one reads into a 'long', which is
     * 32 bits on Windows, and a total score outgrows it. 'end' is set to
     * where the number stopped: all of the value must be the number. */
    char *end = NULL;
    const long long n = SDL_strtoll(value, &end, 10);
    if (end == value || *end != '\0' || n < 0) return;   /* junk or negative: ignored */
    for (int i = 0; i < STAT_COUNT; i++) {
        if (SDL_strcmp(key, STAT_INFO[i].key) == 0) {
            /* A number too large (a damaged or hand-edited file) is brought
             * down to the most a stat holds, so bump has room to add to it. */
            s->value[i] = SDL_min(n, STATS_VALUE_MAX);
            return;
        }
    }
}

void stats_parse(Stats *s, const char *text)
{
    (void)kv_parse(text, on_entry, s);   /* bad lines are skipped: the other stats are kept */
}

size_t stats_format(const Stats *s, char *buffer, size_t size)
{
    size_t used = 0;
    if (!kv_appendf(buffer, size, &used, "# " GAME_WINDOW_NAME " lifetime statistics.\n")) return 0;
    for (int i = 0; i < STAT_COUNT; i++) {
        if (!kv_appendf(buffer, size, &used, "%s = %lld\n", STAT_INFO[i].key, s->value[i])) return 0;
    }
    return used;
}

bool stats_read_file(Stats *s, const char *path)
{
    return kv_parse_file(path, on_entry, s);
}

bool stats_write_file(Stats *s, const char *path)
{
    /* Sized for the stats there ARE (the engine's and the game's: STAT_COUNT),
     * never a guess: each line is a key (shorter than KV_MAX_KEY, checked
     * where STAT_INFO is made) + " = " + a long long (at most 20 characters)
     * + '\n', and the first line names the game. About 100 bytes a stat. */
    char text[STATS_TEXT_MAX];
    size_t len = stats_format(s, text, sizeof text);
    if (len == 0 || !kv_write_file(path, text, len)) {
        return false;
    }
    s->dirty = false;
    return true;
}
