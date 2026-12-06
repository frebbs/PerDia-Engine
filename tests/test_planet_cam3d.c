/* =============================================================================
 * tests/test_planet_cam3d.c: the map-style camera over a planet
 * (render3d/planet_cam3d.h), with no window
 *
 * Checked: the pose's directions (straight down, north up the picture, east
 * to the right) and, turned by planet3_turn_below, the lit pass's own hand;
 * a pick hits a perfect sphere where the sum says and a bumpy ground on its
 * surface, first where the ray meets it; a grab keeps the grabbed point
 * under the pointer, from orbit and low over hills; zooming toward the
 * pointer keeps the point under it; tilting into a hill leaves the eye its
 * clearance; from orbit the tilt is held at 0; panning by the keys scales
 * with the distance; and the same calls give the same bytes. With
 * OBSTACLES (a square tower): a callback finding nothing changes nothing;
 * a pick lands on the roof and the wall; zooming toward the roof keeps it
 * under the pointer and a grab takes the tower; a fly-over never puts the
 * eye inside it, climbing a ramp (with a rise) rather than jumping.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/planet_cam3d.h"
#include "render3d/planet3d.h"

static const double R      = 6.4e6;     /* the planets' sea radius, metres */
static const double BUMP   = 200.0;     /* the bumpy ground's highest bump */
static const double BUMP_F = 3000.0;    /* its waves across the unit sphere (about 13 km long) */
static const double HILL   = 600.0;     /* the hill's height */
static const double HILL_W = 1500.0;    /* and its width, metres */
static const PlanetCam3Lens LENS = { 1.2, 16.0 / 9.0 };

/* ---- Three grounds (PlanetCam3GroundFn) -------------------------------------------- */

static double sphere(const void *ctx, DVec3 u)
{
    (void)ctx;
    (void)u;
    return R;
}

static double bumpy(const void *ctx, DVec3 u)
{
    (void)ctx;
    const double w = SDL_sin(u.x * BUMP_F) * SDL_sin(u.y * BUMP_F) * SDL_sin(u.z * BUMP_F);
    return R + BUMP * 0.5 * (1.0 + w);
}

/* A round hill on a sphere, its top at the direction 'ctx' points to. */
static double hill(const void *ctx, DVec3 u)
{
    const DVec3 *top = ctx;
    const double a = SDL_acos(SDL_clamp(dvec3_dot(u, *top), -1.0, 1.0)) * R;   /* metres from the top */
    return R + HILL * SDL_exp(-(a * a) / (HILL_W * HILL_W));
}

static const PlanetCam3Ground SPHERE = { .ground = sphere, .ctx = NULL, .top = 6.4e6 };   /* no obstacles */
static const PlanetCam3Ground BUMPY = { .ground = bumpy, .ctx = NULL, .top = 6.4e6 + 200.0 };

static DVec3 dir_at(double lat, double lon)
{
    return dvec3(SDL_cos(lat) * SDL_sin(lon), SDL_sin(lat), SDL_cos(lat) * SDL_cos(lon));
}

static bool near3(DVec3 a, DVec3 b, double tol)
{
    return dvec3_distance(a, b) < tol;
}

/* The grabbed point's place on the picture against the pointer's. */
static double miss_by(const PlanetCam3 *c, const PlanetCam3Ground *g, DVec3 point, double x, double y)
{
    const PlanetCam3Pose p = planet_cam3_pose(c, g);
    double px, py;
    if (!planet_cam3_project(&p, LENS, point, &px, &py)) return 1e9;
    return SDL_sqrt((px - x) * (px - x) + (py - y) * (py - y));
}

/* ---- Obstacles: a tower on the sphere ---------------------------------------------- */

static const double TOWER_H = 40.0;   /* a square tower at direction (0, 0, 1): its height */
static const double TOWER_A = 10.0;   /* and its half width, metres */

/* The tower (a PlanetCam3ObstacleFn): east is +x, north +y there. */
static double tower(const void *ctx, DVec3 u, double spread)
{
    (void)ctx;
    if (u.z <= 0.0) return 0.0;
    const double de = SDL_max(SDL_fabs(u.x * R) - TOWER_A, 0.0), dn = SDL_max(SDL_fabs(u.y * R) - TOWER_A, 0.0);
    const double d = SDL_sqrt(de * de + dn * dn);
    if (spread <= 0.0) return d == 0.0 ? TOWER_H : 0.0;
    return SDL_max(TOWER_H - d / spread, 0.0);
}

