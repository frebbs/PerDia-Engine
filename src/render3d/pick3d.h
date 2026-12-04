/* =============================================================================
 * render3d/pick3d.h: from the screen back into the world (picking)
 *
 * view3_project (view3d.h) takes a point of the world to a place on the
 * screen. Picking goes the other way: the pointer is at a place on the
 * screen, so what in the world is under it? A place on the screen is not
 * one point of the world but a whole line of them, all drawn on the same
 * spot: the SCREEN RAY (UNPROJECTING).
 *   - Perspective: the ray starts at the eye and fans out through the
 *     pointer's place on the picture.
 *   - Orthographic (view3_set_ortho): every ray points straight along the
 *     view; they start at different places beside the eye.
 * Either way, every point of the ray projects back onto the pointer, and a
 * Ray3 is what physics/collide3d.h's ray tests take: ray3_ground (the
 * pointer on the floor), ray3_sphere, ray3_aabb (the thing under it).
 *
 * The other way to pick needs no shapes at all: project every candidate's
 * middle and take the one NEAREST the pointer on the screen, within a
 * radius in screen units (view3_pick_nearest). That is forgiving for small
 * or far things (a planet a few pixels wide), and is what a map or a
 * strategy view clicks with.
 *
 * Ownership: nothing is kept and nothing allocated. The views and the
 * candidates' array are only read (hence 'const'); results are returned by
 * value or written to the caller's variables.
 *
 * Used by the labs (lab_ortho_pick). Pure functions of their arguments.
 *
 * Example (from labs/game/lab_ortho_pick.c):
 *     const Ray3 ray = view3_screen_ray(v, s->pointer);
 *     Hit3 hit;
 *     s->on_ground = ray3_ground(ray, 0.0f, &hit);
 *     if (s->on_ground) s->ground = hit.point;
 *     s->hover = view3_pick_nearest(v, tops, PILLAR_COUNT, s->pointer, PICK_RADIUS);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "physics/collide3d.h"
#include "render3d/math3d.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

/* The ray of the world that lands on screen place 'screen' (game units, y
 * down) through camera 'v'. Its 'dir' has length 1, so a hit's time is a
 * distance. Perspective: from the eye through the picture. Orthographic:
 * along the view, from the point beside the eye that lands there. Points
 * nearer than the near plane are on the ray too but never drawn: a hit
 * with an 'ahead' (view3_depth) below v->near is on nothing the player
 * sees. */
Ray3 view3_screen_ray(const View3 *v, Vec2 screen);

/* The same through a camera that can roll (render3d/orient3d.h). */
Ray3 view3r_screen_ray(const View3R *v, Vec2 screen);

/* Where screen place 'screen' meets the level ground y = 'h', in front of
 * the camera: true and '*at' (the caller's) set, or false if the ray runs
 * level or away from it (the pointer is above the horizon). */
bool view3_screen_ground(const View3 *v, Vec2 screen, float h, Vec3 *at);

/* Which of 'points' (an array of 'count', only read) lands nearest the
 * screen place 'pointer', no farther than 'max_px' screen units from it:
 * its index, or -1 if none does. Points the camera cannot project (behind
 * it) are skipped. Equally near on the screen (one exactly behind another,
 * as an orthographic view stacks them): the one in FRONT, then the lower
 * index. */
int view3_pick_nearest(const View3 *v, const Vec3 *points, int count, Vec2 pointer, float max_px);

/* The same through a camera that can roll. */
int view3r_pick_nearest(const View3R *v, const Vec3 *points, int count, Vec2 pointer, float max_px);
