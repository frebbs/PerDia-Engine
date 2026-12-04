/* =============================================================================
 * render3d/dvec3.h: places in double precision, and a floating origin
 *
 * A float (Vec3, render3d/math3d.h) keeps about 7 significant digits. Near
 * the world's origin that is plenty; a billion metres out (1e9 m, about
 * three times the way to the Moon) the nearest floats are 64 m apart, so a
 * ship there could only stand on a 64 m grid: everything drawn would snap
 * and shake as the camera moved. A double keeps about 16 digits: at 1e9 m it
 * still places a point to well under a millimetre.
 *
 * THE PATTERN (a "floating origin"): WHERE things are in a big world is a
 * DVec3 (the rules, the saves, the tests). The drawing never hands those
 * numbers to a float view directly: it first subtracts a point near the
 * camera, IN DOUBLES, and only then turns the small difference into a Vec3
 * (dvec3_relative). The float views (view3_*, view3r_*, painter3_*, every
 * mesh and line) then only ever see numbers near zero, where floats are
 * precise. Two ways to choose that point:
 *   - the camera itself, every frame: dvec3_relative(p, camera). Simplest;
 *     the eye of the View3 is then (0, 0, 0).
 *   - a DVec3Origin: a point that stays put while the camera wanders within
 *     its 'reach', and jumps to the camera (a REBASE) when it goes farther.
 *     For a game that keeps some things in floats relative to the origin
 *     from one frame to the next (particles, dust, a trail): they stay valid
 *     until a rebase, which says how far everything moved so the game can
 *     shift them once (dvec3_origin_follow's 'shift').
 *
 * Units are the game's (metres, kilometres): the helpers do not care. A
 * float relative position is good to about reach / 1e7: keep 'reach' (and
 * the distance from the camera to whatever is drawn) where that is fine.
 *
 * Ownership: DVec3 and DVec3Origin are plain values the caller owns (a
 * DVec3Origin usually lives in the World, or in the drawing's own state);
 * nothing here keeps a pointer or allocates. Header only: small 'static
 * inline' functions (as math3d.h), so there is no dvec3.c.
 *
 * Example (as the removed DVEC3 lab did it):
 *     // update, after the camera moved (in doubles):
 *     s->cam = dvec3_add(s->cam, move);
 *     (void)dvec3_origin_follow(&s->origin, s->cam, NULL);
 *     // draw: the eye and every corner relative to the origin, as floats
 *     // (to_view: dvec3_origin_local(&s->origin, p), or dvec3_to_vec3(p)
 *     // when the lab shows what plain floats do).
 *     const DVec3 cam = dvec3_lerp(s->prev_cam, s->cam, (double)alpha);
 *     view3_init(&v, to_view(s, cam), yaw, pitch, VIEW_FOV, screen, middle, VIEW_NEAR);
 *     k[i] = to_view(s, dvec3_add(mid, d));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* SDL_sqrt, Uint64 */
#include "render3d/math3d.h"   /* Vec3 */

/* A point or a direction in a big world: three doubles (sizeof (DVec3) is
 * 24: three 8-byte doubles, no padding, so two equal ones compare equal
 * byte for byte). */
typedef struct DVec3 {
    double x, y, z;
} DVec3;

/* The DVec3 (x, y, z). */
static inline DVec3 dvec3(double x, double y, double z)
{
    return (DVec3){ x, y, z };
}

/* a + b, each part added. */
static inline DVec3 dvec3_add(DVec3 a, DVec3 b)
{
    return dvec3(a.x + b.x, a.y + b.y, a.z + b.z);
}

