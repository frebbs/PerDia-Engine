/* =============================================================================
 * core/png_write.c: writing a picture as a PNG file (see png_write.h)
 *
 * The file, in the order it is written:
 *     signature   137 'P' 'N' 'G' 13 10 26 10
 *     IHDR        width, height, 8 bits, colour type 2 (RGB; 6, RGBA, with
 *                 PNG_RGBA_ALPHA), 0, 0, 0
 *     IDAT        the zlib header (0x78 0x01)
 *     IDAT ...    one stored deflate block each: rows of filter byte 0 + RGB (or RGBA)
 *     IDAT        the Adler-32 of every row byte
 *     IEND
 * A decoder joins the IDATs' bytes into one zlib stream, so where the stream
 * is cut between chunks does not matter.
 * ============================================================================= */

#include "core/png_write.h"

#include <SDL3/SDL_filesystem.h>

/* The CRC-32 four bits at a time: a table of 16 instead of the usual 256, so
 * it can be a 'const' array written out here rather than one filled at the
 * first call (which two threads could race to fill). Each entry is the CRC
 * of one 4-bit value with the polynomial 0xEDB88320 (zip's, zlib's, PNG's). */
static const Uint32 CRC_NIBBLE[16] = {
    0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
    0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
};

Uint32 png_crc32(Uint32 crc, const void *bytes, size_t size)
{
    const Uint8 *b = bytes;   /* 'const void *' converts to any const pointer in C: no cast needed */
    crc = ~crc;               /* the CRC is kept inverted between bytes, as the standard defines it */
    for (size_t i = 0; i < size; i++) {
        crc ^= b[i];
        crc = (crc >> 4) ^ CRC_NIBBLE[crc & 15u];   /* the low four bits ... */
        crc = (crc >> 4) ^ CRC_NIBBLE[crc & 15u];   /* ... and the high four */
    }
    return ~crc;
}

Uint32 png_adler32(Uint32 adler, const void *bytes, size_t size)
{
    enum { ADLER_MOD = 65521 };   /* the largest prime below 65536 */
    const Uint8 *b = bytes;
    Uint32 a = adler & 0xFFFFu, s = adler >> 16;   /* the two running sums, packed in one Uint32 */
    for (size_t i = 0; i < size; i++) {
        a = (a + b[i]) % ADLER_MOD;
        s = (s + a) % ADLER_MOD;
    }
    return (s << 16) | a;
}

/* The bytes of one row in the zlib stream: a filter byte and 3 a pixel (4 with its alpha). */
static size_t row_bytes(int width, size_t channels)
{
    return 1u + (size_t)width * channels;
}

size_t png_file_size(int width, int height)
{
    if (width < 1 || height < 1 || width > PNG_SIZE_MAX || height > PNG_SIZE_MAX) return 0;
    const size_t raw = row_bytes(width, 3u) * (size_t)height;
    const size_t blocks = (raw + PNG_BLOCK - 1) / PNG_BLOCK;   /* rounded up: the last block may be short */
    enum { SIG = 8, CHUNK = 12, IHDR = 13, ZHEAD = 2, BLOCK_HEAD = 5, ADLER = 4 };   /* CHUNK: length + kind + CRC */
    return SIG + (CHUNK + IHDR) + (CHUNK + ZHEAD) + blocks * (CHUNK + BLOCK_HEAD) + raw + (CHUNK + ADLER) + CHUNK;
}

/* Puts 'v' into b[0..3], the most significant byte first (PNG's order). */
static void put_be32(Uint8 *b, Uint32 v)
{
    b[0] = (Uint8)(v >> 24);
    b[1] = (Uint8)(v >> 16);
    b[2] = (Uint8)(v >> 8);
    b[3] = (Uint8)v;
}

/* The writer's state for one call of png_write_io, on its stack. */
typedef struct PngOut {
    SDL_IOStream *io;                   /* BORROWED */
    bool   ok;                          /* false after the first short write: everything after is skipped */
    size_t left;                        /* row bytes not yet put into a block */
    size_t fill;                        /* row bytes in 'block' so far */
    Uint32 adler;                       /* Adler-32 of the row bytes so far */
    Uint8  block[5 + PNG_BLOCK];        /* a stored block: its 5-byte header, then its bytes */
} PngOut;

static void put(PngOut *o, const void *bytes, size_t size)
{
    if (size == 0) return;   /* IEND has no bytes (and its 'bytes' is NULL) */
    if (o->ok && SDL_WriteIO(o->io, bytes, size) != size) o->ok = false;   /* fewer bytes written: a full disk */
}

