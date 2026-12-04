/* =============================================================================
 * core/math.h: small maths helpers (2D vectors, interpolation, clamping,
 * easing)
 *
 * These are "static inline" functions defined in the header itself:
 *   - 'inline' suggests the compiler paste the body where it's called
 *     instead of making a real function call (these are tiny, so that's faster).
 *   - 'static' gives each .c file that includes this header its own private
 *     copy, so the linker never sees duplicate definitions.
 * This is the usual way to put small helper functions in a C header.
 *
 * Also here: vec2_turn_towards, the turn of a homing missile, and the
 * pieces of shape maths (vec2_dot, vec2_cross, vec2_perp, vec2_rotate,
 * vec2_normalise) that physics/poly2d.h builds turned polygons from.
 *
 * Every function is a pure function of its arguments: no state, no
 * pointers, everything passed and returned by value. Used by the engine
 * and every example game (2D positions, blends, hit tests).
 *
 * Example (from arena/game/world_enemies.c: did a shot moving from a to b
 * this tick pass through an enemy?):
 *     for (int i = 0; i < ENEMY_MAX; i++) {
 *         const Enemy *e = &w->enemies[i];
 *         if (e->active && segment_point_distance(a, b, e->body.pos) <= tune.enemy_hit_radius) return i;
 *     }
 *     Vec2 mid = vec2_lerp(a, b, 0.5f);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* SDL_sqrtf, SDL_fabsf, SDL_expf, SDL_atan2f, SDL_cosf, SDL_sinf, SDL_min, SDL_max */

/* A 2D vector or point. Structs this small (8 bytes) are cheap to pass and
 * return BY VALUE, which keeps maths code readable: c = vec2_add(a, b). */
typedef struct Vec2 {
    float x;
    float y;
} Vec2;

/* The vector (x, y): vec2(3.0f, 4.0f). */
static inline Vec2 vec2(float x, float y)
{
    /* A "compound literal": builds a temporary Vec2 in place. */
    return (Vec2){ x, y };
}

/* a + b, component by component (a point moved by an offset). */
static inline Vec2 vec2_add(Vec2 a, Vec2 b)
{
    return (Vec2){ a.x + b.x, a.y + b.y };
}

/* a - b: the offset that leads from b to a. */
static inline Vec2 vec2_sub(Vec2 a, Vec2 b)
{
    return (Vec2){ a.x - b.x, a.y - b.y };
}

/* v times the number s (both components): a velocity x dt, a direction x a speed. */
static inline Vec2 vec2_scale(Vec2 v, float s)
{
    return (Vec2){ v.x * s, v.y * s };
}

/* The length of v (Pythagoras: the square root of x*x + y*y). */
static inline float vec2_length(Vec2 v)
{
    return SDL_sqrtf(v.x * v.x + v.y * v.y);
}

/* The dot product a.x * b.x + a.y * b.y: |a| |b| cos(angle between them).
 * Positive when the two point roughly the same way, 0 when they are at a
 * right angle, negative when they point apart. With a unit vector 'b' it is
 * how far 'a' reaches along b (its "projection"). */
static inline float vec2_dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

/* The 2D cross product a.x * b.y - a.y * b.x: a single number, |a| |b|
 * sin(angle from a to b). Its SIGN says which side of a the vector b lies
 * on (positive: turned the way of +x towards +y; with +y down on the
 * screen, that is clockwise), 0 when they are parallel. */
static inline float vec2_cross(Vec2 a, Vec2 b)
{
    return a.x * b.y - a.y * b.x;
}

/* v turned a quarter turn, from +x towards +y: (x, y) becomes (-y, x). Same
 * length. The perpendicular of a polygon's edge is the direction straight
 * out of (or into) that edge. */
static inline Vec2 vec2_perp(Vec2 v)
{
    return (Vec2){ -v.y, v.x };
}

/* v turned by 'angle' radians about the origin, from +x towards +y (with
 * +y down on the screen, a positive angle turns clockwise): the rotation
 * (x cos - y sin, x sin + y cos). Same length. Points of a shape turned by
 * its heading, then moved to its place: vec2_add(pos, vec2_rotate(p, heading)). */
static inline Vec2 vec2_rotate(Vec2 v, float angle)
{
    const float c = SDL_cosf(angle), s = SDL_sinf(angle);
    return (Vec2){ v.x * c - v.y * s, v.x * s + v.y * c };
}

/* v scaled to length 1 (a "unit vector": a pure direction), or 'fallback'
 * when v is too short to have a direction (zero, or nearly): the caller says
 * what "no direction" means, so nothing divides by zero. As vec3_normalise. */
