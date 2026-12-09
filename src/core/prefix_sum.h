/* =============================================================================
 * core/prefix_sum.h: the exclusive prefix sum (a "scan") of whole numbers, on
 * the CPU
 *
 * WHAT IT IS. The EXCLUSIVE PREFIX SUM of n numbers in[0..n-1] is the n + 1
 * numbers
 *
 *     out[i] = in[0] + in[1] + ... + in[i - 1]      (out[0] = 0, out[n] = the total)
 *
 * Each out[i] says where item i's share STARTS when the shares are laid end
 * to end: in[] = { 3, 0, 2 } gives out[] = { 0, 3, 3, 5 }. That is what turns
 * "how many particles fall in each cell" into "where each cell's particles
 * begin" in a counting sort (core/neighbours.h), and what packs the items a
 * pass keeps into a list without gaps.
 *
 * Sums are taken modulo 2^32, as a GPU's unsigned adds are: the GPU's scan
 * (render/gpu_scan.h) is checked against this one number for number.
 *
 * Pattern: one plain function on the caller's arrays. OWNERSHIP: both arrays
 * are the caller's; nothing is allocated.
 *
 * Example (from tests/test_neighbours.c):
 *     const Uint32 in[3] = { 3, 0, 2 };
 *     Uint32 out[4];
 *     CHECK(prefix_sum_exclusive(in, out, 3) == 5 && out[1] == 3 && out[2] == 3);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>

/* Writes the n + 1 exclusive prefix sums of in[0..n-1] into out[0..n] (see
 * above; 'out' has room for n + 1) and returns the total, out[n]. The two
 * arrays must not overlap. n 0 writes out[0] = 0. */
Uint32 prefix_sum_exclusive(const Uint32 *in, Uint32 *out, Uint32 n);
