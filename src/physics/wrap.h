/* =============================================================================
 * physics/wrap.h: a world that wraps round at its edges (a torus)
 *
 * In a world that WRAPS, flying off the east edge brings you back on the
 * west, and off the north edge back in the south: x and z both run from 0
 * to 'size' and then start again (the surface of a doughnut, a TORUS).
 * Three questions come up all the time in such a world:
 *
 *   wrap:      where is a coordinate that has gone past an edge, put back
 *              inside 0 .. size?
 *   delta:     how far is it from a to b, the SHORT way round? (Between
 *              x = 10 and x = size - 10 it is 20, across the edge, not
 *              size - 20.)
 *   near copy: a world that wraps shows every thing many times over, a
 *              world's width apart. Which copy of a thing is nearest a
 *              point (the camera, the craft)? That copy is the one to draw
 *              and to aim at.
 *
 * Each question has more than one way of being written in floats, and the
 * ways differ in the last bit (or, for one, beyond 1.5 widths). A game
 * keeps the one it was built with, so each form below is its own named
 * function, and the comment says which arithmetic it does:
 *   wrap_floor          v - floor(v / size) * size: any v, into 0 .. size
 *   wrap_once           one width at most, and the previous place with it
 *   wrap_delta_round    d - round(d / size) * size: exact for any distance
 *   wrap_delta_fmod     fmod(d + 1.5 size, size) - 0.5 size: right only
 *                       while d is above -1.5 widths (see below)
 *   wrap_near_round     ref + wrap_delta_round(ref, v): the copy of v nearest ref
 *   wrap_shift_round    v + round((ref - v) / size) * size: the same copy,
 *                       reached by moving v, which differs in the last bit
 *   wrap_share          fmod(v / size, 1): how far across the world, 0..1
 * and the same for whole numbers on a grid whose size is a power of two
 * (wrap_int_pow2, wrap_int_delta_pow2), and two Vec3 forms that wrap x and
 * z and leave the height alone (wrap_near_round_xz, wrap_shift_round_xz).
 *
 * All are 'static inline' pure functions (see core/math.h). 'size' must be
 * above 0; nothing here checks. Pointers (wrap_once) are the caller's
 * floats, changed in place; nothing is kept.
 *
 * Example (from tests/test_helpers.c; a world 1000 units across):
 *     const float size = 1000.0f;
 *     float pos = 1010.0f, prev = 995.0f;
 *     wrap_once(&pos, &prev, size);                        // pos 10, prev -5: no streak
 *     float d = wrap_delta_round(990.0f, 10.0f, size);     // 20: across the edge
 *     float x = wrap_near_round(10.0f, 990.0f, size);      // 1010: the copy to draw near 990
 *     Vec3 seen = wrap_shift_round_xz(p, eye, size);       // the copy of p nearest the eye
 *     int cell = wrap_int_pow2(-1, 256);                   // 255
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* SDL_floorf, SDL_roundf, SDL_fmodf */
#include "render3d/math3d.h"   /* Vec3 (core like this file: header-only maths) */

/* 'v' moved by whole widths into 0 .. size (any v, however far out). */
static inline float wrap_floor(float v, float size)
{
    return v - SDL_floorf(v / size) * size;
}

/* Keeps '*pos' inside 0 .. size by ONE width at most, moving '*prev' (last
 * tick's place, for drawing between ticks) by the same amount, so the
 * thing does not seem to streak across the world. For things that move
 * less than a width a tick: a craft, a shot. The pointers are the
 * caller's floats, changed in place. */
static inline void wrap_once(float *pos, float *prev, float size)
{
    if (*pos >= size) {
        *pos -= size;
        *prev -= size;
    } else if (*pos < 0.0f) {
        *pos += size;
        *prev += size;
    }
}

/* The signed distance from 'a' to 'b' the short way round: -size/2 ..
 * size/2, right for any a and b. */
static inline float wrap_delta_round(float a, float b, float size)
{
    const float d = b - a;
    return d - SDL_roundf(d / size) * size;
}

/* The same distance by fmod: fmod(b - a + 1.5 size, size) - 0.5 size.
 * C's fmod keeps the sign of what it divides, so while b - a is above
 * -1.5 widths the first part is in 0 .. size and the answer is right;
 * further below it comes out more than half a width off (wrong). Fine
 * between two places already inside the world (then b - a is within one
 * width); use wrap_delta_round for anything else. */
static inline float wrap_delta_fmod(float a, float b, float size)
{
    return SDL_fmodf(b - a + size * 1.5f, size) - size * 0.5f;
}

/* The copy of 'v' nearest 'ref': ref plus the short distance to v. */
static inline float wrap_near_round(float v, float ref, float size)
{
    return ref + wrap_delta_round(ref, v, size);
}

/* The copy of 'v' nearest 'ref', found by moving v by whole widths. The
 * same copy as wrap_near_round, but the floats round differently, so the
 * two can differ in the last bit. */
static inline float wrap_shift_round(float v, float ref, float size)
{
    return v + SDL_roundf((ref - v) / size) * size;
}

/* How far across the world 'v' is, as a share: fmod(v / size, 1), 0..1
 * for a v inside the world (negative for a negative v: wrap it first).
 * For a map of the whole world in a HUD corner. */
static inline float wrap_share(float v, float size)
{
    return SDL_fmodf(v / size, 1.0f);
}

/* A whole number wrapped into 0 .. size - 1, on a grid whose 'size' is a
 * power of two: 'size - 1' is all ones below it, so '&' is the remainder,
 * and in two's complement a negative number wraps the right way too
 * (-1 & 255 == 255). */
static inline int wrap_int_pow2(int i, int size)
{
    return i & (size - 1);
}

/* The signed distance from 'a' to 'b' round such a grid: -size/2 ..
 * size/2 - 1 (for 256: -128 .. 127). */
static inline int wrap_int_delta_pow2(int a, int b, int size)
{
    return wrap_int_pow2(b - a + size / 2, size) - size / 2;
}

/* The copy of the point 'p' nearest 'ref' across x and z: ref plus the
 * short way to p on each (wrap_near_round); the height is ref.y plus the
 * difference in height, which is p.y up to the last bit. */
static inline Vec3 wrap_near_round_xz(Vec3 p, Vec3 ref, float size)
{
    return vec3_add(ref, vec3(wrap_delta_round(ref.x, p.x, size), p.y - ref.y, wrap_delta_round(ref.z, p.z, size)));
}

/* The copy of the point 'p' nearest 'ref' across x and z, by moving p
 * (wrap_shift_round); its height is untouched. */
static inline Vec3 wrap_shift_round_xz(Vec3 p, Vec3 ref, float size)
{
    p.x = wrap_shift_round(p.x, ref.x, size);
    p.z = wrap_shift_round(p.z, ref.z, size);
    return p;
}