/* Nothing anywhere (a PlanetCam3ObstacleFn that always answers 0). */
static double nothing(const void *ctx, DVec3 u, double spread)
{
    (void)ctx;
    (void)u;
    (void)spread;
    return 0.0;
}

static const PlanetCam3Ground TOWER = { .ground = sphere, .ctx = NULL, .top = 6.4e6, .obstacles = tower, .obstacle_top = 40.0, .obstacle_step = 1.0 };
static const PlanetCam3Ground EMPTY = { .ground = sphere, .ctx = NULL, .top = 6.4e6, .obstacles = nothing, .obstacle_top = 0.0 };

/* True when 'p' (planet frame) is inside the tower. */
static bool in_tower(DVec3 p)
{
    const double r = dvec3_length(p);
    return p.z > 0.0 && SDL_fabs(p.x / r * R) < TOWER_A && SDL_fabs(p.y / r * R) < TOWER_A && r - R < TOWER_H;
}

static void test_obstacles_none(void)
{
    /* An obstacles callback that finds nothing picks and settles as none does. */
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3 a, b;
    planet_cam3_init(&a, dir_at(0.2, 0.3), 800.0, 0.4, 1.2);
    b = a;
    planet_cam3_settle(&a, &SPHERE, &l);
    planet_cam3_settle(&b, &EMPTY, &l);
    CHECK(same_bytes(&a, &b, sizeof a));
    const PlanetCam3Pose p = planet_cam3_pose(&a, &SPHERE);
    for (int i = 0; i < 8; i++) {
        PlanetCam3Hit h0, h1;
        const PlanetCam3Ray ray = planet_cam3_ray(&p, LENS, -0.7 + 0.2 * i, -0.5 + 0.1 * i);
        const bool k0 = planet_cam3_pick(&SPHERE, ray, &h0), k1 = planet_cam3_pick(&EMPTY, ray, &h1);
        CHECK(k0 == k1 && (!k0 || SDL_fabs(h0.t - h1.t) < 1e-5));
    }
}

static void test_obstacles_pick(void)
{
    PlanetCam3Hit hit;
    /* Straight down onto the roof, and straight down beside the tower. */
    REQUIRE(planet_cam3_pick(&TOWER, (PlanetCam3Ray){ dvec3(5.0, 3.0, R + 1000.0), dvec3(0, 0, -1) }, &hit));
    CHECK(SDL_fabs(dvec3_length(hit.point) - (R + TOWER_H)) < 1e-4);
    REQUIRE(planet_cam3_pick(&TOWER, (PlanetCam3Ray){ dvec3(25.0, 3.0, R + 1000.0), dvec3(0, 0, -1) }, &hit));
    CHECK(SDL_fabs(dvec3_length(hit.point) - R) < 1e-4);
    /* Level, 20 m up, from 200 m east: the east wall, 190 m on. */
    REQUIRE(planet_cam3_pick(&TOWER, (PlanetCam3Ray){ dvec3(200.0, 0.0, R + 20.0), dvec3(-1, 0, 0) }, &hit));
    CHECK(SDL_fabs(hit.t - 190.0) < 1e-3);
    /* Starting inside: a hit at the start. */
    REQUIRE(planet_cam3_pick(&TOWER, (PlanetCam3Ray){ dvec3(0.0, 0.0, R + 20.0), dvec3(1, 0, 0) }, &hit));
    CHECK(hit.t == 0.0);
}

static void test_obstacles_zoom_grab(void)
{
    /* From 100 m west, looking east at the tower: the roof under the pointer. */
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.0, -100.0 / R), 300.0, SDL_PI_D * 0.5, 0.7);
    planet_cam3_settle(&c, &TOWER, &l);
    const DVec3 roof = dvec3(2.0, -3.0, R + TOWER_H);
    const PlanetCam3Pose p = planet_cam3_pose(&c, &TOWER);
    double x, y;
    REQUIRE(planet_cam3_project(&p, LENS, roof, &x, &y));
    PlanetCam3Hit hit;
    REQUIRE(planet_cam3_pick(&TOWER, planet_cam3_ray(&p, LENS, x, y), &hit));
    CHECK(dvec3_distance(hit.point, roof) < 1e-3);
    REQUIRE(planet_cam3_zoom_at(&c, &TOWER, &l, LENS, x, y, 0.6));
    CHECK(miss_by(&c, &TOWER, roof, x, y) < 1e-4);   /* toward the roof: it stays under the pointer */
    REQUIRE(planet_cam3_grab_begin(&c, &TOWER, LENS, x, y));
    CHECK(SDL_fabs(dvec3_length(c.grab.point) - (R + TOWER_H)) < 1e-3);   /* the building is grabbed */
    planet_cam3_grab_move(&c, &TOWER, &l, LENS, x + 0.2, y - 0.1);
    CHECK(miss_by(&c, &TOWER, c.grab.point, x + 0.2, y - 0.1) < 1e-4);
}

