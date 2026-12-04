/* =============================================================================
 * render3d/shake3d.h: screen shake for a 3D camera
 *
 * The same shake as render/shake.h, as a small move of the camera's EYE
 * along its own right and up directions (so the view shakes on the screen
 * however the camera is turned or rolled). Add the result to the eye's
 * position before making the view.
 *
 * Header only: one small inline function on top of shake.h, a pure
 * function of its arguments. Used by orbit/.
 *
 * Example (from orbit/game/scene_draw.c):
 *     const Basis3 basis = chase3_basis_at(&w->cam, alpha);
 *     const Vec3 jolt = shake_offset3(&w->shake, tune.shake_max, w->shake_strength, w->time, basis.right, basis.up);
 *     scene_view(&view, vec3_add(chase3_eye_at(&w->cam, alpha), jolt), &basis);
 * ============================================================================= */
#pragma once

#include "render/shake.h"
#include "render3d/math3d.h"

/* The eye's offset: the 2D offset's x along 'right', its y along 'up'
 * (both unit vectors of the camera's basis, render3d/orient3d.h). Exactly
 * zero when there is no shake. 's' is only read; 'max_offset', 'strength'
 * and 't' mean what they mean to shake_offset (render/shake.h). */
static inline Vec3 shake_offset3(const Shake *s, float max_offset, float strength, float t, Vec3 right, Vec3 up)
{
    if (shake_amount(s, max_offset, strength) <= 0.0f) return vec3(0.0f, 0.0f, 0.0f);
    const Vec2 o = shake_offset(s, max_offset, strength, t);
    return vec3_add(vec3_scale(right, o.x), vec3_scale(up, o.y));
}