/* One chunk: its length, its kind, 'size' bytes of 'data' and the CRC of
 * the kind and the data. */
static void chunk(PngOut *o, const char kind[4], const Uint8 *data, size_t size)
{
    Uint8 head[8], tail[4];
    put_be32(head, (Uint32)size);
    SDL_memcpy(head + 4, kind, 4);
    put_be32(tail, png_crc32(png_crc32(0, kind, 4), data, size));
    put(o, head, sizeof head);
    put(o, data, size);
    put(o, tail, sizeof tail);
}

/* Sends the block's bytes as one stored deflate block in one IDAT. Its
 * header: one byte (bit 0 set on the stream's LAST block; bits 1-2, the
 * block's kind, 00 = stored), then the length and its ones' complement,
 * each 16 bits, LITTLE-endian (deflate's order, not PNG's). */
static void flush_block(PngOut *o)
{
    const Uint16 len = (Uint16)o->fill;
    o->block[0] = o->left == 0 ? 1u : 0u;
    o->block[1] = (Uint8)(len & 0xFFu);
    o->block[2] = (Uint8)(len >> 8);
    o->block[3] = (Uint8)(~len & 0xFFu);
    o->block[4] = (Uint8)((Uint16)~len >> 8);
    o->adler = png_adler32(o->adler, o->block + 5, o->fill);
    chunk(o, "IDAT", o->block, 5 + o->fill);
    o->fill = 0;
}

/* One byte of row data into the block; a full block (or the last byte)
 * sends it. */
static void push(PngOut *o, Uint8 byte)
{
    o->block[5 + o->fill++] = byte;
    o->left--;
    if (o->fill == PNG_BLOCK || o->left == 0) flush_block(o);
}

bool png_write_io(SDL_IOStream *out, const void *pixels, int width, int height, size_t stride, PngOrder order)
{
    if (out == NULL || pixels == NULL || png_file_size(width, height) == 0 || stride < (size_t)width * 4u) return false;
    static const Uint8 SIGNATURE[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    const bool alpha = order == PNG_RGBA_ALPHA;
    PngOut o = { .io = out, .ok = true, .left = row_bytes(width, alpha ? 4u : 3u) * (size_t)height, .adler = 1 };
    put(&o, SIGNATURE, sizeof SIGNATURE);

    Uint8 ihdr[13] = { 0 };   /* 8 bits a channel, colour type 2 (RGB) or 6 (RGBA); compression, filter and interlace 0 */
    put_be32(ihdr, (Uint32)width);
    put_be32(ihdr + 4, (Uint32)height);
    ihdr[8] = 8;
    ihdr[9] = alpha ? 6 : 2;
    chunk(&o, "IHDR", ihdr, sizeof ihdr);
    /* The zlib header: 0x78 (deflate, a 32 KB window) and 0x01, chosen so
     * that 0x7801 is a multiple of 31, which is how a reader checks it. */
    static const Uint8 ZHEAD[2] = { 0x78, 0x01 };
    chunk(&o, "IDAT", ZHEAD, sizeof ZHEAD);

    /* Which of the four bytes is red and which blue; green is always byte 1. */
    const int red = order == PNG_BGRA ? 2 : 0, blue = 2 - red;
    const Uint8 *rows = pixels;
    for (int y = 0; y < height && o.ok; y++) {
        const Uint8 *p = rows + (size_t)y * stride;   /* this row's first pixel */
        push(&o, 0);                                   /* filter: none */
        for (int x = 0; x < width; x++, p += 4) {
            push(&o, p[red]);
            push(&o, p[1]);
            push(&o, p[blue]);
            if (alpha) push(&o, p[3]);
        }
    }
    Uint8 adler[4];
    put_be32(adler, o.adler);
    chunk(&o, "IDAT", adler, sizeof adler);
    chunk(&o, "IEND", NULL, 0);
    return o.ok;
}

bool png_write_file(const char *path, const void *pixels, int width, int height, size_t stride, PngOrder order)
{
    SDL_IOStream *out = SDL_IOFromFile(path, "wb");   /* OWNED here: closed below */
    if (out == NULL) return false;
    bool ok = png_write_io(out, pixels, width, height, stride, order);
    ok = SDL_CloseIO(out) && ok;   /* closing writes what SDL held back: it can fail like a write */
    if (!ok) (void)SDL_RemovePath(path);   /* a part-written picture is worse than none */
    return ok;
}