/* a - b: from b to a. */
static inline DVec3 dvec3_sub(DVec3 a, DVec3 b)
{
    return dvec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

/* 'a' times 's'. */
static inline DVec3 dvec3_scale(DVec3 a, double s)
{
    return dvec3(a.x * s, a.y * s, a.z * s);
}

/* The dot product: |a| |b| cos(angle). */
static inline double dvec3_dot(DVec3 a, DVec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/* At right angles to both a and b (the same hand as vec3_cross). */
static inline DVec3 dvec3_cross(DVec3 a, DVec3 b)
{
    return dvec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

/* The length of 'a'. */
static inline double dvec3_length(DVec3 a)
{
    return SDL_sqrt(dvec3_dot(a, a));
}

/* How far apart a and b are. */
static inline double dvec3_distance(DVec3 a, DVec3 b)
{
    return dvec3_length(dvec3_sub(a, b));
}

/* The share 't' of the way from a to b (0: a, 1: b): a place between two
 * ticks, drawn at 'alpha'. */
static inline DVec3 dvec3_lerp(DVec3 a, DVec3 b, double t)
{
    return dvec3_add(a, dvec3_scale(dvec3_sub(b, a), t));
}

/* 'a' at length 1, or 'fallback' if 'a' is (nearly) zero long. */
static inline DVec3 dvec3_normalise(DVec3 a, DVec3 fallback)
{
    const double len = dvec3_length(a);
    return len > 1e-12 ? dvec3_scale(a, 1.0 / len) : fallback;
}

/* A float vector widened to doubles: exact, nothing is lost. */
static inline DVec3 dvec3_from_vec3(Vec3 v)
{
    return dvec3((double)v.x, (double)v.y, (double)v.z);
}

/* Narrowed to floats: each part rounded to the nearest float. Fine for a
 * direction or a small offset; for a PLACE far from zero it is the loss this
 * header exists to avoid (use dvec3_relative). */
static inline Vec3 dvec3_to_vec3(DVec3 a)
{
    return vec3((float)a.x, (float)a.y, (float)a.z);
}

/* 'p' as seen from 'origin' (the camera, or a DVec3Origin's point), as
 * floats: the difference is taken in doubles first, so it is exact to the
 * double's precision, and only the small result is rounded. */
static inline Vec3 dvec3_relative(DVec3 p, DVec3 origin)
{
    return dvec3_to_vec3(dvec3_sub(p, origin));
}

/* A floating origin: the point the float views' numbers are measured from.
 * Fill it with dvec3_origin_init; move it with dvec3_origin_follow. sizeof
 * is 40: no padding (the state stays equal byte for byte when replayed). */
typedef struct DVec3Origin {
    DVec3  at;        /* the origin itself, in the world's doubles */
    double reach;     /* how far the camera may go from 'at' before it rebases */
    Uint64 rebases;   /* how many times it has rebased (for a readout, and tests) */
} DVec3Origin;

/* An origin at 'at' that rebases when the camera goes farther than 'reach'
 * from it. Fills '*o', the caller's. */
static inline void dvec3_origin_init(DVec3Origin *o, DVec3 at, double reach)
{
    o->at = at;
    o->reach = reach;
    o->rebases = 0;
}

/* Call once a tick (or a frame) with the camera's place. If the camera is
 * farther than 'reach' from the origin, the origin jumps to the camera and
 * it returns true; '*shift' (may be NULL; the caller's) is then how far the
 * origin moved, as floats: SUBTRACT it from anything the game keeps relative
 * to the origin, to keep it where it was. Otherwise false and '*shift' is
 * (0, 0, 0). On purpose: it jumps to the camera exactly, not to a grid, so
 * the eye is at (0, 0, 0) right after a rebase. */
static inline bool dvec3_origin_follow(DVec3Origin *o, DVec3 camera, Vec3 *shift)
{
    const DVec3 d = dvec3_sub(camera, o->at);
    const bool gone = dvec3_dot(d, d) > o->reach * o->reach;
    if (gone) {
        o->at = camera;
        o->rebases++;
    }
    if (shift) *shift = gone ? dvec3_to_vec3(d) : vec3(0.0f, 0.0f, 0.0f);
    return gone;
}

/* A world place 'p' relative to the origin, as floats: what a float view is
 * given (its eye, and every point drawn). */
static inline Vec3 dvec3_origin_local(const DVec3Origin *o, DVec3 p)
{
    return dvec3_relative(p, o->at);
}

/* The other way: a float place relative to the origin, back in the world's
 * doubles (a spark's place, a picked point). */
static inline DVec3 dvec3_origin_world(const DVec3Origin *o, Vec3 local)
{
    return dvec3_add(o->at, dvec3_from_vec3(local));
}