/* Flies the target west to east across the tower at a low distance, tilted
 * north: never inside it, and with a rise the eye climbs, never jumps. */
static double fly_over_tower(double rise)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3Ground g = TOWER;
    g.obstacle_rise = rise;
    double jump = 0.0, last = -1.0;
    for (int i = 0; i <= 240; i++) {
        PlanetCam3 c;
        planet_cam3_init(&c, dir_at(0.3 * TOWER_A / R, (-60.0 + 0.5 * i) / R), 8.0, 0.0, 1.0);   /* the eye 6.7 m south */
        planet_cam3_settle(&c, &g, &l);
        const PlanetCam3Pose p = planet_cam3_pose(&c, &g);
        const double up = planet_cam3_eye_height(&p, &g);
        CHECK(c.distance == 8.0 && c.tilt == 1.0);   /* the lift is the pose's: the camera's numbers stay */
        CHECK(!in_tower(p.eye));
        CHECK(up - tower(NULL, dvec3_normalise(p.eye, p.target), 0.0) >= l.clearance - 1e-6);
        if (last >= 0.0) jump = SDL_max(jump, SDL_fabs(up - last));
        last = up;
    }
    return jump;
}

static void test_obstacles_settle(void)
{
    const double smooth = fly_over_tower(3.0), snap = fly_over_tower(1.0e9);
    printf("  obstacles: the eye's largest change a half-metre step: %.2f m with a rise of 3, %.2f m with none\n", smooth, snap);
    CHECK(smooth < 2.5 && snap > 20.0);   /* climbs a ramp; without one, jumps the tower's height */
}

/* ---- The tests ------------------------------------------------------------------ */

static void test_pose(void)
{
    PlanetCam3 c;
    planet_cam3_init(&c, dvec3(0.0, 0.0, 5.0), 1000.0, 0.0, 0.0);
    PlanetCam3Pose p = planet_cam3_pose(&c, &SPHERE);
    CHECK(near3(p.target, dvec3(0, 0, R), 1e-6) && near3(p.eye, dvec3(0, 0, R + 1000.0), 1e-6));
    CHECK(near3(p.forward, dvec3(0, 0, -1), 1e-12) && near3(p.up, dvec3(0, 1, 0), 1e-12));   /* north up the picture */
    CHECK(near3(p.right, dvec3(1, 0, 0), 1e-12));   /* east (+x at longitude 0: planet3_turn_below's) to the right */
    CHECK(SDL_fabs(planet_cam3_eye_height(&p, &SPHERE) - 1000.0) < 1e-6);
    /* Turned below the eye by planet3_turn_below, any pose is the lit pass's
     * view: right = cross(up, forward), and the eye straight above. */
    planet_cam3_init(&c, dir_at(0.7, -2.1), 3000.0, 1.1, 0.9);
    p = planet_cam3_pose(&c, &SPHERE);
    double lat, lon;
    planet_cam3_lat_lon(p.eye, &lat, &lon);
    CHECK(near3(dir_at(lat, lon), dvec3_normalise(p.eye, dvec3(0, 1, 0)), 1e-12));
    const Planet3Turn t = planet3_turn_below(lat, lon);
#define TO_WORLD(v) dvec3_add(dvec3_add(dvec3_scale(t.x, (v).x), dvec3_scale(t.y, (v).y)), dvec3_scale(t.z, (v).z))
    const DVec3 f = TO_WORLD(p.forward), u = TO_WORLD(p.up), r = TO_WORLD(p.right), e = TO_WORLD(p.eye);
#undef TO_WORLD
    CHECK(near3(dvec3_cross(u, f), r, 1e-12));
    CHECK(SDL_fabs(e.x) < 1e-6 && SDL_fabs(e.z) < 1e-6 && e.y > R);
    CHECK(near3(planet3_dir_in_planet(&t, f), p.forward, 1e-12));
}

