/* =============================================================================
 * core/picture_check.c: a picture compared with an approved one (see
 * picture_check.h for what is measured and why)
 *
 * The work, for two pictures of w x h pixels:
 *   planes      each picture as three planes of floats (Y, Cb, Cr: BT.601,
 *               the same weights as JPEG), one malloc of 6 * w * h floats
 *               for both pictures, laid out plane after plane;
 *   blurred     the same six planes after a 3 x 3 box blur (another malloc),
 *               for the light and colour numbers, so a sub-pixel shift of an
 *               edge spreads into a small difference over three pixels
 *               instead of a large one at one;
 *   tiles       for each tile: the means over its pixels, and SSIM over its
 *               PICTURE_SSIM_BLOCK-pixel blocks of the blurred light. Tried
 *               on the unblurred light first: a one-pixel shift of lines
 *               finer than the reduction (text two pixels tall) moved
 *               their weight between rows and scored like a change.
 * Floats are summed in doubles: a tile is small, but the habit keeps the sum
 * exact enough on any size.
 * ============================================================================= */

#include "core/picture_check.h"
#include "core/png_write.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>

/* SSIM's two constants, from its paper: (0.01 * 255)^2 and (0.03 * 255)^2.
 * They keep the ratio steady where the light is dark and flat (where the
 * means and the spreads are near zero): without them two black tiles that
 * differ by one level would score as unlike as black and white. */
static const double SSIM_C1 = 6.5025, SSIM_C2 = 58.5225;

PictureTolerance picture_tolerance_default(void)
{
    /* Tuned: see picture_check.h and tests/test_picture_check.c. */
    return (PictureTolerance){ .structure_min = 0.70f, .light_max = 6.0f, .colour_max = 6.0f };
}

void picture_free(Picture *p)
{
    if (p == NULL) return;
    SDL_free(p->rgb);
    SDL_zero(*p);
}

bool picture_reduce(const Picture *in, int width, int height, Picture *out)
{
    picture_free(out);
    if (in == NULL || in->rgb == NULL || width < 1 || height < 1) return SDL_SetError("picture_reduce: no picture or no size");
    const int f = in->width / width;   /* the block's side: the same across and down */
    if (f < 1 || in->width != f * width || in->height != f * height) {
        return SDL_SetError("picture_reduce: %dx%d is not a whole multiple of %dx%d", in->width, in->height, width, height);
    }
    out->rgb = SDL_malloc((size_t)width * (size_t)height * 3u);
    if (out->rgb == NULL) return false;
    out->width = width;
    out->height = height;
    const unsigned n = (unsigned)(f * f), half = n / 2u;   /* 'half': rounds the mean to the nearest level */
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            unsigned sum[3] = { 0, 0, 0 };
            for (int dy = 0; dy < f; dy++) {
                const Uint8 *p = in->rgb + ((size_t)(y * f + dy) * (size_t)in->width + (size_t)(x * f)) * 3u;
                for (int dx = 0; dx < f * 3; dx++) sum[dx % 3] += p[dx];
            }
            Uint8 *o = out->rgb + ((size_t)y * (size_t)width + (size_t)x) * 3u;
            for (int c = 0; c < 3; c++) o[c] = (Uint8)((sum[c] + half) / n);
        }
    }
    return true;
}

/* The three planes (Y, Cb, Cr: each n floats, one after another) of 'p'. */
static void to_planes(const Picture *p, float *planes)
{
    const size_t n = (size_t)p->width * (size_t)p->height;
    for (size_t i = 0; i < n; i++) {
        const float r = p->rgb[i * 3u], g = p->rgb[i * 3u + 1u], b = p->rgb[i * 3u + 2u];
        const float y = 0.299f * r + 0.587f * g + 0.114f * b;
        planes[i] = y;
        planes[n + i] = 0.564f * (b - y);           /* Cb: blue against the light */
        planes[2u * n + i] = 0.713f * (r - y);      /* Cr: red against the light */
    }
}

/* A 3 x 3 box blur of one w x h plane 'in' into 'out' (not the same memory);
 * at the borders the mean is of the pixels that exist. */
static void blur3(const float *in, float *out, int w, int h)
{
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            double sum = 0.0;
            int count = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    const int sx = x + dx, sy = y + dy;
                    if (sx < 0 || sy < 0 || sx >= w || sy >= h) continue;
                    sum += in[(size_t)sy * (size_t)w + (size_t)sx];
                    count++;
                }
            }
            out[(size_t)y * (size_t)w + (size_t)x] = (float)(sum / count);
        }
    }
}

/* SSIM of the light 'a' and 'b' (planes 'w' wide) over the rectangle
 * x0..x1, y0..y1 (ends excluded). */
