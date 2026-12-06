/* =============================================================================
 * render3d/planet_cam3d.h: a map-style camera over a planet, with ground
 * picking in doubles
 *
 * The camera a map or a world observer flies: from orbit, where the whole
 * globe is seen straight on, down to a few metres above a street, with the
 * controls of a map program (Google Earth's): the LEFT DRAG grabs the ground
 * and drags it (the point grabbed stays under the pointer), the WHEEL zooms
 * toward the pointer (the point under it stays under it), the RIGHT DRAG
 * turns round the point looked at and tilts toward the horizon, and the keys
 * or a pad pan and zoom at a speed that grows with the height.
 *
 * WHAT IT IS. A plain value (PlanetCam3) of four numbers and a grab:
 *   target    the point looked at: a direction from the planet's centre,
 *             length 1. Its place is on the ground: target * ground(target).
 *   distance  metres from the eye to that point (a few metres to several
 *             planet radii; zoom multiplies it, so it moves on a log scale);
 *   heading   radians round the local up at the target: 0 looks north (the
 *             planet's +y pole), pi / 2 looks east;
 *   tilt      radians from straight down: 0 looks straight down, near
 *             pi / 2 along the ground. A limit lets it tilt only when low
 *             (PlanetCam3Limits), so the globe is seen straight on from orbit.
 * The eye is the target's ground point moved back along the view by
 * 'distance'. After every change the eye is kept 'clearance' metres above
 * the ground under it, by tilting less (planet_cam3_settle).
 *
 * THE GROUND IS A CALLBACK. The camera knows no planet type and no surface:
 * a PlanetCam3Ground hands it a function giving the ground's distance from
 * the planet's centre (metres) for a direction, and a bound: the planet's
 * largest radius (sea radius + relief). A Planet3 surface (planet3d.h), a
 * height map wrapped round a ball, a perfect sphere in a test: all the same.
 *
 * OBSTACLES: AN OPTIONAL SECOND CALLBACK. What stands on the ground (a
 * town's buildings, a tower, a mast) is handed over apart from it: for a
 * direction, the height of the highest solid thing there above the ground
 * (render3d/town3d.h's town3_solids_height answers it for a town). With it
 * the pick finds a roof, not the ground under it, so zooming toward a roof
 * goes toward the roof and a grab on a building drags the building; and
 * the pose LIFTS the eye straight up over them, a clearance above. So that
 * the eye RISES over a building rather than jumping onto its roof at the
 * wall, the pose asks for the obstacles' smooth COVER (the callback's
 * 'spread': each thing counted beside its footprint too, lower by
 * obstacle_rise metres a metre away): the eye climbs a ramp toward a
 * building's top before it reaches it, never goes inside, and comes down
 * the other side (the camera's own numbers are not changed by the lift). With no obstacles callback (NULL) every call
 * does exactly what it did without one.
 *
 * THE FRAME. The planet's own, centre at (0, 0, 0), in doubles (dvec3.h):
 * metres, north pole +y, the frame render3d/planet3d.h's surfaces and
 * planet3_turn_below's latitude and longitude are in (longitude from +z
 * toward +x, which is east). planet3_turn_below takes that frame into the
 * world with x east, y up and z north; the pose's right, up and forward,
 * taken through the same turn, are then the lit pass's view (right =
 * cross(up, forward)). planet_cam3_lat_lon gives the latitude and longitude
 * of a direction, so a game draws as the PLANET AIR lab does: the turn below
 * the eye, the planet's centre straight under the world's origin, and the
 * eye near the origin, where floats are precise.
 *
 * PICKING. planet_cam3_ray turns a point of the picture (normalised device
 * coordinates: x -1 left to 1 right, y -1 bottom to 1 top) into a ray in
 * doubles; planet_cam3_pick finds where it meets the ground: the ray against
 * the bounding sphere, then a march along it (steps as long as the ground
 * allows, taking its slopes to be at most 45 degrees), then bisection to a
 * millimetre's millionth. A ray that misses the planet gives false.
 *
 * GRAB, ZOOM TO THE POINTER. Both turn the whole camera about the planet's
 * centre: a rotation keeps the tilt and the heading as the ground sees them,
 * so nothing spins. The grab stores the ground point under the pointer at
 * its start; each move finds the rotation that brings it back under the
 * pointer (three corrections, so a rise or a dip in the ground under the
 * target keeps it there to well under a pixel). A grab that starts off the
 * planet pans instead, by the pointer's motion scaled by the distance.
 *
 * Determinism: pure functions of their arguments and the ground callback;
 * no clock, no randomness, no memory kept. The same inputs give the same
 * bits on one build. The cost: a pick calls the ground some tens of times
 * (more for a ray grazing the ground: at most PLANET_CAM3_MARCH_STEPS);
 * settle calls it once, or some twenty times while it tilts less.
 *
 * Ownership: PlanetCam3 is the caller's value (in a game's World, a lab's
 * state); it holds no pointer, so it copies, saves and replays as bytes
 * (no padding: sizeof is 96). PlanetCam3Ground holds a pointer the camera
 * only passes back to the callback: its context is the caller's and must
 * outlive the call. Nothing is allocated.
 *
 * Example (from labs/game/lab_planet_camera.c):
 *     const PlanetCam3Ground g = ground();
 *     const PlanetCam3Limits l = planet_cam3_limits_default(RADIUS);
 *     if (left && !was_left) (void)planet_cam3_grab_begin(&s->cam, &g, LENS, x, y);
 *     else if (left) planet_cam3_grab_move(&s->cam, &g, &l, LENS, x, y);
 *     else planet_cam3_grab_end(&s->cam);
 *     if (in->wheel != 0.0f) (void)planet_cam3_zoom_at(&s->cam, &g, &l, LENS, x, y, SDL_pow(WHEEL_STEP, in->wheel));
 *     ...
 *     const PlanetCam3Pose p = planet_cam3_pose(&cam, &g);
 *     double lat, lon;
 *     planet_cam3_lat_lon(p.eye, &lat, &lon);
 *     const Planet3Turn turn = planet3_turn_below(lat, lon);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/dvec3.h"

/* The most steps planet_cam3_pick marches along one ray before it gives up
 * (a ray grazing a flat sea takes the most). */
