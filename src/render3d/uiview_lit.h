/* =============================================================================
 * render3d/uiview_lit.h: a UiView filled from the lit 3D pass's camera
 *
 * render/uiview.h is the seam the interface asks "where on screen is this
 * world point" and "what ray is under this screen point" through. This
 * file fills one from a Depth3Scene (render3d/depth3d.h): its eye, its
 * view basis, its horizontal field of view and its near plane, on the
 * 1920 x 1080 screen (the lit picture is 16:9, letterboxed otherwise). It
 * projects where depth3_project does.
 *
 * A BIG WORLD draws camera-relative: the scene's eye is the eye MINUS an
 * origin (usually the eye itself, so scene.eye is (0, 0, 0)), worked out
 * in doubles (render3d/dvec3.h). ui_view_from_depth3_at takes that origin,
 * and the UiView is then asked about points of the world in doubles: a
 * label stays on a station a billion metres out.
 *
 * Ownership: the scene is only read during the call; the UiView is
 * returned by value and is the caller's.
 *
 * Example (a sketch: a world that draws relative to its eye, in doubles):
 *     scene.eye = vec3(0.0f, 0.0f, 0.0f);
 *     scene.view = rig3_basis_at(&w->rig, alpha);
 *     const UiView ui = ui_view_from_depth3_at(&scene, eye);   // 'eye': a DVec3, the camera in the world
 *     Vec2 at;
 *     if (ui_view_project(&ui, station_pos, &at, NULL)) draw_label(r, at, "STATION");
 * ============================================================================= */
#pragma once

#include "render/uiview.h"
#include "render3d/depth3d.h"
#include "render3d/dvec3.h"

/* What the lit pass draws for 'scene', for a world kept in floats. */
UiView ui_view_from_depth3(const Depth3Scene *scene);

/* The same for a scene whose numbers are measured from 'origin' (the world
 * place the scene's (0, 0, 0) stands for: the eye, when it draws
 * camera-relative). */
UiView ui_view_from_depth3_at(const Depth3Scene *scene, DVec3 origin);
