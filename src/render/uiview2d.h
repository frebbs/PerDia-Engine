/* =============================================================================
 * render/uiview2d.h: a UiView filled from the 2D renderers
 *
 * render/uiview.h is the seam the interface asks "where on screen is this
 * world point" and "what is under this screen point" through. This file
 * fills one for a world drawn flat:
 *   - through a Camera (render/camera.h): a FLAT view. A world point (x, y)
 *     is given as the DVec3 (x, y, 0); the ray's origin is the world point
 *     under the pointer.
 *   - as the eye-view's line (render/eyeview.h): a STRIP view. A point of
 *     the plane lands on the line by its angle from the eye's facing; the
 *     ray is the one the cast sends out through that place.
 *
 * Ownership: the camera, the eye and the strip are only read during the
 * call; the UiView is returned by value and is the caller's.
 *
 * Example (a sketch: a label pinned to a thing of a 2D world):
 *     const UiView ui = ui_view_from_camera(&w->camera, alpha);
 *     Vec2 at;
 *     if (ui_view_project(&ui, dvec3((double)foe.x, (double)foe.y, 0.0), &at, NULL)) draw_name(r, at);
 *     const UiRay under = ui_view_ray(&ui, pointer);   // under.origin.x, .y: the world point under the pointer
 * ============================================================================= */
#pragma once

#include "render/camera.h"
#include "render/eyeview.h"
#include "render/uiview.h"

/* The view camera_begin(c, r, alpha, ...) draws: the camera's place blended
 * between its last two ticks by 'alpha' (1: where it is now, which is what
 * camera_to_screen and camera_to_world use), its zoom, the screen's middle.
 * On purpose: a screen shake is not in it (a label should not tremble with
 * the world; add the shake's offset to the projected place if it should). */
UiView ui_view_from_camera(const Camera *c, float alpha);

/* The line eyeview_draw_strip draws for 'eye' on 'strip' (its x0, x1 and
 * cy; the rest of the strip's look is not read). */
UiView ui_view_from_eyeview(const EyeViewEye *eye, const EyeViewStrip *strip);
