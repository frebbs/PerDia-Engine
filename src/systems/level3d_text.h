/* =============================================================================
 * systems/level3d_text.h: a first-person level as a text file, and its reader
 *
 * A level of a depth game is brushes (physics/brush3d.h), things standing
 * in it, lights, a spawn, named places, and records of the game's own (an
 * objective, a link between two things). Written in C it is rebuilt and
 * restarted for every change; written as TEXT it is read again while the
 * game runs (core/filewatch.h says when the file was saved), so a level is
 * seen as it is built. The format is docs/level_format.md:
 *
 *     default thick 0.25 walls panel floor plate ceil plain
 *     room  -8 0 -28   8 4 -12  north concrete   # the space walked in; walls go round it
 *       gap north 0 2.5 3  lintel 0.3            # a doorway: centre, width, height
 *     wall  -8 0 2   8 4 2  mat concrete         # a wall of its own, with a doorway
 *       gap 0 2.5 3
 *     ramp  10 0 9  14 2 12  east  mat stone  turn 20
 *     door   0 0 -11.9  size 2.5 3 0.2  lock red  name gate_a
 *     switch 5.9 0 0  yaw 270  name lift_terminal  needs power_cell
 *     light  0 3.5 -24  radius 11  color 1 0.86 0.66  flicker 0.3  group hall_lamps
 *     objective cell collect power_cell "FIND THE POWER CELL"
 *     spawn  0 0 -24  yaw 0
 *     set    fog 0.02
 *
 * THE ENGINE OWNS THE STATEMENTS; THE GAME OWNS ITS WORDS. box, block,
 * prism, ramp, cut, steps, room, wall, gap, open, default, origin, light,
 * spot, spawn, point, area, set, repeat, define, end and place are the
 * reader's. Everything else is the game's, handed in as tables
 * (Level3Words) that give each word a number of the game's own:
 *   materials   what a solid is made of ("panel" -> MAT_PANEL)
 *   kinds       what a thing is: the first word of its line ("walker",
 *               "door"), each with the keys only it takes
 *   keys        the named values any thing may carry: numbers ("size" 1 to
 *               3), one word of a list of its own ("lock": red, blue), a
 *               NAME the game resolves ("needs power_cell"), a quoted text,
 *               or a flag that takes nothing
 *   light_keys  the same for 'light' and 'spot' lines ("flicker", "group")
 *   records     lines that are not AT a place ("objective", "link"): a
 *               first word, values in a fixed order, then keys
 *   settings    the level-wide 'set' lines ("fog", "sun", a title)
 * A word in none of them is a mistake on its line. A game adds a kind of
 * thing or a material without changing the engine.
 *
 * NEVER HALF A LEVEL. The text is read TWICE: once writing nothing (every
 * mistake is found, everything is counted), then, only if that passed, into
 * the caller's arrays. So after a mistake the Level3 and its arrays are
 * exactly as they were: a game keeps the level it had, shows the message
 * and tries again when the file is next saved. Bad input never crashes the
 * reader and never makes it write past an array. THE GAME'S OWN CHECK
 * (Level3Words.check) is asked between the two: it sees the whole level to
 * be and may refuse it with a line and a reason (level3_refuse), which
 * reads as the reader's own mistakes do.
 *
 * Who owns what: the CALLER owns every array (static arrays of its own, as
 * big as its levels need) and lends them through the pointers in a Level3;
 * the reader fills them and their counts. What does not fit is counted
 * (brush_dropped ...), not an error: the level is still usable and the game
 * says which array to make larger. Nothing in a Level3 points at the text
 * or the word tables: both are only read during the call. Names and texts
 * are copied into the records. Reading happens on a load, never in a tick;
 * level3_load reads the file into memory SDL allocates and frees it before
 * it returns, and a read with a check allocates the level to be and frees
 * it. No hidden state: two levels can be read side by side.
 *
 * Example (from labs/game/lab_level_text.c):
 *     static Brush3 g_brushes[MAX_BRUSHES];           // the caller's arrays ...
 *     static const Level3Word LOCKS[] = { { "red", 1 }, { "blue", 2 } };
 *     static const Level3Key KEYS[] = { LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 1, 3), LEVEL3_KEY_WORD("lock", KEY_LOCK, LOCKS),
 *                                       LEVEL3_KEY_NAME("needs", KEY_NEEDS), LEVEL3_KEY_TEXT("label", KEY_LABEL) };
 *     static const Level3Words WORDS = { .materials = MATERIALS, .material_count = MAT_COUNT, .keys = KEYS, ... };
 *     g_level.brushes = g_brushes;                    // ... lent to the Level3
 *     g_level.brush_max = MAX_BRUSHES;
 *     Level3Error err;
 *     if (!level3_load(&g_level, path, &WORDS, &err)) show(err.message);   // the old level is kept
 *     const int exit_area = level3_find_area(&g_level, "exit", 0);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* SDL_PRINTF_FORMAT_STRING: the compiler checks level3_refuse's arguments */