static double ssim_block(const float *a, const float *b, int w, int x0, int y0, int x1, int y1)
{
    double sa = 0.0, sb = 0.0, saa = 0.0, sbb = 0.0, sab = 0.0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const double va = a[(size_t)y * (size_t)w + (size_t)x], vb = b[(size_t)y * (size_t)w + (size_t)x];
            sa += va;
            sb += vb;
            saa += va * va;
            sbb += vb * vb;
            sab += va * vb;
        }
    }
    const double n = (double)(x1 - x0) * (double)(y1 - y0);
    const double ma = sa / n, mb = sb / n;
    const double va = saa / n - ma * ma, vb = sbb / n - mb * mb, cov = sab / n - ma * mb;
    return ((2.0 * ma * mb + SSIM_C1) * (2.0 * cov + SSIM_C2)) / ((ma * ma + mb * mb + SSIM_C1) * (va + vb + SSIM_C2));
}

/* The bounds of tile (col, row) of a w x h picture: x0..x1, y0..y1 (ends excluded). */
static void tile_bounds(int col, int row, int w, int h, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = col * w / PICTURE_TILES_X;
    *x1 = (col + 1) * w / PICTURE_TILES_X;
    *y0 = row * h / PICTURE_TILES_Y;
    *y1 = (row + 1) * h / PICTURE_TILES_Y;
}

/* One tile's numbers. 'blur' holds the six blurred planes (approved Y, Cb,
 * Cr, then fresh Y, Cb, Cr), each n floats. */
static PictureTile measure_tile(int col, int row, int w, int h, const float *blur, const PictureTolerance *tol)
{
    const size_t n = (size_t)w * (size_t)h;
    int x0, y0, x1, y1;
    tile_bounds(col, row, w, h, &x0, &y0, &x1, &y1);
    double light = 0.0, colour = 0.0, ssim = 0.0;
    int blocks = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const size_t i = (size_t)y * (size_t)w + (size_t)x;
            light += SDL_fabs((double)blur[i] - (double)blur[3u * n + i]);
            const double db = (double)blur[n + i] - (double)blur[4u * n + i], dr = (double)blur[2u * n + i] - (double)blur[5u * n + i];
            colour += SDL_sqrt(db * db + dr * dr);
        }
    }
    for (int by = y0; by < y1; by += PICTURE_SSIM_BLOCK) {
        for (int bx = x0; bx < x1; bx += PICTURE_SSIM_BLOCK) {
            const int ex = SDL_min(bx + PICTURE_SSIM_BLOCK, x1), ey = SDL_min(by + PICTURE_SSIM_BLOCK, y1);
            ssim += ssim_block(blur, blur + 3u * n, w, bx, by, ex, ey);
            blocks++;
        }
    }
    const double pixels = (double)(x1 - x0) * (double)(y1 - y0);
    PictureTile t = { .col = col, .row = row };
    t.structure = (float)(ssim / blocks);
    t.light = (float)(light / pixels);
    t.colour = (float)(colour / pixels);
    const float s_room = SDL_max(1.0f - tol->structure_min, 1e-6f);   /* never divide by zero */
    t.score = SDL_max((1.0f - t.structure) / s_room, SDL_max(t.light / SDL_max(tol->light_max, 1e-6f), t.colour / SDL_max(tol->colour_max, 1e-6f)));
    return t;
}

/* Puts 't' into the verdict's list of the worst, kept highest score first. */
static void keep_worst(PictureVerdict *v, PictureTile t)
{
    int at = v->worst_count;
    if (at == PICTURE_WORST_MAX) {
        if (t.score <= v->worst[PICTURE_WORST_MAX - 1].score) return;
        at = PICTURE_WORST_MAX - 1;   /* drops the lowest */
    } else {
        v->worst_count++;
    }
    while (at > 0 && v->worst[at - 1].score < t.score) {   /* insertion: move lower scores down one */
        v->worst[at] = v->worst[at - 1];
        at--;
    }
    v->worst[at] = t;
}

bool picture_compare(const Picture *approved, const Picture *fresh, const PictureTolerance *tol, PictureVerdict *out)
{
    SDL_zero(*out);
    const PictureTolerance fallback = picture_tolerance_default();
    if (tol == NULL) tol = &fallback;
    if (approved == NULL || fresh == NULL || approved->rgb == NULL || fresh->rgb == NULL) return SDL_SetError("picture_compare: no picture");
    const int w = approved->width, h = approved->height;
    if (fresh->width != w || fresh->height != h) {
        return SDL_SetError("picture_compare: the sizes differ (approved %dx%d, fresh %dx%d)", w, h, fresh->width, fresh->height);
    }
    if (w < PICTURE_TILES_X * PICTURE_MIN_SIDE || h < PICTURE_TILES_Y * PICTURE_MIN_SIDE) {
        return SDL_SetError("picture_compare: %dx%d is too small for the grid of tiles", w, h);
    }
    const size_t n = (size_t)w * (size_t)h;
    float *raw = SDL_malloc(n * 6u * sizeof *raw);    /* OWNED: freed below. sizeof *raw: the size of one float */
    float *blur = SDL_malloc(n * 6u * sizeof *blur);
    if (raw == NULL || blur == NULL) {
        SDL_free(raw);
        SDL_free(blur);
        return false;
    }
    to_planes(approved, raw);
    to_planes(fresh, raw + 3u * n);
    for (size_t p = 0; p < 6u; p++) blur3(raw + p * n, blur + p * n, w, h);
    out->same = true;
    for (int row = 0; row < PICTURE_TILES_Y; row++) {
        for (int col = 0; col < PICTURE_TILES_X; col++) {
            const PictureTile t = measure_tile(col, row, w, h, blur, tol);
            out->tile[row][col] = t;
            keep_worst(out, t);
            if (t.score > 1.0f) {
                out->changed++;
                out->same = false;
            }
        }
    }
    SDL_free(raw);
    SDL_free(blur);
    return true;
}

