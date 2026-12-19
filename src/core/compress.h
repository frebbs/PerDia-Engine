/* =============================================================================
 * core/compress.h: bytes made smaller and back again, by a named method
 *
 * Saved chunks and records are compressed before they reach the disk and
 * decompressed when read. This header is the engine's one door to that, so
 * the library behind it can change without touching a caller: every record
 * written says WHICH method made it (a CompressMethod, one byte in the
 * file), and a reader asks for that method back.
 *
 *   COMPRESS_STORED  the bytes as they are (also what is written when
 *                    compressing would not make them smaller)
 *   COMPRESS_LZ4     LZ4's block format (src/third_party/lz4.c, version
 *                    1.11.1, BSD 2-clause licence: THIRD-PARTY-NOTICES.md)
 *
 * WHY LZ4 (decided 2026-12-19): chunks are written and read while the game
 * runs, so speed matters more than size. On made-up block columns
 * (systems/chunk_sample.h, about 50 KB each) LZ4 made them 4.4 times
 * smaller at about 1250 MB/s and read them back at about 3900 MB/s; zlib's
 * deflate at its fastest level made them 7.2 times smaller at 320 MB/s and
 * 740 MB/s back. A method that packs tighter can be added as another number
 * beside these two: old files keep reading.
 *
 * SAFETY. compress_unpack never writes past 'cap' and never reads past
 * 'len', whatever the bytes are (damaged or hostile): LZ4's "safe" decoder.
 * It succeeds only when the result is exactly the length the record said.
 *
 * MEMORY. Nothing is allocated. LZ4's compressor needs a table of about
 * 16 KB; the caller lends it as a CompressState (one per thread that
 * compresses: the chunk store's I/O thread keeps its own), so nothing large
 * sits on a stack. Decompression needs no state.
 *
 * Example (from src/systems/regions.c):
 *     const size_t stored = compress_pack(COMPRESS_LZ4, r->state, blob, len, h + REGION_BLOB_HEAD,
 *                                         r->scratch_cap - REGION_BLOB_HEAD, &used);
 *     ...
 *     } else if (!compress_unpack(got.method, r->scratch + REGION_BLOB_HEAD, stored, dst, got.len)) {
 *         got.status = REGION_READ_DAMAGED;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

/* How a record's bytes were packed. The numbers are written in files:
 * never renumber one, only add. */
typedef enum CompressMethod {
    COMPRESS_STORED = 0,   /* as they are */
    COMPRESS_LZ4    = 1,   /* LZ4 block format */
    COMPRESS_METHODS       /* how many there are: a byte at or above this is unknown */
} CompressMethod;

enum {
    /* The most bytes one call packs (LZ4's own limit is about 2 GB; this is
     * the engine's, which no record comes near). */
    COMPRESS_INPUT_MAX = 256 * 1024 * 1024,
    /* The bytes of a CompressState: LZ4's table at its default size (16 KB
     * and 32 bytes, LZ4_STREAM_MINSIZE); compress.c checks it at compile time. */
    COMPRESS_STATE_BYTES = 16416,
};

/* LZ4's working table, lent to compress_pack. Plain bytes, aligned for the
 * pointers LZ4 keeps in it; it holds nothing between calls (it is reset each
 * time), so one state serves any number of calls on ONE thread at a time. */
typedef struct CompressState {
    _Alignas(8) unsigned char bytes[COMPRESS_STATE_BYTES];
} CompressState;

/* The most bytes compress_pack can write for 'len' bytes in: size an output
 * buffer with it and packing never fails for want of room. (LZ4's bound:
 * len + len / 255 + 16.) 0 when 'len' is above COMPRESS_INPUT_MAX. */
size_t compress_bound(size_t len);

/* Packs 'len' bytes of 'src' into 'dst' ('cap' bytes) with method 'want'
 * and returns the bytes written, with the method used in '*used'. When the
 * packed form would not be smaller (bytes that do not compress) it stores
 * them instead: '*used' is then COMPRESS_STORED. 'state' is used by LZ4 and
 * may be NULL for COMPRESS_STORED. Returns 0 when 'cap' is too small (it
 * never is at compress_bound(len)), 'want' is unknown or 'len' is too big;
 * 0 bytes in gives 0 bytes out, stored. 'src' and 'dst' must not overlap. */
size_t compress_pack(CompressMethod want, CompressState *state, const void *src, size_t len,
                     void *dst, size_t cap, CompressMethod *used);

/* Unpacks 'len' bytes of 'src', packed by 'method', into 'dst', which must
 * become EXACTLY 'raw_len' bytes (the length the record said). False, and
 * 'dst' holding nothing useful, when the method is unknown or the bytes are
 * damaged, cut short or unpack to another length. */
bool compress_unpack(int method, const void *src, size_t len, void *dst, size_t raw_len);

/* The method's name in lower case ("stored", "lz4"), "unknown" for others. */
const char *compress_method_name(int method);