#include "physics/brush3d.h"
#include "render3d/math3d.h"

/* ---- Sizes --------------------------------------------------------------- */
enum {
    LEVEL3_NAME_LEN = 32,          /* a name's bytes, '\0' included (a point, an area, a thing, a NAME value) */
    LEVEL3_TEXT_LEN = 96,          /* a text's bytes, '\0' included (a setting's, a TEXT value's) */
    LEVEL3_MAX_NUMBERS = 4,        /* numbers one key or setting takes at most */
    LEVEL3_MAX_VALUES = 8,         /* named values one thing, light or record carries at most */
    LEVEL3_MAX_LINE = 512,         /* bytes in one line of the file */
    LEVEL3_ROOM_GAPS = 16,         /* gaps cut in one room (its walls, floor and ceiling) or one 'wall' at most */
    LEVEL3_MAX_STEPS = 64,         /* steps one 'steps' line makes at most */
    LEVEL3_MAX_SETTING_WORDS = 64, /* settings a game may list */
    LEVEL3_MAX_REPEAT = 256,       /* times one 'repeat' line runs its statement at most */
    LEVEL3_MAX_DEFINES = 32,       /* groups one file may 'define' */
    LEVEL3_ERROR_SIZE = 256,       /* bytes of a mistake's message */
    LEVEL3_MAX_FILE = 4 * 1024 * 1024,   /* bytes of a level file level3_load reads at most */
};

/* Walls a 'room' builds when no 'thick' is given, metres. */
#define LEVEL3_DEFAULT_THICK 0.25f

/* ---- The game's words ---------------------------------------------------- */

/* One word of the game's and the game's own number for it (an enum of the
 * game's: a material, a value of a key). Arrays of these are usually
 * 'static const' tables; the strings are only read during a call. */
typedef struct Level3Word {
    const char *word;   /* letters, digits and _ . - ; at most LEVEL3_NAME_LEN - 1 of them */
    int         id;     /* what the reader writes where the word was used */
} Level3Word;

/* What stands after a key (or a setting's name) in the file. */
typedef enum Level3KeyKind {
    LEVEL3_NUMBERS,   /* 'min' to 'max' decimals:            size 2.5 3 0.2   or   size 0.8 */
    LEVEL3_WORD,      /* one word of the key's own list:      lock red */
    LEVEL3_NAME,      /* a name of the level's, kept as text: needs power_cell */
    LEVEL3_TEXT,      /* one "quoted text":                   label "POWER CELL" */
    LEVEL3_FLAG,      /* nothing: the word alone says it:     optional */
} Level3KeyKind;

/* A word that is followed by a value: a key of a thing, a light or a
 * record, a record's field, or a setting. Written with the LEVEL3_KEY_...
 * macros below, which fill the members a kind has no use for. */
typedef struct Level3Key {
    const char       *word;
    int               id;           /* the game's number for it */
    Level3KeyKind     kind;
    int               min, max;     /* LEVEL3_NUMBERS: the least and the most numbers, 1 .. LEVEL3_MAX_NUMBERS */
    const Level3Word *words;        /* LEVEL3_WORD: BORROWED, the words this key takes, each with its number ... */
    int               word_count;   /* ... and how many */
} Level3Key;

/* One row of a Level3Key table. 'list' of LEVEL3_KEY_WORD is an ARRAY of
 * Level3Word (not a pointer): sizeof counts its rows here. */
#define LEVEL3_KEY_NUMBERS(word, id, min, max) { (word), (id), LEVEL3_NUMBERS, (min), (max), NULL, 0 }
#define LEVEL3_KEY_WORD(word, id, list)        { (word), (id), LEVEL3_WORD, 0, 0, (list), (int)(sizeof(list) / sizeof((list)[0])) }
#define LEVEL3_KEY_NAME(word, id)              { (word), (id), LEVEL3_NAME, 0, 0, NULL, 0 }
#define LEVEL3_KEY_TEXT(word, id)              { (word), (id), LEVEL3_TEXT, 0, 0, NULL, 0 }
#define LEVEL3_KEY_FLAG(word, id)              { (word), (id), LEVEL3_FLAG, 0, 0, NULL, 0 }