/* Copies picture 'p' into panel 'panel' of the RGBA strip 'strip' (rows
 * 'stride' bytes), each pixel a PICTURE_DIFF_SCALE-pixel square. */
static void put_panel(Uint8 *strip, size_t stride, int panel, const Picture *p)
{
    const int s = PICTURE_DIFF_SCALE, pw = p->width * s;
    for (int y = 0; y < p->height * s; y++) {
        for (int x = 0; x < pw; x++) {
            const Uint8 *src = p->rgb + ((size_t)(y / s) * (size_t)p->width + (size_t)(x / s)) * 3u;
            Uint8 *d = strip + (size_t)y * stride + (size_t)(panel * pw + x) * 4u;
            d[0] = src[0];
            d[1] = src[1];
            d[2] = src[2];
            d[3] = 255;
        }
    }
}

/* Outlines tile (col, row) in panel 'panel' with a red frame two pixels wide. */
static void outline_tile(Uint8 *strip, size_t stride, int panel, int w, int h, int col, int row)
{
    const int s = PICTURE_DIFF_SCALE;
    int x0, y0, x1, y1;
    tile_bounds(col, row, w, h, &x0, &y0, &x1, &y1);
    x0 *= s; x1 *= s; y0 *= s; y1 *= s;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            if (x >= x0 + 2 && x < x1 - 2 && y >= y0 + 2 && y < y1 - 2) continue;   /* inside the frame */
            Uint8 *d = strip + (size_t)y * stride + (size_t)(panel * w * s + x) * 4u;
            d[0] = 255;
            d[1] = 0;
            d[2] = 40;
        }
    }
}

/* The third panel: per pixel, the difference of light and colour, four
 * times as bright as it is (so a small one shows), grey; red inside a
 * changed tile. */
static void put_difference(Uint8 *strip, size_t stride, const Picture *a, const Picture *b, const PictureVerdict *v)
{
    const int s = PICTURE_DIFF_SCALE, w = a->width, h = a->height;
    for (int y = 0; y < h * s; y++) {
        for (int x = 0; x < w * s; x++) {
            const size_t i = ((size_t)(y / s) * (size_t)w + (size_t)(x / s)) * 3u;
            int d = 0;
            for (int c = 0; c < 3; c++) d += SDL_abs((int)a->rgb[i + (size_t)c] - (int)b->rgb[i + (size_t)c]);
            const Uint8 level = (Uint8)SDL_min(d * 4 / 3, 255);
            const PictureTile *t = &v->tile[(y / s) * PICTURE_TILES_Y / h][(x / s) * PICTURE_TILES_X / w];
            Uint8 *o = strip + (size_t)y * stride + (size_t)(2 * w * s + x) * 4u;
            o[0] = level;
            o[1] = t->score > 1.0f ? level / 3 : level;
            o[2] = t->score > 1.0f ? level / 3 : level;
            o[3] = 255;
        }
    }
}

bool picture_write_difference(const char *path, const Picture *approved, const Picture *fresh, const PictureVerdict *v)
{
    if (approved == NULL || fresh == NULL || v == NULL || approved->rgb == NULL || fresh->rgb == NULL
        || approved->width != fresh->width || approved->height != fresh->height) {
        return SDL_SetError("picture_write_difference: two pictures of one size are needed");
    }
    const int w = approved->width, h = approved->height, s = PICTURE_DIFF_SCALE;
    const size_t stride = (size_t)w * (size_t)s * 3u * 4u;   /* three panels, 4 bytes a pixel */
    Uint8 *strip = SDL_malloc(stride * (size_t)h * (size_t)s);   /* OWNED: freed below */
    if (strip == NULL) return false;
    put_panel(strip, stride, 0, approved);
    put_panel(strip, stride, 1, fresh);
    for (int row = 0; row < PICTURE_TILES_Y; row++) {
        for (int col = 0; col < PICTURE_TILES_X; col++) {
            if (v->tile[row][col].score > 1.0f) outline_tile(strip, stride, 1, w, h, col, row);
        }
    }
    put_difference(strip, stride, approved, fresh, v);
    const bool ok = png_write_file(path, strip, w * s * 3, h * s, stride, PNG_RGBA);
    SDL_free(strip);
    return ok;
}
