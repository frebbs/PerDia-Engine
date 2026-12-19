/* =============================================================================
 * tests/test_picture_check.c: pictures compared with approved ones
 * (core/picture_check.h) and the PNG reader under it (core/png_read.h)
 *
 * A made-up scene is drawn at the frames' size (960 x 540: a sky, a floor,
 * boxes of several colours with a shadow under one, a fine checker, thin
 * lines like text), reduced as the picture checks reduce a frame (to
 * PICTURE_CHECK_WIDTH x PICTURE_CHECK_HEIGHT), and compared with itself
 * drawn again with one change. What must PASS (harmless): the same picture;
 * everything moved by one pixel; noise of +-12 on every channel; the light
 * three levels brighter. What must FAIL (real): a box about a quarter of a
 * tile removed, and the worst tile is where it was; a tint; one box in the
 * wrong colour; the shadow lost; the layout moved by 15 pixels. Each
 * verdict's numbers are printed, so the margin under the tolerance shows.
 *
 * The reader: a picture written by png_write and read back is the same,
 * byte for byte, in both byte orders; refused are a file that is not a
 * PNG, a cut-off one, a chunk whose CRC is wrong, and pixels whose
 * Adler-32 is wrong. picture_reduce takes the mean of each block and
 * refuses a size that is not a whole multiple. The difference picture is
 * written and has the expected size. Files go to the working folder (the
 * build's).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/picture_check.h"
#include "core/png_read.h"
#include "core/png_write.h"

enum {
    SW = PICTURE_CHECK_WIDTH * PICTURE_CHECK_SCALE,    /* the scene's size: a frame's */
    SH = PICTURE_CHECK_HEIGHT * PICTURE_CHECK_SCALE,
};

/* What to change in the scene. All zero: the scene as approved. */
typedef struct SceneChange {
    int  dx, dy;          /* everything moved by this many pixels */
    int  noise;           /* +- this much random on every channel */
    int  brighter;        /* added to every channel */
    int  tint;            /* added to red, taken from blue */
    bool no_block;        /* the small box is gone */
    bool green_box;       /* the red box drawn green */
    bool no_shadow;       /* the shadow under the tall box is gone */
} SceneChange;

static Uint8 g_full[SW * SH * 3];   /* the scene at full size: static, too big for a stack */

static void set_px(int x, int y, int r, int g, int b)
{
    if (x < 0 || y < 0 || x >= SW || y >= SH) return;
    Uint8 *p = g_full + ((size_t)y * SW + (size_t)x) * 3u;
    p[0] = (Uint8)SDL_clamp(r, 0, 255);
    p[1] = (Uint8)SDL_clamp(g, 0, 255);
    p[2] = (Uint8)SDL_clamp(b, 0, 255);
}

static void box(const SceneChange *c, int x0, int y0, int w, int h, int r, int g, int b)
{
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) set_px(x + c->dx, y + c->dy, r, g, b);
    }
}

/* Multiplies what is already drawn in a rectangle by 'k' percent: a shadow. */
static void shade(const SceneChange *c, int x0, int y0, int w, int h, int k)
{
    for (int y = y0 + c->dy; y < y0 + c->dy + h; y++) {
        for (int x = x0 + c->dx; x < x0 + c->dx + w; x++) {
            if (x < 0 || y < 0 || x >= SW || y >= SH) continue;
            Uint8 *p = g_full + ((size_t)y * SW + (size_t)x) * 3u;
            for (int i = 0; i < 3; i++) p[i] = (Uint8)(p[i] * k / 100);
        }
    }
}

/* Draws the scene with change 'c' into g_full and gives it as a Picture
 * reduced to the checked size ('*out', owned by the caller). */
static bool scene(const SceneChange *c, Picture *out)
{
    for (int y = 0; y < SH; y++) {   /* a sky above the horizon, a floor below; the border is not moved */
        for (int x = 0; x < SW; x++) {
            if (y < 300) set_px(x, y, 40 + y / 5, 70 + y / 5, 160 - y / 8);
            else set_px(x, y, 110, 100, 85);
        }
    }
    box(c, 100, 150, 160, 200, 200, 40, 40);                       /* the red box */
    if (c->green_box) box(c, 100, 150, 160, 200, 40, 190, 50);
    box(c, 420, 80, 90, 260, 170, 170, 180);                       /* the tall box ... */
    if (!c->no_shadow) shade(c, 510, 300, 180, 60, 45);            /* ... and its shadow on the floor */
    if (!c->no_block) box(c, 785, 375, 30, 30, 20, 20, 30);        /* the small box: inside one tile (60 x 60 at this size) */
    for (int y = 400; y < 500; y++) {                              /* a fine checker of two-pixel squares */
        for (int x = 200; x < 360; x++) {
            const int on = ((x / 2) + (y / 2)) % 2;
            set_px(x + c->dx, y + c->dy, on ? 230 : 60, on ? 230 : 60, on ? 230 : 60);
        }
    }
    for (int line = 0; line < 4; line++) box(c, 600, 60 + line * 14, 220 - line * 30, 2, 250, 250, 250);   /* "text" */
    Uint32 seed = 12345u;
    for (size_t i = 0; i < sizeof g_full; i++) {   /* the changes that touch every pixel */
        int v = g_full[i] + c->brighter;
        if (i % 3u == 0) v += c->tint;
        if (i % 3u == 2) v -= c->tint;
        if (c->noise > 0) {
            seed = seed * 1664525u + 1013904223u;   /* a fixed LCG: the same noise on every run */
            v += (int)(seed >> 16) % (2 * c->noise + 1) - c->noise;
        }
        g_full[i] = (Uint8)SDL_clamp(v, 0, 255);
    }
    const Picture full = { .width = SW, .height = SH, .rgb = g_full };   /* borrowed: g_full is not freed */
    return picture_reduce(&full, PICTURE_CHECK_WIDTH, PICTURE_CHECK_HEIGHT, out);
}

