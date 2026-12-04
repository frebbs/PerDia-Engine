/* =============================================================================
 * systems/achievements.h: achievements, driven by game events
 *
 * WHAT an achievement is comes from a data file (data/achievements.txt):
 *
 *     [exterminator]              <- id (used in the progress file)
 *     name  = EXTERMINATOR
 *     desc  = CLEAR 10 WAVES
 *     event = enemy_killed        <- which event counts (core/events.h names)
 *     count = 100                 <- how many matching events unlock it
 *     scope = lifetime            <- 'lifetime' (default) or 'game' (resets each game)
 *
 * Optional FILTERS make an event count only in some situations; they are
 * checked against the snapshot every event carries:
 *
 *     min_wave = 5   min_score = 10000   min_difficulty = hard
 *     max_lives = 1  flawless = 1        perfect = 1
 *     value = 5      min_value = 8       (M10: the event's own value, e.g. the
 *                                         special used, or the combo reached)
 *
 * The system is an event-bus LISTENER (achievements_listener). Gameplay
 * never calls it and doesn't know it exists. When something unlocks, its
 * index goes into a small "pending" queue; the App pops them to show toasts.
 *
 * Progress (lifetime counts + unlocked flags) is saved in its own file in
 * the pref folder, achievements.cfg, in the same key = value format.
 *
 * MEMORY: everything is fixed-size arrays inside the struct. Strings from
 * the data file are COPIED into char arrays here, so nothing points into
 * the file buffer after loading (that buffer is freed straight away).
 * One Achievements lives inside the App for the whole run; the example
 * games' tests make their own on the stack to check their data files.
 *
 * Example (from src/core/app.c):
 *     achievements_load_defs(&app->achievements, defs_path);
 *     if (kv_pref_path("achievements.cfg", app->achievements_path, sizeof app->achievements_path))
 *         achievements_read_progress(&app->achievements, app->achievements_path);
 *     event_bus_subscribe(&app->bus, achievements_listener, &app->achievements);
 *     while ((i = achievements_pop_unlocked(&app->achievements)) >= 0)
 *         toast_push(&app->toast, app->achievements.defs[i].name);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "core/events.h"

/* The sizes of the fixed arrays below. */
enum {
    ACH_MAX      = 64,   /* at most this many achievements are loaded (M13: 48 in the data file) */
    ACH_ID_LEN   = 32,   /* sizes INCLUDE the terminating '\0' */
    ACH_NAME_LEN = 32,
    ACH_DESC_LEN = 64,
};

/* Whether an achievement's progress lasts across games. */
typedef enum AchScope {
    ACH_SCOPE_LIFETIME,   /* progress adds up over every game, and is saved */
    ACH_SCOPE_GAME,       /* progress restarts at every EVT_GAME_STARTED */
} AchScope;

/* M12: the icon shown beside an achievement (art ART_ICON_KILL + icon). The
 * data file can name one ("icon = boss"); otherwise it follows from the
 * event and filters (see achievements.c, default_icon). */
typedef enum AchIcon {
    ACH_ICON_KILL, ACH_ICON_WAVE, ACH_ICON_SKILL, ACH_ICON_SCORE, ACH_ICON_HARD,
    ACH_ICON_BOSS, ACH_ICON_POWER, ACH_ICON_BONUS, ACH_ICON_COSMOS, ACH_ICON_SHIP,
    ACH_ICON_COUNT
} AchIcon;

/* One achievement as the data file describes it: its words, the event that
 * counts, how many, and the filters. Copied in by achievements_parse_defs. */
typedef struct AchievementDef {
    char      id[ACH_ID_LEN];      /* the [section] name: the key in the progress file */
    char      name[ACH_NAME_LEN];  /* shown on the toast and the achievements screen */
    char      desc[ACH_DESC_LEN];
    EventType event;           /* EVT_COUNT until the data file sets it */
    int       count;           /* matching events needed (>= 1) */
    AchScope  scope;
    /* Filters. The defaults (0, -1, false) let every event through. */
    int       min_wave;
    int       min_score;
    int       min_difficulty;  /* a Difficulty value */
    int       mode;            /* M13: only events from this GameMode count; -1 = any mode */
    int       max_lives;       /* -1 = any */
    bool      need_flawless;
    bool      need_perfect;
    /* M10: filters on the event's own VALUE (what it means depends on the
     * event, see core/events.h): 'value' must equal, or be at least. */
    bool      need_value;      int value;
    bool      need_min_value;  int min_value;
    int       icon;            /* M12: an AchIcon; -1 until set (then the default rule picks one) */
} AchievementDef;

