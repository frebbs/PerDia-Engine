/* =============================================================================
 * systems/scores.h: the top-10 high-score tables (M13)
 *
 * One table of SCORES_TOP entries for every mode and difficulty:
 * tables[mode][difficulty]. An entry is the score, the player's initials,
 * the wave reached, the ship flown and the game's MARK for the run (0.18:
 * a small number the game gives with the rest of the entry through its
 * GAME_SCORE_RUN hook, such as the help a run was flown with, shown as a
 * word beside the craft through GAME_SCORE_MARK_WORD; 0 is none). Tables
 * are kept sorted, best first. A game without GAME_SCORE_RUN keeps no
 * score: the App files nothing and the screens offer no table.
 *
 * The DAILY tables only hold today's runs ("best of the day", the day being
 * UTC's so it turns over for everyone at once, or the player's own for a
 * game with GAME_DAILY_LOCAL_DAY: core/game_mode.h): every Daily
 * run uses the same seed for the whole day, so yesterday's scores were made
 * on a different run. Scores remembers which date its Daily tables belong
 * to (daily_date, as yyyymmdd); scores_set_today clears them when the date
 * has moved on.
 *
 * Stored in scores.cfg next to save.cfg, one line per entry:
 *
 *     daily_date = 20261126
 *     initials = ABC                       (the last initials typed)
 *     classic_normal_1 = 48210 14 ABC 0 1  (rank 1: score, wave, initials, ship, mark)
 *
 * Like the other files, it is tolerant: bad lines are skipped, numbers are
 * clamped, and a table is re-sorted after loading, so a hand-edited file
 * can't break anything. Pure data: no SDL, so the tests can use it freely.
 * One Scores lives inside the App for the whole run (about 3 KB of plain
 * arrays with four modes, nothing to free); scores_table hands out a pointer INTO it,
 * valid as long as the Scores is.
 *
 * Example (from src/core/app.c; 'run' came from the game's GAME_SCORE_RUN):
 *     ScoreEntry e = *run;
 *     SDL_snprintf(e.initials, sizeof e.initials, "%s", initials);
 *     if (w->mode == MODE_DAILY) scores_set_today(&app->scores, app_today());
 *     int rank = scores_insert(&app->scores, w->mode, w->difficulty, &e);
 *     scores_write_file(&app->scores, app->scores_path);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "core/game_mode.h"
#include "core/difficulty.h"

/* The table sizes. */
enum {
    SCORES_TOP      = 10,   /* entries per table */
    SCORES_INITIALS = 3,    /* letters in a name */
};

/* One line of a table: a run that made it. */
typedef struct ScoreEntry {
    int  score;
    int  wave;                           /* the wave the run ended on */
    int  ship;                           /* a ShipType */
    int  mark;                           /* the game's mark for the run (GAME_SCORE_RUN fills it), 0..99; 0 = none */
    char initials[SCORES_INITIALS + 1];  /* 3 letters and the '\0' that ends the string */
} ScoreEntry;

/* One mode and difficulty's top SCORES_TOP, best first. */
typedef struct ScoreTable {
    ScoreEntry entries[SCORES_TOP];      /* entries[0] is the best */
    int        count;                    /* how many are filled (0..SCORES_TOP) */
} ScoreTable;

/* Every table, by [mode][difficulty], and what the file keeps with them. */
typedef struct Scores {
    ScoreTable tables[MODE_COUNT][DIFFICULTY_COUNT];
    int  daily_date;                     /* yyyymmdd the Daily tables belong to (0 = none yet) */
    char last_initials[SCORES_INITIALS + 1];   /* offered first next time ("AAA" at first) */
    bool dirty;                          /* changed since the last write */
} Scores;

/* Empty tables, "AAA" as the initials, no daily date, not dirty (every
 * field written). */
void scores_clear(Scores *s);

/* A date as one number, yyyymmdd: 2026-11-26 -> 20261126. */
int scores_date(int year, int month, int day);

/* Makes the Daily tables today's: if 'date' (yyyymmdd) isn't the date they
 * belong to, they are emptied, the date is kept and 'dirty' set. Returns
 * true if they were (the caller then saves). */
bool scores_set_today(Scores *s, int date);

/* The table for a mode and difficulty (out-of-range values are clamped).
 * A pointer into 's' (borrowed: valid while 's' is), 'const': read only. */
const ScoreTable *scores_table(const Scores *s, GameMode mode, Difficulty difficulty);

/* The best score in that table, 0 if it's empty. */
int scores_best(const Scores *s, GameMode mode, Difficulty difficulty);

/* The place (0 = first) 'score' would take in that table, or -1 if it
 * doesn't make the table (0 points never does). An equal score goes BELOW
 * the ones already there: the first to reach it keeps the higher place. */
int scores_rank(const Scores *s, GameMode mode, Difficulty difficulty, int score);

/* Puts a copy of 'entry' (only read) into its place (moving the ones below
 * down, dropping the last if the table is full) and sets 'dirty'. Returns
 * the place, or -1 if it didn't make the table. The copy's initials are
 * cleaned up (scores_clean_initials). */
int scores_insert(Scores *s, GameMode mode, Difficulty difficulty, const ScoreEntry *entry);

/* Makes 'text' a valid name in place: upper case, A-Z, 0-9 or '.', exactly
 * SCORES_INITIALS letters (missing or bad ones become '.'). 'text' must have
 * room for SCORES_INITIALS + 1 chars. */
void scores_clean_initials(char *text);

/* The letters a name can use, in the order the name entry cycles them:
 * A-Z, 0-9 and '.'. An array, so sizeof SCORES_ALPHABET - 1 is the count
 * only in scores.c, where its size is known; elsewhere strlen counts them. */
extern const char SCORES_ALPHABET[];

/* Text in memory <-> Scores (the tests use these directly). parse ADDS the
 * text's entries to what 's' holds (call scores_clear first for a fresh
 * read) and re-sorts every table. On purpose: parse is the building block
 * (it can merge two texts), scores_read_file is "load the file" and so
 * clears first; the same split as achievements_parse_progress. format writes into the caller's 'buffer'
 * and returns the length, or 0 if 'size' was too small. */
void   scores_parse(Scores *s, const char *text);
size_t scores_format(const Scores *s, char *buffer, size_t size);

/* Files. Reading clears 's' first and leaves it not dirty (it holds what
 * the file holds); a missing file is not an error (first run): returns
 * false and leaves 's' empty. Writing is safe (kv_write_file)
 * from a buffer on the stack big enough for every table full (about 15 KB)
 * and clears 'dirty' on success. */
bool scores_read_file(Scores *s, const char *path);
bool scores_write_file(Scores *s, const char *path);