static void test_pick_sphere(void)
{
    PlanetCam3Hit hit;
    /* Straight down from 3 R. */
    const PlanetCam3Ray down = { dvec3(0, 0, 3.0 * R), dvec3(0, 0, -1) };
    REQUIRE(planet_cam3_pick(&SPHERE, down, &hit));
    CHECK(near3(hit.point, dvec3(0, 0, R), 1e-6) && SDL_fabs(hit.t - 2.0 * R) < 1e-6);
    /* Slanting: the sum for a ray against a sphere. */
    const PlanetCam3Ray slant = { dvec3(0.3 * R, 0.2 * R, 2.0 * R), dvec3_normalise(dvec3(-0.25, -0.1, -1.0), dvec3(0, 0, 1)) };
    const double b = dvec3_dot(slant.from, slant.dir), cc = dvec3_dot(slant.from, slant.from) - R * R;
    const double t = -b - SDL_sqrt(b * b - cc);
    REQUIRE(planet_cam3_pick(&SPHERE, slant, &hit));
    CHECK(SDL_fabs(hit.t - t) < 1e-5 && SDL_fabs(dvec3_length(hit.point) - R) < 1e-5);
    CHECK(near3(hit.dir, dvec3_normalise(hit.point, dvec3(0, 1, 0)), 1e-12));
    /* Past the edge, and away from it: misses. */
    CHECK(!planet_cam3_pick(&SPHERE, (PlanetCam3Ray){ dvec3(1.01 * R, 0, 3.0 * R), dvec3(0, 0, -1) }, &hit));
    CHECK(!planet_cam3_pick(&SPHERE, (PlanetCam3Ray){ dvec3(0, 0, 3.0 * R), dvec3(0, 0, 1) }, &hit));
    /* Low and grazing: from 2 m up, a ray 1 degree down meets the ground about 115 m ahead. */
    const double a = 0.01745;   /* one degree, radians */
    const PlanetCam3Ray graze = { dvec3(0, 0, R + 2.0), dvec3(0, SDL_cos(a), -SDL_sin(a)) };
    REQUIRE(planet_cam3_pick(&SPHERE, graze, &hit));
    CHECK(SDL_fabs(hit.t - 2.0 / SDL_sin(a)) < 0.1);
}

static void test_pick_bumpy(void)
{
    int hits = 0;
    for (int i = 0; i < 40; i++) {
        const DVec3 at = dvec3_scale(dir_at(0.3 + 0.01 * i, 1.0 - 0.013 * i), R + BUMP + 50.0 + 400.0 * i);
        const DVec3 dir = dvec3_normalise(dvec3_add(dvec3_scale(at, -1.0 / R), dvec3(0.3 * SDL_sin(i), 0.2, 0.25 * SDL_cos(i))), dvec3(0, 1, 0));
        const PlanetCam3Ray ray = { at, dir };
        PlanetCam3Hit hit;
        if (!planet_cam3_pick(&BUMPY, ray, &hit)) continue;
        hits++;
        /* On the ground, to a millimetre... */
        CHECK(SDL_fabs(dvec3_length(hit.point) - bumpy(NULL, hit.dir)) < 1e-3);
        /* ...and the first meeting: no point before it is under the ground. */
        bool above = true;
        for (int k = 0; k < 400; k++) {
            const DVec3 q = dvec3_add(ray.from, dvec3_scale(ray.dir, hit.t * k / 400.0));
            above = above && dvec3_length(q) - bumpy(NULL, dvec3_normalise(q, dir)) > -1e-3;
        }
        CHECK(above);
    }
    CHECK(hits > 30);
}

/* Grabs at 'from' and drags to each of 'to': the point stays under the pointer. */
static void grab_case(PlanetCam3 c, const PlanetCam3Ground *g, double tol)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    planet_cam3_settle(&c, g, &l);
    const PlanetCam3 before = c;
    REQUIRE(planet_cam3_grab_begin(&c, g, LENS, 0.3, -0.2));
    const DVec3 grabbed = c.grab.point;
    const double path[4][2] = { { 0.25, -0.1 }, { 0.0, 0.2 }, { -0.4, 0.3 }, { -0.1, -0.35 } };
    for (int i = 0; i < 4; i++) {
        planet_cam3_grab_move(&c, g, &l, LENS, path[i][0], path[i][1]);
        CHECK(miss_by(&c, g, grabbed, path[i][0], path[i][1]) < tol);
    }
    CHECK(SDL_fabs(c.tilt - before.tilt) < 1e-9 && SDL_fabs(c.distance - before.distance) < 1e-9);
    CHECK(dvec3_distance(c.target, before.target) > 1e-6);   /* it moved */
    planet_cam3_grab_end(&c);
    CHECK(c.grab.active == 0);
    planet_cam3_grab_move(&c, g, &l, LENS, 0.9, 0.9);   /* no grab: nothing */
}

