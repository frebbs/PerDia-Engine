/* =============================================================================
 * tests/test_png_write.c: the PNG writer (core/png_write.h)
 *
 * Pictures written to a file and read back byte by byte, with a decoder of
 * this test's own (its own CRC-32 and Adler-32, worked bit by bit, so the
 * writer's sums are not checked against themselves): the signature, the
 * chunks in order (IHDR, IDAT ..., IEND), each chunk's CRC, the IHDR's
 * fields (the size, 8 bits, RGB), the IDATs joined into a zlib stream (its
 * header, its stored blocks, the last flagged, each length beside its ones'
 * complement, the Adler-32 at the end), and every pixel, red and blue in
 * their places for both byte orders, with rows padded (a stride wider than
 * the row). A small picture fits one block; a larger one needs three. The
 * sums against known values; the file's size as png_file_size says.
 * Refused: no stream, no pixels, a size of 0 or too big, a stride too
 * short, and a stream too small for the file. The files go to the test's
 * working folder (the build's).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/png_write.h"

static const char *PATH = "test_png_write.png";

enum { PW_MAX_W = 128, PW_MAX_H = 160, PW_PAD = 8 };   /* the largest test picture; bytes of padding a row */

/* The source pixels (4 bytes each, rows PW_PAD bytes wider than needed) and
 * the decoded ones (3 bytes each, packed): static, too big for a stack. */
static Uint8 g_src[PW_MAX_H * (PW_MAX_W * 4 + PW_PAD)];
static Uint8 g_zlib[PW_MAX_H * (1 + PW_MAX_W * 3) + 4096];   /* the IDATs' bytes, joined */
static Uint8 g_rows[PW_MAX_H * (1 + PW_MAX_W * 3)];          /* the stored blocks' bytes, joined */

static Uint32 be32(const Uint8 *b)
{
    return (Uint32)b[0] << 24 | (Uint32)b[1] << 16 | (Uint32)b[2] << 8 | (Uint32)b[3];
}

/* CRC-32 one bit at a time: slow, plain, independent of the writer's table. */
static Uint32 slow_crc(Uint32 crc, const Uint8 *b, size_t n)
{
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= b[i];
        for (int k = 0; k < 8; k++) crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

static Uint32 slow_adler(const Uint8 *b, size_t n)
{
    Uint32 a = 1, s = 0;
    for (size_t i = 0; i < n; i++) {
        a = (a + b[i]) % 65521u;
        s = (s + a) % 65521u;
    }
    return s << 16 | a;
}

/* Pixel (x, y)'s four bytes: R, G, B distinct and different everywhere. */
static void fill(int w, int h, size_t stride, PngOrder order)
{
    SDL_memset(g_src, 0xEE, sizeof g_src);   /* the padding: must never be read into the picture */
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            Uint8 *p = g_src + (size_t)y * stride + (size_t)x * 4u;
            const Uint8 r = (Uint8)(x * 7 + y), g = (Uint8)(y * 3 + 100), b = (Uint8)(x ^ (y * 5));
            p[order == PNG_BGRA ? 2 : 0] = r;
            p[1] = g;
            p[order == PNG_BGRA ? 0 : 2] = b;
            p[3] = 0x55;
        }
    }
}

/* Walks the chunks of 'f' (n bytes), checking each CRC; joins the IDATs
 * into g_zlib. Returns the zlib stream's length, or 0 on a fault. */
