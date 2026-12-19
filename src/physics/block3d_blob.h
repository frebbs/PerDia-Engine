/* =============================================================================
 * physics/block3d_blob.h: a block grid's column as a compact run of bytes
 *                         (a BLOB), to save, to send, and to make on a job
 *
 * A blob is a column of physics/block3d.h written out section by section, as
 * the grid packs it (a palette and indices at the fewest bits), in a fixed
 * byte order: the same cells always give the same bytes, on every machine,
 * whatever order they were made or edited in (the palette is written in
 * order of first use, at the fewest bits of the ladder). A blob read back
 * gives the column it was made from, and saving that column again gives the
 * same bytes. It is what a save file stores, one blob a column, keyed by the
 * column's position (B6: compress it, write it; the blob checks itself).
 *
 * ---- The layout, version 1 (every number little-endian) ------------------------
 *
 *     offset  bytes  what
 *          0      4  'P' 'B' '3' 'C'                (BLOCK3_BLOB_MAGIC)
 *          4      2  the layout's version: 1        (BLOCK3_BLOB_VERSION)
 *          6      2  the header's size: 40
 *          8      4  cx, signed                     the column's position
 *         12      4  cz, signed
 *         16      4  y_min, signed                  the grid's height ...
 *         20      2  sections                       ... and sections a column
 *         22      2  flags: bit 0 BLOCK3_EDITED     (no other bit may be set)
 *         24      4  the blob's whole size in bytes
 *         28      4  0
 *         32      8  a check: the column's hash (Block3Column.hash) mixed
 *                    with cx, cz, y_min, sections and flags
 *         40         the sections, bottom first, each:
 *                 1  bits: 0, 1, 2, 4, 8 or 16
 *                 1  0
 *                 2  palette entries n (1 at 0 bits; 2 .. 2^bits, the fewest
 *                    that fit, below 16 bits; 0 at 16 bits)
 *              2 n   the palette: cell values, in order of first use
 *         512 bits   the indices: 128 * bits words of 32 bits, index i at bit
 *                    i * bits (cells in block3_index order); at 16 bits the
 *                    cell values themselves
 *
 * An empty column of 32 sections is 40 + 32 * 6 = 232 bytes; a section at 2
 * bits adds 1 KB. A blob is refused (and nothing changes) when its magic,
 * sizes, flags or palette break these rules, an index points past its
 * palette, or its cells do not give the hash in its header: so a flipped
 * byte, a blob cut short, or one of another version is never loaded.
 *
 * Threads: block3_draft_pack and block3_blob_check touch only what they are
 * given and may run on a job; block3_column_save_slot reads one column (a
 * job, while it is pinned); block3_column_save (it looks the column up in the
 * table) and block3_column_load are main thread only.
 *
 * Example (from tests/test_block3d_blob.c):
 *     const size_t n = block3_column_save(g, 3, -2, blob, sizeof blob);
 *     CHECK(block3_column_unload(g, 3, -2));
 *     CHECK(block3_column_load(g, blob, n) == BLOCK3_LOADED);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"

enum {
    BLOCK3_BLOB_VERSION = 1,
    BLOCK3_BLOB_HEADER = 40,
    BLOCK3_BLOB_SECTION_MAX = 4 + 2 * 256 + 4096 * 2,   /* a section's most bytes (16 bits: 4 + 8192) */
};
#define BLOCK3_BLOB_MAGIC "PB3C"

/* The most bytes a blob of 'sections' sections can take. */
#define BLOCK3_BLOB_MAX(sections) ((size_t)BLOCK3_BLOB_HEADER + (size_t)(sections) * (size_t)BLOCK3_BLOB_SECTION_MAX)

/* What a blob says about itself (block3_blob_check). */
typedef struct Block3BlobInfo {
    Sint32 cx, cz;       /* its column's position */
    Sint32 y_min;        /* its height */
    Uint32 sections;
    Uint32 flags;        /* BLOCK3_EDITED */
    Uint32 bytes;        /* its size */
    Uint32 pages;        /* pages its sections take in a grid */
    Uint32 reserved;
    Uint64 hash;         /* its column's hash (Block3Column.hash, from its cells) */
} Block3BlobInfo;

/* Writes a draft as a blob (on a job, too): 'edited' sets BLOCK3_EDITED. The
 * blob's size, or 0 when 'cap' is too small (BLOCK3_BLOB_MAX is always enough). */
size_t block3_draft_pack(const Block3Draft *d, bool edited, Uint8 *out, size_t cap);

/* Writes loaded column (cx, cz) as a blob, its flags as the column's. The
 * size, or 0 when it is not loaded or 'cap' is too small. Main thread (it
 * reads the position table). */
size_t block3_column_save(const Block3Grid *g, Sint32 cx, Sint32 cz, Uint8 *out, size_t cap);

/* The same for column slot 'slot' (found on the main thread): safe on a job
 * while that column is pinned and not edited, as it reads nothing else. */
size_t block3_column_save_slot(const Block3Grid *g, Uint32 slot, Uint8 *out, size_t cap);

/* Checks a blob all through (its cells and their hash too) without a grid
 * (on a job, too). BLOCK3_LOADED when it is whole, with '*info' filled
 * ('info' may be NULL); BLOCK3_WRONG_VERSION or BLOCK3_BAD_BLOB if not. */
Block3Load block3_blob_check(const Uint8 *blob, size_t size, Block3BlobInfo *info);

/* Loads a column from a blob (main thread): checked first, then refused
 * unchanged if its height is not the grid's (BLOCK3_WRONG_SHAPE), its column
 * is loaded already, or the pools have no room. Stamps it and its
 * neighbours as block3_column_load_draft does. */
Block3Load block3_column_load(Block3Grid *g, const Uint8 *blob, size_t size);

/* ---- A blob checked on a job, loaded without a second look (B3) ------------------ */

/* What block3_blob_check_seen learnt about a blob on a job, so the main
 * thread's block3_column_load_seen need not read every cell again: the
 * blob's own facts, its header's check (which ties this record to those
 * bytes) and, per section, its hash, its cells that are not air and how
 * many cells use each palette entry (kept at 1 to 4 bits; a section at 8
 * bits is counted again on load, one at 16 bits needs no counts). About
 * 2.7 KB: one per blob waiting to be loaded. */
typedef struct Block3BlobSeen {
    Block3BlobInfo info;
    Uint64         check;                                /* the header's check (bytes 32 to 39) */
    Uint64         hash[BLOCK3_MAX_SECTIONS];            /* each section's hash */
    Uint16         filled[BLOCK3_MAX_SECTIONS];          /* each section's cells that are not air */
    Uint16         uses[BLOCK3_MAX_SECTIONS][16];        /* cells of each palette entry, at 1 to 4 bits */
} Block3BlobSeen;

/* block3_blob_check, keeping what a load needs in '*seen' (on a job, too). */
Block3Load block3_blob_check_seen(const Uint8 *blob, size_t size, Block3BlobSeen *seen);

/* Loads a blob that block3_blob_check_seen passed (main thread), trusting
 * that check: its sections' words are copied into pages, nothing is decoded
 * or hashed again (measured at -O2 on plain land 512 tall: about 5 us a
 * column, against about 190 us for block3_column_load). The
 * header is compared with 'seen' first (its size and check); a blob that
 * does not match it is loaded the slow way, by block3_column_load. Refused
 * as block3_column_load refuses (shape, already loaded, no room). */
Block3Load block3_column_load_seen(Block3Grid *g, const Uint8 *blob, size_t size, const Block3BlobSeen *seen);
