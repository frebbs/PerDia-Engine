/* =============================================================================
 * physics/repeat3d.h: the solids of a long REPEATING world, built round each move
 *
 * A corridor of thousands of metres, a city street of the same blocks, a ring
 * station's deck: the world is a few kinds of UNIT laid end to end, and each
 * unit holds a few solid boxes (walls, doors' frames, counters). Kept as
 * brushes (physics/brush3d.h) that is thousands of them, held in memory and
 * tested by every trace. A REPEATING TRACK keeps none: for each move it works
 * out the few units the move can touch, asks the game for their boxes, builds
 * a brush from each on the stack, clips the trace by it and forgets it.
 *
 * THE TRACK runs along x. Unit u covers x = u * L .. (u + 1) * L ('L' the
 * unit's length), so its middle is at (u + 0.5) * L; there are 'count' of
 * them, unit 0 starting at x = 0. The game gives a unit's boxes in the unit's
 * OWN space, its middle at x = 0 (a callback, below), and the track moves
 * them to their place. Heights (y) and depths (z) are the game's.
 *
 * WRAPPING. A track with a 'period' > 0 closes on itself (a ring: x and
 * x + period are the same place). The period may be longer than count * L:
 * the left-over length after the last unit, the REST, is given either as a
 * plain box (the track's 'rest_box', stretched along the rest) or to the
 * callback as the unit REPEAT3_REST (its middle at 0, half its length from
 * repeat3_rest_half_length). A move near one end of the track also meets the
 * units at the other: the track looks one period either side. On purpose,
 * one period and no more: the game keeps its bodies' x in 0 .. period (a
 * wrap, physics/wrap.h) and no move is longer than a period.
 *
 * NUMBERS. A box's hit number (Trace3.hit) is first_id + unit *
 * REPEAT3_MAX_UNIT_BOXES + its index in the callback's list; the rest's
 * boxes come after the last unit's. The same solid has the same number in
 * every move and on either side of the wrap, so a body's ground_hit holds
 * still as it walks; repeat3_hit_unit gives the unit back.
 *
 * THE STACK BUDGET of one repeat3_trace: REPEAT3_MAX_NEAR near units (a few
 * hundred bytes), one unit's REPEAT3_MAX_UNIT_BOXES boxes (1.5 KB) and one
 * Brush3 (about 680 bytes) at a time: under 3 KB. A move touching more than
 * REPEAT3_MAX_NEAR units (a move longer than about REPEAT3_MAX_NEAR - 3 units,
 * so never a walker's step) is clipped by the first REPEAT3_MAX_NEAR only.
 *
 * Pure functions on caller-owned data, no allocation, nothing kept between
 * calls. The track is read only; the callback is called with the caller's
 * 'user' pointer, which the track never touches.
 *
 * Example (from labs/game/lab_repeat.c):
 *     static int unit_boxes(void *user, int unit, Repeat3Box *out, int max) { ... }  // a unit's boxes, its middle at 0
 *     static void trace_cb(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
 *     {
 *         brush3_trace_begin(t);
 *         // the level's own few long brushes first (numbered 0 ..), then the units'
 *         repeat3_trace(&TRACK, unit_boxes, user, start, end, half, t, FIRST_UNIT_ID);
 *         brush3_trace_finish(t, start, end);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"   /* Trace3 */
#include "render3d/math3d.h"

enum {
    REPEAT3_MAX_UNIT_BOXES = 64,   /* boxes one unit may have (the callback's 'max'); its hit numbers' stride */
    REPEAT3_MAX_NEAR = 16,         /* units (and rests) one trace looks at, at most */
    REPEAT3_REST = -1,             /* the unit number of the rest, the length after the last unit */
};

/* A solid box, its lowest and highest corners: in a unit's own space (its
 * middle at x = 0) from the callback, in the world's after the track has
 * placed it. */
typedef struct Repeat3Box {
    Vec3 lo, hi;
} Repeat3Box;

/* The track's shape: plain data, usually a constant or a field of the level. */
typedef struct Repeat3Track {
    float      unit_length;   /* L, metres along x; > 0 */
    int        count;         /* units 0 .. count - 1 */
    float      period;        /* 0: no wrap. Else the length after which x repeats, at least count * L */
    float      reach;         /* how far a unit's boxes may stick out past its ends (0: none) */
    bool       has_rest_box;  /* the rest is the plain box below; false: the callback is asked for REPEAT3_REST */
    Repeat3Box rest_box;      /* its y and z (its x is ignored: the rest's whole length) */
} Repeat3Track;

/* A unit near a move: which, and where. 'offset' is the x its own space's
 * middle has in the world (on this side of the wrap): add it to its boxes'
 * x. For the rest (unit REPEAT3_REST), its middle. */
typedef struct Repeat3Near {
    int   unit;
    float offset;
} Repeat3Near;

/* Asked for unit 'unit''s boxes (0 .. count - 1, or REPEAT3_REST when the
 * track has no rest box), in its own space: write at most 'max' into 'out'
 * and return how many. 'user' is the pointer given to repeat3_trace. */
typedef int (*Repeat3UnitBoxesFn)(void *user, int unit, Repeat3Box *out, int max);

/* Half the rest's length: (period - count * L) / 2; 0 with no wrap or no rest. */
float repeat3_rest_half_length(const Repeat3Track *track);

/* The units (and rests) the box 'half' moved from 'start' to 'end' may touch,
 * with the track's reach, one period either side when it wraps, in order of
 * x: writes at most 'max' to 'out', returns how many. */
int repeat3_units_near(const Repeat3Track *track, Vec3 start, Vec3 end, Vec3 half, Repeat3Near *out, int max);

/* Clips trace '*t' (begun by the caller, finished by the caller: as
 * brushgrid3_trace) by every box of every unit the move may touch: the
 * boxes from 'unit_boxes', placed, built as brushes on the stack. Hit
 * numbers from 'first_id' (above, NUMBERS). */
void repeat3_trace(const Repeat3Track *track, Repeat3UnitBoxesFn unit_boxes, void *user, Vec3 start, Vec3 end,
                   Vec3 half, Trace3 *t, int first_id);

/* The unit a hit number of repeat3_trace belongs to (REPEAT3_REST for the
 * rest's), its box's index in '*box' (may be NULL); false when 'hit' is not
 * one of the track's (another solid's, or -1). */
bool repeat3_hit_unit(const Repeat3Track *track, int first_id, int hit, int *unit, int *box);
