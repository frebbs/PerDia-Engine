/* =============================================================================
 * core/describe.h: a struct described once, by name and type, so that a
 * World can be read, dumped, compared and fingerprinted field by field
 *
 * C cannot list a struct's fields at run time. So each struct that should be
 * laid open gets a DESCRIPTION: a table, written once beside the code, of its
 * fields by name, with where each one lies (offsetof), how big it is
 * (sizeof), and what kind of value it holds. Everything else is made from
 * that table, for any struct, by code that knows no game:
 *
 *   core/dump.h  a DUMP as text ("walkers.items[7].state = WALKER3_CHASE",
 *                one field a line, in a stable order), the same as a machine
 *                file (JSON), a FINGERPRINT (a hash made field by field:
 *                never the padding, never a pointer), and the DIFFERENCE of
 *                two dumps: the fields that changed
 *
 * WRITING A DESCRIPTION. One line a field, in the order the struct declares
 * them, then DESC_TYPE round the table:
 *
 *     static const DescField PICKUP3_FIELDS[] = {
 *         DESC_FIELD(Pickup3, active),        // bool, int, Uint64, float, Vec3 ...
 *         DESC_FIELD(Pickup3, kind),
 *         ...
 *     };
 *     const DescType desc_pickup3 = DESC_TYPE(Pickup3, PICKUP3_FIELDS);
 *
 * The macros CHECK AT COMPILE TIME what they can: DESC_FIELD picks the kind
 * from the field's own type (_Generic, C11: a selection by type made by the
 * compiler), and a field of a type it has no kind for (a struct, a pointer)
 * does not compile; DESC_STRUCT names the field's struct type and does not
 * compile when the field is of another; DESC_ENUM checks the field is as big
 * as an int. What they cannot check, desc_check does at run time (a test
 * calls it): the fields in order, none overlapping, and NO BYTES LEFT OVER
 * but the padding the compiler must put between them. So a field added to
 * the struct and not to its table is found, unless it is small enough to
 * hide in padding that was already there (a bool after a bool before an int);
 * tools/check_describe.py (ctest engine.describe_names) compares the names with
 * the struct's own and finds those too.
 *
 * KINDS OF FIELD (one line each, the struct's type first):
 *   DESC_FIELD(S, f)                  one value of a plain type (DescKind)
 *   DESC_ARRAY(S, f)                  an array of them, every element
 *   DESC_ARRAY_COUNTED(S, f, n)       ... its first S.n elements are live
 *   DESC_ENUM(S, f, names)            an enum, printed by its names (DescNames)
 *   DESC_FLAGS(S, f, names)           a set of bits, printed by their names
 *   DESC_TEXT(S, f)                   a char array holding a string
 *   DESC_STRUCT(S, f, T, desc)        a nested struct of type T, described by 'desc'
 *   DESC_STRUCTS(S, f, T, desc)       an array of them, every element
 *   DESC_STRUCTS_COUNTED(S, f, T, desc, n)        a POOL filled from the front (S.n live)
 *   DESC_SLOTS(S, f, T, desc, flag)               a POOL of slots, live where T.flag is true
 *   DESC_SLOTS_COUNTED(S, f, T, desc, n, flag)    both: the first S.n, of those the ones flagged
 *   DESC_SKIP(S, f, why)              not read at all: a pointer, a union, bytes with no meaning
 * and any of them with a last argument of flags in the _F forms
 * (DESC_FIELD_F(S, f, DESC_SETUP)):
 *   DESC_SETUP  set up at the start and not expected to change (a level's
 *               brushes, a kind's numbers): hashed, but dumped only when asked
 *   DESC_CACHE  made again from other fields (a walking map built from the
 *               level, a search's working rows): neither hashed nor dumped
 *               unless asked by name
 *
 * POINTERS, UNIONS, PADDING. A World holds no pointer (core/snapshot.h's
 * rule), and a description never reads through one: a pointer field is a
 * DESC_SKIP (its bytes are an address, which differs between runs). A union
 * is a DESC_SKIP too, or one of its members described as DESC_FIELD where the
 * game knows which is live. Padding is never read: the dump, the hash and
 * the difference all go field by field, so two equal Worlds give the same
 * print however their padding was left (desc_fill_padding scribbles on it,
 * for the test that shows this).
 *
 * Ownership: descriptions are static const data, made at compile time and
 * never changed; a DescType only points at other static tables. Nothing here
 * allocates. The code that reads a struct through a description only reads.
 *
 * Example (from src/systems/describe3d.c):
 *     static const DescField PICKUP3_FIELDS[] = {
 *         DESC_FIELD(Pickup3, active),
 *         DESC_FIELD(Pickup3, kind),
 *         DESC_FIELD(Pickup3, amount),
 *         DESC_FIELD(Pickup3, pos),
 *         DESC_FIELD(Pickup3, respawn_time),
 *         DESC_FIELD(Pickup3, wait),
 *         DESC_FIELD(Pickup3, phase),
 *     };
 *     const DescType desc_pickup3 = DESC_TYPE(Pickup3, PICKUP3_FIELDS);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>            /* offsetof, size_t */
