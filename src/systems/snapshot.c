/* =============================================================================
 * systems/snapshot.c: a running world kept as bytes (see snapshot.h)
 *
 * The pure half builds a set of named blocks, encodes them into a buffer and
 * decodes them back; the file half moves a buffer to and from a file.
 *
 * Reading a learner should take away from this file:
 *  - Bytes from outside are HOSTILE. Every length in the stream is checked
 *    against what is left of it BEFORE it is used, in 64-bit arithmetic so
 *    that a length near the top of the range cannot wrap round to a small
 *    one; a pointer is never moved past the end.
 *  - snap_decode runs the same walk twice. The first pass only checks (it
 *    decodes each block's data to count bytes and add up the CRC, but stores
 *    nothing); the second pass, which cannot fail any more, stores. That is
 *    how "all or nothing" is kept without a copy of the world.
 *  - Numbers in the headers are written a byte at a time (little-endian), so
 *    the headers do not depend on the machine's alignment or byte order; the
 *    blocks' own data is raw bytes, as the machine holds it.
 * ============================================================================= */

#include "systems/snapshot.h"

#include <SDL3/SDL.h>
#include "systems/kvfile.h"

/* The stream's layout. */
enum {
    HEADER_BYTES = 32,           /* magic 4, format 4, version 4, key 8, count 4, total 4, header CRC 4 */
    HEADER_CRC_AT = 28,          /* the header's own CRC covers the bytes before it */
    BLOCK_FIXED = 1 + 4 + 4 + 4 + 4, /* name length, raw size, live size, encoded length, CRC (the name itself varies) */
};
static const Uint8 MAGIC[4] = { 'P', 'D', 'S', 'N' };
static const size_t BLOCK_SIZE_MAX = (size_t)1 << 30;   /* a block of more than 1 GiB is refused */

/* ---- CRC-32 and the hash ------------------------------------------------- */

/* CRC-32 (the zip / PNG one), a nibble at a time: a table of 16 numbers
 * instead of 256 keeps it static and const. 'crc' is the running value
 * (start at 0xFFFFFFFF, finish by inverting). */
static Uint32 crc_update(Uint32 crc, const Uint8 *p, size_t n)
{
    static const Uint32 TABLE[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
    };
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        crc = (crc >> 4) ^ TABLE[crc & 15u];
        crc = (crc >> 4) ^ TABLE[crc & 15u];
    }
    return crc;
}

static Uint32 crc_of(const Uint8 *p, size_t n) { return ~crc_update(0xFFFFFFFFu, p, n); }

Uint64 snap_key_add(Uint64 key, const void *data, size_t len)
{
    const Uint8 *p = (const Uint8 *)data;   /* FNV-1a: xor a byte in, then multiply */
    for (size_t i = 0; p != NULL && i < len; i++) {
        key ^= p[i];
        key *= 0x100000001B3ull;
    }
    return key;
}

Uint64 snap_key(const void *data, size_t len)
{
    return snap_key_add(0xCBF29CE484222325ull, data, len);
}

/* ---- The set ------------------------------------------------------------- */

void snap_set_begin(SnapSet *s, int game_version, Uint64 key)
{
    SDL_memset(s, 0, sizeof *s);
    s->version = game_version < 0 ? 0 : game_version;
    s->key = key;
}

static bool name_ok(const char *name)
{
    if (name == NULL || name[0] == '\0') return false;
    size_t n = 0;
    for (; name[n] != '\0'; n++) {
        const char c = name[n];
        const bool good = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!good || n >= SNAP_NAME_LEN - 1) return false;
    }
    return true;
}

bool snap_set_add_live(SnapSet *s, const char *name, void *data, size_t size, size_t live)
{
    if (s->count < 0 || s->count >= SNAP_BLOCKS_MAX || !name_ok(name) || data == NULL || size == 0 || size > BLOCK_SIZE_MAX || live > size) return false;
    for (int i = 0; i < s->count; i++) {
        if (SDL_strcmp(s->blocks[i].name, name) == 0) return false;
    }
    SnapBlock *b = &s->blocks[s->count];
    SDL_memset(b->name, 0, sizeof b->name);
    SDL_memcpy(b->name, name, SDL_strlen(name));
    b->data = data;
    b->size = size;
    b->live = live;
    s->count++;
    return true;
}

