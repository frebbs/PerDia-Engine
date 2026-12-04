/* =============================================================================
 * render3d/math3d.h: 3D vectors
 *
 * The engine's core/math.h is 2D. These are the same kind of small helpers
 * for 3D: a point or direction as three floats, passed and returned BY VALUE
 * (12 bytes is cheap to copy), so maths reads like c = vec3_add(a, b).
 *
 * Axes, as every render3d module uses them: x east (right), y up, z north
 * (into the screen when the camera faces north).
 *
 * Used by every render3d module, and by halls/ and orbit/. It is in the
 * CORE part, not 3d, although it lives in render3d/ (ARCHITECTURE.md,
 * "Parts"): physics/wrap.h, which is core, has two Vec3 forms, and this
 * file needs nothing but core/math.h. A 2D game that never includes it
 * pays nothing (it is a header only). Header only: small 'static inline'
 * functions, pure functions of their arguments, no state ('static inline'
 * lets every file that includes this have its own copy without a clash at
 * link time).
 *
 * Example (from halls/game/combat.c and halls/game/scene_draw.c):
 *     const Vec3 dir = vec3_normalise(vec3_add(vec3_sub(c, b->pos), vec3(0, 0.5f, 0)), vec3(0, 1, 0));
 *     // drawing between two ticks:
 *     const Vec3 pos = vec3_lerp(m->body.prev_pos, m->body.pos, alpha);
 *     const float yaw = m->body.prev_yaw + angle_delta(m->body.prev_yaw, m->body.yaw) * alpha;
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* SDL_sqrtf */
#include "core/math.h"         /* lerpf */

/* A point or a direction in the world: three floats (sizeof (Vec3) is 12). */
typedef struct Vec3 {
    float x, y, z;
} Vec3;

/* The Vec3 (x, y, z): a short way to write a compound literal. */
static inline Vec3 vec3(float x, float y, float z)
{
    return (Vec3){ x, y, z };
}

/* a + b, each part added. */
static inline Vec3 vec3_add(Vec3 a, Vec3 b)
{
    return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z };
}

/* a - b: from b to a (the target's place minus one's own points at it). */
static inline Vec3 vec3_sub(Vec3 a, Vec3 b)
{
    return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z };
}

/* 'v' times 's': longer, shorter, or reversed if s is negative. */
static inline Vec3 vec3_scale(Vec3 v, float s)
{
    return (Vec3){ v.x * s, v.y * s, v.z * s };
}

/* The dot product: |a| |b| cos(angle). Positive if they point the same
 * general way, 0 at right angles; with b of length 1, how far a goes along b. */
static inline float vec3_dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/* At right angles to both a and b; its length is |a| |b| sin(angle). With
 * x east, y up, z north: cross(up, north) = east. */
static inline Vec3 vec3_cross(Vec3 a, Vec3 b)
{
    return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

/* The length of 'v' (a square root: compare vec3_dot(v, v) with a squared
 * distance instead when only "nearer or farther" is wanted). */
static inline float vec3_length(Vec3 v)
{
    return SDL_sqrtf(vec3_dot(v, v));
}

/* 'v' at length 1; 'fallback' if v is (nearly) zero, which has no direction. */
static inline Vec3 vec3_normalise(Vec3 v, Vec3 fallback)
{
    const float len = vec3_length(v);
    return len > 0.000001f ? vec3_scale(v, 1.0f / len) : fallback;
}

/* Part of the way from 'a' (t = 0) to 'b' (t = 1), in a straight line; t
 * outside 0..1 goes past them. Drawing between two ticks uses it with alpha. */
static inline Vec3 vec3_lerp(Vec3 a, Vec3 b, float t)
{
    return (Vec3){ lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t) };
}

/* The signed difference b - a between two angles in radians, taken the
 * short way round: always in -pi .. pi. Turning by it goes from a to b.
 * The loops below take one turn off at a time, which is exact for the
 * angles a game has. A difference that is not a number, or so large that
 * taking a turn off no longer changes it (a float has about 7 digits),
 * would keep them going for ever: such a difference gives 0, "no turn". */
static inline float angle_delta(float a, float b)
{
    float d = b - a;
    if (!(d > -1.0e6f && d < 1.0e6f)) return 0.0f;   /* also true for NaN: every comparison with it is false */
    while (d > SDL_PI_F) d -= 2.0f * SDL_PI_F;
    while (d < -SDL_PI_F) d += 2.0f * SDL_PI_F;
    return d;
}

/* ---- Turning towards a target ---------------------------------------------
 * A seeker, a chasing ship, a camera: each tick it turns a SHARE of the way
 * from where it points ('now', length 1) to where it wants to point
 * ('want', length 1), share = rate x dt (at most 1: all the way). Mixing
 * the two directions and making the result length 1 again is cheaper than
 * turning by an angle, and slows as it comes round (like an easing). */

/* 'now' turned share min(1, rate x dt) of the way to 'want', length 1
 * ('fallback' if the mix has no direction: want exactly opposite now). */
static inline Vec3 vec3_turn_towards(Vec3 now, Vec3 want, float rate, float dt, Vec3 fallback)
{
    return vec3_normalise(vec3_add(now, vec3_scale(vec3_sub(want, now), SDL_min(1.0f, rate * dt))), fallback);
}

/* A velocity steered towards 'to_target' (the target's place minus its
 * own), KEEPING its speed. With no target direction it keeps its own, and
 * with no speed it does nothing. */
static inline Vec3 vec3_steer_keep_speed(Vec3 vel, Vec3 to_target, float rate, float dt)
{
    const float speed = vec3_length(vel);
    const Vec3 want = vec3_normalise(to_target, vel);
    const Vec3 now = vec3_normalise(vel, want);
    return vec3_scale(vec3_turn_towards(now, want, rate, dt, now), speed);
}

/* A velocity steered towards 'to_target' and SET to 'speed' (a seeker that
 * flies at one speed). 'no_way' is the direction used when to_target is
 * zero (length 1). */
static inline Vec3 vec3_steer_set_speed(Vec3 vel, Vec3 to_target, float rate, float dt, float speed, Vec3 no_way)
{
    const Vec3 want = vec3_normalise(to_target, no_way);
    const Vec3 now = vec3_normalise(vel, want);
    return vec3_scale(vec3_turn_towards(now, want, rate, dt, want), speed);
}