#include <SDL3/SDL_stdinc.h>   /* Uint64, Sint64 */
#include "render3d/math3d.h"   /* Vec3: a kind of its own (core, despite the folder) */

/* What a field holds (DescField.kind). */
typedef enum DescKind {
    DESC_BOOL,     /* true or false */
    DESC_INT,      /* a signed whole number of 1, 2, 4 or 8 bytes */
    DESC_UINT,     /* an unsigned one */
    DESC_FLOAT,    /* a float, printed so that it reads back to the same bits */
    DESC_DOUBLE,
    DESC_VEC3,     /* three floats (render3d/math3d.h) */
    DESC_ENUM,     /* an int printed by its name (DescField.names) */
    DESC_FLAGS,    /* bits printed by their names ("A|C"), or in hexadecimal with no names */
    DESC_TEXT,     /* a char array holding a string (up to its first 0) */
    DESC_STRUCT,   /* a nested struct (DescField.type) */
    DESC_SKIP,     /* not read: a pointer, a union, bytes with no meaning (DescField.note says why) */
} DescKind;

/* Field flags (DescField.flags). The first two are a description's
 * choice; the rest are set by the macros. */
enum {
    DESC_SETUP    = 1,    /* set up at the start: hashed, dumped only when asked (see above) */
    DESC_CACHE    = 2,    /* made from other fields: neither hashed nor dumped unless asked */
    DESC_COUNTED  = 4,    /* an array whose first 'count_at' elements are live */
    DESC_FLAGGED  = 8,    /* an array of structs, live where the element's bool at 'flag_at' is true */
};

/* The names of an enum's values (DESC_ENUM) or of a set's bits (DESC_FLAGS):
 * a table, value i named names[i], or a function of the game's that names
 * any value (event_type_name), or both (the table is asked first). A value
 * with no name is printed as its number. */
typedef struct DescNames {
    const char *const *names;          /* names[0 .. count - 1]; NULL: none */
    int                count;
    const char *(*name_of)(int value); /* NULL: none; may answer NULL for a value it does not know */
} DescNames;

/* A names table from a static array of strings. */
#define DESC_NAMES(array) { (array), (int)(sizeof(array) / sizeof((array)[0])), NULL }

struct DescType;