static void test_grab(void)
{
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.4, 0.8), 2.0 * R, 0.0, 0.0);   /* from orbit, the globe whole */
    grab_case(c, &SPHERE, 1e-7);
    planet_cam3_init(&c, dir_at(-0.2, 2.5), 2000.0, 0.7, 0.8);   /* low, tilted */
    grab_case(c, &SPHERE, 1e-7);
    planet_cam3_init(&c, dir_at(0.31, 1.02), 900.0, -1.2, 1.0);  /* low over the bumps */
    grab_case(c, &BUMPY, 1e-4);
    /* Off the planet: a pan by the motion, scaled by the distance. */
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    planet_cam3_init(&c, dir_at(0.0, 0.0), 2.0 * R, 0.0, 0.0);
    CHECK(!planet_cam3_grab_begin(&c, &SPHERE, LENS, 0.97, 0.97));
    planet_cam3_init(&c, dir_at(0.0, 0.0), 1000.0, 0.0, 0.0);
    c.grab = (PlanetCam3Grab){ .x = 0.0, .y = 0.0, .active = 1, .hit = 0 };
    planet_cam3_grab_move(&c, &SPHERE, &l, LENS, 0.0, -0.1);   /* dragged down: the target goes north */
    const double moved = SDL_acos(dvec3_dot(c.target, dir_at(0.0, 0.0))) * R;
    CHECK(c.target.y > 0.0 && SDL_fabs(moved - 0.1 * 1000.0 * SDL_tan(0.6) * 9.0 / 16.0) < 0.01);
}

static void test_zoom(void)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.31, 1.02), 5000.0, 0.4, 1.3);
    planet_cam3_settle(&c, &BUMPY, &l);
    const PlanetCam3Pose p = planet_cam3_pose(&c, &BUMPY);
    PlanetCam3Hit hit;
    REQUIRE(planet_cam3_pick(&BUMPY, planet_cam3_ray(&p, LENS, 0.4, -0.3), &hit));
    for (int i = 0; i < 6; i++) {
        const double before = c.distance;
        CHECK(planet_cam3_zoom_at(&c, &BUMPY, &l, LENS, 0.4, -0.3, i < 4 ? 0.6 : 1.5));
        CHECK(SDL_fabs(c.distance - before * (i < 4 ? 0.6 : 1.5)) < 1e-6);
        CHECK(miss_by(&c, &BUMPY, hit.point, 0.4, -0.3) < 1e-4);
    }
    /* Into the sky (tilted, the picture's top): no ground, the target stays. */
    const DVec3 target = c.target;
    CHECK(!planet_cam3_zoom_at(&c, &BUMPY, &l, LENS, 0.0, 0.99, 0.5));
    CHECK(near3(c.target, target, 1e-15));
    /* The limits hold. */
    for (int i = 0; i < 100; i++) (void)planet_cam3_zoom_at(&c, &BUMPY, &l, LENS, 0.0, 0.0, 0.5);
    CHECK(c.distance == l.min_distance);
    for (int i = 0; i < 100; i++) (void)planet_cam3_zoom_at(&c, &BUMPY, &l, LENS, 0.0, 0.0, 2.0);
    CHECK(c.distance == l.max_distance && c.tilt == 0.0);
}

static void test_clearance(void)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    /* The hill 1.2 km south of the target; looking north, the eye swings
     * south over it as the camera tilts. */
    const DVec3 top = dir_at(-1200.0 / R, 0.5);
    const PlanetCam3Ground g = { .ground = hill, .ctx = &top, .top = R + HILL };
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.0, 0.5), 1500.0, 0.0, 0.0);
    planet_cam3_settle(&c, &g, &l);
    for (int i = 0; i < 30; i++) {
        planet_cam3_orbit(&c, &g, &l, 0.0, 0.05);
        const PlanetCam3Pose p = planet_cam3_pose(&c, &g);
        CHECK(planet_cam3_eye_height(&p, &g) >= l.clearance - 1e-6);
    }
    CHECK(c.tilt > 0.5 && c.tilt < 1.45);   /* it tilted, but not all the way: the hill stopped it */
    const PlanetCam3Pose p = planet_cam3_pose(&c, &g);
    CHECK(planet_cam3_eye_height(&p, &g) < l.clearance + 1.0);   /* stopped at the hill, not short of it */
    /* The target stays on the ground. */
    CHECK(SDL_fabs(dvec3_length(p.target) - hill(&top, c.target)) < 1e-6);
}

