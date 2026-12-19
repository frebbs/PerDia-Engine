/* =============================================================================
 * physics/block3d_origin.h: a block world walked far from its start, with
 *                           every float kept small (a FLOATING ORIGIN of
 *                           whole cells)
 *
 * A float (Vec3) keeps about 7 significant digits. A few hundred metres from
 * zero it tells a tenth of a millimetre; ten thousand kilometres out (1e7 m)
 * the nearest floats are a whole METRE apart: a walking body could only stand
 * on a 1 m grid, a step of 16 cm a tick would round to nothing, and a vertex,
 * a shadow or the eye would jump by a block. So a block world never keeps its
 * WORLD places in floats. It keeps:
 *   - the ORIGIN: a whole cell (Block3Pos, Sint32 a side: about two million
 *     kilometres each way), part of the World;
 *   - every float (the walking body, the eye, a ray's start, a lamp, a
 *     particle) measured from that cell's low corner, so it stays small.
 * A place in the world is the pair: origin + float. In doubles (a save, a
 * readout) it is block3_origin_world.
 *
 * Everything that reads the grid already takes this origin: a Block3Frame's
 * 'origin' (physics/block3d_ray.h: rays, the swept box, the walking body's
 * trace) and the lit pass's block meshes (depth3_blocks_set_origin,
 * render3d/depth3d_blocks.h). The ring (block3d_stream.h), the light and
 * the stores work in whole cells and columns, which never lose precision.
 *
 * FOLLOWING THE WALKER (a REBASE): the origin stays put while the walker
 * moves within 'reach' of it across the ground; when the walker goes farther
 * along x or z, block3_origin_follow moves the origin by a whole number of
 * cells to the walker's own cell, and says by how much ('shift'). The game
 * then subtracts that shift from every float place it keeps from one tick to
 * the next: the body (pmove3_shift, prev_pos too), the spawner's things
 * (spawn3_shift), and what the engine does not keep for it: its projectiles
 * (systems/projectiles3d.h), particles (render3d/particle3d.h), decals,
 * rigid bodies, lamps and marks. The sounds playing follow by themselves when
 * the game hands the origin to its AudioScene (audio/audio3d.h). The followed
 * place itself moves EXACTLY (x less floor(x)): the walker is at the same world
 * point, and the rays and the swept box give the same cells and the same bits
 * on either side of the rebase (block3d_ray.h, a frame). Any other float place
 * keeps its world point to its own rounding: a whole number added to a float
 * rounds at most once, a few hundredths of a millimetre at 500 m.
 *
 * The RULES a game keeps:
 *   - rebase in the TICK (the World's update), first, before anything this
 *     tick reads or writes a float place: the origin is World state (saved,
 *     dumped, compared by a replay), never moved by drawing;
 *   - shift EVERY float kept across ticks, the 'prev_' places as well (the
 *     drawing blends prev_pos to pos: one left behind smears the eye across
 *     the shift for a frame);
 *   - hand the same origin to the frame (Block3Frame.origin), to the pass
 *     (depth3_blocks_set_origin), to the scene (Depth3Scene.origin, in
 *     doubles: block3_origin_world(origin, zero)) and to the sound
 *     (AudioScene.origin, the same doubles) each frame: the meshes are
 *     placed by it, their patterns drawn by the world place (so a block looks
 *     the same after a rebase), and the shadow maps step in whole texels of
 *     the world (so shadows hold still).
 *
 * NOT FOLLOWED (later): the sky's cloud deck (Depth3Scene.cloud_cover) is
 * placed by the floats and jumps at a rebase.
 *
 * On purpose: only x and z move. A grid is at most 1024 cells tall, so y
 * never strays far, and the lit pass's height fog and clouds read y from the
 * floats' zero (render3d/depth3d.h): keeping y fixed keeps them right.
 *
 * Ownership: plain values; nothing is kept, nothing allocates.
 *
 * Example (from labs/game/lab_far_walk.c):
 *     Vec3 shift;
 *     if (block3_origin_follow(&s->origin, s->body.pos, LAB_REACH, &shift)) {
 *         pmove3_shift(&s->body, shift);
 *         s->rebases++;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"
#include "render3d/dvec3.h"
#include "render3d/math3d.h"

/* A reach for a game on foot, metres (tuned, not derived): a rebase about every
 * half kilometre walked, and every float within about a kilometre of zero
 * (the reach and the view), where floats are good to a tenth of a millimetre. */
#define BLOCK3_ORIGIN_REACH 512.0f

/* The block shaders draw a pattern by the world place it is at, repeated every
 * BLOCK3_LOOK_PERIOD cells (render3d/depth3d_blocks.h, "FAR FROM THE START"). */
#define BLOCK3_LOOK_PERIOD 4096

/* Moves '*origin' to the cell of 'at' (floats from the origin) along each of x
 * and z where 'at' is more than 'reach' metres from it; y is never moved. Writes
 * to '*shift' (may be NULL) what to subtract from every float place kept (whole
 * metres; 0 on an axis not moved). True when the origin moved. An axis whose new
 * origin would leave the grid's range (Sint32), or a place that is not a number,
 * is not moved. */
bool block3_origin_follow(Block3Pos *origin, Vec3 at, float reach, Vec3 *shift);

/* The low corner of the world cell (x, y, z) as floats from 'origin' (the
 * difference taken in whole numbers first: exact while it is under 2^24). */
Vec3 block3_origin_place(Block3Pos origin, Sint64 x, Sint64 y, Sint64 z);

/* The world cell that holds 'local' (floats from 'origin'). */
Block3Pos block3_origin_cell(Block3Pos origin, Vec3 local);

/* 'local' (floats from 'origin') as a place in the world, in doubles: for a
 * save, a readout, a distance between two far places. */
DVec3 block3_origin_world(Block3Pos origin, Vec3 local);

/* The world place 'world' as floats from 'origin' (the difference taken in
 * doubles first). */
Vec3 block3_origin_local(Block3Pos origin, DVec3 world);

/* An origin for a walker put down at 'world' (a load, a teleport): the cell
 * under it on x and z, y 0. Then block3_origin_local gives its floats. */
Block3Pos block3_origin_at(DVec3 world);

/* The origin wrapped into one period of the block shaders' patterns: each of
 * x, y, z in -BLOCK3_LOOK_PERIOD / 2 .. BLOCK3_LOOK_PERIOD / 2 - 1, the same as
 * the origin's own modulo BLOCK3_LOOK_PERIOD (whole numbers, exact as floats).
 * The lit pass hands it to the block shaders (depth3d_blocks_draw.c). */
void block3_origin_look(Block3Pos origin, float out[3]);
