/* =============================================================================
 * systems/scores.c: the top-10 high-score tables (see scores.h)
 * ============================================================================= */

#include "systems/scores.h"
#include "game/game_info.h"   /* the game's name and save folder */

#include <stdio.h>    /* snprintf */
#include <stdlib.h>   /* strtoll */
#include <string.h>
#include "systems/kvfile.h"

/* A-Z, then 0-9, then '.' as a blank. A string literal is an array of char
 * with a '\0' at the end, so sizeof SCORES_ALPHABET - 1 is the letter count. */
const char SCORES_ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.";

/* The words used in the file's keys: "classic_normal_3". */
static const char *const MODE_KEYS[MODE_COUNT] = { "classic", "endless", "daily", "campaign" };
static const char *const DIFF_KEYS[DIFFICULTY_COUNT] = { "easy", "normal", "hard", "insane" };

/* A clamped copy of the indices, so a bad mode or difficulty can never
 * index outside the tables array. */
static int clamp_mode(GameMode m)       { return (m >= 0 && m < MODE_COUNT) ? (int)m : 0; }
static int clamp_diff(Difficulty d)     { return (d >= 0 && d < DIFFICULTY_COUNT) ? (int)d : 0; }

static ScoreTable *table_of(Scores *s, GameMode mode, Difficulty difficulty)
{
    return &s->tables[clamp_mode(mode)][clamp_diff(difficulty)];
}

void scores_clear(Scores *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->last_initials, "AAA", SCORES_INITIALS + 1);   /* + 1 copies the '\0' too */
}

int scores_date(int year, int month, int day)
{
    return year * 10000 + month * 100 + day;
}

bool scores_set_today(Scores *s, int date)
{
    if (s->daily_date == date) return false;
    for (int d = 0; d < DIFFICULTY_COUNT; d++) {
        memset(&s->tables[MODE_DAILY][d], 0, sizeof s->tables[MODE_DAILY][d]);
    }
    s->daily_date = date;
    s->dirty = true;
    return true;
}

const ScoreTable *scores_table(const Scores *s, GameMode mode, Difficulty difficulty)
{
    return &s->tables[clamp_mode(mode)][clamp_diff(difficulty)];
}

int scores_best(const Scores *s, GameMode mode, Difficulty difficulty)
{
    const ScoreTable *t = scores_table(s, mode, difficulty);
    return t->count > 0 ? t->entries[0].score : 0;
}

int scores_rank(const Scores *s, GameMode mode, Difficulty difficulty, int score)
{
    if (score <= 0) return -1;
    const ScoreTable *t = scores_table(s, mode, difficulty);
    for (int i = 0; i < t->count; i++) {
        if (score > t->entries[i].score) return i;   /* '>' not '>=': ties go below */
    }
    return t->count < SCORES_TOP ? t->count : -1;
}