/* Compares the scene with change 'c' against the approved one; prints and
 * returns the verdict. 'diff' (or NULL): where to write the difference. */
static PictureVerdict compare_with(const char *name, const SceneChange *c, const char *diff)
{
    PictureVerdict v;
    SDL_zero(v);
    Picture approved = { 0 }, fresh = { 0 };
    const SceneChange none = { 0 };
    const bool made = scene(&none, &approved) && scene(c, &fresh);
    CHECK(made);
    if (made) CHECK(picture_compare(&approved, &fresh, NULL, &v));
    const PictureTile *w = &v.worst[0];
    printf("  %-14s %s: %d changed; worst tile (%d,%d) score %.2f: structure %.3f, light %.2f, colour %.2f\n", name,
           v.same ? "same" : "DIFFERENT", v.changed, w->col, w->row, (double)w->score, (double)w->structure, (double)w->light,
           (double)w->colour);
    if (diff != NULL && made) CHECK(picture_write_difference(diff, &approved, &fresh, &v));
    picture_free(&approved);
    picture_free(&fresh);
    return v;
}

static void test_harmless(void)
{
    printf("harmless changes (must pass):\n");
    PictureVerdict v = compare_with("identical", &(SceneChange){ 0 }, NULL);
    CHECK(v.same && v.changed == 0 && v.worst[0].score == 0.0f && v.worst_count == PICTURE_WORST_MAX);
    CHECK(compare_with("moved 1 px", &(SceneChange){ .dx = 1, .dy = 1 }, NULL).same);
    CHECK(compare_with("moved -1 px", &(SceneChange){ .dx = -1 }, NULL).same);
    CHECK(compare_with("noise +-12", &(SceneChange){ .noise = 12 }, NULL).same);
    CHECK(compare_with("3 brighter", &(SceneChange){ .brighter = 3 }, NULL).same);
}

static void test_real(void)
{
    printf("real changes (must fail):\n");
    PictureVerdict v = compare_with("block removed", &(SceneChange){ .no_block = true }, "test_picture_check_block.png");
    CHECK(!v.same && v.changed >= 1 && v.changed <= 2);
    /* The small box was at 785..815, 375..405 of 960 x 540: tile column 13, row 6 (60 pixels a tile). */
    CHECK(v.worst[0].col == 13 && v.worst[0].row == 6);
    CHECK(!compare_with("tint", &(SceneChange){ .tint = 15 }, NULL).same);
    v = compare_with("green box", &(SceneChange){ .green_box = true }, "test_picture_check_colour.png");
    CHECK(!v.same && v.worst[0].colour > v.worst[0].light);   /* found by its colour */
    CHECK(!compare_with("no shadow", &(SceneChange){ .no_shadow = true }, "test_picture_check_shadow.png").same);
    CHECK(!compare_with("moved 15 px", &(SceneChange){ .dx = 15 }, "test_picture_check_moved.png").same);
}

static void test_reduce(void)
{
    Uint8 px[4 * 2 * 3];   /* 4 x 2 pixels: two 2 x 2 blocks */
    for (int i = 0; i < 4 * 2; i++) {
        px[i * 3] = (Uint8)(i % 4 < 2 ? 10 * i : 200);   /* left block red: 0, 10, 40, 50 -> mean 25 */
        px[i * 3 + 1] = 7;
        px[i * 3 + 2] = (Uint8)(i % 2);                  /* 0, 1, 0, 1 -> mean 0.5, rounded to 1 */
    }
    const Picture in = { .width = 4, .height = 2, .rgb = px };
    Picture out = { 0 };
    REQUIRE(picture_reduce(&in, 2, 1, &out));
    CHECK(out.width == 2 && out.height == 1);
    CHECK(out.rgb[0] == 25 && out.rgb[1] == 7 && out.rgb[2] == 1 && out.rgb[3] == 200);
    CHECK(!picture_reduce(&in, 3, 1, &out) && out.rgb == NULL);   /* not a whole multiple: refused, left empty */
    CHECK(!picture_reduce(&in, 2, 2, &out));                      /* not the same multiple both ways */
    picture_free(&out);
    /* Comparing refuses pictures of two sizes, or too small for the grid. */
    PictureVerdict v;
    Picture a = { 0 }, b = { 0 };
    const SceneChange none = { 0 };
    REQUIRE(scene(&none, &a));
    const Picture half = { .width = a.width / 2, .height = a.height / 2, .rgb = a.rgb };
    CHECK(!picture_compare(&a, &half, NULL, &v));
    CHECK(!picture_compare(&in, &in, NULL, &v));
    CHECK(picture_reduce(&a, a.width, a.height, &b) && same_bytes(a.rgb, b.rgb, (size_t)a.width * (size_t)a.height * 3u));
    picture_free(&a);
    picture_free(&b);
    CHECK(a.rgb == NULL && a.width == 0);
}