/* One field of a description. Made by the DESC_ macros; read-only. */
typedef struct DescField {
    const char             *name;      /* the field's name in the struct */
    DescKind                kind;
    int                     flags;     /* DESC_SETUP, DESC_CACHE, DESC_COUNTED, DESC_FLAGGED */
    size_t                  offset;    /* bytes from the struct's start (offsetof) */
    size_t                  size;      /* ONE element's bytes */
    size_t                  count;     /* elements: 1 for a single value, the length of an array */
    size_t                  align;     /* one element's alignment (bytes), for desc_check */
    size_t                  count_at;  /* DESC_COUNTED: offset in THIS struct of the int that counts the live elements */
    size_t                  flag_at;   /* DESC_FLAGGED: offset in the ELEMENT of the bool that says it is live */
    const struct DescType  *type;      /* DESC_STRUCT: the element's description */
    const DescNames        *names;     /* DESC_ENUM, DESC_FLAGS: its names (NULL: numbers) */
    const char             *note;      /* DESC_SKIP: why it is not read */
} DescField;

/* A struct's description: its name, size, alignment and fields. */
typedef struct DescType {
    const char      *name;     /* the C type's name, "Walker3" */
    size_t           size;     /* sizeof the struct */
    size_t           align;    /* its alignment (_Alignof) */
    const DescField *fields;   /* in the order the struct declares them */
    int              count;
} DescType;

/* ---- The macros that write a description (see the file's comment) ---------------- */

/* The member 'f' of a struct 'S', as an expression the compiler only looks
 * at (in sizeof and _Generic, which never evaluate it): no S is made. */
#define DESC_M(S, f) (((S *)0)->f)

/* 0, and a compile error when 'cond' is false: an array of -1 chars cannot
 * exist. A constant expression, so it can sit inside a static table. */
#define DESC_CHECK(cond) (0 * sizeof(char[(cond) ? 1 : -1]))

/* The kind of a plain value, chosen by its type at compile time. A type not
 * listed (a struct other than Vec3, a pointer) has no match: a compile error,
 * which is the point. An enum is one of the integer types to the compiler:
 * DESC_FIELD prints it as a number, DESC_ENUM by its names. */
#define DESC_KIND_OF(x) _Generic((x),                                                           \
    bool: DESC_BOOL, char: DESC_INT, signed char: DESC_INT, short: DESC_INT, int: DESC_INT,     \
    long: DESC_INT, long long: DESC_INT, unsigned char: DESC_UINT, unsigned short: DESC_UINT,   \
    unsigned int: DESC_UINT, unsigned long: DESC_UINT, unsigned long long: DESC_UINT,           \
    float: DESC_FLOAT, double: DESC_DOUBLE, Vec3: DESC_VEC3)

/* A plain value's alignment: its size for a number (true of every machine
 * the engine builds for), a float's for a Vec3. */
#define DESC_ALIGN_OF(x) (DESC_KIND_OF(x) == DESC_VEC3 ? sizeof(float) : sizeof(x))

/* 1 when 'x' is of type T (a compile error when it is not). */
#define DESC_IS(x, T) _Generic((x), T: 1)

/* The common form every macro below fills. */
#define DESC_RAW(S, f, kind_, flags_, size_, count_, align_, count_at_, flag_at_, type_, names_, note_)  \
    { .name = #f, .kind = (kind_), .flags = (flags_), .offset = offsetof(S, f), .size = (size_),         \
      .count = (count_), .align = (align_), .count_at = (count_at_), .flag_at = (flag_at_),              \
      .type = (type_), .names = (names_), .note = (note_) }

/* The offset of S's live count 'n', checked to be an int. */
#define DESC_COUNT_AT(S, n) (offsetof(S, n) + DESC_CHECK(sizeof DESC_M(S, n) == sizeof(int)))
/* The offset of T's live flag 'flag', checked to be a bool. */
#define DESC_FLAG_AT(T, flag) (offsetof(T, flag) + DESC_CHECK(DESC_IS(DESC_M(T, flag), bool)))

#define DESC_FIELD_F(S, f, fl) DESC_RAW(S, f, DESC_KIND_OF(DESC_M(S, f)), (fl), sizeof DESC_M(S, f), 1, \
                                         DESC_ALIGN_OF(DESC_M(S, f)), 0, 0, NULL, NULL, NULL)