static size_t read_chunks(const Uint8 *f, size_t n, int w, int h)
{
    static const Uint8 SIG[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (n < 8 || SDL_memcmp(f, SIG, 8) != 0) return 0;
    size_t at = 8, z = 0;
    int index = 0;
    bool ended = false;
    while (at + 12 <= n && !ended) {
        const Uint32 len = be32(f + at);
        if (at + 12 + len > n) return 0;
        const Uint8 *kind = f + at + 4, *data = f + at + 8;
        CHECK(be32(data + len) == slow_crc(0, kind, 4 + (size_t)len));   /* the CRC covers the kind and the data */
        if (index == 0) {
            CHECK(SDL_memcmp(kind, "IHDR", 4) == 0 && len == 13);
            CHECK(be32(data) == (Uint32)w && be32(data + 4) == (Uint32)h);
            CHECK(data[8] == 8 && data[9] == 2 && data[10] == 0 && data[11] == 0 && data[12] == 0);
        } else if (SDL_memcmp(kind, "IDAT", 4) == 0) {
            if (z + len > sizeof g_zlib) return 0;
            SDL_memcpy(g_zlib + z, data, len);
            z += len;
        } else {
            CHECK(SDL_memcmp(kind, "IEND", 4) == 0 && len == 0);
            ended = true;
        }
        at += 12 + len;
        index++;
    }
    CHECK(ended && at == n);   /* IEND last, nothing after it */
    return z;
}

/* Decodes the zlib stream of stored blocks into g_rows; its length, or 0. */
static size_t read_zlib(size_t z, int *blocks)
{
    if (z < 6 || g_zlib[0] != 0x78 || ((Uint32)g_zlib[0] << 8 | g_zlib[1]) % 31u != 0) return 0;
    size_t at = 2, out = 0;
    bool last = false;
    *blocks = 0;
    while (!last) {
        if (at + 5 > z) return 0;
        const Uint8 head = g_zlib[at];
        last = (head & 1u) != 0;
        CHECK((head & 6u) == 0);   /* kind 00: stored */
        const unsigned len = (unsigned)g_zlib[at + 1] | (unsigned)g_zlib[at + 2] << 8;
        const unsigned nlen = (unsigned)g_zlib[at + 3] | (unsigned)g_zlib[at + 4] << 8;
        CHECK((len ^ 0xFFFFu) == nlen);
        at += 5;
        if (at + len > z || out + len > sizeof g_rows) return 0;
        SDL_memcpy(g_rows + out, g_zlib + at, len);
        at += len;
        out += len;
        (*blocks)++;
    }
    CHECK(at + 4 == z && be32(g_zlib + at) == slow_adler(g_rows, out));   /* the Adler-32 ends the stream */
    return out;
}

/* Writes a w x h picture in 'order', reads it back and checks every pixel. */
static void check_picture(int w, int h, PngOrder order, int want_blocks)
{
    const size_t stride = (size_t)w * 4u + PW_PAD;
    fill(w, h, stride, order);
    REQUIRE(png_write_file(PATH, g_src, w, h, stride, order));
    size_t n = 0;
    Uint8 *f = SDL_LoadFile(PATH, &n);   /* OWNED: SDL_free below */
    REQUIRE(f != NULL);
    CHECK(n == png_file_size(w, h));
    const size_t z = read_chunks(f, n, w, h);
    int blocks = 0;
    const size_t raw = z > 0 ? read_zlib(z, &blocks) : 0;
    CHECK(raw == (size_t)h * (1u + (size_t)w * 3u) && blocks == want_blocks);
    int wrong = 0;
    for (int y = 0; y < h && raw > 0; y++) {
        const Uint8 *row = g_rows + (size_t)y * (1u + (size_t)w * 3u);
        if (row[0] != 0) wrong++;   /* filter: none */
        for (int x = 0; x < w; x++) {
            const Uint8 *q = row + 1 + x * 3;
            const Uint8 r = (Uint8)(x * 7 + y), g = (Uint8)(y * 3 + 100), b = (Uint8)(x ^ (y * 5));
            if (q[0] != r || q[1] != g || q[2] != b) wrong++;
        }
    }
    CHECK(wrong == 0);
    SDL_free(f);
    (void)SDL_RemovePath(PATH);
}

static void test_sums(void)
{
    CHECK(png_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(png_crc32(png_crc32(0, "1234", 4), "56789", 5) == 0xCBF43926u);   /* in pieces: the same */
    CHECK(png_adler32(1, "Wikipedia", 9) == 0x11E60398u);
    CHECK(png_adler32(png_adler32(1, "Wiki", 4), "pedia", 5) == 0x11E60398u);
    CHECK(png_crc32(0, NULL, 0) == 0 && png_adler32(1, NULL, 0) == 1);
}

static void test_pictures(void)
{
    check_picture(5, 3, PNG_BGRA, 1);      /* 48 bytes: one block */
    check_picture(5, 3, PNG_RGBA, 1);
    check_picture(1, 1, PNG_BGRA, 1);
    /* 160 rows of 385 bytes = 61600: three full blocks of 16384 and a short one */
    check_picture(PW_MAX_W, PW_MAX_H, PNG_BGRA, 4);
}

static void test_refusals(void)
{
    static const Uint8 px[16] = { 0 };
    Uint8 mem[64];
    SDL_IOStream *small = SDL_IOFromMem(mem, sizeof mem);   /* OWNED: closed below */
    REQUIRE(small != NULL);
    CHECK(!png_write_io(NULL, px, 2, 2, 8, PNG_RGBA));
    CHECK(!png_write_io(small, NULL, 2, 2, 8, PNG_RGBA));
    CHECK(!png_write_io(small, px, 0, 2, 8, PNG_RGBA) && !png_write_io(small, px, 2, 0, 8, PNG_RGBA));
    CHECK(!png_write_io(small, px, PNG_SIZE_MAX + 1, 1, 8, PNG_RGBA));
    CHECK(!png_write_io(small, px, 2, 2, 7, PNG_RGBA));     /* a row of 2 pixels needs 8 bytes */
    CHECK(png_file_size(0, 1) == 0 && png_file_size(1, PNG_SIZE_MAX + 1) == 0);
    CHECK(png_file_size(2, 2) > sizeof mem);
    CHECK(!png_write_io(small, px, 2, 2, 8, PNG_RGBA));     /* 64 bytes is too few: a short write */
    SDL_CloseIO(small);
    CHECK(!png_write_file("no_such_folder_for_png/x.png", px, 2, 2, 8, PNG_RGBA));
}

int main(void)
{
    printf("test_png_write\n");
    test_sums();
    test_pictures();
    test_refusals();
    return test_finish();
}
