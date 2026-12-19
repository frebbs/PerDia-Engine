/* =============================================================================
 * systems/slots.h: save slots for a game's progress (a story's flags, its
 * counters, the act and scene, a checkpoint, the time played)
 *
 * systems/save.h keeps the player's SETTINGS and craft, one file for the
 * whole game. A game with a story also needs its PROGRESS kept, in several
 * slots the player picks from ("Continue", "Load"): which flags are set, what
 * was chosen, the act and scene, the checkpoint to start from, how long they
 * have played and when the slot was saved. This module is that, in two
 * halves:
 *
 *   PURE (text in, text out; nothing here opens a file or reads a clock, so
 *   the tests and a World may call it):
 *     SlotData        what one slot holds; the game fills it
 *     slot_data_*     set and read its named values ("lamp_lit" = 1) and its
 *                     named WORDS (slot_data_set_str: "item.3.name" = "KEY")
 *     slot_encode     a SlotData to the text of a small "key = value" file
 *     slot_decode     that text back, refused whole if it is damaged
 *     SlotSummary     the few things a slot list shows, made from a SlotData,
 *                     with up to two numbers the game chose (a difficulty, a
 *                     "finished" mark: save_slots_summary_keys)
 *     slot_latest     which slot "Continue" opens: the newest that a
 *                     filter of the game's accepts (a finished story may be
 *                     passed by)
 *     slot_time_text  a play time as "4:05" or "1:02:05"
 *
 *   FILES (the edge between the rules and the disk: called from the game's
 *   hooks between frames, never from the World):
 *     SaveSlots       N slots in one folder: "<folder><prefix>_<n>.cfg", the
 *                     first numbered 'first' (0 or 1: what the player sees)
 *     save_slots_*    scan the folder, save, load, delete, continue
 *
 * THE TEXT (one example; the order is the order written):
 *
 *     # save slot
 *     format = 1
 *     version = 3
 *     label = 1.3 THE WARNING
 *     act = 1
 *     scene = 1.3
 *     checkpoint = desk
 *     play_time = 245.25
 *     saved_at = 1764547200
 *     value.hex_sent_harshly = 1
 *     value.coins = 12
 *     end = 1
 *
 * A slot with words in it (slot_data_set_str) says "format = 2" and has a
 * line "text.item.3.name = POWER CELL" for each; a slot with none says
 * "format = 1", so a build that only knows format 1 still reads it.
 * 'format' is this module's (SLOT_FORMAT, the newest it reads); 'version' is
 * the GAME's own number for what its names mean (raise it when a name
 * changes meaning).
 * Values are kept BY NAME, so a game that adds, removes or reorders them
 * still reads an old slot: a name it no longer asks for is simply never
 * read. "end = 1" comes last: a file cut short anywhere is missing it.
 *
 * DAMAGE IS REPORTED, NEVER HALF-LOADED. A text that is cut short, has a
 * key this format never writes, a line that is not "key = value" (or a
 * comment, or empty), a value too long to be read whole, a number that is
 * not one or is out of range, a name used twice or too many values is
 * SLOT_DAMAGED; a slot written by a NEWER format or a
 * newer game version is SLOT_TOO_NEW; a slot with no file is SLOT_EMPTY. In
 * every case but SLOT_OK the caller's SlotData is left exactly as it was.
 * An OLDER game version is SLOT_OK: the game reads data.version and moves
 * old names on itself.
 *
 * THE CLOCK. A World has no clock (its rules are a pure function of seed and
 * input), so this module never reads one: 'saved_at' is a stamp the CALLER
 * puts in (seconds since 1970 from SDL_GetCurrentTime / 1e9, say, in the
 * hook that saves; or a tick count, in a test). slot_latest picks the
 * largest. 'play_time' is the seconds the World counted.
 *
 * WHERE THE FILES GO. save_slots_init takes the folder the engine hands the
 * game's GAME_STARTED_UP hook (core/app.h): the save folder, or NULL in an
 * unattended run (a snapshot, a benchmark, a --check). With NULL every read
 * and write fails quietly and every slot is empty, so such a run never
 * touches the player's files. A folder that may be READ but not written
 * (the 'writable' the hook is also handed: false in an unattended run given a
 * throwaway profile) is told to the slots by save_slots_set_writable. Writes are atomic (kv_write_file: a ".tmp"
 * renamed over the old file, systems/kvfile.h); reads go into a buffer on
 * the stack, so nothing is allocated.
 *
 * OWNERSHIP. Every type here is plain data with no pointer inside: copy it
 * with '=', keep it in the World or in a static. A SaveSlots is about 2 KB;
 * a SlotData about 3.5 KB (pass it by pointer). Strings handed in are
 * borrowed for the call and copied.
 *
 * Example (from labs/game/lab_save_slots.c):
 *     SlotData d;
 *     slot_data_clear(&d, LAB_GAME_VERSION);
 *     slot_data_set(&d, "lamp", s->lamp ? 1 : 0);
 *     slot_data_set(&d, "coins", s->coins);
 *     slot_data_set_text(d.label, sizeof d.label, s->lamp ? "LAMP LIT" : "IN THE DARK");
 *     // (a scene or checkpoint is an id: slot_data_set_id(d.scene, sizeof d.scene, "hall"))
 *     d.play_time = s->play_time;
 *     d.saved_at = (Sint64)s->ticks;   // the lab's clock: its tick count
 *     const int len = slot_encode(&d, s->text[slot], (int)sizeof s->text[slot]);
 * and in a game's hook, with the World's SlotData:
 *     save_slots_save(&g_slots, 1, &w->progress);   // false: not written (logged)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>   /* Sint64 */

