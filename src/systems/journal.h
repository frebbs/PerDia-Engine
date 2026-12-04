/* =============================================================================
 * systems/journal.h: a journal (a logbook) of entries kept between sessions
 *
 * A list of up to JOURNAL_MAX_ENTRIES entries, each with:
 *   category  the game's own small number (0 .. JOURNAL_MAX_CATEGORIES-1):
 *             OBJECTIVES, STORY, PEOPLE; or DISCOVERIES, CONTACTS...
 *   key       a short id the game names the entry by ("met-hex",
 *             "scan-io"), copied in: an entry is ADDED ONCE, a second add
 *             with the same key changes nothing, so a rule may say "add
 *             this" every time it runs;
 *   title     a line for the list;
 *   text      the entry's words (a sentence or a few; '\n' starts a line);
 *   time      a time stamp the CALLER gives (its game clock, a date in its
 *             own calendar: the journal only keeps and compares it);
 *   read      false until the game marks it read (an unread count per
 *             category for a badge on a tab);
 *   done      an objective achieved (drawn dim and struck through).
 *
 * ORDER: entries stay in the order they were added; "newest first" is that
 * order backwards (journal_list). On purpose: changing an entry
 * (journal_revise, journal_complete) keeps its place and marks it unread,
 * so the list does not jump about under the reader.
 *
 * FULL: what an add does when every slot is used is the journal's
 * 'when_full', set by journal_init: refuse the new entry
 * (JOURNAL_FULL_REFUSE, journal_add answers JOURNAL_FULL), or drop the
 * oldest entry to make room (JOURNAL_FULL_DROP_OLDEST: a logbook that
 * keeps the latest; 'dropped' counts them).
 *
 * KEPT BETWEEN SESSIONS: journal_encode appends the journal to a buffer as
 * "key = value" lines (systems/kvfile.h), each name starting with a prefix
 * the game chooses, so it can sit in the game's own save file next to its
 * other lines; journal_decode reads them back. The text round trip is pure:
 * writing the file is the game's (kv_write_file, kv_pref_path). Every
 * character survives it: '\', new lines, tabs, '#', '=', spaces at either
 * end, any byte (escaped as \\ \n \r \t \s \xHH), and a text longer than
 * one kvfile value is cut into numbered pieces.
 *
 * Ownership: a Journal is plain fixed-size data with no pointers (about
 * 23 KB), owned by the game, usually inside its World (a World copy copies
 * it). Every string handed in is COPIED (cut to fit); every pointer handed
 * out points into the Journal and lives as long as it, until the next add,
 * which may move the entries. No allocation, no clock, no file: the World's
 * rules may use it and the tests run it headless.
 *
 * Drawing it, and the reader's place in it (tabs, selection, scroll), is
 * ui/journal_draw.h.
 *
 * Example (from labs/game/lab_journal.c):
 *     journal_init(&s->journal, JOURNAL_FULL_DROP_OLDEST);
 *     if (journal_add(&s->journal, CAT_PEOPLE, key, title, text, (double)t->time) == JOURNAL_ADDED) { ... }
 *     journal_complete(&s->journal, OBJECTIVE_KEY, (double)t->time);
 *     size_t used = 0;
 *     const bool fits = journal_encode(&s->journal, "log", buffer, sizeof buffer, &used);
 *     journal_decode(&s->copy, "log", buffer, JOURNAL_FULL_DROP_OLDEST);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* The sizes. A string's room includes its '\0'; a longer one is cut. */
enum {
    JOURNAL_MAX_ENTRIES    = 64,    /* entries one journal holds */
    JOURNAL_MAX_CATEGORIES = 16,    /* categories 0 .. 15 */
    JOURNAL_MAX_KEY        = 32,    /* "scan-io" */
    JOURNAL_MAX_TITLE      = 48,    /* one line of the list */
    JOURNAL_MAX_TEXT       = 256,   /* a few sentences */
};

/* "Every category" for the calls that take one. */
enum { JOURNAL_ANY = -1 };

/* What journal_add does when the journal is full. */
typedef enum JournalFull {
    JOURNAL_FULL_REFUSE,        /* the new entry is not added (JOURNAL_FULL) */
    JOURNAL_FULL_DROP_OLDEST,   /* the oldest entry goes to make room */
} JournalFull;

/* What journal_add did. */
typedef enum JournalAdd {
    JOURNAL_ADDED,   /* a new entry, the newest */
    JOURNAL_KNOWN,   /* an entry with that key was there already: nothing changed */
    JOURNAL_FULL,    /* full, and the journal refuses: nothing changed */
    JOURNAL_BAD,     /* an empty key, or a category out of range: nothing changed */
} JournalAdd;

/* One entry. The strings are arrays inside the struct (not pointers), so
 * the entry owns its words and copies with the Journal. */