/* A kind of thing: the first word of its line. 'keys' are the keys ONLY
 * this kind takes (NULL, 0: none); they are looked at before the shared
 * ones (Level3Words.keys), so two kinds may give one word different lists:
 * a weapon's 'kind' is a weapon, a barrel's 'kind' a barrel. */
typedef struct Level3Kind {
    const char      *word;
    int              id;
    const Level3Key *keys;   /* BORROWED */
    int              key_count;
} Level3Kind;

/* A kind of RECORD: a line that is not at a place. After its word stand
 * its 'fields', every one, in the table's order (no word before them);
 * then its 'keys', each with its word, in any order:
 *     objective lift use lift_terminal  after cell  "POWER THE LIFT"
 * (fields: a NAME, a WORD, a NAME; keys: 'after' a NAME, and a TEXT). */
typedef struct Level3RecordKind {
    const char      *word;
    int              id;
    const Level3Key *fields;   /* BORROWED; their 'word' is only used in messages */
    int              field_count;
    const Level3Key *keys;     /* BORROWED */
    int              key_count;
} Level3RecordKind;

struct Level3;
struct Level3Error;

/* The game's own check of a level that read well, called before anything
 * of the caller's is replaced. 'level' is the level to be, whole (every
 * lookup below works on it). False refuses it: say why with
 * level3_refuse(err, line, ...), the line from the record at fault. */
typedef bool (*Level3CheckFn)(const struct Level3 *level, struct Level3Error *err, void *user);

/* All of a game's words for its levels. A table a game has no use for is
 * NULL with a count of 0. The struct only borrows the tables. */
typedef struct Level3Words {
    const Level3Word       *materials;   /* after 'mat', 'walls', 'floor', 'ceil', 'trim', 'roof', 'top', 'bottom', 'north' ... */
    int                     material_count;
    const Level3Kind       *kinds;       /* a thing's line starts with one of these (never a statement of the reader's) */
    int                     kind_count;
    const Level3Key        *keys;        /* the named values every kind of thing takes */
    int                     key_count;
    const Level3Key        *light_keys;  /* the named values a 'light' or a 'spot' takes beside the reader's own */
    int                     light_key_count;
    const Level3RecordKind *records;     /* lines without a place */
    int                     record_count;
    const Level3Key        *settings;    /* the names 'set' takes; at most LEVEL3_MAX_SETTING_WORDS */
    int                     setting_count;
    Level3CheckFn           check;       /* or NULL: no check of the game's own */
    void                   *check_user;  /* handed to 'check' as it is */
} Level3Words;

/* ---- What a level holds -------------------------------------------------- */

/* The materials of brush i, beside it (Level3.surfaces[i]): its sides (also
 * Brush3.material), and its faces looking up and down when a line gave
 * 'top' or 'bottom' (else the same as the sides; a room's ceiling with a
 * 'roof' has it as its top). A drawing picks one by a face's normal
 * (level3_surface_material). 'line' is the line of the file that made the
 * brush, for a game's own messages. */
typedef struct Level3Surface {
    int side, top, bottom;
    int line;
} Level3Surface;

/* One named value: 'size 2.5 3 0.2' is key SIZE, kind LEVEL3_NUMBERS,
 * count 3; 'lock red' is count 1 with red's number in v[0] and "red" in
 * 'text'; 'needs power_cell' and 'label "POWER CELL"' have count 0 and the
 * name or the text in 'text'; a flag has count 0 and "". */
typedef struct Level3Value {
    int           key;                     /* the Level3Key's id */
    Level3KeyKind kind;
    int           count;                   /* how many of v[] were given */
    float         v[LEVEL3_MAX_NUMBERS];
    char          text[LEVEL3_TEXT_LEN];   /* a copy: the word, the name or the text */
} Level3Value;

/* One thing standing in the level: what the game makes a walker, a pickup,
 * a door or a prop from. The reader knows nothing about any kind. */