enum {
    SLOT_FORMAT       = 2,     /* this module's newest text format; raised only if the KEYS change (1: no words; 2: "text." lines) */
    SLOT_MAX_VALUES   = 64,    /* named values one slot holds */
    SLOT_MAX_STRINGS  = 16,    /* named words (slot_data_set_str) one slot holds */
    SLOT_STR_LEN      = 32,    /* a named word's text, '\0' included */
    SLOT_SUMMARY_NUMBERS = 2,  /* the game's own numbers a SlotSummary carries */
    SLOT_NAME_LEN     = 32,    /* a value's, a scene's or a checkpoint's name, '\0' included */
    SLOT_LABEL_LEN    = 48,    /* the label shown on the slot list, '\0' included */
    SLOT_TEXT_MAX     = 6144,  /* bytes a full slot's text may take, '\0' included (64 values and 16 words fit) */
    SAVE_SLOTS_MAX    = 8,     /* slots one SaveSlots keeps */
    SAVE_SLOTS_PATH   = 768,   /* the folder's path, '\0' included */
    SAVE_SLOTS_PREFIX = 16,    /* the files' prefix ("story"), '\0' included */
};

/* What reading a slot found. */
typedef enum SlotStatus {
    SLOT_EMPTY = 0,   /* no file (or an unattended run): nothing saved there */
    SLOT_OK,          /* a whole, sound slot */
    SLOT_DAMAGED,     /* a file that is not a sound slot: cut short, garbage, a bad number */
    SLOT_TOO_NEW,     /* written by a newer format or a newer version of the game */
} SlotStatus;

/* One named value: a flag (0 or 1), a counter, a choice's number. */
typedef struct SlotValue {
    char name[SLOT_NAME_LEN];   /* letters, digits, '_', '.', '-'; never empty */
    int  value;
} SlotValue;

/* One named word: a text a slot keeps beside its numbers ("item.3.name" =
 * "POWER CELL"). The text is what slot_data_set_str makes: printable ASCII. */
typedef struct SlotString {
    char name[SLOT_NAME_LEN];   /* as a value's name: slot_name_ok */
    char text[SLOT_STR_LEN];    /* the words; may be "" */
} SlotString;

