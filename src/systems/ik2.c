/* =============================================================================
 * systems/ik2.c: two-bone inverse kinematics (see ik2.h)
 *
 * The distance used is kept a hair inside the bones' reach at both ends
 * (a 'margin' of 1e-4 of the limb's length): at exactly upper + lower the
 * circle the middle lies on has radius 0, and a float's rounding could
 * ask for the square root of a tiny negative number.
 * ============================================================================= */

#include "systems/ik2.h"

#include <SDL3/SDL.h>

Ik2 ik2_solve(Vec3 root, Vec3 target, float upper, float lower, Vec3 bend)
{
    const float margin = 1e-4f * (upper + lower);
    const float longest = upper + lower - margin, shortest = SDL_fabsf(upper - lower) + margin;
    const Vec3 to = vec3_sub(target, root);
    const float want = vec3_length(to);
    const Vec3 dir = vec3_normalise(to, vec3(0, -1, 0));   /* a target on the root: the limb hangs down */
    const float dist = SDL_clamp(want, shortest, longest);
    Ik2 limb = { .reached = SDL_fabsf(dist - want) <= margin };
    limb.end = limb.reached ? target : vec3_add(root, vec3_scale(dir, dist));
    /* The middle lies on a circle round the line from root to end: 'along'
     * the line from the root to that circle's centre, 'out' its radius (the
     * two bones and the line make a triangle: the law of cosines). */
    const float along = (upper * upper - lower * lower + dist * dist) / (2.0f * dist);
    const float out = SDL_sqrtf(SDL_max(upper * upper - along * along, 0.0f));
    /* The side it bends to: 'bend' with its part along the limb taken off. */
    Vec3 side = vec3_sub(bend, vec3_scale(dir, vec3_dot(bend, dir)));
    if (vec3_length(side) < 1e-5f) side = vec3_cross(dir, SDL_fabsf(dir.x) < 0.9f ? vec3(1, 0, 0) : vec3(0, 0, 1));
    side = vec3_normalise(side, vec3(0, 0, 1));
    limb.middle = vec3_add(root, vec3_add(vec3_scale(dir, along), vec3_scale(side, out)));
    return limb;
}
