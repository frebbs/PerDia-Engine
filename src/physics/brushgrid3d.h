/* =============================================================================
 * physics/brushgrid3d.h: which brushes are where, so a trace tests only a few
 *
 * A level of brushes (physics/brush3d.h) may have thousands of them, and a
 * game traces many boxes a tick (the player, every monster's moves and
 * looks). Testing every brush each time is slow. A BRUSH GRID lays squares
 * over the level seen from above; each square lists the brushes over it.
 * A trace gathers the brushes listed in the squares its move covers into a
 * SET (one bit per brush: a brush listed in several squares is still tested
 * once) and tests those, in brush order, as a loop over all of them would:
 * the same results, only quicker.
 *
 *   - Built once the brushes stand (brushgrid3_build). Brushes added after
 *     it are in no list, so every gather includes them: a level is always
 *     traced right, indexed or not, only slower.
 *   - A brush over very many squares (the ground, a mountain) is WIDE:
 *     listed once and in every set.
 *   - The grid covers at most 256 m round where most brushes are (the
 *     median of their middles, so scenery far off does not stretch it);
 *     beyond it the edge squares hold what is out there.
 *   - Heights are not looked at: a square lists every brush above or below.
 *
 * Fixed arrays, no allocation: a BrushGrid3 is about 274 KB, so a game keeps
 * one inside its level (static or in the World), not on the stack. At most
 * BRUSHGRID3_MAX_BRUSHES (8192) brushes: brushes past that are never in a set (a
 * game with more brushes must not use a grid). A set (BrushSet3, 1 KB) is
 * cleared and walked only as far as the brushes there are, so a small level
 * pays nothing for the room a big one has.
 *
 * The lists are packed one after another: square s's brushes are
 * refs[first[s]] .. refs[first[s + 1] - 1].
 *
 * For a level of many brushes; halls/ has few and loops over all of them.
 * tests/test_brush3d.c checks that a trace through the grid finds what a
 * trace of every brush finds. The caller owns the grid and the brush
 * array; the grid keeps brush NUMBERS, never pointers, so the same array
 * must be handed to every call after the build.
 *
 * Example (from tests/test_brush3d.c, and as a game's walking map uses it):
 *     brushgrid3_build(&grid, brushes, count);   // once the brushes stand
 *     // a trace: only the brushes near the move are tested
 *     Trace3 got;
 *     brush3_trace_begin(&got);
 *     brushgrid3_trace(&grid, brushes, count, s, e, B3_HALF, &got);
 *     brush3_trace_finish(&got, s, e);
 *     // a box: walk the set of brushes near it, in order
 *     BrushSet3 set;
 *     brushset3_near(&grid, count, vec3(0, 0, 0), vec3(1, 0, 1), &set);
 *     for (int i = brushset3_next(&set, 0); i >= 0; i = brushset3_next(&set, i + 1)) { ... }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint16, Uint64 */
#include "physics/brush3d.h"
#include "render3d/math3d.h"

/* The grid's fixed sizes (they set sizeof(BrushGrid3)). */
enum {
    BRUSHGRID3_SIDE = 64,            /* at most this many squares along each axis */
    BRUSHGRID3_REFS = 131072,        /* at most this many listings in all (more: the grid stays unbuilt) */
    BRUSHGRID3_MAX_BRUSHES = 8192,   /* brushes a set can hold (brush numbers are stored in 16 bits) */
};

/* A set of brushes, one bit each: brush i is bit i % 64 of bits[i / 64].
 * Only the first 'words' words are meaningful (brushset3_near sets it from
 * the brush count); the rest are never read. A zeroed set is empty. */
typedef struct BrushSet3 {
    int    words;
    Uint64 bits[BRUSHGRID3_MAX_BRUSHES / 64];
} BrushSet3;

/* The index: filled by brushgrid3_build, then only read. Zeroed (built
 * false) it is valid too: every gather then says "test them all". */
typedef struct BrushGrid3 {
    bool   built;                       /* false: every gather says "test them all" */
    int    brush_count;                 /* the brushes indexed: 0 .. brush_count - 1 */
    float  x0, z0;                      /* the corner of square (0, 0) */
    float  cell;                        /* metres a square's side */
    int    side_x, side_z;              /* squares along x and z */
    Uint32 first[BRUSHGRID3_SIDE * BRUSHGRID3_SIDE + 1];   /* square s's listings start at refs[first[s]] */
    Uint16 refs[BRUSHGRID3_REFS];       /* brush numbers */
    Uint64 wide[BRUSHGRID3_MAX_BRUSHES / 64];   /* a bit per brush: in every set */
} BrushGrid3;

/* Indexes brushes[0 .. count - 1] into '*g' (the caller's; overwritten).
 * 'brushes' is read during the call only. Leaves the grid unbuilt (every brush
 * tested) when there are none, more than BRUSHGRID3_MAX_BRUSHES, or more
 * listings than BRUSHGRID3_REFS. On purpose, not for two threads at once:
 * it sorts and counts in 'static' scratch arrays of its own (64 KB, too big
 * for the stack of a small thread), as a level is built once, on one thread,
 * before play. The traces and gathers after it only read and are safe. */
void brushgrid3_build(BrushGrid3 *g, const Brush3 *brushes, int count);

/* The brushes that may touch the box 'lo'..'hi' (any heights), out of
 * 'count' brushes now: their bits in 'set' (an array of the caller's of
 * BRUSHGRID3_MAX_BRUSHES / 64 words, such as a BrushSet3's bits; the first
 * (count + 63) / 64 words are overwritten, the rest left alone). False, and 'set' untouched, when the grid is not built
 * or the box covers much of it: then the caller tests every brush
 * (brushset3_near does that for you). */
bool brushgrid3_gather(const BrushGrid3 *g, int count, Vec3 lo, Vec3 hi, Uint64 *set);

/* As brushgrid3_gather, but always fills the set: with every brush when
 * the grid cannot say. '*s' is the caller's (a local: 1 KB, only as much of it as 'count' needs is touched). */
void brushset3_near(const BrushGrid3 *g, int count, Vec3 lo, Vec3 hi, BrushSet3 *s);

/* The lowest brush number in the set from 'from' on, -1 when none is left.
 * Walk a set with: for (i = brushset3_next(s, 0); i >= 0; i = brushset3_next(s, i + 1)). */
int brushset3_next(const BrushSet3 *s, int from);

/* The floors straight under (x, z): the top of every brush near that column
 * whose top face is walkable (brush3_top_at: its normal's y at least
 * 'min_normal_y'), in brush order. Writes at most 'max' heights into 'tops'
 * (an array of the caller's) and returns how many. The same answer as asking
 * every brush, only the brushes in the column's square are asked. It has
 * the shape the walking map wants of a world (Nav3dWorld.floors, systems/nav3d.h):
 * a game's own callback hands the arguments on with its grid and brushes. */
int brushgrid3_floors(const BrushGrid3 *g, const Brush3 *brushes, int count, float x, float z, float min_normal_y, float *tops, int max);

/* Clips the move of a box (centre start..end, 'half' its half size) by
 * every brush near it (with the cheap box test), brush i numbered i, into trace 't' (as
 * brush3_trace_clip; stops once all_solid). Call between
 * brush3_trace_begin and _finish; movers (physics/mover3d.h) may follow. */
void brushgrid3_trace(const BrushGrid3 *g, const Brush3 *brushes, int count, Vec3 start, Vec3 end, Vec3 half, Trace3 *t);
