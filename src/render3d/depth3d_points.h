/* =============================================================================
 * render3d/depth3d_points.h: POINTS OF LIGHT by the hundred thousand, drawn
 * straight from a buffer on the GPU, inside the lit 3D pass
 *
 * OPTIONAL, beside render3d/depth3d.h: a game that never calls depth3_points
 * pays nothing (no pipeline, no memory).
 *
 * WHY. Everything else the lit pass draws is listed by the CPU every frame:
 * a retained mesh's copies (render3d/depth3d_mesh.h) are 80 bytes each,
 * written, culled and copied to the GPU again, at most DEPTH3_MAX_INSTANCES
 * of them. That is right for rocks and lamps and wrong for the stars of a
 * galaxy, the grains of a simulation or a storm of sparks, where there are
 * a million of them and a COMPUTE SHADER (render/gpu_compute.h) already
 * holds them on the GPU. A POINT SET is such a buffer, borrowed: the pass
 * is told "draw points 'first' to 'first + count' of this buffer" and the
 * vertex shader reads each point from it by its number. The CPU touches
 * nothing per point, per frame.
 *
 * WHAT A POINT IS (Depth3Point, 32 bytes): a place, a radius, and the
 * light it gives off (rgb times a, HDR: above 1 blooms). It is drawn as a
 * soft round spot facing the eye, brightest in the middle, gone at its
 * radius, and its light is ADDED to what is behind it: a point never hides
 * another, so no order is needed and none is kept.
 *
 * SMALL AND FAR. A point whose radius would cover less than 'min_pixels'
 * of the screen is drawn at that size and DIMMED by the square of the
 * ratio: the light it sends to the eye stays what it was (a star too far
 * to show a disc is a fainter dot, not a missing one, and does not
 * flicker as it crosses pixels). One that would cover more than
 * 'max_pixels' is drawn at that size, no brighter: flying through a cloud
 * of points does not fill the screen with a few huge discs.
 *
 * WHERE THE BUFFER COMES FROM. depth3_points_buffer_create makes one that a
 * compute shader may write (binding it read-write: std430, two vec4 a
 * point) and the pass reads; depth3_points_upload fills one from the CPU
 * for points that never move (or move seldom). Either way it is the
 * CALLER'S: released with depth3_points_buffer_release before the pass is
 * shut down. Any storage buffer of the same layout serves
 * (gpu_compute_buffer).
 *
 * CHUNKS: A FRAME FOR EACH PIECE OF A SET. A point is a float: kept round
 * one middle, it is good to about 6e-8 of its distance from that middle,
 * and the set's offset to about 6e-8 of its distance from the eye. For a
 * galaxy 1e21 m across seen from one of its stars that is about 1.5e13 m on
 * a neighbour 1e16 m away: several pixels at 4K (tests/test_vast3d.c
 * measures 7), and it steps as the eye moves. So a set may be split into CHUNKS of 'chunk_points' points in a
 * row (the points of a chunk near one another: sorted along a curve
 * through space), each kept round its own middle, and given a TABLE of
 * 'chunk_count' offsets, one a chunk, worked out on the CPU in doubles each
 * frame (render3d/depth3d_vast.h, vast3_points_chunks: the middle minus the
 * eye, divided by the view's unit). Point k of the set (k from 0 at 'first')
 * is drawn at chunks[k / chunk_points] + scale x point; 'offset' is then not
 * used. Each point is then good to 6e-8 of its chunk's size plus 6e-8 of
 * its own chunk's distance from the eye, which is what a thing that far
 * needs: a million stars in about 1,000 chunks are steady from any star
 * (the same neighbour, its chunk's middle 5e18 m away: 0.12 pixel; smaller
 * chunks do better still, the error goes with the chunk's size).
 * The table is copied by depth3_points (the caller's may go) into one
 * storage buffer of the pass, at most DEPTH3_POINTS_MAX_CHUNKS rows a frame
 * for all the sets together, sent with the frame's other uploads; its cost
 * is 16 bytes a chunk a frame. A set with no table (chunks NULL) is drawn
 * exactly as before.
 *
 * ORDER AND DEPTH, what is guaranteed:
 *   - points are drawn in the blended sub-pass (render3d/depth3d_blend.h),
 *     after everything opaque; depth-TESTED against it (a wall hides them),
 *     never depth-written;
 *   - a set is drawn BEFORE the blended quads and the volumes, or, with
 *     'over' set, AFTER them. On purpose a set is not sorted among them:
 *     a volume that hides (its extinction) dims the sets drawn before it
 *     wherever they are, in front of it too, and never the sets drawn after;
 *   - they cast no shadow, are not lit, and the fog does not dim them.
 *
 * LINES: A SET AS STRIPS. With 'strip' set (2 or more), the same buffer
 * is drawn as LINES instead of spots: the set's points are taken in runs of
 * 'strip' (point 'first' on; 'count' a whole number of runs), and each
 * point of a run is joined to the next by a straight piece; with 'closed'
 * the last of a run is joined back to its first (an orbit, a ring). One
 * draw call for every run of the set: a few dozen orbits of a thousand
 * points each are one set. A piece is a flat band facing the eye, its two
 * ends each as wide as that end's point says, the same way a spot's size
 * is found: radius x scale x size, in pixels at that distance, kept
 * between 'min_pixels' and 'max_pixels' (half widths, as a spot's radius).
 * A radius of 0 is a line 'min_pixels' wide at any distance: a constant
 * ANGLE on the screen, which reads the same from near and from very far.
 * On purpose a line is NEVER DIMMED for being drawn wider than it is (a
 * spot is): a line is a guide to the eye, not a light that must add up
 * right. Its light (rgb x a) runs from one end's to the other's; a point
 * with no light (a <= 0) breaks the line on both sides of it. Pieces meet
 * end to end with no joint: at a bend the outer side shows a notch as wide
 * as the bend's angle times the half width (with 256 pieces round a
 * circle, under a hundredth of a pixel). A piece with one end behind the
 * eye is cut where it passes the eye's plane, so a line through the eye
 * (an orbit the camera rides on) is drawn up to it. Chunks work for strips
 * as for spots: each end reads its own chunk's offset (one chunk a run puts
 * each orbit round its own moving parent).
 *
 * COST. Six vertices a point, made by the vertex shader (no vertex buffer),
 * one draw call a set. A million points is six million vertices: under a
 * millisecond of vertex work on a desktop GPU; the pixels cost what they
 * cover (overdraw: keep far points near 'min_pixels').
 *
 * OWNERSHIP: depth3_points copies the Depth3Points (the caller's may go);
 * its buffer is BORROWED until the frame is drawn. The pass's pipeline for
 * points is OWNED by the Depth3, made by the first frame with a set,
 * released by depth3_shutdown. At most DEPTH3_MAX_POINT_SETS a frame.
 *
 * TESTS AND HEADLESS: a collecting pass (depth3_begin_collect) keeps the
 * frame's sets all the same (depth3_point_sets), a buffer of NULL included,
 * so a game's drawing is checked with no GPU.
 *
 * Example (from labs/game/lab_points.c):
 *     g_stars = depth3_points_buffer_create(d, STARS);               // once
 *     (void)depth3_points_upload(d, g_stars, STARS, stars);          // STARS x Depth3Point
 *     // ... each frame, between depth3_begin and depth3_end:
 *     const Depth3Points set = { .buffer = g_stars, .count = STARS, .brightness = 1.0f, .min_pixels = 0.8f };
 *     (void)depth3_points(d, &set);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"   /* Basis3 */

