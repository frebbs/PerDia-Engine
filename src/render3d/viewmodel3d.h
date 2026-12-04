/* =============================================================================
 * render3d/viewmodel3d.h: where a first-person WEAPON sits in the view
 *
 * WHAT. In a first-person game the weapon in the player's hands is drawn in
 * front of the camera: the "view model". It is not simply bolted to the
 * screen. It LAGS a little behind a turn of the head and catches up (sway),
 * rises and falls with the steps (bob), jumps back and up at a shot (kick),
 * leans into a sidestep (roll), and comes up from below the screen when it
 * is drawn and sinks when it is put away (raise). All of that is a FRAME:
 * a point and three axes in front of the eye (render3d/shape3d.h), which
 * this file works out from a few numbers. The weapon's SHAPE stays the
 * game's: it draws its boxes and prisms in the frame, and asks where the
 * muzzle is in the world for its flash and its tracer.
 *
 * THE PATTERN: a ViewModel3 (the game's tuning: where the weapon sits and
 * how far each motion goes; viewmodel3_default fills a sensible one) and a
 * ViewModel3State (what is happening this frame: how fast the eye turns,
 * the walk's phase, how long ago the shot was, how far it is raised), both
 * plain values the game fills. viewmodel3_frame returns the frame. Pure:
 * no state is kept here, nothing allocates, nothing is drawn.
 *
 * AXES: the frame's x is the eye's right, y its up, z the way it looks; the
 * weapon is modelled pointing along +z with its grip near the origin, at a
 * natural size (the frame's scale shrinks it into the corner of the view).
 *
 * WEAPON VIEW (labs/game/lab_weapon_view.c) is the lab.
 *
 * Example (as labs/game/lab_weapon_view.c draws its gun):
 *     ViewModel3 gun = viewmodel3_default();
 *     ViewModel3State now = { .turn_yaw = yaw_rate, .turn_pitch = pitch_rate, .walk_phase = walk, .stride = stride,
 *                             .kick = viewmodel3_kick(shot_age, 0.18f), .raised = raised, .strafe = move_x };
 *     const Frame3 f = viewmodel3_frame(&gun, &now, scene.eye, &scene.view);
 *     shape_box_in(d, &f, vec3(0, 0, 0.2f), vec3(0.03f, 0.04f, 0.2f), steel);   // the game's own shape
 *     const Vec3 muzzle = viewmodel3_point(&f, vec3(0, 0.02f, 0.42f));          // in the world: the flash, the tracer
 * ============================================================================= */
#pragma once

#include "render3d/orient3d.h"   /* Basis3: the camera's right, up and forward */
#include "render3d/shape3d.h"    /* Frame3 */

/* How a weapon sits in the view and how far each of its motions goes: a
 * game's tuning (metres in front of the eye, radians, seconds). */
typedef struct ViewModel3 {
    float right, down, forward;   /* where its origin sits: to the right of the eye, below it, ahead of it */
    float scale;                  /* it is drawn this much of its modelled size (0 or less counts as 1) */
    float sway;                   /* metres it lags behind for a turn of 1 radian a second ... */
    float sway_max;               /* ... at most this far */
    float sway_turn;              /* radians it also turns back against the turn, for 1 radian a second */
    float bob_up, bob_side;       /* metres it rises and falls, and swings sideways, at a full stride */
    float kick_back;              /* metres it jumps back at the instant of a shot ... */
    float kick_up;                /* ... and radians its muzzle rises */
    float lower_drop;             /* metres it hangs below its place when fully lowered ... */
    float lower_pitch;            /* ... and radians its muzzle points down */
    float roll;                   /* radians it rolls at a full sidestep */
} ViewModel3;

/* What is happening this frame: the game's numbers of the moment. All zero
 * but 'raised' 1: held still at its place. */
typedef struct ViewModel3State {
    float turn_yaw, turn_pitch;   /* how fast the eye is turning now, radians a second (yaw to the right, pitch down positive) */
    float walk_phase;             /* the walk's cycle, radians (a full turn: two steps) */
    float stride;                 /* 0 standing .. 1 walking at full stride */
    float kick;                   /* 0 .. 1: 1 at the instant of a shot (viewmodel3_kick) */
    float raised;                 /* 0 put away (below the view) .. 1 held up */
    float strafe;                 /* -1 .. 1: sidestepping left .. right */
} ViewModel3State;

/* A weapon held low on the right: 0.2 m right, 0.2 m down, 0.45 m ahead, at
 * full size, with a gentle sway, bob, kick and roll. A value: change it freely. */
ViewModel3 viewmodel3_default(void);

/* The kick 'shot_age' seconds after a shot whose kick lasts 'kick_time': 1
 * at the shot, easing to 0 (the square of what is left); 0 before the shot
 * (a negative age), after it, or for a time of 0 or less. Pure. */
float viewmodel3_kick(float shot_age, float kick_time);

/* The weapon's frame for an eye at 'eye' looking by 'view' (the scene's:
 * Depth3Scene.eye and .view): its place from 'v', moved and turned by what
 * 's' says. 'v', 's' and 'view' are read only. Pure. */
Frame3 viewmodel3_frame(const ViewModel3 *v, const ViewModel3State *s, Vec3 eye, const Basis3 *view);

/* A point of the weapon ('local': in its own modelled coordinates, such as
 * its muzzle) in the world, for the frame viewmodel3_frame gave. Pure. */
Vec3 viewmodel3_point(const Frame3 *frame, Vec3 local);
