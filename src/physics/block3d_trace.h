/* =============================================================================
 * physics/block3d_trace.h: a block grid as the brush world's traces see it
 *                          (Trace3), so walking bodies and shots work in it
 *
 * The first-person part of the engine asks its world through TRACES
 * (physics/brush3d.h's Trace3): the walking body (physics/pmove3d.h, a
 * Pmove3TraceFn), the walkers (systems/walker3d.h, through the game's own
 * pmove callback) and shots (systems/projectiles3d.h, a point's trace).
 * This file answers them from a block grid, with block3_sweep
 * (physics/block3d_sweep.h) underneath:
 *
 *   block3_trace_clip    narrows a trace begun by brush3_trace_begin, in
 *                        the brush world's pattern (begin, clip by each
 *                        thing, finish): so one callback can clip the grid,
 *                        a lift (mover3_clip) and a level's brushes together;
 *   block3_pmove_trace   a whole Pmove3TraceFn: begin, clip the grid,
 *                        finish ('user' is a const Block3Frame *);
 *   block3_point_trace   the same for a point (Projectiles3World.trace).
 *
 * What a trace says, filled as the brush trace fills it:
 *   fraction, end   the share of the move made, the centre where it stops
 *                   (BRUSH3_TRACE_EPSILON short of the face touched, which
 *                   is BLOCK3_SWEEP_GAP: the walking body's ground probe
 *                   relies on that gap);
 *   normal          the outward normal of the face touched: always one of
 *                   the six axis directions;
 *   hit             the caller's number for the grid ('hit_base') plus the
 *                   touched cell's KIND (0 to 4095): a body's ground_hit
 *                   then says what it stands on (footsteps); -1 none;
 *   start_solid, all_solid   as block3_sweep's (a touch no deeper than
 *                   BLOCK3_TOUCH is not inside).
 *
 * So a walking body in a block world, with no change to pmove3: it walks,
 * slides along walls, never catches on the seams between blocks, falls,
 * lands, jumps and is stopped by ceilings. It steps up what its tuning's
 * step_height allows: a whole block is 1 m, above pmove3_default_tuning's
 * 0.55 m, so a game that wants a body to walk up single blocks raises
 * step_height past 1 (1.05: the BLOCK RAYS lab); with the default it must
 * jump.
 *
 * Far from the world's origin: the body's floats are measured from the
 * frame's origin (Block3Frame, physics/block3d_ray.h). A game moves the
 * origin by whole cells as its player goes and shifts the body's floats by
 * the same: the traces give the same answers, bit for bit.
 *
 * Ownership: the frame is borrowed for each call; nothing is kept.
 *
 * Example (from labs/game/lab_block_rays.c):
 *     const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
 *     pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
 * ============================================================================= */
#pragma once

#include "physics/block3d_sweep.h"
#include "physics/brush3d.h"   /* Trace3 */

/* Narrows trace '*t' (begun by brush3_trace_begin) by the frame's grid: the
 * box (centre start..end, 'half' its half size) touches a cell sooner than
 * anything clipped so far, or starts or stays inside one. 'hit_base' plus
 * the cell's kind becomes t->hit. Finish the trace with brush3_trace_finish. */
void block3_trace_clip(Trace3 *t, const Block3Frame *f, int hit_base, Vec3 start, Vec3 end, Vec3 half);

/* A Pmove3TraceFn for a world that is only a block grid: 'user' is a
 * const Block3Frame * (hit numbers are the kinds: hit_base 0). */
void block3_pmove_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out);

/* A point's trace from 'a' to 'b' (Projectiles3World.trace): 'user' as above. */
void block3_point_trace(void *user, Vec3 a, Vec3 b, Trace3 *out);