typedef struct JournalEntry {
    double time;                      /* the caller's time stamp, when added or last changed */
    int    category;                  /* 0 .. JOURNAL_MAX_CATEGORIES-1 */
    bool   read;                      /* the reader has seen it */
    bool   done;                      /* achieved (an objective) */
    char   key[JOURNAL_MAX_KEY];      /* the id it is found by: unique in the journal */
    char   title[JOURNAL_MAX_TITLE];
    char   text[JOURNAL_MAX_TEXT];
} JournalEntry;

/* The journal: entries[0 .. count-1], oldest first. */
typedef struct Journal {
    JournalEntry entries[JOURNAL_MAX_ENTRIES];
    int          count;      /* entries in use */
    JournalFull  when_full;  /* what an add does when count is JOURNAL_MAX_ENTRIES */
    int          dropped;    /* entries dropped to make room since journal_init (not saved) */
} Journal;

/* Empties '*j' (every byte zeroed first, so two journals with the same
 * entries compare equal byte for byte) and sets what a full journal does. */
void journal_init(Journal *j, JournalFull when_full);

/* Adds an entry, unread and not done, as the newest. 'title' and 'text'
 * may be NULL (empty). An entry with 'key' already there is left exactly
 * as it is (JOURNAL_KNOWN): to change one, journal_revise. */
JournalAdd journal_add(Journal *j, int category, const char *key, const char *title, const char *text, double time);

/* The index (0 = oldest) of the entry with 'key', or -1. */
int journal_find(const Journal *j, const char *key);

/* Entry 'index' (0 = oldest, as journal_find and journal_list give), or
 * NULL when out of range. Points into '*j': valid until the next add. */
const JournalEntry *journal_entry(const Journal *j, int index);

/* Changes the entry with 'key': a non-NULL 'title' or 'text' replaces its
 * own, 'time' is its new stamp, and it becomes unread. Its place and 'done'
 * stay. False if there is no such entry. */
bool journal_revise(Journal *j, const char *key, const char *title, const char *text, double time);

/* Marks the entry with 'key' done (achieved), stamped 'time' and unread,
 * news to the reader. False if there is no such entry or it was done
 * already (then nothing changes). */
bool journal_complete(Journal *j, const char *key, double time);

/* Marks entry 'index' read (an index out of range is ignored). */
void journal_mark_read(Journal *j, int index);

/* Marks every entry of 'category' (or JOURNAL_ANY) read. */
void journal_mark_all_read(Journal *j, int category);

/* How many entries 'category' (or JOURNAL_ANY) has. */
int journal_count(const Journal *j, int category);

/* How many of them are unread: the badge on a tab. */
int journal_unread(const Journal *j, int category);

/* Writes the indexes of the entries of 'category' (or JOURNAL_ANY) into
 * 'out', NEWEST FIRST, at most 'max' of them; returns how many there are
 * in all (which may be more than 'max': 'out' NULL with 'max' 0 only
 * counts). */
int journal_list(const Journal *j, int category, int *out, int max);

/* True if 'a' and 'b' hold the same entries in the same order, field by
 * field ('when_full' and 'dropped' are not compared). */
bool journal_equal(const Journal *a, const Journal *b);

/* Appends the journal to 'buffer' ('size' bytes) at '*used' as kvfile
 * lines named '<prefix>.<field>' and '<prefix>.<n>.<field>' (the prefix:
 * letters, digits, '_' or '-', not empty, at most 40 characters: a kvfile
 * name holds 63), and moves '*used' on (the text
 * stays '\0'-terminated). False if it did not all fit: the caller then
 * writes nothing (a cut-off journal must never be saved). A full journal
 * of long plain entries takes about 30 KB (up to four times that if every
 * byte were a control character, each written as \xHH); a typical one a
 * few KB. A time stamp goes out with 17 digits, enough to read back the
 * same double; one that is not finite (NaN, infinity) goes out as 0. */
bool journal_encode(const Journal *j, const char *prefix, char *buffer, size_t size, size_t *used);

/* Reads a journal written by journal_encode: empties '*j'
 * (journal_init(j, when_full)), reads every line of 'text' named
 * '<prefix>....' and ends with journal_decode_end. Lines of other names
 * are skipped, so 'text' may be the game's whole save file. */
void journal_decode(Journal *j, const char *prefix, const char *text, JournalFull when_full);

/* The same, one line at a time, for a game that reads its own save file
 * with kv_parse: after journal_init, hand every (key, value) of the file
 * to journal_decode_kv (true: the line was the journal's), then call
 * journal_decode_end once. */
bool journal_decode_kv(Journal *j, const char *prefix, const char *key, const char *value);

/* Finishes a decode: drops what a damaged file left half-made (an entry
 * with no key, a key seen twice, a category out of range) and closes the
 * gaps, oldest first. (A time stamp that is not a finite number, "nan" or
 * "12x", is not read at all: the entry keeps a stamp of 0.) */
void journal_decode_end(Journal *j);