#define DESC_FIELD(S, f) DESC_FIELD_F(S, f, 0)

#define DESC_ARRAY_F(S, f, fl) DESC_RAW(S, f, DESC_KIND_OF(DESC_M(S, f)[0]), (fl), sizeof DESC_M(S, f)[0],      \
                                         sizeof DESC_M(S, f) / sizeof DESC_M(S, f)[0],                          \
                                         DESC_ALIGN_OF(DESC_M(S, f)[0]), 0, 0, NULL, NULL, NULL)
#define DESC_ARRAY(S, f) DESC_ARRAY_F(S, f, 0)
#define DESC_ARRAY_COUNTED(S, f, n) DESC_RAW(S, f, DESC_KIND_OF(DESC_M(S, f)[0]), DESC_COUNTED, sizeof DESC_M(S, f)[0], \
                                              sizeof DESC_M(S, f) / sizeof DESC_M(S, f)[0],                              \
                                              DESC_ALIGN_OF(DESC_M(S, f)[0]), DESC_COUNT_AT(S, n), 0, NULL, NULL, NULL)

#define DESC_ENUM_F(S, f, nm, fl) DESC_RAW(S, f, DESC_ENUM, (fl), sizeof DESC_M(S, f) + DESC_CHECK(sizeof DESC_M(S, f) == sizeof(int)), \
                                            1, sizeof(int), 0, 0, NULL, (nm), NULL)
#define DESC_ENUM(S, f, nm) DESC_ENUM_F(S, f, nm, 0)
#define DESC_FLAGS(S, f, nm) DESC_RAW(S, f, DESC_FLAGS, 0, sizeof DESC_M(S, f) + DESC_CHECK(DESC_KIND_OF(DESC_M(S, f)) == DESC_UINT || \
                                                                                           DESC_KIND_OF(DESC_M(S, f)) == DESC_INT),    \
                                       1, sizeof DESC_M(S, f), 0, 0, NULL, (nm), NULL)
#define DESC_TEXT(S, f) DESC_RAW(S, f, DESC_TEXT, 0, sizeof DESC_M(S, f) + DESC_CHECK(DESC_IS(DESC_M(S, f)[0], char)), 1, 1, \
                                 0, 0, NULL, NULL, NULL)

#define DESC_STRUCT_F(S, f, T, d, fl) DESC_RAW(S, f, DESC_STRUCT, (fl), sizeof DESC_M(S, f) + DESC_CHECK(DESC_IS(DESC_M(S, f), T)), \
                                                1, _Alignof(T), 0, 0, (d), NULL, NULL)
#define DESC_STRUCT(S, f, T, d) DESC_STRUCT_F(S, f, T, d, 0)
#define DESC_STRUCTS_F(S, f, T, d, fl) DESC_RAW(S, f, DESC_STRUCT, (fl), sizeof(T) + DESC_CHECK(DESC_IS(DESC_M(S, f)[0], T)), \
                                                 sizeof DESC_M(S, f) / sizeof(T), _Alignof(T), 0, 0, (d), NULL, NULL)
#define DESC_STRUCTS(S, f, T, d) DESC_STRUCTS_F(S, f, T, d, 0)
#define DESC_STRUCTS_COUNTED_F(S, f, T, d, n, fl) DESC_RAW(S, f, DESC_STRUCT, DESC_COUNTED | (fl),                             \
                                                            sizeof(T) + DESC_CHECK(DESC_IS(DESC_M(S, f)[0], T)),                 \
                                                            sizeof DESC_M(S, f) / sizeof(T), _Alignof(T), DESC_COUNT_AT(S, n),   \
                                                            0, (d), NULL, NULL)
