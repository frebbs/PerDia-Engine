/* =============================================================================
 * view/view_camera.c: the viewer's god camera (see view_camera.h)
 *
 * Every turn is the same small rule: two vectors at right angles, a and b,
 * turned by an angle in their own plane, become
 *     a' = a cos t + b sin t,     b' = b cos t - a sin t
 * (a towards b). Orbiting ahead turns (up, north); aside turns (up, right);
 * turning the heading turns (north, right). After each, the pair is made
 * length 1 and at right angles again, so rounding never adds up.
 * ============================================================================= */

#include "view_camera.h"

#include <SDL3/SDL.h>

static const double LOOK_LOW = 0.18;    /* radians below the horizon at the least height */
static const double LOOK_TOPS = 0.5;    /* at this many tops of height and above: straight down */
static const double FOV_SPAN = 1.4;     /* the ground across the picture, times the height (a 70-degree view) */
static const double LOGICAL_W = 1920.0; /* the renderer's logical width (core/config.h) */

/* The right of a camera standing on 'up' facing 'north'; the engine's
 * bases have right = up x forward (render3d/orient3d.h). */
static DVec3 right_of(const ViewCamera *c)
{
    return dvec3_cross(c->up, c->north);
}

/* 'up' length 1; 'north' made at right angles to it and length 1. */
static void tidy(ViewCamera *c)
{
    c->up = dvec3_normalise(c->up, dvec3(0.0, 1.0, 0.0));
    DVec3 n = dvec3_sub(c->north, dvec3_scale(c->up, dvec3_dot(c->north, c->up)));   /* the part along up taken out */
    if (dvec3_length(n) < 1e-9) n = dvec3_cross(c->up, dvec3(1.0, 0.0, 0.0));
    if (dvec3_length(n) < 1e-9) n = dvec3_cross(c->up, dvec3(0.0, 0.0, 1.0));
    c->north = dvec3_normalise(n, dvec3(0.0, 0.0, 1.0));
}

/* *a turned 't' radians towards *b, and *b with it (the rule above). */
static void turn_pair(DVec3 *a, DVec3 *b, double t)
{
    const double co = SDL_cos(t), si = SDL_sin(t);
    const DVec3 na = dvec3_add(dvec3_scale(*a, co), dvec3_scale(*b, si));
    const DVec3 nb = dvec3_sub(dvec3_scale(*b, co), dvec3_scale(*a, si));
    *a = na;
    *b = nb;
}

void view_camera_init(ViewCamera *c, DVec3 dir, double height)
{
    c->up = dir;
    c->north = dvec3(0.0, 1.0, 0.0);
    c->height = height;
    tidy(c);
}

void view_camera_orbit(ViewCamera *c, double ahead, double aside)
{
    turn_pair(&c->up, &c->north, ahead);
    DVec3 right = right_of(c);
    turn_pair(&c->up, &right, aside);
    tidy(c);
}

void view_camera_turn(ViewCamera *c, double angle)
{
    DVec3 right = right_of(c);
    turn_pair(&c->north, &right, angle);
    tidy(c);
}

void view_camera_zoom(ViewCamera *c, double notches, double top)
{
    c->height *= SDL_pow(VIEW_ZOOM_STEP, notches);
    c->height = SDL_clamp(c->height, VIEW_HEIGHT_MIN, VIEW_HEIGHT_TOPS * top);
}

DVec3 view_camera_eye(const ViewCamera *c, double top)
{
    return dvec3_scale(c->up, top + c->height);
}

/* How far below the horizon the eye looks: LOOK_LOW at the least height,
 * straight down (pi / 2) from LOOK_TOPS tops up, in between by the log of
 * the height. */
static double look_down(const ViewCamera *c, double top)
{
    const double high = SDL_max(LOOK_TOPS * top, VIEW_HEIGHT_MIN * 2.0);
    const double h = SDL_clamp(c->height, VIEW_HEIGHT_MIN, high);
    const double t = SDL_log(h / VIEW_HEIGHT_MIN) / SDL_log(high / VIEW_HEIGHT_MIN);   /* 0 low .. 1 high */
    return LOOK_LOW + (SDL_PI_D * 0.5 - LOOK_LOW) * t * t;   /* t squared: stays low longer, tips over late */
}

Basis3 view_camera_basis(const ViewCamera *c, double top)
{
    const double look = look_down(c, top);
    const DVec3 forward = dvec3_sub(dvec3_scale(c->north, SDL_cos(look)), dvec3_scale(c->up, SDL_sin(look)));
    /* The picture's up: the heading, tipped up as forward tips down (the
     * same turn: up and north turned together). */
    const DVec3 up = dvec3_add(dvec3_scale(c->up, SDL_cos(look)), dvec3_scale(c->north, SDL_sin(look)));
    const Basis3 rough = { .right = dvec3_to_vec3(right_of(c)), .up = dvec3_to_vec3(up), .forward = dvec3_to_vec3(forward) };
    return basis3_orthonormalise(&rough);
}

double view_camera_drag_angle(const ViewCamera *c, double top, double pixels)
{
    const double span = FOV_SPAN * SDL_min(c->height, top);   /* metres of ground across the picture, roughly */
    return pixels / LOGICAL_W * span / top;                     /* metres on the ground over the top's radius */
}