/* What one slot holds. The game fills it from its World when it saves and
 * reads it back into its World when it loads. Laid out with no padding (the
 * 8-byte numbers first), so two equal SlotData are equal byte for byte. */
typedef struct SlotData {
    double    play_time;                 /* seconds played (0 .. 1e9) */
    Sint64    saved_at;                  /* the caller's stamp for "when" (see the header); larger = newer (0 .. 4e18) */
    int       version;                   /* the GAME's version of what its names mean (>= 0) */
    int       act;                       /* the act, chapter or level (the game's numbering) */
    int       value_count;               /* values[0 .. value_count-1] are in use */
    int       string_count;              /* strings[0 .. string_count-1] are in use */
    char      label[SLOT_LABEL_LEN];     /* the slot list's words ("1.3 THE WARNING"); may be ""; slot_data_set_text */
    char      scene[SLOT_NAME_LEN];      /* the scene's id ("1.3"); may be ""; slot_data_set_id */
    char      checkpoint[SLOT_NAME_LEN]; /* where in it play starts again ("desk"); may be ""; slot_data_set_id */
    SlotValue values[SLOT_MAX_VALUES];
    SlotString strings[SLOT_MAX_STRINGS];
} SlotData;

/* Which two named values of the game's own a SlotSummary carries (a
 * difficulty, a "finished" mark). A name that is "" is not asked for: its
 * number stays 0. A plain value, kept in the SaveSlots. */
typedef struct SlotSummaryKeys {
    char name[SLOT_SUMMARY_NUMBERS][SLOT_NAME_LEN];
} SlotSummaryKeys;

/* What a slot list shows of one slot, without the whole SlotData. */
typedef struct SlotSummary {
    double play_time;              /* as in SlotData (0 unless SLOT_OK) */
    Sint64 saved_at;               /* as in SlotData (0 unless SLOT_OK) */
    int    status;                 /* a SlotStatus */
    int    act;
    int    number[SLOT_SUMMARY_NUMBERS];   /* the values the SlotSummaryKeys name (0 when the slot lacks one, or unless SLOT_OK) */
    char   label[SLOT_LABEL_LEN];
    char   scene[SLOT_NAME_LEN];
} SlotSummary;

/* A question a game asks of a summary: "may Continue open this slot?". True
 * to accept. 'user' is whatever the game handed slot_latest (BORROWED). */
typedef bool (*SlotFilter)(const SlotSummary *summary, void *user);

/* N slots in one folder, and what each held when last scanned or saved.
 * Fixed size; init it once (the GAME_STARTED_UP hook), then scan. */
typedef struct SaveSlots {
    char        folder[SAVE_SLOTS_PATH];   /* ends in '/', or "" (unattended: no file is touched) */
    char        prefix[SAVE_SLOTS_PREFIX]; /* the files are "<prefix>_<n>.cfg" */
    int         first;                     /* the number of the first slot, 0 or 1 (the files' names and the 'slot' arguments); summary[0] is this one */
    int         count;                     /* slots in use, 1 .. SAVE_SLOTS_MAX */
    SlotSummaryKeys keys;                  /* the numbers the summaries carry (save_slots_summary_keys) */
    int         game_version;              /* the newest version this build reads */
    bool        read_only;                 /* true: save and delete do nothing and return false (save_slots_set_writable) */
    SlotSummary summary[SAVE_SLOTS_MAX];   /* one per slot, from the last scan, save or delete */
} SaveSlots;

/* ---- The pure half ------------------------------------------------------- */

/* Empties '*d' (every byte 0, no values) and sets its game version. */
void slot_data_clear(SlotData *d, int version);

/* True if 'name' can be a value's, a scene's or a checkpoint's name: 1 to
 * SLOT_NAME_LEN-1 characters, each a letter, a digit, '_', '.' or '-'. */
bool slot_name_ok(const char *name);

/* Sets the value called 'name' (adding it if it is new). False, and '*d'
 * unchanged, if the name is not a sound name (slot_name_ok) or the table
 * already holds SLOT_MAX_VALUES other names. */