void scores_clean_initials(char *text)
{
    bool ended = false;   /* past the string's end: the rest are blanks */
    for (int i = 0; i < SCORES_INITIALS; i++) {
        if (text[i] == '\0') ended = true;
        char c = ended ? '.' : text[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (strchr(SCORES_ALPHABET, c) == NULL || c == '\0') c = '.';
        text[i] = c;
    }
    text[SCORES_INITIALS] = '\0';
}

int scores_insert(Scores *s, GameMode mode, Difficulty difficulty, const ScoreEntry *entry)
{
    int rank = scores_rank(s, mode, difficulty, entry->score);
    if (rank < 0) return -1;
    ScoreTable *t = table_of(s, mode, difficulty);
    int last = (t->count < SCORES_TOP) ? t->count : SCORES_TOP - 1;   /* the slot that gets used or dropped */
    /* memmove (not memcpy): the source and destination overlap. It shifts
     * entries rank .. last-1 one place down, over the dropped last one. */
    memmove(&t->entries[rank + 1], &t->entries[rank], (size_t)(last - rank) * sizeof t->entries[0]);
    t->entries[rank] = *entry;   /* a struct assignment copies all of it, initials included */
    scores_clean_initials(t->entries[rank].initials);
    if (t->count < SCORES_TOP) t->count++;
    s->dirty = true;
    return rank;
}

/* ---------------------------------------------------------------------------
 * The file
 * --------------------------------------------------------------------------- */

/* Insertion sort, best first: tables have at most 10 entries, and a file
 * written by the game is already sorted, so this is nearly free. */
static void sort_table(ScoreTable *t)
{
    for (int i = 1; i < t->count; i++) {
        ScoreEntry e = t->entries[i];
        int j = i - 1;
        while (j >= 0 && t->entries[j].score < e.score) {
            t->entries[j + 1] = t->entries[j];
            j--;
        }
        t->entries[j + 1] = e;
    }
}

/* "classic_normal_3" -> mode, difficulty (rank is ignored: the table is
 * re-sorted after loading). Returns false if it isn't a table key. */
static bool parse_table_key(const char *key, int *mode, int *diff)
{
    for (int m = 0; m < MODE_COUNT; m++) {
        size_t ml = strlen(MODE_KEYS[m]);
        if (strncmp(key, MODE_KEYS[m], ml) != 0 || key[ml] != '_') continue;
        for (int d = 0; d < DIFFICULTY_COUNT; d++) {
            size_t dl = strlen(DIFF_KEYS[d]);
            const char *rest = key + ml + 1;
            if (strncmp(rest, DIFF_KEYS[d], dl) == 0 && rest[dl] == '_') {
                *mode = m;
                *diff = d;
                return true;
            }
        }
    }
    return false;
}

/* The next whitespace-separated number in '*text', moved past it. False
 * if there isn't one. strtoll (unlike sscanf's %d) is defined for any
 * input: too big a number comes back clamped, never undefined behaviour. */
static bool next_number(const char **text, long long *out)
{
    char *end = NULL;
    long long v = strtoll(*text, &end, 10);
    if (end == *text) return false;
    *out  = v;
    *text = end;
    return true;
}

/* "12345 7 ABC 2 1": score, wave, initials, ship, mark (the last three
 * optional: a file from before 0.18 has no mark, and its entries get 0).
 * Values are clamped to sensible ranges; false if it isn't an entry. */
static bool parse_entry(const char *value, ScoreEntry *e)
{
    long long score, wave, ship = 0, mark = 0;
    if (!next_number(&value, &score) || !next_number(&value, &wave) || score <= 0) return false;
    while (*value == ' ' || *value == '\t') value++;
    char initials[SCORES_INITIALS + 1] = "";
    size_t n = 0;
    while (*value != '\0' && *value != ' ' && *value != '\t') {
        if (n < SCORES_INITIALS) initials[n++] = *value;
        value++;
    }
    if (next_number(&value, &ship)) next_number(&value, &mark);   /* optional: they stay 0 */
    e->score = (int)(score < 999999999LL ? score : 999999999LL);
    e->wave  = (int)(wave < 0 ? 0 : wave > 9999 ? 9999 : wave);
    e->ship  = (int)(ship < 0 ? 0 : ship > 99 ? 99 : ship);   /* the App checks the upper end against SHIP_COUNT when drawing */
    e->mark  = (int)(mark < 0 ? 0 : mark > 99 ? 99 : mark);   /* the game's word for it may be none (GAME_SCORE_MARK_WORD) */
    memcpy(e->initials, initials, sizeof initials);
    scores_clean_initials(e->initials);
    return true;
}

static void on_entry(void *ctx, const char *section, const char *key, const char *value)
{
    (void)section;
    Scores *s = ctx;   /* void * converts to any object pointer in C */
    long n;
    if (strcmp(key, "daily_date") == 0) {
        if (kv_parse_int(value, &n) && n >= 0 && n <= 99991231) s->daily_date = (int)n;
        return;
    }
    if (strcmp(key, "initials") == 0) {
        snprintf(s->last_initials, sizeof s->last_initials, "%s", value);
        scores_clean_initials(s->last_initials);
        return;
    }
    int mode, diff;
    if (!parse_table_key(key, &mode, &diff)) return;   /* unknown key: ignored */
    ScoreEntry e = { 0 };
    if (!parse_entry(value, &e)) return;
    /* Inserted, not appended (M14 review): a hand-edited file with more
     * than 10 lines keeps the BEST 10, whatever order they're in. */
    scores_insert(s, (GameMode)mode, (Difficulty)diff, &e);
}

void scores_parse(Scores *s, const char *text)
{
    (void)kv_parse(text, on_entry, s);   /* bad lines are skipped: the other entries are kept */
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int d = 0; d < DIFFICULTY_COUNT; d++) sort_table(&s->tables[m][d]);
    }
}

size_t scores_format(const Scores *s, char *buffer, size_t size)
{
    size_t used = 0;
    if (!kv_appendf(buffer, size, &used, "# " GAME_WINDOW_NAME " high scores: score wave initials ship mark\ndaily_date = %d\ninitials = %s\n",
                    s->daily_date, s->last_initials)) return 0;
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int d = 0; d < DIFFICULTY_COUNT; d++) {
            const ScoreTable *t = &s->tables[m][d];
            for (int i = 0; i < t->count; i++) {
                const ScoreEntry *e = &t->entries[i];
                if (!kv_appendf(buffer, size, &used, "%s_%s_%d = %d %d %s %d %d\n", MODE_KEYS[m], DIFF_KEYS[d],
                                i + 1, e->score, e->wave, e->initials, e->ship, e->mark)) return 0;   /* didn't fit */
            }
        }
    }
    return used;
}

bool scores_read_file(Scores *s, const char *path)
{
    scores_clear(s);
    bool ok = kv_parse_file(path, on_entry, s);
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int d = 0; d < DIFFICULTY_COUNT; d++) sort_table(&s->tables[m][d]);
    }
    /* Each entry went in through scores_insert, which sets 'dirty'. But what
     * 's' holds now IS the file: left set, the file would be written again
     * on every run, by a build that may not know all of its keys. */
    s->dirty = false;
    return ok;
}

bool scores_write_file(Scores *s, const char *path)
{
    /* Room for EVERY entry at its longest, not a guess: a line is the key
     * ("campaign_insane_10", under 24 characters), " = ", five numbers of
     * at most 11 characters, the initials, the spaces and '\n': under 96.
     * The first lines name the game, the date and the last initials.
     * About 15 KB with 4 modes x 4 difficulties x SCORES_TOP: on the stack,
     * freed when the function returns. */
    enum { LINE_MAX = 96, TEXT_MAX = 128 + (int)sizeof GAME_WINDOW_NAME + (int)MODE_COUNT * (int)DIFFICULTY_COUNT * SCORES_TOP * LINE_MAX };
    char text[TEXT_MAX];
    size_t len = scores_format(s, text, sizeof text);
    if (len == 0 || !kv_write_file(path, text, len)) return false;
    s->dirty = false;
    return true;
}