bool snap_set_add(SnapSet *s, const char *name, void *data, size_t size)
{
    return snap_set_add_live(s, name, data, size, size);   /* the whole block is live */
}

/* The most the zero-run encoding can take for 'size' raw bytes: a zero
 * between every other byte costs 2 bytes for the zero and 1 for the other. */
static size_t encoded_bound(size_t size) { return (3 * size + 1) / 2; }

size_t snap_set_bound(const SnapSet *s)
{
    if (s->count <= 0) return 0;
    size_t total = HEADER_BYTES;
    for (int i = 0; i < s->count && i < SNAP_BLOCKS_MAX; i++) {
        total += BLOCK_FIXED + SDL_strlen(s->blocks[i].name) + encoded_bound(s->blocks[i].live);   /* only the live part is written */
    }
    return total;
}

/* ---- Writing and reading the numbers ------------------------------------- */

static void put32(Uint8 *p, Uint32 v)
{
    for (int i = 0; i < 4; i++) p[i] = (Uint8)(v >> (8 * i));
}

static void put64(Uint8 *p, Uint64 v)
{
    for (int i = 0; i < 8; i++) p[i] = (Uint8)(v >> (8 * i));
}

static Uint32 get32(const Uint8 *p)
{
    return (Uint32)p[0] | (Uint32)p[1] << 8 | (Uint32)p[2] << 16 | (Uint32)p[3] << 24;
}

static Uint64 get64(const Uint8 *p) { return (Uint64)get32(p) | (Uint64)get32(p + 4) << 32; }

/* ---- The zero-run encoding ----------------------------------------------- */

/* Encodes 'n' raw bytes into 'out' (room for 'room' bytes). Returns the bytes
 * written, or (size_t)-1 if they do not fit. A byte that is not 0 is copied;
 * a run of zeros is a 0 and the run's length, 7 bits at a time, low bits
 * first, the top bit of a byte saying "more follow". */
static size_t rle_encode(const Uint8 *src, size_t n, Uint8 *out, size_t room)
{
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        if (src[i] != 0) {
            if (o >= room) return (size_t)-1;
            out[o++] = src[i++];
            continue;
        }
        size_t run = 0;
        while (i + run < n && src[i + run] == 0) run++;
        if (o >= room) return (size_t)-1;
        out[o++] = 0;
        for (size_t v = run;;) {
            if (o >= room) return (size_t)-1;
            const Uint8 low = (Uint8)(v & 0x7Fu);
            v >>= 7;
            out[o++] = v != 0 ? (Uint8)(low | 0x80u) : low;
            if (v == 0) break;
        }
        i += run;
    }
    return o;
}

/* Decodes 'enc_len' encoded bytes that must make exactly 'raw' raw bytes.
 * The CRC of the raw bytes goes to '*crc'. 'dst' is where they are stored,
 * or NULL to only check (the first pass). False for anything not exactly
 * that: a count that would run past 'raw', a count cut short, a bad count
 * (0), bytes left over, too few. Never reads outside 'src' or writes outside
 * 'dst'[0 .. raw-1]. */
