/* =============================================================================
 * render/color.h: blending two colours
 *
 * Color (render/renderer.h) is four floats: red, green, blue and opacity.
 * Blending two of them is blending each of the four on its own, the way
 * lerpf (core/math.h) blends two numbers. Passed and returned BY VALUE: a
 * Color is 16 bytes, and the caller's colours are never changed.
 *
 * A header of its own (not render/neon.h) so that a game with its own
 * function of this name can keep it until it moves to this one.
 *
 * The pattern: pure 'static inline' functions of their arguments, no state.
 * 'static inline' in a header means each .c file that includes it gets its
 * own copy, which the compiler can fold into the caller; no .c file needed.
 *
 * Example (from tests/test_world3d.c: a line's colour along a height ramp):
 *     const float k = height / max_height;
 *     Color line = k < 0.5f ? color_lerp(LOW, MID, k * 2.0f)
 *                           : color_lerp(MID, HIGH, k * 2.0f - 1.0f);
 *     Color lit  = color_mix(line, (Color){ 1.0f, 1.0f, 1.0f, 1.0f }, glare);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"   /* Color */

/* Part way from colour 'a' (t = 0) to colour 'b' (t = 1), opacity too:
 * a + (b - a) * t for each of the four. t outside 0..1 goes beyond them
 * (clamp it first if that is not wanted). */
static inline Color color_lerp(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
}

/* Colour 'c' mixed towards 'to' by t, clamped to 0..1; unlike color_lerp,
 * c's opacity stays as it is (a lit surface's colour changing its shade). */
static inline Color color_mix(Color c, Color to, float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return (Color){ c.r + (to.r - c.r) * t, c.g + (to.g - c.g) * t, c.b + (to.b - c.b) * t, c.a };
}