#define PLANET_CAM3_MARCH_STEPS 4096

/* The ground's distance from the planet's centre, metres, in direction
 * 'unit_dir' (length 1, planet frame). 'ctx' is PlanetCam3Ground.ctx. It
 * must be pure: the same direction gives the same distance every time. */
typedef double (*PlanetCam3GroundFn)(const void *ctx, DVec3 unit_dir);

/* What stands on the ground in direction 'unit_dir' (length 1, planet
 * frame): the height of the highest solid thing there above the ground,
 * metres (0: nothing). 'spread' 0 asks for exactly what is there; above 0
 * for its smooth COVER: each thing counted beside its footprint too, at its
 * top less 1 / spread metres a metre from it, so the answer is never below
 * the exact one and changes by at most 1 / spread metres a metre across
 * the ground (town3_solids_height's spread). 'ctx' is PlanetCam3Ground.ctx.
 * It must be pure, as the ground. */
typedef double (*PlanetCam3ObstacleFn)(const void *ctx, DVec3 unit_dir, double spread);

/* The ground the camera flies over (a value; 'ctx' is borrowed). The
 * obstacles' fields may be left zeroed: no obstacles. */
typedef struct PlanetCam3Ground {
    PlanetCam3GroundFn   ground;          /* never NULL */
    const void          *ctx;             /* handed back to 'ground' and 'obstacles'; may be NULL */
    double               top;             /* the largest distance 'ground' returns: sea radius + relief, metres */
    PlanetCam3ObstacleFn obstacles;       /* what stands on the ground (NULL: nothing) */
    double               obstacle_top;    /* the most 'obstacles' returns, metres (a bound: the tallest thing) */
    double               obstacle_step;   /* the narrowest thing, about, metres: a pick steps no farther
                                           * among them (0: 1 m) */
    double               obstacle_clear;  /* metres the eye keeps above their cover (0: 2 m) */
    double               obstacle_rise;   /* metres the eye climbs a metre nearer one, at most (0: 3; a
                                           * very large rise: none, the eye jumps up at the wall) */
} PlanetCam3Ground;

