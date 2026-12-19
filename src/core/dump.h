/* =============================================================================
 * core/dump.h: a described struct (core/describe.h) written out as text a
 * person or an agent reads, as a machine file, as a fingerprint, and the
 * difference of two dumps
 *
 * THE TEXT: one field a line, its whole PATH from the top, " = ", its value,
 * in the order of the description (the order the structs declare their
 * fields), so the same World always gives the same lines and two dumps line
 * up for a diff tool:
 *
 *     phase = PHASE_PLAYING
 *     player.body.pos = (12.5, 0, -3.25)
 *     walkers.items[7].state = WALKER3_CHASE
 *     # walkers.items: 9 live of 256
 *
 * Values: true or false; whole numbers in decimal; a float with 9
 * significant digits and a double with 17 (C's %.9g, %.17g: enough that
 * reading the text back gives the same bits, -0 and all); a Vec3 as
 * "(x, y, z)"; an enum by its name (its number when it has none); a set of
 * bits as "A|C" (0 when empty); text in double quotes with \" and \\
 * escaped. A line starting with '#' is a note for the reader: a pool's
 * live count, a part left out and why.
 *
 * WHAT IS LEFT OUT unless asked (DumpOptions): the free slots of a pool (an
 * array whose elements are counted or flagged live: core/describe.h), the
 * parts set up at the start (DESC_SETUP: a level's brushes) and the caches
 * (DESC_CACHE: a walking map's nodes). 'all' shows them all; a 'part' shows
 * one named part whole ("walkers", "walkers.items[7]", "level.brushes"),
 * free slot or not.
 *
 * THE MACHINE FILE (DUMP_JSON): one JSON object, the same paths as keys,
 * the same values as JSON values (numbers, true/false, strings for enums,
 * bits and text; a float that is not finite as the string "nan", "inf" or
 * "-inf"; a Vec3 as an array of three numbers), the same fields left out.
 *
 * THE FINGERPRINT (dump_hash): every value the dump would show by default,
 * plus the DESC_SETUP parts, folded field by field into a 64-bit FNV-1a, a
 * float by its exact bits, each live slot of a flagged pool by its index
 * too. Never a padding byte, a free slot, a cache or a pointer. Two Worlds
 * equal field by field give equal prints however their bytes were left
 * between the fields (core/players.h uses it, when the game describes its
 * World).
 *
 * THE DIFFERENCE (dump_diff): two text dumps compared path by path; each
 * changed value is one line "path: old -> new", a path in one dump only
 * "- path = old" or "+ path = new". Notes are ignored. So "what changed
 * between tick 600 and tick 1200" and "where did these two runs part" are
 * one call on two dumps.
 *
 * Ownership: nothing is kept. The text goes to a DumpOut, a function and its
 * 'user' pointer, both borrowed for the call: dump_to_buffer writes into the
 * caller's array (never past its end: 'full' says it was cut short),
 * dump_to_file into an open SDL file. Only dump_diff allocates (its index of
 * paths, freed before it returns); a dump and a fingerprint allocate nothing.
 * Nothing here is ever called by a World's rules: a dump only reads.
 *
 * Example (from tests/test_describe.c and core/world_open.c):
 *     DumpBuffer b = { text, cap, 0, false };
 *     const int n = dump_write(&DESC_TOY, toy, o, f, dump_to_buffer(&b));
 *     ...
 *     const int differences = dump_diff(a, b, (DumpOut){ stdout_write, NULL });
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_iostream.h>   /* SDL_IOStream: a file to write to */
#include "core/describe.h"

/* Where text goes: write(user, text, len) is called with pieces of it
 * ('text' is not 0-terminated; 'len' bytes). */
typedef struct DumpOut {
    void (*write)(void *user, const char *text, size_t len);
    void *user;
} DumpOut;

/* A caller's array to write into: 'text' (BORROWED, 'cap' bytes) is kept
 * 0-terminated; 'len' bytes are written so far; 'full' is set when a piece
 * did not fit (the text then ends where the array did). */
typedef struct DumpBuffer {
    char  *text;
    size_t cap;
    size_t len;
    bool   full;
} DumpBuffer;

/* A DumpOut into 'b' (BORROWED: it must outlive the writing). */
DumpOut dump_to_buffer(DumpBuffer *b);

/* A DumpOut into the open file 'io' (BORROWED; the caller closes it). */
DumpOut dump_to_file(SDL_IOStream *io);

/* Writes printf-style text to 'out' (at most 1024 bytes a call). */
void dump_printf(DumpOut out, SDL_PRINTF_FORMAT_STRING const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);

/* What a dump shows. Zeroed: the whole struct, live slots only, no setup or
 * cache parts. */
typedef struct DumpOptions {
    const char *part;   /* a path: only that part, whole ("walkers.items[7]"); NULL or "": everything */
    bool        all;    /* free slots, DESC_SETUP and DESC_CACHE parts too (and a line for each DESC_SKIP) */
} DumpOptions;

/* The form of a dump. */
typedef enum DumpFormat {
    DUMP_TEXT,   /* "path = value" lines (see above) */
    DUMP_JSON,   /* one JSON object, path to value */
} DumpFormat;

/* Writes the struct at 'obj', described by 't', to 'out' in 'format', as
 * 'o' says (NULL: the defaults). Returns the number of values written: 0
 * when 'o->part' names nothing in it. Only reads 'obj'. */
int dump_write(const DescType *t, const void *obj, const DumpOptions *o, DumpFormat format, DumpOut out);

/* Folds the struct at 'obj', described by 't', into the fingerprint 'h'
 * and returns the new one (start from DUMP_HASH_START, or fold it into
 * another print). See the file's comment for what it folds. Only reads. */
#define DUMP_HASH_START 0xcbf29ce484222325ull   /* FNV-1a's offset basis (a macro: an enum cannot hold 64 bits) */
Uint64 dump_hash(Uint64 h, const DescType *t, const void *obj);

/* Compares the text dumps 'a' and 'b' (0-terminated; only read) and writes
 * each difference to 'out' as one line (see above), in a's order, then the
 * paths in b only. Returns how many differences there are (0: the same
 * values), or -1 when there was no memory for the index of paths. */
int dump_diff(const char *a, const char *b, DumpOut out);
