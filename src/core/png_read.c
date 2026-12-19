/* =============================================================================
 * core/png_read.c: reading back the PNG files the engine writes (png_read.h)
 *
 * Three steps, each with its own buffer:
 *   1. the whole file in memory (SDL_LoadFile_IO), its chunks walked and
 *      checked, the IDATs' bytes joined into one zlib stream ('z');
 *   2. the stream's stored deflate blocks copied out, one after another,
 *      into the row bytes ('rows': a filter byte and 3 bytes a pixel a row),
 *      and their Adler-32 checked against the stream's last four bytes;
 *   3. the filter bytes dropped: the pixels, packed, for the caller.
 * Every failure frees what was made so far and returns NULL with a reason.
 * ============================================================================= */

#include "core/png_read.h"
#include "core/png_write.h"   /* png_crc32, png_adler32, PNG_SIZE_MAX */

static Uint32 be32(const Uint8 *b)
{
    return (Uint32)b[0] << 24 | (Uint32)b[1] << 16 | (Uint32)b[2] << 8 | (Uint32)b[3];
}

/* What the chunks said: the size, and the zlib stream joined from the IDATs. */
typedef struct PngChunks {
    int    width, height;
    Uint8 *z;        /* OWNED: SDL_free */
    size_t z_size;
} PngChunks;

/* Checks the IHDR's 13 bytes: the size, and exactly png_write's kind of PNG
 * (8 bits, colour type 2 = RGB, compression 0, filter method 0, no interlace). */
static bool read_header(const Uint8 *d, PngChunks *c)
{
    const Uint32 w = be32(d), h = be32(d + 4);
    if (w < 1 || h < 1 || w > PNG_SIZE_MAX || h > PNG_SIZE_MAX) {
        return SDL_SetError("png_read: size %ux%u is outside 1..%d", (unsigned)w, (unsigned)h, PNG_SIZE_MAX);
    }
    if (d[8] != 8 || d[9] != 2 || d[10] != 0 || d[11] != 0 || d[12] != 0) {
        return SDL_SetError("png_read: not an 8-bit RGB PNG without interlace (only png_write's kind is read)");
    }
    c->width = (int)w;
    c->height = (int)h;
    return true;
}

/* Step 1: walks the chunks of the file 'f' ('n' bytes, borrowed), checking
 * each CRC; fills 'c' (c->z is new memory on success). */
