/* =============================================================================
 * render3d/ballcam3d.h: the surface camera, a camera that flies over a ball
 *
 * An orbit camera (render3d/orbitcam3d.h) turns round a point. Over a ball
 * seen from close by (a star's surface, a planet's ground) that is the
 * wrong move: the point is deep inside, and a person wants to go ACROSS the
 * surface, as in a map. This camera is placed by where it is over the
 * ball, not by what it turns round. Decided 2026-12-09 (usable for any
 * ball: everything is in the ball's own frame). render3d/planet_cam3d.h is
 * the other camera over a ball: a planet's, in metres, its ground a callback
 * of heights, with a map program's grab-and-drag; this one flies over a
 * perfect sphere in radii, from pose to pose.
 *
 * THE BALL'S FRAME: its centre at 0, lengths in its RADII (so the surface
 * is the unit sphere), any right-handed axes; the caller turns the
 * frame into its world (a centre, three axes, world units a radius).
 *
 * A POSE (BallCam3Pose) is
 *   ground   the point of the surface straight under the eye (unit),
 *   heading  the way the view faces along the surface there (unit, square
 *            to ground): up the picture when looking straight down,
 *   height   the eye's height over the surface (radii, > 0), and
 *   tilt     the look's angle from straight down, towards 'heading'
 *            (0: straight down at the centre of the ball's face under the
 *            eye; pi/2: along the surface, to the horizon).
 * So the eye is at (1 + height) ground, and it can never be under the
 * surface: the height is a positive number, held between 'lowest' and
 * 'highest'. Looking straight down from high up, the camera looks at the
 * ball's centre: an orbit view of the whole ball is the same
 * camera at a large height, so there is one camera from the whole ball
 * down to the ground, and no jump between the two.
 *
 * THE MOVES (ballcam3_tick, from a BallCam3Input):
 *   SLIDE (drag; W A S D or the arrows): the eye moves over the surface
 *     and the ground follows the pointer, as in a map: a pixel of drag is
 *     the ground's width of a pixel where the view looks (its distance
 *     times the view's angle a pixel), so it is slow close in and fast
 *     high up (no faster than the orbit camera's drag, BALLCAM3_SLIDE_MOST
 *     radians a pixel). The heading is carried along the great circle.
 *   TURN AND TILT (drag with the other button): sideways turns the heading
 *     round the ground's upright, up and down tilts the look between
 *     straight down and BALLCAM3_TILT_MOST, never further than
 *     BALLCAM3_SKY past the horizon's line (high up, the tilt so stays
 *     gentle: the ball does not leave the picture).
 *   HEIGHT (the wheel): a notch is BALLCAM3_STEP times nearer or farther
 *     (even in the logarithm, as the orbit camera's), and the height
 *     eases to it (BALLCAM3_EASE a second), so a notch glides.
 * Any move ends a flight, from where it had got to.
 *
 * A FLIGHT (ballcam3_go): from the pose now to a goal, eased (a smooth
 * step in time) over a few seconds (more for a longer way): the ground
 * and the heading turned together as one rotation (a quaternion's slerp,
 * so the ground stays on the surface and the heading square to it), the
 * height even in its logarithm with a HOP over a long way (it rises to
 * BALLCAM3_HOP times the arc, so the way ahead is in view), the tilt
 * even in between. The goal may move as it flies (ballcam3_retarget: a
 * sunspot carried by the turning star); the flight ends on it.
 *
 * TURNING WITH THE BALL (ballcam3_turn): the whole camera turned round
 * an axis through the centre (following a spot on a turning star). With
 * 'blend' false the last tick's pose turns too, so the draw shows the turn
 * exactly where the world puts the thing turned with it (a world that
 * moves its things once a tick); true: it is blended in by the draw, as a
 * move is.
 *
 * Pure arithmetic on numbers, no state outside the struct, tested headless
 * (tests/test_ballcam3d.c): the eye never under the surface through
 * flights and moves, a flight ends on its goal, a pose looking at a point
 * looks at it.
 *
 * Ownership: a BallCam3 is a value inside its owner's state; nothing is
 * allocated.
 *
 * Example:
 *     BallCam3 cam;
 *     const BallCam3Pose start = ballcam3_looking_at(dvec3(0, 0, 1), dvec3(0, 1, 0), 2.0, 0.3);
 *     ballcam3_init(&cam, &start, 0.001, 20.0);             // between a thousandth and 20 radii up
 *     ballcam3_tick(&cam, &moves, dt);                      // each tick
 *     BallCam3Pose pose; BallCam3View view;
 *     ballcam3_pose(&cam, alpha, &pose);                    // each frame
 *     ballcam3_view(&pose, &view);                          // in radii: scale and turn into the world
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/dvec3.h"

/* THE MOVES' numbers (above), TUNED for the hand: no claim. */
#define BALLCAM3_STEP 1.12          /* a wheel notch: this many times nearer or farther (as the orbit camera's) */
#define BALLCAM3_EASE 10.0          /* the height eases to the wheel's goal at this rate (1 / s) */
#define BALLCAM3_SLIDE_MOST 0.006   /* a pixel of drag turns the eye round the ball at most this much (radians) */
#define BALLCAM3_KEYS 0.8           /* a key held slides this many times the distance looked at, a second ... */
#define BALLCAM3_KEYS_MOST 1.0      /* ... and at most this many radians a second round the ball */
#define BALLCAM3_TURN 0.006         /* a pixel of the turning drag: radians of heading or of tilt */
#define BALLCAM3_TILT_MOST 1.40     /* the most tilt: 80 degrees from straight down */
#define BALLCAM3_SKY 0.25           /* ... and never more than this past the line to the horizon (radians) */
#define BALLCAM3_HOP 0.7            /* a flight rises to this many times its arc (radians: radii of ground) */