bool slot_data_set(SlotData *d, const char *name, int value);

/* The value called 'name', or 'fallback' if the slot has none by that name
 * (a value a newer game added: an older slot simply lacks it). */
int slot_data_get(const SlotData *d, const char *name, int fallback);

/* Adds 'delta' to the value called 'name' (from 0 if it is new). Returns the
 * new value; on a refused name or a full table, '*d' is unchanged and the
 * return is what slot_data_get gives. */
int slot_data_add(SlotData *d, const char *name, int delta);

/* Sets the word called 'name' (adding it if it is new) to 'text', made as
 * slot_data_set_text makes a label (printable ASCII, no space at either end,
 * a control character a space, a character past ASCII one '?', cut to
 * SLOT_STR_LEN - 1): so a mission item's name or a player's own words are
 * kept by NAME, not carried in some value's name. NULL gives "". False, and
 * '*d' unchanged, if 'name' is not a sound name (slot_name_ok) or the table
 * already holds SLOT_MAX_STRINGS other names. Words and numbers have names
 * of their own: "x" may be both. */
bool slot_data_set_str(SlotData *d, const char *name, const char *text);

/* The word called 'name', or 'fallback' if the slot has none by that name.
 * The string is inside '*d': valid while '*d' is (do not free it). */
const char *slot_data_get_str(const SlotData *d, const char *name, const char *fallback);

/* Copies 'text' into the LABEL field ('out', 'size' bytes: pass
 * 'sizeof d.label', the ARRAY's size), made into exactly what slot_encode
 * accepts for a label and the file carries back unchanged: printable ASCII
 * with no space at either end. A control character becomes a space, a
 * character past ASCII (an accented letter, in UTF-8 or one byte) becomes
 * one '?' (CAFE with an accent on its E is kept as "CAF?", which the
 * vector font can draw), spaces at either end are dropped, and a text too
 * long is cut. NULL gives "". Always '\0'-ends 'out'. For the
 * scene and the checkpoint use slot_data_set_id: they are ids, not words. */
void slot_data_set_text(char *out, size_t size, const char *text);

/* Copies 'text' into the SCENE or CHECKPOINT field ('out', 'size' bytes:
 * pass 'sizeof d.scene'), made into exactly what slot_encode accepts for
 * them: "" or a name (slot_name_ok). Spaces and control characters at either
 * end are dropped; every other character outside the name's alphabet (a
 * space inside, a character past ASCII) becomes '_' ("the hall" is kept as
 * "the_hall"); a text too long is cut to SLOT_NAME_LEN-1 characters. NULL
 * gives "". Always '\0'-ends 'out'. Returns true if 'text' was kept
 * unchanged; false means the id stored is not the text given, and two
 * texts may now share one id ("the hall" and "the_hall"): a game that looks
 * its scenes up by this id names them within the alphabet. */
bool slot_data_set_id(char *out, size_t size, const char *text);

/* Writes the slot's text for '*d' into 'out' ('size' bytes, '\0' included).
 * Returns its length (no '\0'), or -1 if it did not fit or '*d' holds what
 * the text cannot carry (a bad name, a label with a line break or a
 * character past ASCII, a scene or checkpoint that is not a name, a play
 * time or a stamp out of range): 'out' is then "" and must not be written to
 * a file. Fields filled with slot_data_set_text and slot_data_set_id always
 * pass. */
int slot_encode(const SlotData *d, char *out, int size);

/* Reads a slot's text ('\0'-ended, only read) into '*out'. 'game_version' is
 * the newest version this build of the game reads. SLOT_OK: '*out' holds the
 * slot. Anything else (SLOT_DAMAGED, SLOT_TOO_NEW; SLOT_DAMAGED for NULL or
 * "" too): '*out' is left exactly as it was. */
SlotStatus slot_decode(SlotData *out, const char *text, int game_version);

/* Fills '*out' for a slot list: the status, and from '*d' (when status is
 * SLOT_OK; 'd' may be NULL otherwise) its label, act, scene, play time and
 * stamp, and the values 'keys' name (a value a slot lacks reads 0; 'keys'
 * may be NULL: none asked for). */
