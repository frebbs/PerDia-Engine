/* =============================================================================
 * render3d/orient3d.h: full 3D orientation (yaw, pitch AND roll), and a camera
 * that can roll
 *
 * render3d/view3d.h's camera has a yaw and a pitch, and mesh3_draw turns a
 * shape by a yaw only: enough for things that stand on the ground. A craft
 * that banks, tumbles or loops needs every way of turning. This file adds
 * that BESIDE the old camera; nothing in view3d.h changes.
 *
 * Two ways of writing down an orientation, each good at something:
 *
 *   Basis3: three directions of length 1 at right angles to each other:
 *     where the thing's own RIGHT (+x), UP (+y) and FORWARD (+z) point in
 *     the world. Easy to read and cheap to use: a point of the thing is
 *     x * right + y * up + z * forward.
 *
 *   Quat: a quaternion, four numbers standing for "turn by an angle about
 *     an axis". Good at being COMBINED (one turn after another) and BLENDED
 *     (part of the way from one orientation to another), and it has only
 *     four numbers to drift, so it is the one to keep in a game's state.
 *     Turn it into a Basis3 when it is time to draw.
 *
 * THE CONVENTIONS, the same as view3_init's and mesh3_draw's:
 *   - Axes: x east, y up, z north. Screen: x right, y DOWN.
 *   - No turn at all (the identity): right = east, up = up, forward = north.
 *   - YAW turns to the right, seen from above: yaw 0 faces north (+z), a
 *     quarter turn (pi / 2) faces east (+x).
 *   - PITCH is positive looking DOWN (the nose drops), as view3_init's is.
 *   - ROLL is positive banking to the RIGHT: the right wing drops, the
 *     thing turns clockwise seen from behind. Through a camera rolled a
 *     quarter turn, a point that was on the right of the picture is
 *     straight UP from the middle (the world seems to turn the other way).
 *   - The three are applied yaw first, then pitch about the turned right,
 *     then roll about the turned forward (nose).
 *   - Positive angles about an axis (quat_from_axis_angle): about up (+y)
 *     north turns to east; about right (+x) forward turns to down; about
 *     forward (+z) right turns to up. So yaw and pitch are positive turns
 *     about +y and +x, and roll is a NEGATIVE turn about +z.
 *
 * Everything here is a small struct passed and returned by value or through
 * a 'const' pointer (the function only reads it). No memory is allocated:
 * the caller owns every Quat, Basis3 and View3R, usually in its World.
 *
 * Used by orbit/ (the fighter, its foes and rocks, its rolling camera).
 * Pure functions of their arguments, no state.
 *
 * Example (from orbit/game/rocks.c and orbit/game/scene_draw.c):
 *     r->q = quat_normalise(quat_mul(r->q, r->spin));   // a turn a tick about its own axes
 *     // to draw it, blended between two ticks:
 *     const Basis3 b = quat_to_basis(quat_nlerp(k->prev_q, k->q, alpha));
 *     // the rolling camera, each frame:
 *     view3r_init(v, eye, basis, tune.camera_fov, vec2((float)GAME_WIDTH, (float)GAME_HEIGHT),
 *                 vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), tune.camera_near);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render3d/math3d.h"
#include "render3d/view3d.h"

/* Where a thing's own right (+x), up (+y) and forward (+z) point in the
 * world. All three have length 1 and are at right angles (ORTHONORMAL),
 * with right = cross(up, forward); a camera's may be MIRRORED instead
 * (basis3_mirrored, below). */
typedef struct Basis3 {
    Vec3 right, up, forward;
} Basis3;

/* A quaternion: (x, y, z) is the turn's axis times sin(angle / 2), w is
 * cos(angle / 2). Only quaternions of length 1 are orientations; see
 * quat_normalise. */
typedef struct Quat {
    float x, y, z, w;
} Quat;

/* ---- Basis3 ---------------------------------------------------------------- */

/* No turn: right east, up up, forward north. */
Basis3 basis3_identity(void);

/* The basis after a yaw, a pitch and a roll (radians; see the conventions
 * above). With roll 0 it is exactly the old camera's: its forward is where
 * view3_init's camera looks. */
Basis3 basis3_from_yaw_pitch_roll(float yaw, float pitch, float roll);

/* The same basis made exactly orthonormal again. FORWARD keeps its
 * direction, UP is straightened to be at right angles to it, RIGHT is
 * worked out from the two. Two uses: tidying a basis that has drifted
 * after many small changes, and building one from "face this way, with
 * roughly this up" (set forward and up, call this; right may be anything).
 * A forward of no length becomes north; an up along forward is replaced. */
Basis3 basis3_orthonormalise(const Basis3 *b);

/* MIRRORED BASES, for a CAMERA (a host whose world is right-handed).
 * The engine's axes (x east, y up, z north) are a LEFT-handed set, and a
 * Basis3 keeps right = cross(up, forward): a camera with such a basis draws
 * the world as it would look if its x, y and z were east, up and north. A
 * host whose physics works in a RIGHT-handed set (x right, y up, z towards
 * the viewer, as a textbook draws it) would see its world mirrored through
 * such a camera (a right-hand rule broken on the screen, an orbit turning
 * the wrong way). Its camera's basis is MIRRORED instead: right =
 * cross(forward, up), the other way. The lit pass (Depth3Scene.view), the
 * interface's views (render3d/uiview3d.h, uiview_lit.h) and a vast view
 * (vast3d.h) draw either kind as it is given: they read right, up and
 * forward as three directions and cull nothing by the winding of a
 * triangle. A mirrored basis is for a CAMERA only: a quaternion cannot hold
 * one (quat_from_basis), and basis3_orthonormalise makes an unmirrored one.
 *
 * 'b' with its right turned round: a camera at the same place facing the
 * same way that sees the mirror image of what 'b' sees. Applied twice it
 * gives 'b' back. */