static inline Vec2 vec2_normalise(Vec2 v, Vec2 fallback)
{
    const float len = vec2_length(v);
    return len > 0.000001f ? vec2_scale(v, 1.0f / len) : fallback;
}

/* Linear interpolation: t = 0 gives a, t = 1 gives b, t = 0.5 is halfway.
 * We use this to draw objects smoothly BETWEEN two gameplay ticks. */
static inline float lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* lerpf on both components: the point a fraction t of the way from a to b. */
static inline Vec2 vec2_lerp(Vec2 a, Vec2 b, float t)
{
    return (Vec2){ lerpf(a.x, b.x, t), lerpf(a.y, b.y, t) };
}

/* v kept inside lo..hi: lo if below it, hi if above it, else v itself.
 * Expects lo <= hi. */
static inline float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* "Smoothstep": an S-shaped curve from 0 (at t = 0) to 1 (at t = 1) that
 * starts and ends FLAT, so a blend, a fade or a ramp eased by it has no
 * sudden corner where it begins or ends. Exactly t * t * (3 - 2t), the
 * form the engine and the games wrote out by hand. It does not clamp: give
 * it a t in 0..1 (clampf first if it might stray). */
static inline float smoothstepf(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

/* Moves 'from' towards 'to' by at most 'step' (a positive amount), and
 * stops there: never past it. A turret turning to its target, a gauge
 * catching up with its value. */
static inline float approachf(float from, float to, float step)
{
    if (from < to) return SDL_min(from + step, to);
    return SDL_max(from - step, to);
}

/* "Exponential smoothing": the share (0..1) of the way to a target to move
 * this tick, for something that follows at 'rate' (per second) over a
 * tick of 'dt' seconds:  x += (target - x) * ease_share(rate, dt).
 * It is 1 - e^(-rate * dt), so the follower closes the same share of the
 * gap every second whatever the tick length: a camera, a drone, a bank
 * angle that lags and catches up. */
static inline float ease_share(float rate, float dt)
{
    return 1.0f - SDL_expf(-rate * dt);
}

/* How far point 'p' is from the straight line segment a-b (0 if it lies on
 * it). Used to ask "did this fast shot pass through that thing during the
 * tick?": the shot's path of one tick is the segment, the thing is the
 * point, and a hit is a distance below the thing's radius. */
static inline float segment_point_distance(Vec2 a, Vec2 b, Vec2 p)
{
    const Vec2 ab = vec2_sub(b, a), ap = vec2_sub(p, a);
    const float len2 = ab.x * ab.x + ab.y * ab.y;
    /* 't' says where along a-b the nearest spot is: 0 = at a, 1 = at b.
     * Clamped, so beyond either end the end itself is the nearest. */
    const float t = len2 > 0.0f ? clampf((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
    return vec2_length(vec2_sub(p, vec2_add(a, vec2_scale(ab, t))));
}

/* Axis-aligned bounding box (AABB) overlap test. Each box is given by its
 * CENTRE and full SIZE. Two boxes overlap when the distance between their
 * centres is less than half their combined size, on BOTH axes. */
static inline bool aabb_overlap(Vec2 a_center, Vec2 a_size, Vec2 b_center, Vec2 b_size)
{
    return SDL_fabsf(a_center.x - b_center.x) * 2.0f < a_size.x + b_size.x
        && SDL_fabsf(a_center.y - b_center.y) * 2.0f < a_size.y + b_size.y;
}

/* 'vel' turned towards the direction 'to' by at most 'max_angle' radians,
 * its length kept: a homing missile's turn in one tick (max_angle = the
 * turn rate x dt). The cross product's sign says which way round is
 * shorter, and atan2 of the cross and dot products is the signed angle
 * from vel to 'to'; the turn is that angle clamped, applied as a rotation
 * (x cos - y sin, x sin + y cos). A zero 'vel' or 'to' gives angle 0: no turn. */
static inline Vec2 vec2_turn_towards(Vec2 vel, Vec2 to, float max_angle)
{
    const float cross = vel.x * to.y - vel.y * to.x;
    const float dot = vel.x * to.x + vel.y * to.y;
    const float angle = SDL_atan2f(cross, dot);
    const float turn = SDL_clamp(angle, -max_angle, max_angle);
    const float c = SDL_cosf(turn), s = SDL_sinf(turn);
    return (Vec2){ vel.x * c - vel.y * s, vel.x * s + vel.y * c };
}