void slot_summary_make(SlotSummary *out, SlotStatus status, const SlotData *d, const SlotSummaryKeys *keys);

/* The slot "Continue" opens: of 'list' ('count' summaries), the SLOT_OK one
 * with the largest saved_at (the lowest index on a tie) that 'accept' says
 * yes to, or -1 if none is. 'accept' NULL: any SLOT_OK one. Returns an INDEX
 * into 'list' (from 0). */
int slot_latest(const SlotSummary *list, int count, SlotFilter accept, void *user);

/* A play time as "4:05" (minutes:seconds) or, from an hour, "1:02:05".
 * Negative, NaN or infinite times read "0:00". Always '\0'-ends 'out'. */
void slot_time_text(double seconds, char *out, size_t size);

/* ---- The file half ------------------------------------------------------- */

/* Sets '*s' up for 'count' slots (clamped to 1 .. SAVE_SLOTS_MAX) as files
 * "<folder><prefix>_<n>.cfg", numbered from 'first' (0 or 1, clamped: a game
 * whose players count slots from 1 says 1, and "slot 1" is then file 1 and
 * summary[0]). Every 'slot' argument below is such a NUMBER, first to
 * first + count - 1. 'folder' is the save folder the engine hands
 * GAME_STARTED_UP (a '/' is added if it lacks one), or NULL / "" for an
 * unattended run: then nothing is ever read or written. 'prefix' NULL means
 * "slot". 'game_version' is what slot_decode is given. Every slot starts
 * SLOT_EMPTY: call save_slots_scan to read the folder. */
void save_slots_init(SaveSlots *s, const char *folder, const char *prefix, int first, int count, int game_version);

/* Tells the slots whether they may write: pass the 'writable' the
 * GAME_STARTED_UP hook was handed. With 'writable' false the folder is still
 * read (scan, load, continue work), but save_slots_save and save_slots_delete
 * touch nothing and return false, so a game needs no guard of its own in an
 * unattended run that was given a profile to read. A fresh SaveSlots is
 * writable (when it has a folder). May be called any time after
 * save_slots_init; calling save_slots_init again resets it. */
void save_slots_set_writable(SaveSlots *s, bool writable);

/* Says which two named values of a slot the summaries carry (a name that is
 * NULL, "" or not a sound name asks for none): set it BEFORE save_slots_scan
 * (the summaries are not changed here). */
void save_slots_summary_keys(SaveSlots *s, const char *first_name, const char *second_name);

/* Reads every slot's file and fills s->summary. Returns how many are SLOT_OK.
 * A missing file is SLOT_EMPTY; one that does not decode is SLOT_DAMAGED or
 * SLOT_TOO_NEW (and logged). Nothing else changes. */
int save_slots_scan(SaveSlots *s);

/* Writes '*d' to slot number 'slot' atomically and notes its summary. False (and
 * logged unless unattended) if the run is unattended, the slots are read-only
 * (save_slots_set_writable), the slot is out of range, the data does not encode, or the write failed. */
bool save_slots_save(SaveSlots *s, int slot, const SlotData *d);

/* Reads slot 'slot' into '*out'. Returns what it found (and notes it in the
 * summary); '*out' changes only on SLOT_OK. */
SlotStatus save_slots_load(SaveSlots *s, int slot, SlotData *out);

/* Removes slot 'slot's file; its summary becomes SLOT_EMPTY. True if there
 * is no file now (a slot already empty is fine); false if unattended,
 * read-only (save_slots_set_writable), out of range, or the file could not be removed. */
bool save_slots_delete(SaveSlots *s, int slot);

/* The NUMBER of the slot "Continue" opens, from the summaries: slot_latest
 * over them (with the same 'accept' and 'user'), as a number (first-based),
 * or -1. */
int save_slots_continue(const SaveSlots *s, SlotFilter accept, void *user);
