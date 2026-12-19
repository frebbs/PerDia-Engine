/* =============================================================================
 * systems/worldrec.h: a World's own state saved as a binary record, written
 * from its DESCRIPTION, and read back by field NAME into a newer World
 *
 * A block world keeps its chunks in region files (systems/regions.h). What
 * is left is the World's own plain state: the player, the day, the packs,
 * the creatures. That is tens to hundreds of kilobytes, too much for a text
 * slot (systems/slots.h holds 6 KB) and too often changed in shape to be
 * written field by field by hand. A World that is DESCRIBED (core/describe.h,
 * a table of its fields by name, kind and place) is saved by this module
 * with no code of the game's: a field added to the World and its
 * description is saved from then on.
 *
 * DECIDED 2026-12-19: written from the description, as COLUMNS. Every leaf
 * of the description (a plain value: a bool, a number, a Vec3, an enum, a
 * set of bits, a text) is one column, named by its PATH from the top without
 * indices ("player.body.pos", "walkers.items.state"), with its kind, its
 * element's size and its SHAPE: the lengths of the arrays it sits in
 * ([256] for walkers.items.state; [8, 4] for a door of a room). The column's
 * values follow, every element in order (live or not: a pool's count and
 * live flags are columns of their own, and free slots cost little once
 * packed). Fields marked DESC_CACHE (made again from others) and DESC_SKIP
 * (pointers, unions) are not saved; DESC_SETUP fields are.
 *
 * THE FILE (systems/binfile.h): the head, kind "WORLDREC", format
 * WORLDREC_FORMAT, the game and its version, and as its own bytes the
 * description's key (desc_key: for a person comparing two files; it is never
 * a reason to refuse, or loading by name would be pointless); then a record
 * "COLS" (the columns: per column its path, kind, element size and shape)
 * and a record "VALS" (every column's values, packed with LZ4). All numbers
 * little-endian; a float as its 32 bits.
 *
 * LOADING INTO A NEWER (OR OLDER) WORLD, by name:
 *   - a column the World no longer has is skipped (a field removed);
 *   - a field the file does not have keeps the value the World had before
 *     the load (the game resets its World first: its defaults);
 *   - an array that grew takes the file's elements at the front;
 *   - a number whose type changed is converted when its value fits (a
 *     short that became an int; an int that became an enum; a float that
 *     became a double), and a text that grew is copied;
 * and REFUSED, with the column named, never half-loaded (the whole file is
 * checked against the World before one byte of it is changed):
 *   - a column whose kind changed family (a number that became a Vec3 or a
 *     text), whose number of array levels changed, whose array SHRANK below
 *     the file's length, or a value that does not fit its new type;
 *   - a file that is damaged, another game's, a newer format or from a newer
 *     version of the game (binfile.h's reasons).
 * An OLDER game version is read, and the version is in the report: moving
 * old meanings on (a value whose meaning changed but not its name) is the
 * game's own business after the load, the documented place for its
 * migration (not built here).
 *
 * THE TEXT SLOTS STAY AS THEY ARE (systems/slots.h): small, readable,
 * for a story's progress. This is for a World too big or too changing for
 * them. Nothing existing changes.
 *
 * Ownership: the World is the caller's: encode only reads it, decode writes
 * it only once the whole file has checked out. Both allocate their working
 * lists for the length of the call (SDL_malloc, freed before they return):
 * a save point is not a frame. Off the frame: encode into a buffer, then
 * hand it to the chunk store's disk thread (chunkstore_put_file), which
 * writes it safely with a backup.
 *
 * Example (from tests/test_worldrec.c):
 *     const size_t cap = worldrec_bound(&DESC_TOY1);
 *     ...
 *     return worldrec_encode(&DESC_TOY1, t, GAME, version, g_file, cap, &why);
 *     ...
 *     REQUIRE(worldrec_decode(&DESC_TOY2, &n, g_file, len, GAME, 3, &rep, &why) == BIN_OK);   // a newer World
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/describe.h"
#include "systems/binfile.h"

enum {
    WORLDREC_FORMAT   = 1,      /* the layout above; raised when it changes */
    WORLDREC_PATH_MAX = 160,    /* a column's path, '\0' included */
    WORLDREC_DIMS_MAX = 4,      /* array levels a column may sit in */
    WORLDREC_FILE_MAX = 64 << 20,   /* the largest record file read */
};

/* What a load did. */
typedef struct WorldRecReport {
    int    columns;        /* columns in the file */
    int    read;           /* read into the World */
    int    skipped;        /* in the file, not in the World (fields removed) */
    int    kept;           /* in the World, not in the file (fields added: they keep their values) */
    Uint32 game_version;   /* the game version that wrote the file */
    Uint64 key;            /* the description's key the file was written with */
    bool   from_backup;    /* worldrec_load: the file was damaged or missing; its backup was read */
} WorldRecReport;

/* The most bytes worldrec_encode can write for a World described by 't'. */
size_t worldrec_bound(const DescType *t);

/* Writes the World at 'obj', described by 't', as a record file into 'out'
 * ('cap' bytes: worldrec_bound). Returns its length, or 0 (the reason in
 * 'why': a path longer than WORLDREC_PATH_MAX, arrays nested deeper than
 * WORLDREC_DIMS_MAX, no room, no memory). */
size_t worldrec_encode(const DescType *t, const void *obj, const char *game, Uint32 game_version, Uint8 *out, size_t cap,
                       SaveWhy *why);

/* Reads a record file ('len' bytes) into the World at 'obj', described by
 * 't', all or nothing (see LOADING above). BIN_OK, or the reason: the
 * binfile.h refusals, or BIN_MISMATCH for a column that cannot be read into
 * this World ('why' names it). 'rep' may be NULL. */
BinStatus worldrec_decode(const DescType *t, void *obj, const Uint8 *bytes, size_t len, const char *game, Uint32 game_version,
                          WorldRecReport *rep, SaveWhy *why);

/* worldrec_encode, then the file written at 'path' safely with a backup of
 * the one before (savefs_write_whole). Waits for the disk: for a save point
 * or a tool; a running game hands the bytes to chunkstore_put_file. */
bool worldrec_save(const char *path, const DescType *t, const void *obj, const char *game, Uint32 game_version, SaveWhy *why);

/* Loads 'path' (its ".bak" when it is missing or damaged: rep->from_backup)
 * and decodes it into the World at 'obj'. */
BinStatus worldrec_load(const char *path, const DescType *t, void *obj, const char *game, Uint32 game_version,
                        WorldRecReport *rep, SaveWhy *why);