#define DESC_STRUCTS_COUNTED(S, f, T, d, n) DESC_STRUCTS_COUNTED_F(S, f, T, d, n, 0)
#define DESC_SLOTS(S, f, T, d, flag) DESC_RAW(S, f, DESC_STRUCT, DESC_FLAGGED, sizeof(T) + DESC_CHECK(DESC_IS(DESC_M(S, f)[0], T)), \
                                               sizeof DESC_M(S, f) / sizeof(T), _Alignof(T), 0, DESC_FLAG_AT(T, flag), (d), NULL, NULL)
#define DESC_SLOTS_COUNTED(S, f, T, d, n, flag) DESC_RAW(S, f, DESC_STRUCT, DESC_COUNTED | DESC_FLAGGED,                         \
                                                          sizeof(T) + DESC_CHECK(DESC_IS(DESC_M(S, f)[0], T)),                     \
                                                          sizeof DESC_M(S, f) / sizeof(T), _Alignof(T), DESC_COUNT_AT(S, n),       \
                                                          DESC_FLAG_AT(T, flag), (d), NULL, NULL)

/* A field not read. Its alignment is not known to the macro (no type is
 * named), so desc_check allows it any padding before it up to 8 bytes. */
#define DESC_SKIP(S, f, why) DESC_RAW(S, f, DESC_SKIP, 0, sizeof DESC_M(S, f), 1, 0, 0, 0, NULL, NULL, (why))

/* The description of struct T from its table of fields. */
#define DESC_TYPE(T, fields) { #T, sizeof(T), _Alignof(T), (fields), (int)(sizeof(fields) / sizeof((fields)[0])) }

/* ---- Questions about a description -------------------------------------------- */

/* Checks a description against its struct, and every description it names,
 * all the way down: the fields in the order of their offsets, none past the
 * struct's end, none overlapping, a live count or flag that lies inside its
 * struct, and every byte between two fields (and after the last) no more than
 * the padding the next field's alignment asks for (exactly that, for a field
 * whose alignment is known). False on the first fault, written into
 * 'why' ('size' bytes, may be NULL) with the type's and the field's names. */
bool desc_check(const DescType *t, char *why, size_t size);

/* How many elements of array field 'f' of the struct at 'base' are live:
 * its count (clamped to 0 .. f->count), or f->count when it is not counted.
 * The elements of a DESC_FLAGGED array must still be asked one by one
 * (desc_element_live). */
size_t desc_live_count(const DescField *f, const void *base);

/* True when element 'i' of array field 'f' of the struct at 'base' is live:
 * below its count, and flagged where the array is DESC_FLAGGED. */
bool desc_element_live(const DescField *f, const void *base, size_t i);

/* The field of 't' named 'name' (exactly), or NULL. */
const DescField *desc_find(const DescType *t, const char *name);

/* Writes 'byte' into every byte of the struct at 'obj' that no field of 't'
 * covers (the padding, as the description sees it), all the way down,
 * every element of every array included. For the test that two Worlds equal
 * field by field but not byte by byte dump and hash the same. Changes no
 * field. */
void desc_fill_padding(const DescType *t, void *obj, unsigned char byte);

/* A key of the description itself, all the way down: every type's name and
 * size, and every field's name, kind, flags, offset, size, count and live
 * rule (not the names of enum values). Two builds whose Worlds are described
 * alike give the same key; a field added, removed, moved or retyped gives
 * another (as a hash: almost surely). 0 for NULL. A tape keeps it
 * (input/tape_file.h): a fingerprint made with another description is not
 * compared with this one's. */
Uint64 desc_key(const DescType *t);

/* ---- The core's own types ---------------------------------------------------------- */

extern const DescType desc_rng;     /* core/rng.h: Rng */
extern const DescType desc_shake;   /* render/shake.h: Shake */

/* The names of the engine's GameMode and Difficulty values (core/game_mode.h,
 * core/difficulty.h), for a game's GameSetup: DESC_ENUM(GameSetup, mode, &desc_game_modes). */
extern const DescNames desc_game_modes;
extern const DescNames desc_difficulties;
