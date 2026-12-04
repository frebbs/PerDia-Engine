/* =============================================================================
 * core/noise.h: smooth "random" fields on a grid that wraps (value noise)
 *
 * VALUE NOISE: a random value at every corner of a coarse grid (from a hash,
 * core/hash.h, so nothing is stored), blended smoothly in between. Coarse
 * grids make hills and valleys, finer ones roughness; adding several
 * (OCTAVES), each finer and fainter than the last, gives land that looks
 * natural: noise_wrap_fractal.
 *
 * Everything here lives on a square grid of 'size' x 'size' corners that
 * WRAPS: corner 'size' is corner 0 again, so the field has no edge and a
 * world built on it can be flown round (a torus). 'size' must be a power
 * of two (64, 128, 256...): then every period that is a power of two
 * divides it evenly and the field joins up seamlessly where it wraps.
 *
 * These are pure functions of their arguments: the same seed and corner
 * always give the same value, in any order, on any computer. For a grid of
 * 256 they give bit for bit the numbers of the fixed-size noise they were
 * made from (tests/test_helpers.c checks against a reference copy). The
 * engine's height map (physics/heightmap.c) and scatter rules
 * (physics/scatter.c) build on them.
 *
 * Example (from physics/heightmap.c and physics/scatter.c):
 *     for (int j = 0; j < n; j++)
 *         for (int i = 0; i < n; i++)
 *             m->height[j][i] = noise_wrap_fractal(seed, s->octaves, s->base_period, s->roughness, n, i, j);
 *     const float forest = noise_wrap(seed, rules->salt_density, rules->period, m->size, i, j);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* Uint64 */

/* The largest power of two not above 'n', at least 1 and at most 'size'
 * (1 for any n below 2). */
int noise_power_of_two_below(int n, int size);

/* One octave, 0..1, at corner (i, j), which must already be inside the
 * grid (0 .. size - 1): random values every 'period' corners (a power of
 * two that divides 'size'), blended between with smoothstepf. 'salt' picks
 * one of many unrelated layers from the same seed. */
float noise_wrap_octave(Uint64 seed, int salt, int period, int size, int i, int j);

/* The same for any corner (i, j), negative or past the edge (wrapped), and
 * any 'period' (rounded down to a power of two first): a single smooth
 * layer, for things scattered over a world (forests, sources of a blight). */
float noise_wrap(Uint64 seed, int salt, int period, int size, int i, int j);

/* Several octaves added, 0..1, at corner (i, j) inside the grid (0 ..
 * size - 1, as for noise_wrap_octave): the first has
 * 'base_period' (rounded down to a power of two), each next one half the
 * period of the one before and 'roughness' times its weight (0.5: each
 * octave half as strong). Octave o uses salt o. Stops early when the
 * period would fall below 1. The sum is divided by the total weight, so
 * it stays in 0..1 (crowded round the middle: stretch it if the land
 * should use the whole range). */
float noise_wrap_fractal(Uint64 seed, int octaves, int base_period, float roughness, int size, int i, int j);