/* How far the camera may go (a value). */
typedef struct PlanetCam3Limits {
    double min_distance;      /* metres from the eye to the target, at least */
    double max_distance;      /* and at most */
    double max_tilt;          /* radians from straight down, at most (below pi / 2) */
    double tilt_full_below;   /* at or below this distance the whole max_tilt is allowed */
    double tilt_none_above;   /* at or above this one none: straight down (between: on a log scale) */
    double clearance;         /* metres the eye stays above the ground under it, at least */
} PlanetCam3Limits;

/* The grab in progress (part of PlanetCam3; zeroed: none). */
typedef struct PlanetCam3Grab {
    DVec3  point;    /* the ground point grabbed, planet frame (when 'hit') */
    double x, y;     /* the pointer's last place, normalised device coordinates */
    int    active;   /* 1 between grab_begin and grab_end */
    int    hit;      /* 1: the grab is on the ground; 0: it missed, and pans */
} PlanetCam3Grab;

/* The camera (a value; see the file's comment for each field). */
typedef struct PlanetCam3 {
    DVec3          target;     /* the direction of the point looked at, length 1 */
    double         distance;   /* metres from the eye to the target's ground point */
    double         heading;    /* radians round the local up: 0 north, pi / 2 east (-pi .. pi) */
    double         tilt;       /* radians from straight down */
    PlanetCam3Grab grab;
} PlanetCam3;

/* The picture's lens (a value): the horizontal field of view, radians, and
 * the picture's width / height. */
typedef struct PlanetCam3Lens {
    double fov_x;
    double aspect;
} PlanetCam3Lens;

/* Where the eye is and where it looks, planet frame (a value). 'forward',
 * 'up' and 'right' have length 1 and are at right angles; a point of the
 * picture at (x, y) lies along forward + right * x * tan(fov_x / 2) +
 * up * y * tan(fov_x / 2) / aspect. */
typedef struct PlanetCam3Pose {
    DVec3 eye;       /* from the planet's centre, metres */
    DVec3 target;    /* the target's ground point, from the centre */
    DVec3 forward, up, right;
} PlanetCam3Pose;

/* A ray (a value): from 'from' along 'dir' (length 1), planet frame. */
typedef struct PlanetCam3Ray {
    DVec3 from, dir;
} PlanetCam3Ray;

/* Where a ray met the ground (a value). */
typedef struct PlanetCam3Hit {
    DVec3  point;   /* on the ground, from the centre, metres */
    DVec3  dir;     /* its direction from the centre, length 1 */
    double t;       /* metres along the ray */
} PlanetCam3Hit;

/* Limits for a planet of sea radius 'radius' metres: 5 m to four radii
 * away, tilting up to 1.45 radians below a twentieth of the radius and not
 * at all from one radius up, the eye 2 m above the ground at least. */
PlanetCam3Limits planet_cam3_limits_default(double radius);

/* A camera looking at direction 'target' (any length but 0) from
 * 'distance' metres, at 'heading' and 'tilt', no grab. Fills '*c'. Call
 * planet_cam3_settle after to apply the limits. */
void planet_cam3_init(PlanetCam3 *c, DVec3 target, double distance, double heading, double tilt);

/* The tilt the limits allow at 'distance' metres: max_tilt low, 0 high,
 * on a log scale of the distance between. */
double planet_cam3_tilt_limit(const PlanetCam3Limits *l, double distance);

/* Brings the camera inside the limits: the distance between its bounds,
 * the heading within a turn, the tilt within planet_cam3_tilt_limit, then
 * the eye 'clearance' above the ground under it (tilting less if need be).
 * The obstacles are not its business: planet_cam3_pose lifts the eye over
 * them, and the camera's numbers stay as asked. */
void planet_cam3_settle(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l);

