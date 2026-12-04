/* =============================================================================
 * core/noise3d.h: smooth "random" fields in 3D space, in doubles (gradient noise)
 *
 * GRADIENT NOISE (Perlin's kind): space is cut into cubes one unit across;
 * every corner of every cube gets a "random" slope (a GRADIENT, chosen by
 * a hash of the seed and the corner, so nothing is stored), and a point
 * inside a cube blends the eight corners' slopes with a quintic curve
 * whose own slope is zero at the corners (no creases where cubes meet).
 * The field is 0 at every corner and swings up and down in between: hills
 * and hollows about one unit across. Scale the point first to choose their
 * size: noise3d(seed, x / 2000.0, ...) makes features about 2 km wide when
 * x is in metres.
 *
 * Why 3D and why doubles: a generator for a planet asks for the field at
 * points ON THE SPHERE (a direction times the radius), so the surface has
 * no seam and no pinch at the poles, which a 2D map wrapped round a ball
 * always has. And a point on a sphere tens of thousands of km across,
 * written in metres, needs doubles: a float there is a few metres from
 * one value to the next, so all detail below that would be lost.
 *
 * Over the plain field (one OCTAVE) two sums of octaves, each octave finer
 * ('lacunarity' times the frequency of the one before, usually 2) and
 * fainter ('gain' times its weight, usually 0.5):
 *   noise3d_fbm     ("fractional Brownian motion") the octaves added: land,
 *                   clouds, roughness. -1..1, crowded round 0.
 *   noise3d_ridged  each octave folded at 0 into a sharp crest (1 - |n|),
 *                   squared, and each next octave weighted by the crest
 *                   below it: mountain ridges and their branching spurs.
 *                   0..1.
 *
 * Pattern: pure functions, no state and no allocation. The same seed and
 * point give the same value in any order, on any computer: the corners come
 * from integer hashing (64-bit, the family of core/hash.h's
 * hash_lattice01), the blend from multiplies and adds in a fixed order (the
 * build has -ffp-contract=off, so no compiler fuses them differently), and
 * SDL_floor, which is exact. Ownership: nothing to own.
 *
 * Range of the point: the cube's corner numbers are taken modulo 2^32, so
 * the field repeats every 4 294 967 296 units on each axis; keep each
 * coordinate (after scaling) within about +-1e15, where a double still
 * resolves a thousandth of a unit.
 *
 * Kept apart from core/noise.h on purpose: that one is float value noise on
 * a 2D grid that wraps, kept bit for bit as it is; this one is unbounded
 * 3D space in doubles. They share no code and no caller.
 *
 * Example (from labs/game/lab_noise3d.c: one cell of a slice through the
 * field, the slice at depth 'z'):
 *     const double x = (double)i * CELL_STEP, y = (double)j * CELL_STEP;
 *     switch (mode) {
 *     case LAB_NOISE3D_PLAIN:  return 0.5 + 0.5 * noise3d(seed, x, y, z);
 *     case LAB_NOISE3D_FBM:    return 0.5 + 0.5 * noise3d_fbm(seed, x, y, z, OCTAVES, LACUNARITY, GAIN);
 *     default:                 return noise3d_ridged(seed, x, y, z, OCTAVES, LACUNARITY, GAIN);
 *     }
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* Uint64 */

/* The most octaves a sum adds; more are ignored (by 2^32 times the first
 * frequency the field repeats, so further octaves add nothing). */
enum { NOISE3D_MAX_OCTAVES = 32 };

/* Gradient noise at (x, y, z), in units of the cubes: -1..1 (it is 0 at
 * every whole-numbered point, rarely beyond +-0.8, and about 0.22 from 0
 * on average, root mean square: a use that wants -1..1 filled stretches
 * it). 'seed' picks one of many unrelated fields. */
double noise3d(Uint64 seed, double x, double y, double z);

/* 'octaves' of noise3d added, -1..1: the first at (x, y, z) with weight 1,
 * each next one at 'lacunarity' times the frequency and 'gain' (0 or more;
 * 0.5 is usual) times the weight of the one before. Octave o uses its own field (the seed mixed
 * with o) and a shifted origin, so the octaves never line up. The sum is
 * divided by the total weight, so it stays in -1..1 (crowded round 0, more
 * so with more octaves: stretch it if a use wants the whole range). 0 for
 * octaves below 1; at most NOISE3D_MAX_OCTAVES count. */
double noise3d_fbm(Uint64 seed, double x, double y, double z, int octaves, double lacunarity, double gain);

/* Ridged sum, 0..1: each octave as for noise3d_fbm, folded into a crest
 * (1 - |n|, so 1 where the noise crosses 0), squared to sharpen it, and
 * multiplied by the crest of the octave before (clamped to 0..1 after
 * doubling): the fine octaves show on the ridges and fade in the valleys.
 * Divided by the total weight. 0 for octaves below 1; at most
 * NOISE3D_MAX_OCTAVES count; 'gain' 0 or more, as for noise3d_fbm. */
double noise3d_ridged(Uint64 seed, double x, double y, double z, int octaves, double lacunarity, double gain);
