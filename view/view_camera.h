/* =============================================================================
 * view/view_camera.h: the viewer's "god camera" round a body at the origin
 *
 * The eye stands above a point of the body's ground and looks at it: the
 * place is a direction from the centre ('up', length 1), a heading along
 * the ground ('north', length 1, at right angles to 'up') and a HEIGHT above
 * the body's highest ground ('top'), so the eye can never go inside it: a
 * height of a few metres is a few metres above the highest mountain.
 *
 *   ORBIT   moves the eye over the body: 'up' turns towards 'north' (ahead)
 *           or towards the right (aside), and 'north' turns with it;
 *   TURN    turns the heading round 'up';
 *   ZOOM    multiplies the height: a notch is the same share of it high or
 *           low (logarithmic), between VIEW_HEIGHT_MIN metres and
 *           VIEW_HEIGHT_TOPS times the top.
 *
 * WHERE IT LOOKS. High up, straight at the centre (the whole body in view);
 * coming down, it tips up towards the horizon, on a log scale of the
 * height, so the ground below is seen ahead as from a low flight.
 *
 * Pure: doubles, no state but the struct, no clock; the caller owns the
 * value. A value of length-1 vectors kept at right angles after every turn.
 *
 * Example (from view/main.c):
 *     view_camera_orbit(c, ahead * rate, aside * rate);
 *     view_camera_turn(c, turn * KEY_TURN * (double)dt);
 *     if (in->wheel != 0.0f) view_camera_zoom(c, (double)in->wheel, top);
 *     ...
 *     const DVec3 eye = view_camera_eye(&v->camera, top);
 *     const Basis3 view = view_camera_basis(&v->camera, top);
 * ============================================================================= */
#pragma once

#include "render3d/dvec3.h"
#include "render3d/orient3d.h"

/* The least height (metres above the highest ground) and the most (times
 * the top's radius). */
#define VIEW_HEIGHT_MIN 3.0
#define VIEW_HEIGHT_TOPS 4.0

/* The camera (a value). */
typedef struct ViewCamera {
    DVec3  up;       /* from the centre to the eye, length 1 */
    DVec3  north;    /* the heading along the ground, length 1, at right angles to 'up' */
    double height;   /* metres above the top */
} ViewCamera;

/* Above 'dir' (any length but 0), heading towards +y where it can (else +z),
 * 'height' metres above the top. */
void view_camera_init(ViewCamera *c, DVec3 dir, double height);

/* Moves the eye over the body: 'ahead' radians towards the heading,
 * 'aside' radians to the right. */
void view_camera_orbit(ViewCamera *c, double ahead, double aside);

/* Turns the heading 'angle' radians round 'up' (clockwise seen from above). */
void view_camera_turn(ViewCamera *c, double angle);

/* 'notches' > 0 comes down (each times VIEW_ZOOM_STEP), < 0 goes up; the
 * height stays between VIEW_HEIGHT_MIN and VIEW_HEIGHT_TOPS * top. */
#define VIEW_ZOOM_STEP 0.85
void view_camera_zoom(ViewCamera *c, double notches, double top);

/* The eye, from the centre, for a body whose highest ground is 'top' metres out. */
DVec3 view_camera_eye(const ViewCamera *c, double top);

/* Where the eye looks for that body (a basis: right, up, forward). */
Basis3 view_camera_basis(const ViewCamera *c, double top);

/* Radians the eye should orbit for a motion of 'pixels' logical pixels on
 * the screen, so the ground under the pointer follows it roughly: the
 * ground seen across the picture is about twice the height (at a 70-degree
 * view), less when high above the whole body. */
double view_camera_drag_angle(const ViewCamera *c, double top, double pixels);