typedef struct Level3Thing {
    int         kind;                          /* the Level3Kind's id of its line's first word */
    Vec3        pos;                           /* where (the origin added) */
    float       yaw;                           /* the way it faces, RADIANS (the file says degrees) */
    char        name[LEVEL3_NAME_LEN];         /* from 'name <word>'; "" without one */
    Level3Value values[LEVEL3_MAX_VALUES];     /* its named values, in the line's order */
    int         value_count;
    int         line;                          /* its line in the file */
} Level3Thing;

/* A light: a point light, or a spot with a cone. Plain numbers: the game
 * turns it into the lit pass's Depth3Lamp (colour times strength). The
 * name and the values are the game's (a lamp a switch lights, a flicker). */
typedef struct Level3Light {
    Vec3        pos;
    float       r, g, b;        /* its colour, 0..1 and above (white when not given) */
    float       radius;         /* metres it reaches */
    float       strength;       /* multiplies the colour (1 when not given) */
    bool        spot;           /* true: a cone along 'dir' */
    Vec3        dir;            /* a spot's axis, length 1 (straight down when not given) */
    float       cone_inner;     /* a spot: RADIANS from the axis at full strength ... */
    float       cone_outer;     /* ... and where it has fallen to nothing */
    char        name[LEVEL3_NAME_LEN];       /* from 'name <word>'; "" without one */
    Level3Value values[LEVEL3_MAX_VALUES];   /* the game's light_keys given on its line */
    int         value_count;
    int         line;
} Level3Light;

/* A line without a place (an objective, a link): its fields first, in the
 * record kind's order, then the keys its line gave. */
typedef struct Level3Record {
    int         kind;                          /* the Level3RecordKind's id */
    Level3Value values[LEVEL3_MAX_VALUES];
    int         value_count;
    int         line;
} Level3Record;

/* A named place: a mission's marker, a route's corner, a camera. */
typedef struct Level3Point {
    char  name[LEVEL3_NAME_LEN];
    Vec3  pos;
    float yaw;            /* radians; 0 when not given */
    int   line;
} Level3Point;

/* A named box: a trigger, a mission area, the exit. Several may share a name. */
typedef struct Level3Area {
    char name[LEVEL3_NAME_LEN];
    Vec3 lo, hi;          /* sorted: lo below hi on every axis */
    int  line;
} Level3Area;

/* One 'set' line: a level-wide value the game reads (fog, the sun, a title). */
typedef struct Level3Setting {
    int           id;                       /* the Level3Key's id */
    Level3KeyKind kind;
    int           count;                    /* numbers given (1 for a word: its number); 0 for a name or a text */
    float         v[LEVEL3_MAX_NUMBERS];
    char          text[LEVEL3_TEXT_LEN];    /* the word, the name or the text; "" for numbers */
    int           line;
} Level3Setting;

/* A level: the caller's arrays (BORROWED: each pointer with how many
 * records it has room for), and what the reader put in them. Zero it, set
 * the pointers and the '_max' fields once, then read into it as often as
 * the file changes. An array a game has no use for may be NULL with a max
 * of 0 (its statements are then counted as dropped); 'surfaces' may be NULL
 * whatever brush_max is.
 *
 * '_count' is how many records were written; '_dropped' how many more the
 * file held than fitted (should be 0: make the array larger). */
typedef struct Level3 {
    Brush3        *brushes;      /* brush_max of them */
    Level3Surface *surfaces;     /* brush_max of them, beside the brushes; or NULL */
    int            brush_max, brush_count, brush_dropped;
    Level3Thing   *things;
    int            thing_max, thing_count, thing_dropped;
    Level3Light   *lights;
    int            light_max, light_count, light_dropped;
    Level3Point   *points;
    int            point_max, point_count, point_dropped;
    Level3Area    *areas;
    int            area_max, area_count, area_dropped;
    Level3Setting *settings;
    int            setting_max, setting_count, setting_dropped;
    Level3Record  *records;      /* in the file's order, whatever their kinds */
    int            record_max, record_count, record_dropped;
    bool           has_spawn;    /* the file had a 'spawn' line */
    Vec3           spawn;        /* the player's feet */
    float          spawn_yaw;    /* radians */
} Level3;

/* The first mistake found: its line (from 1; 0 for a mistake in the game's
 * tables, in the Level3's arrays, or a file that cannot be read) and the
 * message, which already says the line ("line 12: unknown material 'x'";
 * level3_load puts the file's name before it). */
typedef struct Level3Error {
    int  line;
    char message[LEVEL3_ERROR_SIZE];
} Level3Error;

/* ---- Reading ------------------------------------------------------------- */

