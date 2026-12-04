/* =============================================================================
 * systems/stats.h: lifetime STATISTICS, driven by game events
 *
 * Like the achievements, the stats are an event-bus LISTENER: gameplay
 * never calls them. Each event adds to a counter or raises a best value
 * ("kills", "best combo"). Events from a cheated run are ignored, exactly
 * as the achievements ignore them.
 *
 * Every stat is described by one row of a table in stats.c (its name in
 * the file, its label on screen, whether it adds up or keeps the best).
 * The engine has the stats every arcade game has; a game adds its own with
 * one line each in its game/stats.def. A game stat with the label "" (engine
 * 0.17) is a RECORD: kept and saved like the others, never shown on the
 * stats screen; the game reads it back through its GAME_READ_STATS hook
 * (a campaign's best score for each mission, say). THE ENGINE'S OWN STATS
 * follow the same rule: each one's label is a word of the game's
 * (GAME_WORD_STAT_*, core/words.h), and a game with no score, lives or
 * combos gives those the label "" in its game/game_info.h:
 *     #define GAME_WORD_STAT_TOTAL_SCORE ""
 * The stat is still counted and saved (the file keeps its key); only the
 * stats page leaves it out and closes the gap.
 *
 * Saved in the pref folder as stats.cfg ("key = value", systems/kvfile.c).
 * Plain numbers in a fixed array: nothing to free. One Stats lives inside
 * the App for the whole run.
 *
 * Example (from src/core/app.c and src/states/play.c):
 *     stats_init(&app->stats);
 *     if (kv_pref_path("stats.cfg", app->stats_path, sizeof app->stats_path))
 *         stats_read_file(&app->stats, app->stats_path);
 *     event_bus_subscribe(&app->bus, stats_listener, &app->stats);
 *     stats_add_play_time(&app->stats, dt);
 *     if (app->stats.dirty) stats_write_file(&app->stats, app->stats_path);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "core/events.h"

/* Every stat by number: the engine's own, then the game's from its
 * game/stats.def (an X-macro list: each GAME_STAT line becomes one name
 * here; GAME_STAT_ALSO lines add an event to a stat already listed, so
 * they add no name). STAT_COUNT counts them. */
typedef enum StatId {
    STAT_GAMES,            /* games started */
    STAT_GAMES_FINISHED,   /* games that reached game over */
    STAT_PLAY_SECONDS,     /* time spent playing (not paused, not in menus) */
    STAT_TOTAL_SCORE,
    STAT_BEST_SCORE,
    STAT_WAVES_CLEARED,
    STAT_BEST_WAVE,        /* the highest wave cleared */
    STAT_SHOTS,            /* shots fired */
    STAT_MISSES,           /* shots that flew off the top */
    STAT_DEATHS,
    STAT_BEST_COMBO,
    STAT_EXTRA_LIVES,
    /* The GAME's own stats follow (its manifest: game/stats.def). */
#define GAME_STAT(id, key, label, kind, event, amount) STAT_##id,
#define GAME_STAT_ALSO(id, event, amount)
#include "game/stats.def"
#undef GAME_STAT
#undef GAME_STAT_ALSO
    STAT_COUNT
} StatId;

/* The most a stat holds (eighteen nines; a 64-bit number holds about
 * 9.2e18). A value read from the file is brought down to it and adding to a
 * stat stops at it, so no sum can overflow. 'LL' makes the constant a
 * 'long long'. */
#define STATS_VALUE_MAX 999999999999999999LL

/* The value of every stat, by StatId. */
typedef struct Stats {
    long long value[STAT_COUNT];   /* 64-bit: total score and play time grow for years; 0 .. STATS_VALUE_MAX */
    float     play_fraction;       /* play time below one whole second, carried over */
    bool      dirty;               /* changed since the last write */
} Stats;

/* Every stat zero, not dirty. */
void stats_init(Stats *s);   /* all zero */

/* The event-bus listener ('ctx' must be a Stats *, kept by the bus) and its
 * typed version. Both skip an event from a cheated run (the check is in
 * stats_on_event). */
void stats_listener(void *ctx, const GameEvent *e);
void stats_on_event(Stats *s, const GameEvent *e);

/* Adds play time (the App calls it every tick of PLAYING): whole seconds
 * go into STAT_PLAY_SECONDS, the rest waits in play_fraction. */
void stats_add_play_time(Stats *s, float seconds);

/* For the stats screen: the label ("WAVES CLEARED"; "" for an id out of
 * range; a constant string, never freed), and the value as text into
 * 'out' ('size' bytes): "12", "1:05:30" for time, "X5" for the best combo,
 * "87%" for accuracy (the MISSES row shows it). */
const char *stats_label(StatId id);
/* False for a stat labelled "": a game's record (game/stats.def), or one of
 * the engine's the game gave no label (GAME_WORD_STAT_*). The stats screen
 * leaves it out. */
bool        stats_shown(StatId id);
void        stats_value_text(const Stats *s, StatId id, char *out, size_t size);

/* Shot accuracy in percent (0 if no shots yet). */
int stats_accuracy(const Stats *s);

/* Text <-> file. parse sets the stats the text names (unknown keys, junk
 * and negative numbers are ignored; a number above STATS_VALUE_MAX is read
 * as STATS_VALUE_MAX; the rest keep their value). format
 * returns the length, 0 if 'size' is too small. read: false if missing.
 * write: safe (kv_write_file), from a buffer sized for STAT_COUNT stats
 * (so any number of game stats fits; a game stat's key must be shorter
 * than KV_MAX_KEY, which the build checks); clears 'dirty'. */
void   stats_parse(Stats *s, const char *text);
size_t stats_format(const Stats *s, char *buffer, size_t size);
bool   stats_read_file(Stats *s, const char *path);    /* false if missing (first run) */
bool   stats_write_file(Stats *s, const char *path);   /* clears 'dirty' */