static bool rle_decode(const Uint8 *src, size_t enc_len, size_t raw, Uint8 *dst, Uint32 *crc)
{
    static const Uint8 ZEROS[64] = { 0 };
    Uint32 c = 0xFFFFFFFFu;
    size_t o = 0;   /* raw bytes made so far */
    for (size_t i = 0; i < enc_len;) {
        if (src[i] != 0) {
            if (o >= raw) return false;
            if (dst != NULL) dst[o] = src[i];
            c = crc_update(c, &src[i], 1);
            o++;
            i++;
            continue;
        }
        i++;
        Uint64 run = 0;
        int shift = 0;
        for (;; shift += 7) {
            if (i >= enc_len || shift > 28) return false;   /* cut short, or a count too long to be real */
            const Uint8 b = src[i++];
            run |= (Uint64)(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) break;
        }
        if (run == 0 || run > (Uint64)(raw - o)) return false;   /* a run of nothing, or past the end */
        if (dst != NULL) SDL_memset(dst + o, 0, (size_t)run);
        for (Uint64 left = run; left > 0;) {
            const size_t step = left < sizeof ZEROS ? (size_t)left : sizeof ZEROS;
            c = crc_update(c, ZEROS, step);
            left -= step;
        }
        o += (size_t)run;
    }
    *crc = ~c;
    return o == raw;
}

/* ---- Encoding ------------------------------------------------------------ */

size_t snap_encode(const SnapSet *s, void *out, size_t cap)
{
    if (s->count <= 0 || s->count > SNAP_BLOCKS_MAX || out == NULL || cap < HEADER_BYTES) return 0;
    Uint8 *p = (Uint8 *)out;
    SDL_memcpy(p, MAGIC, 4);
    put32(p + 4, SNAP_FORMAT);
    put32(p + 8, (Uint32)s->version);
    put64(p + 12, s->key);
    put32(p + 20, (Uint32)s->count);
    size_t at = HEADER_BYTES;   /* the total (at 24) and the header CRC are written at the end */
    for (int i = 0; i < s->count; i++) {
        const SnapBlock *b = &s->blocks[i];
        const size_t name_len = SDL_strlen(b->name);
        if (b->data == NULL || b->size == 0 || b->size > BLOCK_SIZE_MAX || b->live > b->size || cap - at < BLOCK_FIXED + name_len) return 0;
        p[at++] = (Uint8)name_len;
        SDL_memcpy(p + at, b->name, name_len);
        at += name_len;
        put32(p + at, (Uint32)b->size);
        put32(p + at + 4, (Uint32)b->live);
        Uint8 *enc_len_at = p + at + 8;
        at += 12;
        const size_t enc = rle_encode((const Uint8 *)b->data, b->live, p + at, cap - at - 4 /* the CRC after it */);
        if (enc == (size_t)-1 || cap - at < enc + 4) return 0;
        put32(enc_len_at, (Uint32)enc);
        at += enc;
        put32(p + at, crc_of((const Uint8 *)b->data, b->live));
        at += 4;
    }
    if (at > 0xFFFFFFFFu) return 0;
    put32(p + 24, (Uint32)at);
    put32(p + HEADER_CRC_AT, crc_of(p, HEADER_CRC_AT));
    return at;
}

/* ---- Decoding ------------------------------------------------------------ */

/* One block's place in the stream, as read by the walk. */
typedef struct BlockSpan {
    const Uint8 *enc;     /* its encoded data inside the stream */
    size_t       enc_len;
    size_t       live;    /* the raw bytes it makes: the block's front part */
    Uint32       crc;     /* the CRC the stream states for those bytes */
} BlockSpan;

/* Reads block 'i' at '*at' of 'bytes' ('len' bytes), checking it against the
 * set's block and the room left. SNAP_OK moves '*at' past the block. */
static SnapStatus read_block(const SnapBlock *want, const Uint8 *bytes, size_t len, size_t *at, BlockSpan *span)
{
    size_t p = *at;
    if (len - p < 1) return SNAP_DAMAGED;
    const size_t name_len = bytes[p++];
    if (name_len >= SNAP_NAME_LEN || len - p < name_len + 12) return SNAP_DAMAGED;
    const bool same_name = name_len == SDL_strlen(want->name) && SDL_memcmp(bytes + p, want->name, name_len) == 0;
    p += name_len;
    const size_t raw = get32(bytes + p);
    const size_t live = get32(bytes + p + 4);
    const size_t enc_len = get32(bytes + p + 8);
    p += 12;
    if (!same_name || raw != want->size) return SNAP_MISMATCH;   /* another layout */
    /* The stream's live size, not the set's: the pool may hold fewer now. */
    if (live > raw || len - p < 4 || enc_len > len - p - 4) return SNAP_DAMAGED;
    span->enc = bytes + p;
    span->enc_len = enc_len;
    span->live = live;
    span->crc = get32(bytes + p + enc_len);
    *at = p + enc_len + 4;
    return SNAP_OK;
}

