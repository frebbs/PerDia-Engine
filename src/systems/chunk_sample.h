/* =============================================================================
 * systems/chunk_sample.h: made-up chunk blobs shaped like a block world's,
 * for the tests, the benchmark and the lab of the chunk store
 *
 * The chunk store (systems/chunkstore.h) keeps a blob of bytes per chunk and
 * never looks inside it: the block grid writes its own format. To test and
 * measure the store without the grid, this file makes bytes that LOOK like a
 * column of a block world, so that compression and sizes behave as they
 * will: a column of 32 sections of 16 x 16 x 16 blocks (512 blocks tall,
 * from 256 below the zero line), each section a PALETTE (the kinds of block
 * it holds) and the blocks as indices into it, packed into the fewest bits.
 * Sky sections hold one kind (a few bytes); rock with ores and caves holds
 * a handful (4 bits a block); the surface holds more, and a light array.
 *
 * THE BYTES (all little-endian; this is a made-up format, not the grid's):
 *     'S' 'C' 1                   what it is, its version
 *     32                          sections, bottom first
 *     per section:
 *       P                         kinds in its palette, 1 to 255
 *       P x u16                   the kinds
 *       if P > 1: 4096 indices, bottom layer first, each 'bits' bits
 *                 (bits = 4 up to 16 kinds, else 8), the low bits first
 *       L                         1: a light array follows (near the ground)
 *       if L: 2048 bytes of sky light, 2048 of block light (4 bits a block)
 *
 * A pure function of (seed, cx, cz): the same column every time, on any
 * machine. Nothing is allocated; the caller lends the buffer.
 *
 * Example (from tests/regions_test_util.h, which the region tests share):
 *     static inline size_t want_blob(int cx, int cz, int version)
 *     {
 *         return chunk_sample_blob(TEST_SEED, cx, cz, version, g_want, sizeof g_want);
 *     }
 * ============================================================================= */
#pragma once

#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

enum {
    CHUNK_SAMPLE_SECTIONS = 32,     /* 512 blocks tall */
    /* The most one column can take: every section with a full palette, 8-bit
     * indices and its light (a column never comes near it). */
    CHUNK_SAMPLE_MAX = 4 + CHUNK_SAMPLE_SECTIONS * (1 + 255 * 2 + 4096 + 1 + 4096),
};

/* Writes the made-up column (cx, cz) of the world 'seed' into 'out' ('cap'
 * bytes) and returns its length, or 0 if it did not fit. 'edits' changes
 * that many blocks near the surface (0: the column as generated), so a test
 * can rewrite a chunk with another blob of about the same size; the larger
 * 'edits' is, the more sections get a bigger palette. */
size_t chunk_sample_blob(Uint64 seed, int cx, int cz, int edits, Uint8 *out, size_t cap);
