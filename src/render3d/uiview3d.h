/* =============================================================================
 * render3d/uiview3d.h: a UiView filled from the projected 3D cameras
 *
 * render/uiview.h is the seam the interface asks "where on screen is this
 * world point" and "what ray is under this screen point" through. This
 * file fills one from a View3 (render3d/view3d.h: yaw and pitch,
 * perspective or orthographic) or a View3R (render3d/orient3d.h: any
 * orientation), so labels and picking work over the painter's 3D without
 * knowing it.
 *
 * A BIG WORLD draws through a float view whose numbers are measured from
 * an ORIGIN near the camera (render3d/dvec3.h: the camera itself, or a
 * DVec3Origin). The _at forms take that origin: the UiView's eye is then
 * origin + view.eye in doubles, and it is asked about points of the world
 * in doubles. The plain forms are the _at forms with the origin at zero.
 *
 * The way back for physics/collide3d.h's ray tests, which work in floats:
 * ui_ray_local gives the ray measured from an origin, as a Ray3.
 *
 * Ownership: the view is only read during the call; the UiView and the
 * Ray3 are returned by value and are the caller's.
 *
 * Example (from labs/game/lab_rig3d.c):
 *     const UiView ui = ui_view_from_view3r(&v);
 *     Vec2 at;
 *     if (ui_view_project(&ui, dvec3_from_vec3(pillar_top(i)), &at, NULL)) neon_ring(r, at, 16.0f, 16, 2.0f, MARK_COLOR);
 * ============================================================================= */
#pragma once

#include "physics/collide3d.h"
#include "render/uiview.h"
#include "render3d/dvec3.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

/* What 'v' sees, for a world kept in floats: PERSPECTIVE, or ORTHO after
 * view3_set_ortho. It projects where view3_project does. */
UiView ui_view_from_view3(const View3 *v);

/* The same for a view whose numbers are measured from 'origin' (the world
 * place its (0, 0, 0) stands for). */
UiView ui_view_from_view3_at(const View3 *v, DVec3 origin);

/* What a camera that can roll sees: it projects where view3r_project does. */
UiView ui_view_from_view3r(const View3R *v);

/* The same for a rolling view measured from 'origin'. */
UiView ui_view_from_view3r_at(const View3R *v, DVec3 origin);

/* 'ray' measured from 'origin', in floats: the difference is taken in
 * doubles first (dvec3_relative). Test it against shapes given relative to
 * the same origin (ray3_sphere, ray3_aabb, ray3_ground). */
Ray3 ui_ray_local(UiRay ray, DVec3 origin);
