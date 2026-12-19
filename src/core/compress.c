/* =============================================================================
 * core/compress.c: the methods of core/compress.h
 *
 * LZ4 is compiled in core/lz4_impl.c (vendored code, built apart so the
 * engine's warnings stay on here); this file sees only its declarations.
 * The state handed in is reset by LZ4_compress_fast_extState itself.
 * ============================================================================= */
#include "core/compress.h"

#include <SDL3/SDL_stdinc.h>
#include "third_party/lz4.h"

/* The lent table must be big enough for LZ4's: checked when this compiles. */
_Static_assert(COMPRESS_STATE_BYTES >= LZ4_STREAM_MINSIZE, "CompressState is smaller than LZ4's table");
_Static_assert(COMPRESS_INPUT_MAX <= LZ4_MAX_INPUT_SIZE, "COMPRESS_INPUT_MAX is above LZ4's limit");

/* LZ4's speed setting: 1 is its default (the best packing of the fast
 * mode); larger trades size for speed. The made-up columns packed 4.35
 * times at 1 and 4.21 at 8 for about the same speed, so 1. */
enum { LZ4_ACCELERATION = 1 };

size_t compress_bound(size_t len)
{
    if (len > (size_t)COMPRESS_INPUT_MAX) return 0;
    return (size_t)LZ4_COMPRESSBOUND((int)len);
}

/* Stores 'len' bytes as they are. */
static size_t store(const void *src, size_t len, void *dst, size_t cap, CompressMethod *used)
{
    if (len > cap) return 0;
    if (len > 0) SDL_memcpy(dst, src, len);
    *used = COMPRESS_STORED;
    return len;
}

size_t compress_pack(CompressMethod want, CompressState *state, const void *src, size_t len,
                     void *dst, size_t cap, CompressMethod *used)
{
    *used = COMPRESS_STORED;
    if (len > (size_t)COMPRESS_INPUT_MAX) return 0;
    if (want == COMPRESS_STORED || len == 0) return store(src, len, dst, cap, used);
    if (want != COMPRESS_LZ4 || state == NULL) return 0;
    /* LZ4 takes ints; both lengths fit (COMPRESS_INPUT_MAX, and a 'cap'
     * above INT_MAX is told as INT_MAX: more room than it can use). */
    const int room = cap > (size_t)SDL_MAX_SINT32 ? SDL_MAX_SINT32 : (int)cap;
    const int n = LZ4_compress_fast_extState(state->bytes, (const char *)src, (char *)dst, (int)len, room, LZ4_ACCELERATION);
    if (n > 0 && (size_t)n < len) {
        *used = COMPRESS_LZ4;
        return (size_t)n;
    }
    /* No smaller (or no room for the packed form): stored is never worse. */
    return store(src, len, dst, cap, used);
}

bool compress_unpack(int method, const void *src, size_t len, void *dst, size_t raw_len)
{
    if (raw_len > (size_t)COMPRESS_INPUT_MAX || len > (size_t)SDL_MAX_SINT32) return false;
    if (method == COMPRESS_STORED) {
        if (len != raw_len) return false;
        if (len > 0) SDL_memcpy(dst, src, len);
        return true;
    }
    if (method != COMPRESS_LZ4) return false;
    if (raw_len == 0) return len == 0;
    /* The safe decoder: it stops at 'raw_len' bytes written and 'len' read,
     * and says how many it wrote (negative: damaged). */
    const int n = LZ4_decompress_safe((const char *)src, (char *)dst, (int)len, (int)raw_len);
    return n >= 0 && (size_t)n == raw_len;
}

const char *compress_method_name(int method)
{
    switch (method) {
    case COMPRESS_STORED: return "stored";
    case COMPRESS_LZ4:    return "lz4";
    default:              return "unknown";
    }
}