enum {
    DEPTH3_MAX_POINT_SETS = 16,        /* sets a frame; more are refused (counted in Depth3.points_dropped) */
    DEPTH3_POINT_BYTES = 32,           /* bytes a point: two vec4 */
    DEPTH3_POINTS_MAX = 64 * 1024 * 1024,   /* points a buffer may hold (2 GB of them) */
    DEPTH3_POINTS_MAX_CHUNKS = 32768,       /* chunk offsets a frame, all sets together (512 KB of table) */
};
/* What a zero 'min_pixels' and 'max_pixels' count as. */
#define DEPTH3_POINTS_MIN_PIXELS 0.75f
#define DEPTH3_POINTS_MAX_PIXELS 256.0f

/* One point as the buffer holds it (std430: two vec4, 16 bytes apart). */
typedef struct Depth3Point {
    float x, y, z;     /* its place (the set's 'offset' and 'scale' move it into the world) */
    float radius;      /* where its light is gone, in the same units (0 or less: not drawn) */
    float r, g, b;     /* the light it gives off (HDR) ... */
    float a;           /* ... times this (0: dark; a compute shader fades a point by it) */
} Depth3Point;
_Static_assert(sizeof(Depth3Point) == DEPTH3_POINT_BYTES, "engine_points3d.vert: a point is two vec4");