/* A picture written by png_write and read back, in both byte orders. */
static void test_read_back(void)
{
    enum { W = 37, H = 23 };   /* odd sizes: no row lines up with anything */
    static Uint8 rgba[W * H * 4];
    for (int i = 0; i < W * H; i++) {
        rgba[i * 4] = (Uint8)(i * 7);
        rgba[i * 4 + 1] = (Uint8)(i * 3 + 1);
        rgba[i * 4 + 2] = (Uint8)(255 - i);
        rgba[i * 4 + 3] = 0x55;
    }
    for (int order = 0; order < 2; order++) {
        REQUIRE(png_write_file("test_png_read.png", rgba, W, H, W * 4, order == 0 ? PNG_RGBA : PNG_BGRA));
        int w = 0, h = 0;
        Uint8 *rgb = png_read_file("test_png_read.png", &w, &h);   /* OWNED: freed below */
        REQUIRE(rgb != NULL);
        CHECK(w == W && h == H);
        bool same = true;
        for (int i = 0; i < W * H; i++) {
            const int r = order == 0 ? 0 : 2, b = 2 - r;   /* BGRA: the writer read blue first */
            same = same && rgb[i * 3] == rgba[i * 4 + r] && rgb[i * 3 + 1] == rgba[i * 4 + 1] && rgb[i * 3 + 2] == rgba[i * 4 + b];
        }
        CHECK(same);
        SDL_free(rgb);
    }
}

/* Reads 'bytes' (n) as a PNG: true when it was refused, as it should be. */
static bool refused(const void *bytes, size_t n)
{
    SDL_IOStream *in = SDL_IOFromConstMem(bytes, n);   /* OWNED: closed below */
    int w = 1, h = 1;
    Uint8 *rgb = png_read_io(in, &w, &h);
    SDL_CloseIO(in);
    if (rgb != NULL) SDL_free(rgb);
    else printf("  refused: %s\n", SDL_GetError());
    return rgb == NULL && w == 0 && h == 0;
}

static void test_read_refusals(void)
{
    size_t n = 0;
    Uint8 *file = SDL_LoadFile("test_png_read.png", &n);   /* OWNED: test_read_back's last picture */
    REQUIRE(file != NULL && n > 100);
    CHECK(!refused(file, n));                       /* the file as written reads */
    CHECK(refused("not a picture at all", 20));
    CHECK(refused(file, n / 2));                    /* cut off */
    /* png_write's first IDAT holds the zlib header alone (2 bytes); the
     * second holds the first stored block: its data starts after the
     * signature, IHDR (13 + 12), that first IDAT (2 + 12) and its own
     * length and kind. */
    const size_t idat_data = 8 + 25 + 14 + 8;
    REQUIRE(SDL_memcmp(file + idat_data - 4, "IDAT", 4) == 0);
    file[idat_data + 10] ^= 0x01u;                  /* a pixel's byte (past the block's 5-byte header): the CRC no longer matches */
    CHECK(refused(file, n));
    const Uint32 len = (Uint32)file[idat_data - 8] << 24 | (Uint32)file[idat_data - 7] << 16 | (Uint32)file[idat_data - 6] << 8 | file[idat_data - 5];
    REQUIRE(idat_data + len + 4 <= n);
    const Uint32 crc = png_crc32(0, file + idat_data - 4, 4u + len);   /* the CRC made right again ... */
    file[idat_data + len] = (Uint8)(crc >> 24);
    file[idat_data + len + 1] = (Uint8)(crc >> 16);
    file[idat_data + len + 2] = (Uint8)(crc >> 8);
    file[idat_data + len + 3] = (Uint8)crc;
    CHECK(refused(file, n));                        /* ... and the Adler-32 still catches the changed pixel */
    CHECK(png_read_file("no_such_file_for_png_read.png", &(int){ 0 }, &(int){ 0 }) == NULL);
    SDL_free(file);
}

static void test_difference_file(void)
{
    size_t n = 0;
    void *bytes = SDL_LoadFile("test_picture_check_block.png", &n);   /* written by test_real */
    CHECK(bytes != NULL && n == png_file_size(PICTURE_CHECK_WIDTH * PICTURE_DIFF_SCALE * 3, PICTURE_CHECK_HEIGHT * PICTURE_DIFF_SCALE));
    SDL_free(bytes);
}

int main(void)
{
    printf("test_picture_check\n");
    test_harmless();
    test_real();
    test_reduce();
    test_read_back();
    test_read_refusals();
    test_difference_file();
    return test_finish();
}