/* The eye and its view for the camera (calls the ground once). With
 * obstacles the eye is LIFTED straight up over its place on the ground
 * until it is obstacle_clear above their cover (spread 1 / obstacle_rise),
 * the target kept: the view tilts down toward it a little more. The lift
 * is the pose's, not the camera's: its distance and tilt stay as asked, so
 * once past a building the eye comes down again. */
PlanetCam3Pose planet_cam3_pose(const PlanetCam3 *c, const PlanetCam3Ground *g);

/* The eye's height above the ground under it, metres (calls the ground once). */
double planet_cam3_eye_height(const PlanetCam3Pose *p, const PlanetCam3Ground *g);

/* The latitude and longitude (radians) of direction 'dir' (any length but
 * 0), as planet3_turn_below takes them: latitude toward +y, longitude from
 * +z toward +x. Writes '*lat' and '*lon', the caller's. */
void planet_cam3_lat_lon(DVec3 dir, double *lat, double *lon);

/* The ray from the eye through picture point (x, y), normalised device
 * coordinates (x right, y up, -1 .. 1 across the picture). */
PlanetCam3Ray planet_cam3_ray(const PlanetCam3Pose *p, PlanetCam3Lens lens, double x, double y);

/* Where 'point' (planet frame) is on the picture, normalised device
 * coordinates: true and '*x', '*y' set (the caller's) when it is in front
 * of the eye, false (and nothing written) when it is behind. */
bool planet_cam3_project(const PlanetCam3Pose *p, PlanetCam3Lens lens, DVec3 point, double *x, double *y);

/* Where 'ray' first meets the ground, or with obstacles what stands on it
 * (a roof, a wall): true and '*hit' (the caller's) set, or false when it
 * misses the planet. A ray starting under the ground (or inside an
 * obstacle) hits at its start. With obstacles the march steps over their
 * cover, and by at most obstacle_step inside it, then bisects. */
bool planet_cam3_pick(const PlanetCam3Ground *g, PlanetCam3Ray ray, PlanetCam3Hit *hit);

/* Starts a grab at picture point (x, y): picks the ground under it and
 * keeps it. Returns whether there was ground; either way the grab is on. */
bool planet_cam3_grab_begin(PlanetCam3 *c, const PlanetCam3Ground *g, PlanetCam3Lens lens, double x, double y);

/* The pointer, grabbing, is now at (x, y): the camera turns about the
 * planet's centre so the grabbed point is under it (to well under a pixel,
 * unless the limits moved the eye); a grab that missed the ground pans by
 * the pointer's motion times the distance. Nothing without a grab. */
void planet_cam3_grab_move(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                           PlanetCam3Lens lens, double x, double y);

/* Ends the grab (the button let go). */
void planet_cam3_grab_end(PlanetCam3 *c);

/* Zooms by 'factor' (the distance times it: below 1 comes nearer) toward
 * picture point (x, y): the ground point under it stays under it. With no
 * ground there it zooms on the target. Returns whether there was ground. */
bool planet_cam3_zoom_at(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                         PlanetCam3Lens lens, double x, double y, double factor);

/* Turns round the target: 'heading' radians more (clockwise seen from
 * above) and 'tilt' radians more toward the horizon (the right drag). */
void planet_cam3_orbit(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l, double heading, double tilt);

/* Moves the target over the ground: 'right' metres toward the picture's
 * right and 'ahead' metres along the heading. */
void planet_cam3_pan(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l, double right, double ahead);

/* The keys' or a pad's flight for 'dt' seconds: 'right' and 'ahead' in
 * distances a second (the speed grows with the height; past the planet's
 * radius, in radii a second), 'zoom' in e-folds a second (above 0 nearer). */
void planet_cam3_fly(PlanetCam3 *c, const PlanetCam3Ground *g, const PlanetCam3Limits *l,
                     double right, double ahead, double zoom, double dt);

/* The camera the share 't' of the way from 'a' to 'b' (0: a, 1: b), to
 * draw between two ticks: the target along the arc, the distance on a log
 * scale, the heading the short way round; the grab is b's. */
PlanetCam3 planet_cam3_blend(const PlanetCam3 *a, const PlanetCam3 *b, double t);
