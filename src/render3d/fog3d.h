/* =============================================================================
 * render3d/fog3d.h: depth fog, a brightness that fades with distance
 *
 * Far things fade into the dark, so the edge of what a 3D scene draws never
 * shows as a hard line, and near things stand out. Each function here turns
 * a DEPTH (how far along the view, view3_depth / view3r_depth) into a
 * brightness: 1 up to where the fog starts, falling in a straight line to
 * where it ends, and from there on a FLOOR (0: gone; 0.25: a faint shape
 * stays). Multiply a colour by it.
 *
 * Two forms, each the one a game was built with (they round differently in
 * the last bit, so a game keeps its own):
 *   fog3_linear        start and end in world units, with a floor (the
 *                      orbit example's)
 *   fog3_linear_reach  start and end as shares of a REACH (how far the
 *                      view draws: tiles ahead x tile size), no floor
 *                      (a land drawn tile by tile, render3d/landdraw.h)
 *
 * particle3d.h and the games' drawing take the fog as a function of the
 * depth alone, 'float (*fog)(float depth)'. These take numbers too, so a
 * game writes a one-line function of its own that passes its tuning values:
 *     static float scene_fog(float depth)
 *     { return fog3_linear(depth, tune.fog_start, tune.fog_end, tune.fog_floor); }
 *
 * Pure 'static inline' functions (see core/math.h): no state. Used by orbit/
 * (its scene_fog) and tests/test_land3d.c (fog3_linear_reach); a
 * depth-buffered game (Depth3) fogs in its shader instead
 * (Depth3Scene.fog_density).
 *
 * Example (from orbit/game/scene_draw.c):
 *     float scene_fog(float depth)
 *     {
 *         return fog3_linear(depth, tune.fog_start, tune.fog_end, tune.fog_floor);
 *     }
 *     const float fog = scene_fog(view3r_depth(v, p));   // a colour times this
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* SDL_max */
#include "core/math.h"         /* clampf */

/* 1 before 'start', falling to 'lowest' (the floor) at 'end' and beyond (the span is at
 * least 1 unit, so start == end does not divide by 0). */
static inline float fog3_linear(float depth, float start, float end, float lowest)
{
    return clampf(1.0f - (depth - start) / SDL_max(1.0f, end - start), lowest, 1.0f);
}

/* 1 before start_share x reach, falling to 0 at end_share x reach (the span
 * is at least 1 unit). No floor: far enough, a thing is gone. */
static inline float fog3_linear_reach(float depth, float reach, float start_share, float end_share)
{
    const float t = (depth - reach * start_share) / SDL_max(1.0f, reach * (end_share - start_share));
    return 1.0f - clampf(t, 0.0f, 1.0f);
}
