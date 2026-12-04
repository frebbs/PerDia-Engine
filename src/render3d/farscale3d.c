/* =============================================================================
 * render3d/farscale3d.c: far bodies drawn nearer, big spheres sorted by their
 * outline (see farscale3d.h)
 * ============================================================================= */

#include "render3d/farscale3d.h"

#include <SDL3/SDL.h>

float farscale3_distance(const FarScale3 *f, float distance)
{
    if (!(distance > f->knee)) return distance;   /* nearer than the knee (or NaN): as it is */
    const float span = f->cap - f->knee;
    if (!(span > 0.0f)) return f->cap;            /* no room to compress in: clamp */
    /* u grows like a logarithm, so even 1e30 gives a u of about 60, and
     * u / (1 + u) is then still below 1: the result stays below the cap and
     * distinct distances stay apart far longer than with x / (x + span).
     * Worked in double: in float, 1 + x for a tiny x loses most of x's
     * digits, and the slope just past the knee would come out wrong. */
    const double u = SDL_log(1.0 + ((double)distance - (double)f->knee) / (double)span);
    const float drawn = (float)((double)f->knee + (double)span * (u / (1.0 + u)));
    return SDL_min(drawn, distance);   /* the rounding to float never moves it outwards */
}

FarScale3Body farscale3_body(const FarScale3 *f, Vec3 eye, Vec3 centre, float radius)
{
    FarScale3Body b;
    b.key = farscale3_sphere_key(eye, centre, radius);
    const Vec3 from_eye = vec3_sub(centre, eye);
    const float d = vec3_length(from_eye);
    const float drawn = farscale3_distance(f, d);
    /* Scaling the whole sphere about the eye by drawn / d: its centre's
     * direction and the ratio radius / distance (its angular size) are kept. */
    b.scale = (d > 0.0f && drawn < d) ? drawn / d : 1.0f;
    b.centre = vec3_add(eye, vec3_scale(from_eye, b.scale));
    b.radius = radius * b.scale;
    return b;
}

float farscale3_sphere_key(Vec3 eye, Vec3 centre, float radius)
{
    const float d = vec3_length(vec3_sub(centre, eye));
    if (!(d > radius)) return 0.0f;   /* the eye inside (or on) it */
    /* d * sqrt(1 - (r/d)^2) rather than sqrt(d*d - r*r): the same number,
     * and d * d cannot overflow a float for a d of 1e20 or more. */
    const float k = radius / d;
    return d * SDL_sqrtf(1.0f - k * k);
}

float farscale3_point_key(Vec3 eye, Vec3 p)
{
    return vec3_length(vec3_sub(p, eye));
}

bool farscale3_sphere_hides(Vec3 eye, Vec3 centre, float radius, Vec3 p)
{
    const Vec3 to_p = vec3_sub(p, eye);
    const Vec3 to_c = vec3_sub(centre, eye);
    const float r2 = radius * radius;
    const float eye_in = vec3_dot(to_c, to_c) - r2;            /* negative: the eye is inside */
    const Vec3 c_to_p = vec3_sub(p, centre);
    if (eye_in <= 0.0f || vec3_dot(c_to_p, c_to_p) <= r2) return true;
    const float len = vec3_length(to_p);
    if (!(len > 0.0f)) return false;
    /* Along the line eye + dir * t, the sphere is entered at t = b - sqrt(b^2 - eye_in). */
    const Vec3 dir = vec3_scale(to_p, 1.0f / len);
    const float b = vec3_dot(to_c, dir);
    const float disc = b * b - eye_in;
    if (disc < 0.0f) return false;                             /* the line misses it */
    const float enter = b - SDL_sqrtf(disc);
    return enter > 0.0f && enter < len;
}
