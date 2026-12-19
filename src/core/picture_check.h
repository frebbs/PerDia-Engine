/* =============================================================================
 * core/picture_check.h: a picture compared with an approved one, by region
 *
 * A change to the renderer can make a picture worse in ways no number in a
 * test notices: a shadow gone, an object missing, a colour wrong, a layout
 * moved. This compares a FRESH picture with an APPROVED one and says whether
 * they still look the same, which tiles differ most, and draws the
 * difference as a picture. The picture checks (tests/picture_run.c, a
 * game's PERDIA_GAME_PICTURES) render named views and compare them so.
 *
 * WHAT COUNTS AS THE SAME. Two runs of the same build on two machines do not
 * give the same bytes: drivers round differently, edges move by a pixel,
 * dither and noise differ. So the pictures are not compared pixel by pixel:
 *   1. both are REDUCED to a small size (picture_reduce: the mean of each
 *      block of pixels; the approved pictures are kept at that size,
 *      PICTURE_CHECK_WIDTH x PICTURE_CHECK_HEIGHT), which averages away
 *      noise and turns a one-pixel shift into a fifth of one;
 *   2. each is split into LIGHT (luma, Y) and COLOUR (two chroma channels,
 *      Cb and Cr: how blue and how red, with the light taken out);
 *   3. the picture is cut into a grid of PICTURE_TILES_X x PICTURE_TILES_Y
 *      TILES, and each tile gets three numbers:
 *        structure  SSIM of the light (the structural similarity index,
 *                   Wang et al. 2004) over small blocks, averaged: 1 when
 *                   the shapes, edges and contrast are the same, lower as
 *                   they change; it barely moves for a small even change
 *                   of brightness or noise, and drops for a lost edge;
 *        light      the mean difference of light (0..255) after a 3 x 3
 *                   blur: a lost shadow, a missing object, a dimmer lamp;
 *        colour     the mean distance of colour (0..255) after the blur: a
 *                   tint, a wrong material (SSIM of the light is blind to it).
 *      Each is held to its limit in PictureTolerance; a tile's SCORE is the
 *      largest of the three as a share of its limit, and a tile with a
 *      score above 1 has CHANGED.
 * WHY by tiles: a change in one corner is not averaged away by a large
 * unchanged rest, and the report can say WHERE (column, row), which an agent
 * reading a test's output can act on without looking at the picture.
 *
 * THE DIFFERENCE PICTURE (picture_write_difference): three panels side by
 * side, each the checked size scaled up: the approved picture, the fresh
 * one with every changed tile outlined in red, and the difference itself
 * (bright where they differ). Written with core/png_write.h.
 *
 * Ownership: a Picture OWNS its pixels (SDL_malloc'd; picture_free frees
 * them and zeroes the struct). Everything else is borrowed for the call.
 * Pure CPU, deterministic (the same pictures give the same verdict on every
 * machine), no state of its own: any thread may call it.
 *
 * Example (from tests/picture_run.c):
 *     Picture fresh = { 0 }, small = { 0 };
 *     fresh.rgb = png_read_file(frame_path, &fresh.width, &fresh.height);   // OWNED by 'fresh' now
 *     if (picture_reduce(&fresh, PICTURE_CHECK_WIDTH, PICTURE_CHECK_HEIGHT, &small)
 *         && picture_compare(&approved, &small, &tol, &verdict) && !verdict.same) {
 *         picture_write_difference(diff_path, &approved, &small, &verdict);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* Sizes: the grid of tiles; the most tiles a verdict lists; the size of an
 * approved picture (frames are rendered at PICTURE_CHECK_SCALE times it and
 * reduced); the side of the SSIM blocks; the difference picture's scale. */