/* Where the camera is over the ball, and how it looks (A POSE, above). */
typedef struct BallCam3Pose {
    DVec3  ground;   /* unit: the point of the surface under the eye */
    DVec3  heading;  /* unit, square to 'ground': the way the view faces */
    double height;   /* the eye's height over the surface, radii */
    double tilt;     /* the look's angle from straight down, radians */
} BallCam3Pose;

/* One tick's moves, as the caller reads them from its input. */
typedef struct BallCam3Input {
    double slide_x, slide_y;   /* the pointer dragged, logical pixels: x to the right, y down the picture */
    double turn_x, turn_y;     /* dragged with the other button: x turns the heading, y tilts (up: towards the horizon) */
    double move_x, move_y;     /* keys held, -1 .. 1: x to the right, y forward */
    double wheel;              /* wheel notches, > 0 nearer the surface */
    double pixel_angle;        /* the view's angle a logical pixel, radians */
} BallCam3Input;

/* The camera: this tick's pose and the last's, the wheel's goal, the bounds, and a flight under way. */
typedef struct BallCam3 {
    BallCam3Pose now, before;  /* this tick's pose and the last tick's (the draw blends the two) */
    double height_goal;        /* the wheel's goal: the height eases to it */
    double lowest, highest;    /* the height's bounds, radii */
    bool   flying;             /* a flight is under way ... */
    BallCam3Pose from, to;     /* ... from here to there ... */
    double clock, length;      /* ... this many seconds into it, of so many */
} BallCam3;

/* The camera of a pose: the eye and its axes in the ball's frame (right = forward x up: mirrored, as
 * render3d/orbitcam3d.h's basis is). */
typedef struct BallCam3View {
    DVec3 eye, right, up, forward;
} BallCam3View;

/* Placed at 'at' (no flight), the height held between 'lowest' and 'highest' radii. */
void ballcam3_init(BallCam3 *f, const BallCam3Pose *at, double lowest, double highest);
/* Put at 'at' at once (a cut: the draw does not blend from the pose before). */
void ballcam3_place(BallCam3 *f, const BallCam3Pose *at);
/* A flight from the pose now to 'to'. */
void ballcam3_go(BallCam3 *f, const BallCam3Pose *to);
/* The flight's goal moved (nothing when not flying). */
void ballcam3_retarget(BallCam3 *f, const BallCam3Pose *to);
/* One tick of 'dt' real seconds: the flight on, or the moves (any move ends a flight). 'in' may be NULL. */
void ballcam3_tick(BallCam3 *f, const BallCam3Input *in, double dt);
/* The whole camera turned by 'angle' round 'axis' (unit) through the centre (TURNING WITH THE BALL). */
void ballcam3_turn(BallCam3 *f, DVec3 axis, double angle, bool blend);
/* The pose 'alpha' of the way from the last tick's to this tick's (0 .. 1). */
void ballcam3_pose(const BallCam3 *f, double alpha, BallCam3Pose *out);

/* The most tilt at a height (radii): BALLCAM3_TILT_MOST, or BALLCAM3_SKY past the line to the horizon. */
double ballcam3_tilt_most(double height);
/* The camera of a pose. */
void ballcam3_view(const BallCam3Pose *p, BallCam3View *v);
/* Where the middle of the view meets the surface, and how far that is from the eye (radii); false: it looks
 * past the ball (then '*at' is the ground under the eye and '*distance' the height). Either may be NULL. */
bool ballcam3_look_point(const BallCam3Pose *p, DVec3 *at, double *distance);
/* A pose 'height' over the surface whose view's middle falls on the surface point 'point' (unit), looking at
 * it towards 'toward' (a direction: its part along the surface there is the way the view faces) with 'tilt'
 * from straight down (no more than grazing the surface at 'point'). */
BallCam3Pose ballcam3_looking_at(DVec3 point, DVec3 toward, double height, double tilt);
/* The pose of a camera at 'eye' (outside the ball) looking along 'forward' with 'up' (no roll from the
 * vertical through the eye: the pose cannot hold one). */
BallCam3Pose ballcam3_from_view(DVec3 eye, DVec3 forward, DVec3 up);