static void test_tilt_limit(void)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.2, 0.2), 2.0 * R, 0.0, 0.0);
    planet_cam3_orbit(&c, &SPHERE, &l, 0.3, 1.0);
    CHECK(c.tilt == 0.0 && SDL_fabs(c.heading - 0.3) < 1e-12);   /* from orbit: straight on */
    CHECK(planet_cam3_tilt_limit(&l, 100.0) == l.max_tilt && planet_cam3_tilt_limit(&l, R) == 0.0);
    const double mid = planet_cam3_tilt_limit(&l, R * 0.2);
    CHECK(mid > 0.0 && mid < l.max_tilt);
    c.distance = 300.0;
    planet_cam3_orbit(&c, &SPHERE, &l, 0.0, 1.0);
    CHECK(SDL_fabs(c.tilt - 1.0) < 1e-12);
    planet_cam3_orbit(&c, &SPHERE, &l, 0.0, 1.0);
    CHECK(c.tilt == l.max_tilt);
    /* Zooming out brings it back to straight down. */
    c.distance = 2.0 * R;
    planet_cam3_settle(&c, &SPHERE, &l);
    CHECK(c.tilt == 0.0);
}

static void test_fly(void)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    PlanetCam3 c;
    planet_cam3_init(&c, dir_at(0.0, 0.0), 1000.0, SDL_PI_D * 0.5, 0.0);   /* facing east */
    planet_cam3_fly(&c, &SPHERE, &l, 0.0, 1.0, 0.0, 0.5);   /* half a distance ahead */
    CHECK(SDL_fabs(SDL_acos(dvec3_dot(c.target, dir_at(0.0, 0.0))) * R - 500.0) < 1e-3);
    CHECK(c.target.x > 0.0 && SDL_fabs(c.heading - SDL_PI_D * 0.5) < 1e-9);   /* east: +x, still facing east */
    planet_cam3_fly(&c, &SPHERE, &l, 0.0, 0.0, 1.0, 1.0);
    CHECK(SDL_fabs(c.distance - 1000.0 / SDL_exp(1.0)) < 1e-6);
    /* Blending: halfway on a log scale, the short way round. */
    PlanetCam3 a = c, b = c;
    a.distance = 100.0;
    b.distance = 10000.0;
    a.heading = 3.0;
    b.heading = -3.0;
    const PlanetCam3 m = planet_cam3_blend(&a, &b, 0.5);
    CHECK(SDL_fabs(m.distance - 1000.0) < 1e-9 && SDL_fabs(SDL_fabs(m.heading) - SDL_PI_D) < 1e-9);
}

/* The same calls give the same bytes (no padding in PlanetCam3, so bytes say it). */
static void run_script(PlanetCam3 *c)
{
    const PlanetCam3Limits l = planet_cam3_limits_default(R);
    planet_cam3_init(c, dir_at(0.31, 1.02), 3.0 * R, 0.0, 0.0);
    for (int i = 0; i < 60; i++) {
        (void)planet_cam3_zoom_at(c, &BUMPY, &l, LENS, 0.2 * SDL_sin(i), 0.1, 0.8);
        if (i % 10 == 0) (void)planet_cam3_grab_begin(c, &BUMPY, LENS, 0.1, 0.1);
        planet_cam3_grab_move(c, &BUMPY, &l, LENS, 0.1 + 0.01 * (i % 10), 0.1);
        planet_cam3_orbit(c, &BUMPY, &l, 0.02, 0.03);
        planet_cam3_fly(c, &BUMPY, &l, 0.1, 0.2, 0.0, 1.0 / 60.0);
    }
}

static void test_determinism(void)
{
    CHECK(sizeof(PlanetCam3) == 12 * sizeof(double) && sizeof(PlanetCam3Grab) == 6 * sizeof(double));
    PlanetCam3 a, b;
    run_script(&a);
    run_script(&b);
    CHECK(same_bytes(&a, &b, sizeof a));
    CHECK(a.distance < 3.0 * R && a.distance >= 5.0);
}

int main(void)
{
    printf("test_planet_cam3d\n");
    test_pose();
    test_pick_sphere();
    test_pick_bumpy();
    test_grab();
    test_zoom();
    test_clearance();
    test_tilt_limit();
    test_fly();
    test_determinism();
    test_obstacles_none();
    test_obstacles_pick();
    test_obstacles_zoom_grab();
    test_obstacles_settle();
    return test_finish();
}