static bool read_chunks(const Uint8 *f, size_t n, PngChunks *c)
{
    static const Uint8 SIGNATURE[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (n < 8 || SDL_memcmp(f, SIGNATURE, 8) != 0) return SDL_SetError("png_read: not a PNG file");
    c->z = SDL_malloc(n);   /* the IDATs together are shorter than the file */
    if (c->z == NULL) return false;
    size_t at = 8;
    bool header = false, ended = false;
    while (!ended) {
        if (at + 12 > n) return SDL_SetError("png_read: the file ends inside a chunk");
        const Uint32 len = be32(f + at);
        if (len > n - at - 12) return SDL_SetError("png_read: a chunk runs past the end of the file");
        const Uint8 *kind = f + at + 4, *data = f + at + 8;   /* pointers into the file's bytes */
        if (be32(data + len) != png_crc32(0, kind, 4u + (size_t)len)) return SDL_SetError("png_read: a chunk's CRC does not match");
        if (SDL_memcmp(kind, "IHDR", 4) == 0) {
            if (header || len != 13) return SDL_SetError("png_read: a second IHDR, or one of the wrong length");
            if (!read_header(data, c)) return false;   /* it said why */
            header = true;
        } else if (SDL_memcmp(kind, "IDAT", 4) == 0) {
            if (!header) return SDL_SetError("png_read: pixels before the IHDR");
            SDL_memcpy(c->z + c->z_size, data, len);
            c->z_size += len;
        } else if (SDL_memcmp(kind, "IEND", 4) == 0) {
            ended = true;
        } else if ((kind[0] & 0x20u) == 0) {   /* a lower-case first letter marks a chunk a reader may skip */
            return SDL_SetError("png_read: a chunk this reader does not know (%.4s)", (const char *)kind);
        }
        at += 12u + len;
    }
    return header ? true : SDL_SetError("png_read: no IHDR");
}

/* Step 2: the zlib stream 'z' ('n' bytes) of stored blocks into 'rows',
 * which must come to exactly 'want' bytes. */
static bool read_stored(const Uint8 *z, size_t n, Uint8 *rows, size_t want)
{
    /* The zlib header: deflate (low four bits 8), a check that makes the two
     * bytes a multiple of 31, and no preset dictionary (bit 5 of the second). */
    if (n < 6 || (z[0] & 15u) != 8 || ((Uint32)z[0] << 8 | z[1]) % 31u != 0 || (z[1] & 0x20u) != 0) {
        return SDL_SetError("png_read: not a zlib stream");
    }
    size_t at = 2, out = 0;
    bool last = false;
    while (!last) {
        if (at + 5 > n) return SDL_SetError("png_read: the pixels end early");
        last = (z[at] & 1u) != 0;
        if ((z[at] & 6u) != 0) return SDL_SetError("png_read: compressed pixels (only png_write's stored blocks are read)");
        /* A stored block's header: the last-block bit and kind 00 in the
         * first byte, then its length and the length's ones' complement. */
        const size_t len = (size_t)z[at + 1] | (size_t)z[at + 2] << 8;
        const size_t nlen = (size_t)z[at + 3] | (size_t)z[at + 4] << 8;
        if ((len ^ 0xFFFFu) != nlen) return SDL_SetError("png_read: a damaged block");
        at += 5;
        if (len > n - at || len > want - out) return SDL_SetError("png_read: more pixels than the size says");
        SDL_memcpy(rows + out, z + at, len);
        at += len;
        out += len;
    }
    if (out != want) return SDL_SetError("png_read: fewer pixels than the size says");
    if (at + 4 > n || be32(z + at) != png_adler32(1, rows, out)) return SDL_SetError("png_read: the pixels' Adler-32 does not match");
    return true;
}

/* Step 3: drops each row's filter byte (which must be 0: none). 'rows' and
 * 'rgb' may not overlap. */
static bool unfilter(const Uint8 *rows, int width, int height, Uint8 *rgb)
{
    const size_t row = (size_t)width * 3u;
    for (int y = 0; y < height; y++) {
        const Uint8 *src = rows + (size_t)y * (row + 1u);
        if (src[0] != 0) return SDL_SetError("png_read: a filtered row (only png_write's filter 0 is read)");
        SDL_memcpy(rgb + (size_t)y * row, src + 1, row);
    }
    return true;
}

Uint8 *png_read_io(SDL_IOStream *in, int *width, int *height)
{
    *width = 0;
    *height = 0;
    if (in == NULL) {
        SDL_SetError("png_read: no stream");
        return NULL;
    }
    size_t n = 0;
    Uint8 *file = SDL_LoadFile_IO(in, &n, false);   /* OWNED; 'false': the caller's stream stays open */
    if (file == NULL) return NULL;
    PngChunks c = { 0 };
    Uint8 *rows = NULL, *rgb = NULL;
    bool ok = read_chunks(file, n, &c);
    if (ok) {
        const size_t row_size = (size_t)c.width * 3u;
        rows = SDL_malloc((row_size + 1u) * (size_t)c.height);
        rgb = SDL_malloc(row_size * (size_t)c.height);
        ok = rows != NULL && rgb != NULL
             && read_stored(c.z, c.z_size, rows, (row_size + 1u) * (size_t)c.height)
             && unfilter(rows, c.width, c.height, rgb);
    }
    SDL_free(file);
    SDL_free(c.z);
    SDL_free(rows);
    if (!ok) {
        SDL_free(rgb);
        return NULL;
    }
    *width = c.width;
    *height = c.height;
    return rgb;
}

Uint8 *png_read_file(const char *path, int *width, int *height)
{
    *width = 0;
    *height = 0;
    SDL_IOStream *in = SDL_IOFromFile(path, "rb");   /* OWNED: closed below */
    if (in == NULL) return NULL;
    Uint8 *rgb = png_read_io(in, width, height);
    SDL_CloseIO(in);
    return rgb;
}
