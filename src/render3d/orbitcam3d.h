/* =============================================================================
 * render3d/orbitcam3d.h: an orbit camera that turns round a target
 *
 * The camera turns round a TARGET at a DISTANCE: drag with the left button
 * (or the arrow keys) to turn it, the wheel (or + and -) to come nearer or go
 * farther, and it may turn slowly by itself (AUTO). Its state is a value; the
 * draw blends last tick's and this tick's by alpha, so it is smooth at any
 * frame rate. For a host (core/host.h): one tick reads the host's raw input.
 *
 * ITS AXES ARE RIGHT-HANDED (decided 2026-12-09): x to the right, y up and z
 * TOWARDS the viewer of a camera at yaw 0, pitch 0, as a textbook draws
 * them, so a cross product, a right-hand rule and a counter-clockwise orbit
 * look on the screen as they do on paper. The engine's own axes (x east, y
 * up, z north) are a left-handed set: a camera made only from its yaw and
 * pitch (basis3_from_yaw_pitch_roll) would show such a world mirrored. So
 * this camera's basis is the engine's MIRRORED one (render3d/orient3d.h,
 * basis3_mirrored: right = forward x up), which the lit pass, the
 * interface's views and the vast views draw as given.
 * YAW 0 looks along -z (from +z towards the target), yaw pi/2 along +x;
 * PITCH > 0 looks down.
 *
 * Ownership: an OrbitCam3 is a value inside its owner's state; nothing is
 * allocated.
 *
 * Example:
 *     OrbitCam3 cam = { 0 };
 *     orbitcam3_set(&cam, vec3(0, 0, 0), 12.0f, 0.4f, 0.3f);
 *     orbitcam3_tick(&cam, &host->input, dragging, true, dt);   // each tick
 *     Vec3 eye; Basis3 view;
 *     orbitcam3_pose(&cam, alpha, &eye, &view);                 // each frame
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/orient3d.h"
#include "core/host.h"

/* The camera (a value): what it looks at, from how far, how turned, and the
 * last tick's numbers the draw blends from. */
typedef struct OrbitCam3 {
    Vec3  target;
    float distance, yaw, pitch;
    float prev_yaw, prev_pitch, prev_distance;
    bool  autorotate;
    float auto_rate;   /* radians a second while turning by itself */
    float drag_scale;  /* the person's drag speed (0 counts as 1) */
    float pan;         /* the subject moved across the picture: a share of the distance, > 0 to the right (a title screen's) */
} OrbitCam3;

/* Placed: looking at 'target' from 'distance', turned 'yaw', nodding 'pitch' (down > 0). */
void orbitcam3_set(OrbitCam3 *c, Vec3 target, float distance, float yaw, float pitch);
/* One tick: 'drag' true while the pointer turns the camera (not over a panel);
 * 'wheel' true while the wheel zooms it (the pointer not over a panel). */
void orbitcam3_tick(OrbitCam3 *c, const HostInput *in, bool drag, bool wheel, float dt);
/* The camera's axes for a yaw and a pitch (radians; see the top of the
 * file): right, up and forward in the camera's right-handed world. The
 * basis is MIRRORED in the engine's terms (right = forward x up). */
Basis3 orbitcam3_basis(float yaw, float pitch);
/* Where it is and how it faces, 'alpha' of the way from last tick to this. */
void orbitcam3_pose(const OrbitCam3 *c, float alpha, Vec3 *eye, Basis3 *view);