/* The definitions, each one's progress and unlocked flag (by the same
 * index), and the queue of new unlocks. Plain data: nothing to free. */
typedef struct Achievements {
    AchievementDef defs[ACH_MAX];
    int            count;               /* defs in use */

    int            progress[ACH_MAX];   /* matching events so far (capped at the def's count) */
    bool           unlocked[ACH_MAX];

    /* Just-unlocked achievements, oldest first, waiting to be shown. */
    int            pending[ACH_MAX];
    int            pending_count;

    bool           dirty;   /* progress changed since the last write */
} Achievements;

/* Empty: no definitions, no progress. */
void achievements_init(Achievements *a);

/* Reads definitions from 'text' (0-terminated, only read). It starts with
 * achievements_init, so any definitions AND progress from before are gone:
 * read the progress after. Broken entries (no name, an unknown event, a
 * "value" or "min_value" filter that is not a number) are skipped with a
 * log line: a filter that cannot be read never becomes a filter of 0 or no
 * filter. Returns how many valid definitions were loaded. */
int  achievements_parse_defs(Achievements *a, const char *text);

/* The same from a file (read into a buffer that is freed before returning).
 * Returns false if the file can't be read; 'a' is then empty. */
bool achievements_load_defs(Achievements *a, const char *path);

/* Progress <-> text ("[unlocked]" and "[progress]" sections). Parse AFTER
 * the definitions are loaded: entries are matched by id, unknown ids are
 * ignored, counts are clamped to the def's, and only lifetime achievements
 * keep a count. Parsing adds to what 'a' holds (nothing is cleared first).
 * On purpose: progress is indexed by definition, so loading the
 * definitions (achievements_parse_defs / _load_defs) is what starts it
 * afresh, and progress read after them lands on a clean slate; reading
 * progress again merges (an unlock is never lost).
 * format writes into the caller's 'buffer' and returns the length, or 0 if
 * 'size' was too small. */
void   achievements_parse_progress(Achievements *a, const char *text);
size_t achievements_format_progress(const Achievements *a, char *buffer, size_t size);

/* Progress file at 'path'. read: false if missing (first run), progress
 * untouched (otherwise merged, as achievements_parse_progress). write:
 * safely (kv_write_file), from a buffer sized for ACH_MAX achievements with
 * the longest ids, so it always fits; clears 'dirty' on success; false if
 * the write failed. */
bool achievements_read_progress(Achievements *a, const char *path);
bool achievements_write_progress(Achievements *a, const char *path);

/* The event-bus listener. 'ctx' must be an Achievements * (kept by the bus,
 * so it must outlive the subscription). Events from a cheated run
 * (e->cheated) are ignored here, then the rest go to achievements_on_event. */
void achievements_listener(void *ctx, const GameEvent *e);

/* Counts 'e' towards every achievement it matches; one that reaches its
 * count is unlocked and queued. Unlike the listener it does NOT skip a
 * cheated event. An EVT_GAME_STARTED first resets per-game progress. */
void achievements_on_event(Achievements *a, const GameEvent *e);

/* The index of the oldest just-unlocked achievement (and removes it from
 * the queue), or -1 if there is none. */
int  achievements_pop_unlocked(Achievements *a);

/* How many achievements are unlocked. */
int  achievements_unlocked_count(const Achievements *a);

/* The index of the achievement with this id (not NULL), or -1. */
int  achievements_find(const Achievements *a, const char *id);

/* True if the achievement called 'id' exists and is unlocked. A NULL 'id'
 * is "none": false. (A game whose craft are opened by achievements asks
 * through the engine: GAME_SHIP_ACHIEVEMENT in ARCHITECTURE.md.) */
bool achievements_is_unlocked(const Achievements *a, const char *id);
