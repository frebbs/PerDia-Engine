/* =============================================================================
 * render3d/view3d.h: a camera (perspective or orthographic), and points of
 * the world on the screen
 *
 * The engine's renderer draws flat 2D triangles and lines. To show a 3D
 * world, each point is PROJECTED: described from the camera (how far right,
 * up and ahead it is), then divided by "ahead", so far things come closer
 * to the middle of the screen. What covers what is settled by the ORDER of
 * drawing, far things first (render3d/painter3d.h).
 *
 * The camera has a YAW (the compass direction it faces: 0 = north, a
 * quarter turn = east) and a PITCH (how far it looks down from level). It
 * never rolls: the horizon stays level, as a flight game's chase view does.
 *
 * ORTHOGRAPHIC: view3_set_ortho turns a camera into one
 * with no perspective: nothing shrinks with distance, every point is moved
 * straight onto the picture at a fixed scale (screen units per world unit),
 * as an architect's drawing or a tilted map. Everything else stays: the
 * eye, the facing, 'ahead' as the depth (painter3d.h sorts by it, fog3d.h
 * fades by it), the near plane (keep the eye BACK from the scene: a point
 * behind it is still not drawn). Every view3_ function, the clipping
 * (clip3d.h), the meshes, billboards and particles go through view3_scale,
 * so they draw either kind unchanged. A game reading 'focal' itself uses
 * view3_scale(v, depth) instead, to work in both. (mesh3d.h's
 * 'line_ref_depth' thins lines with depth: leave it 0 in an orthographic
 * view.) Picking, from the screen back into the world: render3d/pick3d.h.
 *
 * Axes: x east, y up, z north. Screen: x right, y DOWN, in game units.
 *
 * Used by orbit/ (through View3R, render3d/orient3d.h, which wraps one) and
 * labs/. A View3 is a small struct the caller owns, filled by
 * view3_init (usually once a frame) and then only read: every other
 * function takes it as 'const View3 *'.
 *
 * Example (from orbit/game/ship.c, then a sketch):
 *     View3 v;
 *     view3_init(&v, vec3(0.0f, depth * 0.35f, -depth), 0.0f, 0.35f, 0.6f,
 *                vec2((float)GAME_WIDTH, (float)GAME_HEIGHT), pos, 0.5f);
 *     Vec2 s;
 *     float d;
 *     if (view3_project(&v, p, &s, &d)) renderer_glow(r, s, 40.0f / d, color);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render3d/math3d.h"

/* The camera: set by view3_init, then read-only (fill it again to move it). */
typedef struct View3 {
    Vec3  eye;            /* where the camera is */
    float sin_yaw, cos_yaw;       /* the yaw, kept as its sine and cosine */
    float sin_pitch, cos_pitch;   /* the pitch (radians down from level) */
    float focal;          /* screen units from the eye to the picture: from the field of view */
    float near;           /* points nearer than this (along the view) are not drawn */
    Vec2  centre;         /* where the view's middle is on the screen */
    Vec2  screen;         /* the screen's size, for "is it on the screen" */
    float ortho;          /* 0: perspective. Above 0: orthographic, screen units per world unit (view3_set_ortho) */
} View3;

/* A point described from the camera: right of it, up from it, ahead of it. */
typedef struct View3Point {
    float right, up, ahead;
} View3Point;

/* A camera at 'eye' facing 'yaw' and looking 'pitch' down (radians), seeing
 * 'fov' radians across the WIDTH of a screen of size 'screen' whose view
 * middle is at 'centre'; nothing nearer than 'near' is projected. Fills
 * '*v', the caller's. */
void view3_init(View3 *v, Vec3 eye, float yaw, float pitch, float fov, Vec2 screen, Vec2 centre, float near);

/* Makes an initialised camera ORTHOGRAPHIC: 'half_height' world units are
 * seen from the view's middle to the top (and bottom) of the screen, at
 * every depth. Everything view3_init set is kept, the field of view too,
 * so view3_set_ortho(v, 0) (or less) makes it a perspective camera again.
 * For a View3R, call it on '&view.base' (orient3d.h). */
void view3_set_ortho(View3 *v, float half_height);

/* Screen units per world unit at 'depth' along the view: focal / depth in
 * perspective (depth taken as at least the near plane), the fixed 'ortho'
 * scale in an orthographic view. The size of a thing on the screen is its
 * size in the world times this. */
float view3_scale(const View3 *v, float depth);

/* The camera's full forward, its look direction (length 1, pitched). */
Vec3 view3_forward(const View3 *v);

/* The camera's up on the screen, in the world (length 1, at right angles
 * to view3_forward and view3_right). */
Vec3 view3_up(const View3 *v);

/* 'p' described from the camera. */
View3Point view3_from_camera(const View3 *v, Vec3 p);

/* Where 'p' lands on the screen ('*screen'), and how far it is along the
 * view ('*depth', may be NULL); both are the caller's variables. False if it is nearer than the near plane
 * (behind the camera, or too close): then 'screen' is not set. */
bool view3_project(const View3 *v, Vec3 p, Vec2 *screen, float *depth);

/* How far along the view 'p' is (negative: behind the camera). The key for
 * drawing far things first. */
float view3_depth(const View3 *v, Vec3 p);

/* True if a ball of 'radius' round 'centre' can show on the screen and is
 * no farther than 'far' along the view. A cheap test to skip things before
 * projecting their every corner. It may say yes for a ball just off a
 * corner of the screen, never no for one that shows. */
bool view3_sphere_visible(const View3 *v, Vec3 centre, float radius, float far);

/* The camera's facing over the ground (level, length 1), and its right. */
Vec3 view3_forward_flat(const View3 *v);
Vec3 view3_right(const View3 *v);
