/* =============================================================================
 * physics/block3d_origin.c: a floating origin of whole cells for a block
 *                           world (physics/block3d_origin.h)
 *
 * Whole numbers are carried in Sint64 and turned into floats only as small
 * differences, so nothing here rounds a world place: a float is made from a
 * difference that is already small (and exact while under 2^24 cells), and a
 * double from a Sint64 below 2^53 (exact).
 * ============================================================================= */

#include "physics/block3d_origin.h"

#include <SDL3/SDL.h>

/* One axis of block3_origin_follow: the new origin on it, or 'o' unmoved. */
static Sint32 follow_axis(Sint32 o, float at, float reach, float *shift)
{
    *shift = 0.0f;
    /* "not more than reach" is written so a NaN place is never moved (every comparison with NaN is false). */
    if (!(SDL_fabsf(at) > reach) || !(SDL_fabsf(at) < 4.0e9f)) return o;
    const Sint64 k = (Sint64)SDL_floorf(at);   /* the walker's own cell: afterwards it is at 0 .. 1 on this axis */
    const Sint64 moved = (Sint64)o + k;
    if (moved < (Sint64)SDL_MIN_SINT32 || moved > (Sint64)SDL_MAX_SINT32) return o;   /* the grid's range: stay */
    *shift = (float)k;   /* |k| < 2^32 and, being floor(at), a float already: exact */
    return (Sint32)moved;
}

bool block3_origin_follow(Block3Pos *origin, Vec3 at, float reach, Vec3 *shift)
{
    Vec3 s = vec3(0.0f, 0.0f, 0.0f);
    if (origin != NULL) {
        const float r = reach > 0.0f ? reach : 0.0f;
        origin->x = follow_axis(origin->x, at.x, r, &s.x);
        origin->z = follow_axis(origin->z, at.z, r, &s.z);
    }
    if (shift != NULL) *shift = s;
    return s.x != 0.0f || s.z != 0.0f;
}

Vec3 block3_origin_place(Block3Pos origin, Sint64 x, Sint64 y, Sint64 z)
{
    return vec3((float)(x - origin.x), (float)(y - origin.y), (float)(z - origin.z));
}

/* floor(v) as a cell, clamped to the grid's range; NaN gives 0. */
static Sint32 floor_cell(double v)
{
    const double c = SDL_clamp(SDL_floor(v), (double)SDL_MIN_SINT32, (double)SDL_MAX_SINT32);
    return c == c ? (Sint32)c : 0;   /* NaN is the one value not equal to itself */
}

/* The whole cell 'o' + floor(v). Not floor(o + v): a tiny negative v would be lost in the sum and give cell o,
 * not o - 1. Both terms are whole numbers below 2^53, so their sum in doubles is exact. */
static Sint32 cell_axis(Sint32 o, float v)
{
    return floor_cell((double)o + SDL_floor((double)v));
}

Block3Pos block3_origin_cell(Block3Pos origin, Vec3 local)
{
    return (Block3Pos){ cell_axis(origin.x, local.x), cell_axis(origin.y, local.y), cell_axis(origin.z, local.z) };
}

DVec3 block3_origin_world(Block3Pos origin, Vec3 local)
{
    return dvec3((double)origin.x + (double)local.x, (double)origin.y + (double)local.y, (double)origin.z + (double)local.z);
}

Vec3 block3_origin_local(Block3Pos origin, DVec3 world)
{
    return vec3((float)(world.x - (double)origin.x), (float)(world.y - (double)origin.y), (float)(world.z - (double)origin.z));
}

Block3Pos block3_origin_at(DVec3 world)
{
    return (Block3Pos){ floor_cell(world.x), 0, floor_cell(world.z) };
}

/* 'v' modulo the period, in -period/2 .. period/2 - 1 (a floor modulo: the same for negative 'v'). */
static float look_axis(Sint32 v)
{
    const Sint64 p = BLOCK3_LOOK_PERIOD, h = p / 2;
    Sint64 m = ((Sint64)v + h) % p;
    if (m < 0) m += p;
    return (float)(m - h);
}

void block3_origin_look(Block3Pos origin, float out[3])
{
    out[0] = look_axis(origin.x);
    out[1] = look_axis(origin.y);
    out[2] = look_axis(origin.z);
}
