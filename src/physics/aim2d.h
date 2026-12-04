/* =============================================================================
 * physics/aim2d.h: where something moving in a straight line reaches a height
 *
 * The 2D counterpart of physics/aim3d.h, for a side or top view: a shot or
 * a missile flying at a steady velocity, and the questions a game asks
 * about it: WHEN does it reach height y, and WHERE across is it then? A
 * bot uses it to see which shots will come down where the ship is; the
 * drawing uses it to mark on the ground where a bomb will land.
 *
 * Two ways of reckoning the place are given, because they round
 * differently in the last bit and a game's replays depend on which it
 * used: aim2_x_at_y works it out in one go (x + vx * dy / vy), aim2_arrival
 * through the time first (t = dy / vy, then x + vx * t).
 *
 * Pure functions of their arguments ("static inline", in the header: tiny,
 * and each file that includes it gets its own copy). The two
 * out-parameters of aim2_arrival are the caller's floats, written only
 * when it returns true.
 *
 * Example (from tests/test_parts.c; no example game uses it yet):
 *     // a bomb at (100, 0) falling at (50, 200): where does it reach the ground at y = 400?
 *     float t = 0.0f, x = 0.0f;
 *     if (aim2_arrival(vec2(100.0f, 0.0f), vec2(50.0f, 200.0f), 400.0f, 1.0f, 0.0f, &t, &x)) {
 *         // t == 2.0f seconds, x == 200.0f: mark the spot
 *     }
 *     const float across = aim2_x_at_y(vec2(100.0f, 0.0f), vec2(50.0f, 200.0f), 400.0f);   // 200.0f too
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"

/* Where the line from 'pos' along 'vel' crosses height 'y': x + vx * (y - py) / vy.
 * Only for vel.y != 0 (the caller checks: a level shot never gets there).
 * On purpose there is no test here: this is the games' own formula, bit for
 * bit, and their replays depend on it; with vel.y == 0 the float division
 * gives an infinity or NaN (no crash), not a place. */
static inline float aim2_x_at_y(Vec2 pos, Vec2 vel, float y)
{
    return pos.x + vel.x * (y - pos.y) / vel.y;
}

/* A thing at 'p' moving at 'v' that must be coming DOWN (larger y) faster
 * than 'min_vy' and be no lower than 'slack' below 'y': when ('*t', seconds)
 * and where ('*x') does it reach height 'y'? False (and nothing written) if
 * it never will. */
static inline bool aim2_arrival(Vec2 p, Vec2 v, float y, float min_vy, float slack, float *t, float *x)
{
    if (v.y <= min_vy || p.y > y + slack) return false;
    *t = (y - p.y) / v.y;
    *x = p.x + v.x * *t;
    return true;
}