enum {
    PICTURE_TILES_X = 16,
    PICTURE_TILES_Y = 9,
    PICTURE_WORST_MAX = 8,
    PICTURE_CHECK_WIDTH = 192,
    PICTURE_CHECK_HEIGHT = 108,
    PICTURE_CHECK_SCALE = 5,     /* frames are 960 x 540: PERDIA_SNAP_SIZE */
    PICTURE_SSIM_BLOCK = 4,
    PICTURE_DIFF_SCALE = 3,
    PICTURE_MIN_SIDE = 4,        /* the least pixels a tile may have along a side: smaller pictures are refused */
};

/* A picture in memory: 'width' x 'height' pixels of 3 bytes (R, G, B), rows
 * packed, the top row first. 'rgb' is OWNED (SDL_malloc; picture_free). A
 * zeroed Picture is empty. */
typedef struct Picture {
    int    width, height;
    Uint8 *rgb;
} Picture;

/* The limits a tile is held to (picture_tolerance_default). */
typedef struct PictureTolerance {
    float structure_min;   /* the least mean SSIM of a tile's light, 0..1 */
    float light_max;       /* the most mean difference of light, 0..255 */
    float colour_max;      /* the most mean distance of colour, 0..255 */
} PictureTolerance;

/* One tile's numbers (see the top of this file). */
typedef struct PictureTile {
    int   col, row;        /* where: 0..PICTURE_TILES_X-1 from the left, 0..PICTURE_TILES_Y-1 from the top */
    float structure;       /* mean SSIM of the light: 1 = the same */
    float light;           /* mean difference of light, 0..255 */
    float colour;          /* mean distance of colour, 0..255 */
    float score;           /* the largest of the three as a share of its limit: above 1 = changed */
} PictureTile;

/* What picture_compare found. */
typedef struct PictureVerdict {
    bool        same;              /* no tile changed */
    int         changed;           /* how many tiles changed */
    int         worst_count;       /* entries in 'worst' (PICTURE_WORST_MAX, or fewer for a tiny grid) */
    PictureTile worst[PICTURE_WORST_MAX];   /* the highest scores, the highest first, changed or not */
    PictureTile tile[PICTURE_TILES_Y][PICTURE_TILES_X];   /* every tile, by row and column */
} PictureVerdict;

/* The limits the picture checks use. Tuned, not derived: chosen so a
 * one-pixel shift, noise of +-12 and a brightness drift of a few levels
 * pass and the unit test's removed block, tint, lost shadow and moved
 * layout fail (tests/test_picture_check.c), with room for two GPUs of the
 * same backend. */
PictureTolerance picture_tolerance_default(void);

/* Frees the picture's pixels and zeroes it (safe on a zeroed Picture). */
void picture_free(Picture *p);

/* Makes '*out' (out: any old pixels in it are freed first) 'width' x
 * 'height', each pixel the mean of the block of 'in' (borrowed) it covers.
 * 'in' must be an exact whole multiple of the size, the same multiple
 * across and down (1: a copy). False (SDL_GetError says why, '*out' left
 * empty) otherwise, or when memory runs out. */
bool picture_reduce(const Picture *in, int width, int height, Picture *out);

/* Compares 'fresh' with 'approved' (both borrowed, the same size, at least
 * PICTURE_TILES_X * PICTURE_MIN_SIDE x PICTURE_TILES_Y * PICTURE_MIN_SIDE)
 * under 'tol' (borrowed; NULL: picture_tolerance_default) and fills
 * '*out'. False (SDL_GetError says why) when the sizes differ or are too
 * small, or memory runs out; '*out' is then zeroed. */
bool picture_compare(const Picture *approved, const Picture *fresh, const PictureTolerance *tol, PictureVerdict *out);

/* Writes the difference picture of a compare (see the top of this file) as
 * a PNG at 'path': the two pictures (borrowed, the same size as compared)
 * and the verdict that compare gave ('v', borrowed). False when the sizes
 * differ or the file cannot be written in full. */
bool picture_write_difference(const char *path, const Picture *approved, const Picture *fresh, const PictureVerdict *v);
