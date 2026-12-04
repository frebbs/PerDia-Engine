/* =============================================================================
 * physics/mover3d.h: brushes that move (doors, lifts, platforms)
 *
 * A level's brushes (physics/brush3d.h) stand still. A MOVER is a brush
 * that a game moves: a door sliding out of its doorway, a lift going up. It
 * keeps its SHAPE where it stands at rest and an OFFSET, where it has been
 * moved to now. Its planes are never moved: to trace a box against the
 * moved solid, the move is shifted BACK by the offset (the same thing seen
 * from the solid), and the share of the move made before the touch is the
 * same either way. So a mover costs nothing to move: change the offset.
 *
 * A trace that touches a mover says so with a hit number of the mover's
 * own: the game gives the first one (say, its count of fixed brushes) and
 * mover k answers first_hit + k, so one Trace3.hit tells a wall from a door.
 *
 * Only the solid is here. What makes a mover move (who comes near, keys,
 * waiting, never closing on a body) is a game's rules. A game with its own
 * door records may call the single-brush functions (mover3_clip,
 * mover3_contains) on them; one with nothing else to keep may use the
 * Mover3 pool below.
 *
 * Pure functions on caller-owned data: no state, no drawing, no allocation.
 * The "pool" is a plain array of Mover3 the caller owns, with 'passable' in
 * place of an 'active' flag; nothing here sends events (the game's door
 * rules do). Used by the engine's systems/doors3d.c (each door is a Mover3),
 * and so by halls/.
 *
 * Example (from systems/doors3d.c, a door slab sliding open):
 *     Brush3 slab;
 *     brush3_box(&slab, mins, maxs, material);
 *     mover3_init(&d->mover, &slab);   // copied: 'slab' may go
 *     // each tick, as the door opens (0 .. 1)
 *     d->mover.offset = mover3_slide_offset(d->slide, open);
 *     // in a trace, after the level's brushes
 *     mover3_clip(t, &d->mover.shape, d->mover.offset, first_hit + k, start, end, half);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/brush3d.h"
#include "render3d/math3d.h"

/* One mover: its shape at rest, where it is now, and whether it is in the way. */
typedef struct Mover3 {
    Brush3 shape;      /* where it stands with offset 0 (its mins, maxs and material as any brush's) */
    Vec3   offset;     /* how far it has been moved from there, now */
    bool   passable;   /* true: out of the way (a door fully open): traces and points ignore it */
} Mover3;

/* Fills '*m' with a mover of shape 'shape' (copied: the caller's brush may
 * go), at rest (offset 0) and in the way (not passable). */
void mover3_init(Mover3 *m, const Brush3 *shape);

/* The offset of a mover that slides along 'slide' (the way and the whole
 * distance) and is 'amount' of the way there (0 at rest .. 1 all the way;
 * outside that range it is clamped). */
Vec3 mover3_slide_offset(Vec3 slide, float amount);

/* Clips the move of a box (centre start..end, 'half' its half size) by
 * brush 'shape' moved by 'offset', numbered 'hit', into trace 't' as
 * brush3_trace_clip does (a nearer touch replaces the trace's). Includes
 * the cheap box test. Call between brush3_trace_begin and _finish. It does
 * not look at 'passable': the caller skips a mover that is out of the way. */
void mover3_clip(Trace3 *t, const Brush3 *shape, Vec3 offset, int hit, Vec3 start, Vec3 end, Vec3 half);

/* True if 'p' is inside brush 'shape' moved by 'offset', deeper than 'margin'
 * (as brush3_contains). '*shape' is only read. */
bool mover3_contains(const Brush3 *shape, Vec3 offset, Vec3 p, float margin);

/* Clips the move by every mover of 'movers[0 .. count - 1]' not passable,
 * mover k numbered first_hit + k; stops once the trace is all_solid. The
 * array is only read; the trace is the caller's, between _begin and _finish. */
void mover3_trace(Trace3 *t, const Mover3 *movers, int count, int first_hit, Vec3 start, Vec3 end, Vec3 half);

/* True if 'p' is inside any mover not passable, deeper than 'margin'. */
bool mover3_point_solid(const Mover3 *movers, int count, Vec3 p, float margin);

/* Which mover a trace's hit number names: k for first_hit + k with
 * 0 <= k < count, -1 for anything else (a fixed brush, nothing). */
int mover3_index(int hit, int first_hit, int count);