Basis3 basis3_mirrored(const Basis3 *b);

/* True when 'b' is mirrored: its right is cross(forward, up), not
 * cross(up, forward) (for an orthonormal basis: the triple product
 * right . (up x forward) is -1, not +1). */
bool basis3_is_mirrored(const Basis3 *b);

/* A point or direction given in the thing's own axes, in the world's:
 * x * right + y * up + z * forward. */
Vec3 basis3_to_world(const Basis3 *b, Vec3 local);

/* The other way: a world direction described along the thing's own right,
 * up and forward. */
Vec3 basis3_to_local(const Basis3 *b, Vec3 world);

/* ---- Quat ------------------------------------------------------------------ */

/* No turn. */
Quat quat_identity(void);

/* A turn of 'angle' radians about 'axis' (any length but zero; a zero axis
 * gives no turn). */
Quat quat_from_axis_angle(Vec3 axis, float angle);

/* The orientation after a yaw, a pitch and a roll: the same one
 * basis3_from_yaw_pitch_roll gives. */
Quat quat_from_yaw_pitch_roll(float yaw, float pitch, float roll);

/* Two turns as one: 'b' first, THEN 'a', both about the world's axes. Read
 * the other way round it is 'a' first, then 'b' about a's turned axes: so
 * q = quat_mul(q, quat_from_axis_angle(vec3(0, 0, 1), -0.1f)) rolls a
 * craft right about its OWN nose. The order matters: a * b is not b * a. */
Quat quat_mul(Quat a, Quat b);

/* The opposite turn (for a quaternion of length 1):
 * quat_mul(q, quat_conjugate(q)) is the identity. */
Quat quat_conjugate(Quat q);

/* 'q' at length 1. Each multiplication adds a tiny rounding error to the
 * length; call this after changing a stored orientation (once a tick is
 * plenty) and it never drifts. A zero quaternion becomes the identity. */
Quat quat_normalise(Quat q);

/* 'v' turned by 'q'. */
Vec3 quat_rotate(Quat q, Vec3 v);

/* The basis of 'q': where it turns east, up and north to. */
Basis3 quat_to_basis(Quat q);

/* The other way: the quaternion of an orthonormal basis (right = up x
 * forward), so that quat_to_basis gives the basis back. For keeping or
 * blending an orientation that was worked out as three directions (a
 * camera that looks at something). q and -q are the same orientation;
 * which of the two comes back is not promised. */
Quat quat_from_basis(const Basis3 *b);

/* Part of the way from 'a' (t = 0) to 'b' (t = 1), the short way round.
 * quat_slerp turns at an even speed; quat_nlerp is cheaper and nearly the
 * same for small differences (easing a camera towards a craft each tick).
 * Both return a quaternion of length 1. */
Quat quat_slerp(Quat a, Quat b, float t);
Quat quat_nlerp(Quat a, Quat b, float t);

/* ---- A camera that can roll ------------------------------------------------- */

/* A View3 and the full orientation it lacks.
 *   'base' holds the eye, the focal length, the near plane, the view's
 *     middle and the screen's size, used as they are. Its yaw and pitch are
 *     those of the facing with the roll left out, so &view.base can be given
 *     to anything that takes a View3: DEPTHS through it are exact (the roll
 *     does not change how far ahead a point is; painter3d and particle3d
 *     sort correctly), screen places are those of the un-rolled camera.
 *   'basis' is the camera's right, up and forward in the world: the view3r_
 *     functions use it and ignore base's yaw and pitch.
 * Treat it as read-only after an init: to move or turn the camera, init it
 * again (each frame is usual). An orthographic rolling camera: init it,
 * then view3_set_ortho(&view.base, half_height) (view3d.h). */
typedef struct View3R {
    View3  base;
    Basis3 basis;
} View3R;

/* A camera at 'eye' turned as 'basis' says (it is copied; it should be
 * orthonormal: see basis3_orthonormalise). The rest as view3_init. */
void view3r_init(View3R *v, Vec3 eye, const Basis3 *basis, float fov, Vec2 screen, Vec2 centre, float near);

/* A camera at 'eye' with a yaw, a pitch (positive: looking down) and a
 * roll (positive: banking right). With roll 0 it sees what view3_init's
 * camera sees. */
void view3r_init_angles(View3R *v, Vec3 eye, float yaw, float pitch, float roll, float fov, Vec2 screen, Vec2 centre, float near);

/* The rolling camera that sees exactly what 'from' sees (roll 0). */
void view3r_from_view3(View3R *v, const View3 *from);

/* The same four jobs as view3_from_camera, view3_project, view3_depth and
 * view3_sphere_visible (see view3d.h), through the camera's basis. */
View3Point view3r_from_camera(const View3R *v, Vec3 p);
bool view3r_project(const View3R *v, Vec3 p, Vec2 *screen, float *depth);
float view3r_depth(const View3R *v, Vec3 p);
bool view3r_sphere_visible(const View3R *v, Vec3 centre, float radius, float far);