/* The header's checks, in the order that tells the truth about what is wrong. */
static SnapStatus check_header(const SnapSet *s, const Uint8 *p, size_t len)
{
    if (len < HEADER_BYTES || SDL_memcmp(p, MAGIC, 4) != 0 || get32(p + HEADER_CRC_AT) != crc_of(p, HEADER_CRC_AT)) return SNAP_DAMAGED;
    const Uint32 format = get32(p + 4);
    if (format > SNAP_FORMAT) return SNAP_TOO_NEW;
    if (format < SNAP_FORMAT) return SNAP_MISMATCH;   /* an older layout of the bytes: another layout, not damage */
    if (get32(p + 24) != len) return SNAP_DAMAGED;    /* cut short or extended */
    if (get32(p + 8) > (Uint32)s->version) return SNAP_TOO_NEW;
    if (get64(p + 12) != s->key || get32(p + 20) != (Uint32)s->count) return SNAP_MISMATCH;
    return SNAP_OK;
}

SnapStatus snap_decode(const SnapSet *s, const void *bytes, size_t len)
{
    if (bytes == NULL || len > 0xFFFFFFFFu) return SNAP_DAMAGED;
    if (s->count <= 0 || s->count > SNAP_BLOCKS_MAX) return SNAP_MISMATCH;
    const Uint8 *p = (const Uint8 *)bytes;
    SnapStatus st = check_header(s, p, len);
    if (st != SNAP_OK) return st;

    /* Pass 1: walk everything, store nothing. */
    BlockSpan spans[SNAP_BLOCKS_MAX];
    size_t at = HEADER_BYTES;
    for (int i = 0; i < s->count; i++) {
        st = read_block(&s->blocks[i], p, len, &at, &spans[i]);
        if (st != SNAP_OK) return st;
        Uint32 crc = 0;
        if (!rle_decode(spans[i].enc, spans[i].enc_len, spans[i].live, NULL, &crc) || crc != spans[i].crc) return SNAP_DAMAGED;
    }
    if (at != len) return SNAP_DAMAGED;   /* bytes left over */

    /* Pass 2: every block is known sound, so storing cannot fail. The live
     * bytes, then zeros to the block's end (what was not live is not
     * kept: zero is the same whatever the block held before). */
    for (int i = 0; i < s->count; i++) {
        Uint32 crc = 0;
        Uint8 *dst = (Uint8 *)s->blocks[i].data;
        (void)rle_decode(spans[i].enc, spans[i].enc_len, spans[i].live, dst, &crc);
        SDL_memset(dst + spans[i].live, 0, s->blocks[i].size - spans[i].live);
    }
    return SNAP_OK;
}

/* ---- Files --------------------------------------------------------------- */

bool snap_save_file(const char *path, const void *bytes, size_t len)
{
    if (path == NULL || path[0] == '\0' || bytes == NULL) return false;
    return kv_write_file(path, (const char *)bytes, len);
}

size_t snap_load_file(const char *path, void *buf, size_t cap)
{
    SDL_PathInfo info;
    if (path == NULL || path[0] == '\0' || buf == NULL || !SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return 0;
    if (info.size == 0 || info.size > (Uint64)cap) return 0;   /* empty, or too big for the buffer: never half-read */
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (io == NULL) return 0;
    const size_t got = SDL_ReadIO(io, buf, (size_t)info.size);
    SDL_CloseIO(io);
    return got == (size_t)info.size ? got : 0;
}

bool snap_delete_file(const char *path)
{
    if (path == NULL || path[0] == '\0') return false;
    if (!SDL_GetPathInfo(path, NULL)) return true;   /* none there */
    return SDL_RemovePath(path);
}