/* A set of points for one frame. Zero it, then set what is needed: a zero
 * brightness draws nothing. */
typedef struct Depth3Points {
    SDL_GPUBuffer *buffer;   /* BORROWED: Depth3Point after Depth3Point; NULL draws nothing */
    Uint32 first, count;     /* which points of it: 'count' from number 'first' */
    Vec3   offset;           /* a point at p is drawn at offset + scale x p ... */
    float  scale;            /* ... and its radius times scale (0 counts as 1) */
    float  brightness;       /* times every point's light */
    float  size;             /* times every point's radius (0 counts as 1) */
    float  min_pixels;       /* the smallest radius drawn, pixels (0: DEPTH3_POINTS_MIN_PIXELS); smaller points are dimmed */
    float  max_pixels;       /* the largest (0: DEPTH3_POINTS_MAX_PIXELS) */
    bool   over;             /* drawn after the blended quads and the volumes, not before */
    /* CHUNKS (above): NULL, or 'chunk_count' offsets, one for each run of
     * 'chunk_points' points from 'first' (BORROWED for the depth3_points
     * call only: copied). With them, a point is drawn at its chunk's offset
     * + scale x p, and 'offset' is not used. */
    const Vec3 *chunks;
    Uint32 chunk_count, chunk_points;
    /* LINES (above): 0 (or 1) draws every point as a spot; 2 or more joins
     * each run of 'strip' points into a line ('count' must then be a whole
     * number of runs: depth3_points refuses it otherwise). */
    Uint32 strip;
    bool   closed;           /* a run's last point joined back to its first */
} Depth3Points;

/* Adds a set to this frame (a copy, its chunk table too; its buffer is
 * borrowed until the frame is drawn). Between depth3_begin and depth3_end;
 * also on a collecting pass, which keeps the list for a test. False when it
 * was not added: outside a frame, the frame's list full, its chunks too
 * many for what is left of the frame's table or too few for its points, or
 * a set of lines whose count is not a whole number of runs (all counted in
 * d->points_dropped), or a set with no points (not counted). */
bool depth3_points(Depth3 *d, const Depth3Points *set);

/* The straight pieces a set of LINES draws: (strip - 1) a run, or 'strip'
 * a run when closed; 0 for a set of spots (strip below 2) or a count that
 * is not a whole number of runs. Pure. */
Uint32 depth3_points_segments(const Depth3Points *set);

/* Which two points of the buffer piece 's' (from 0) of a set of LINES joins:
 * '*a' and '*b' (numbers in the buffer, 'first' included), what the vertex
 * shader works out. False (both set to 0) for s at or past
 * depth3_points_segments. Pure. */
bool depth3_points_segment(const Depth3Points *set, Uint32 s, Uint32 *a, Uint32 *b);

/* This frame's sets as added (d->points_count of them), or NULL if none. A
 * chunked set's 'chunks' then points at its copy in the frame's table. */
const Depth3Points *depth3_point_sets(const Depth3 *d);

/* A buffer for 'count' points (1 to DEPTH3_POINTS_MAX) on d's device, which
 * the pass reads and a compute shader may read and write. Its contents are
 * undefined until filled. OWNED by the caller: depth3_points_buffer_release
 * before the pass is shut down. NULL (logged) on failure or with no GPU. */
SDL_GPUBuffer *depth3_points_buffer_create(Depth3 *d, Uint32 count);

/* Releases a buffer made by depth3_points_buffer_create (safe on NULL). */
void depth3_points_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer);

/* Fills the buffer's first 'count' points from 'points', copied at once on
 * a command buffer of its own (frames submitted after it see them). The
 * buffer is CYCLED: a frame still on the GPU keeps the old points, and
 * what lay beyond 'count' is undefined afterwards. False (logged) on
 * failure or with no GPU. */
bool depth3_points_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const Depth3Point *points);

/* ---- Pure pieces (the tests check them; the vertex shader mirrors them) ------ */

/* Pixels a world unit covers at one unit ahead of the eye, for a picture
 * 'width' pixels wide seen with the horizontal field of view 'fov_x'. */
float depth3_points_pixels_per_unit(Uint32 width, float fov_x);

/* The radius a point is drawn at, pixels: 'pixels' (its true one) kept
 * between 'min_pixels' and 'max_pixels'; '*dim' (out; may be NULL) gets
 * what its light is multiplied by: (pixels / min_pixels)^2 for a point
 * drawn larger than it is, else 1. */
float depth3_points_shown(float pixels, float min_pixels, float max_pixels, float *dim);