/* Reads the level in 'text' (a '\0'-ended string, only read) into '*out',
 * whose pointers and '_max' fields the caller has set. True: the counts,
 * the dropped counts and the spawn are replaced and the arrays filled.
 * False: '*err' (may be NULL) holds the first mistake and '*out' and its
 * arrays are untouched. A text with no statement in it is a mistake (an
 * editor that empties a file before writing it must not empty the level).
 * With a 'words->check' the level is first read into memory of the reader's
 * own (SDL_malloc, freed before the call returns), shown to the check, and
 * copied into the caller's arrays only if the check passes. */
bool level3_parse(Level3 *out, const char *text, const Level3Words *words, Level3Error *err);

/* The same from the file at 'path' (borrowed). A file that is missing,
 * cannot be read or is larger than LEVEL3_MAX_FILE is a mistake with line
 * 0; a mistake's message starts with the file's name. */
bool level3_load(Level3 *out, const char *path, const Level3Words *words, Level3Error *err);

/* For a Level3CheckFn: writes the mistake "line <line>: <reason>" into
 * '*err' (the reason in printf's form; line 0: the reason alone) and
 * returns false, so a check can write
 *     return level3_refuse(err, t->line, "no item is named '%s'", name);
 * level3_load then puts the file's name before it, as for its own. */
bool level3_refuse(Level3Error *err, int line, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(3);

/* Empties a level: every count and dropped count 0, no spawn. The pointers
 * and the '_max' fields stay. */
void level3_clear(Level3 *l);

/* How many records of every kind did not fit (the sum of the '_dropped'). */
int level3_dropped(const Level3 *l);

/* ---- Looking things up --------------------------------------------------- */

/* The index of the first point named 'name' at or after index 'from' (0
 * for the first; the one found + 1 for the next of the same name), or -1. */
int level3_find_point(const Level3 *l, const char *name, int from);

/* The same for the named boxes ... */
int level3_find_area(const Level3 *l, const char *name, int from);

/* ... and for the things given a 'name' ("" finds nothing: it is what
 * a thing without a name has). */
int level3_find_thing(const Level3 *l, const char *name, int from);

/* The same for the lights given a 'name'. */
int level3_find_light(const Level3 *l, const char *name, int from);

/* The index of the first record of the kind 'kind' (the game's number) at
 * or after index 'from', or -1: every objective in the file's order is
 *     for (int i = level3_find_record(l, REC_OBJECTIVE, 0); i >= 0; i = level3_find_record(l, REC_OBJECTIVE, i + 1)) */
int level3_find_record(const Level3 *l, int kind, int from);

/* True if 'p' is inside the area, its faces included. */
bool level3_area_contains(const Level3Area *a, Vec3 p);

/* The 'set' line of the setting with the game's number 'id', or NULL when
 * the file has none. The pointer is into the level's own array. */
const Level3Setting *level3_setting(const Level3 *l, int id);

/* Number 'index' of that setting, or 'fallback' when the file has no such
 * line or it has fewer numbers. */
float level3_setting_number(const Level3 *l, int id, int index, float fallback);

/* The value with the key 'key' (the game's number) among 'count' values
 * (a thing's, a light's or a record's 'values' and 'value_count'), or NULL
 * when the line did not give it. The pointer is into that array. */
const Level3Value *level3_value(const Level3Value *values, int count, int key);

/* Number 'index' of that value, or 'fallback' when the line did not give
 * the key or gave fewer numbers. A LEVEL3_WORD's number is index 0. */
float level3_value_number(const Level3Value *values, int count, int key, int index, float fallback);

/* The text of that value (a name, a quoted text, a word as written), or ""
 * when the line did not give the key. Never NULL. */
const char *level3_value_text(const Level3Value *values, int count, int key);

/* The three for a thing: level3_thing_number(t, KEY_SIZE, 1, 2.0f). */
const Level3Value *level3_thing_value(const Level3Thing *t, int key);
float level3_thing_number(const Level3Thing *t, int key, int index, float fallback);
const char *level3_thing_text(const Level3Thing *t, int key);

/* The material of a face of brush 'brush' whose outward normal is 'normal':
 * the surface's 'top' for a face looking up (normal.y above 0.7), 'bottom'
 * for one looking down, else 'side'. Without a surfaces array, or for a
 * brush outside the level, the brush's own material (or 0). */
int level3_surface_material(const Level3 *l, int brush, Vec3 normal);
