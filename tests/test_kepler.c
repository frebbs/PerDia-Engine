/* =============================================================================
 * tests/test_kepler.c: orbits from the clock, orbit rings and gravity wells
 * (render3d/kepler.h), headless
 *
 * Kepler's equation is solved to the last digits for every eccentricity; a
 * circle keeps its radius and a turn takes one period; an ellipse is
 * nearest at t = 0 and farthest half a period later, and sweeps equal
 * areas in equal times; the velocity is the place's derivative; a body is
 * where it was after a million seconds (no drift); the third law both
 * ways; the ring is drawn into a collecting renderer (closed, cut at the
 * near plane); a well pulls inside its radius only, and the innermost of
 * nested wells is found.
 * ============================================================================= */

#include <math.h>   /* NAN */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "render3d/kepler.h"
#include "render3d/view3d.h"

static bool near(double a, double b, double tolerance)
{
    return SDL_fabs(a - b) <= tolerance;
}

/* E - e sin E = M to the last digits, for eccentricities from a circle to a
 * comet and mean anomalies all round (and beyond: whole turns are kept). */
static void test_kepler_equation(void)
{
    static const double ECCS[] = { 0.0, 0.1, 0.5, 0.8, 0.9, 0.97 };
    for (size_t k = 0; k < SDL_arraysize(ECCS); k++) {
        for (int i = -40; i <= 400; i++) {
            const double m = (double)i * 0.0371;   /* -1.5 .. 14.8 radians: past two whole turns */
            const double e = kepler_eccentric_anomaly(m, ECCS[k]);
            CHECK(near(e - ECCS[k] * SDL_sin(e) - m, 0.0, 1e-12));
        }
    }
    /* At the nearest and farthest points E and M agree. */
    CHECK(near(kepler_eccentric_anomaly(0.0, 0.9), 0.0, 1e-15));
    CHECK(near(kepler_eccentric_anomaly(SDL_PI_D, 0.9), SDL_PI_D, 1e-12));
}

static void test_circle(void)
{
    const KeplerOrbit o = { .radius = 1000.0, .ecc = 0.0, .incline = 0.4, .node = 1.1, .periapsis = 0.3,
                            .period = 100.0, .phase = 0.25 };
    const DVec3 start = kepler_position(&o, 0.0);
    for (int i = 0; i < 50; i++) {
        const double t = (double)i * 3.7;
        CHECK(near(dvec3_length(kepler_position(&o, t)), 1000.0, 1e-9));
        /* The speed of a circle: its length over its period. */
        CHECK(near(dvec3_length(kepler_velocity(&o, t)), 2.0 * SDL_PI_D * 1000.0 / 100.0, 1e-9));
    }
    /* One period later it is back; half a period, opposite. */
    CHECK(dvec3_distance(kepler_position(&o, 100.0), start) < 1e-9);
    const DVec3 half = kepler_position(&o, 50.0);
    CHECK(near(half.x, -start.x, 1e-9) && near(half.y, -start.y, 1e-9) && near(half.z, -start.z, 1e-9));
    /* Untilted, it stays in the plane and goes round anticlockwise from above: +x towards +z. */
    const KeplerOrbit flat = { .radius = 500.0, .period = 60.0 };
    CHECK(SDL_fabs(kepler_position(&flat, 17.0).y) < 1e-12);
    CHECK(near(kepler_position(&flat, 0.0).x, 500.0, 1e-9) && kepler_position(&flat, 5.0).z > 0.0);
    /* No period or no radius: it sits on its parent. */
    const KeplerOrbit still = { .radius = 500.0, .period = 0.0 };
    CHECK(dvec3_length(kepler_position(&still, 5.0)) == 0.0 && dvec3_length(kepler_velocity(&still, 5.0)) == 0.0);
    const KeplerOrbit none = { .period = 10.0 };
    CHECK(dvec3_length(kepler_position(&none, 5.0)) == 0.0 && dvec3_length(kepler_point_at_angle(&none, 1.0)) == 0.0);
}

static void test_ellipse(void)
{
    const double a = 2000.0, e = 0.6;
    const KeplerOrbit o = { .radius = a, .ecc = e, .incline = 0.3, .node = 2.0, .periapsis = 1.0, .period = 3600.0 };
    /* Nearest at t = 0 (no phase), farthest half a period later. */
    CHECK(near(dvec3_length(kepler_position(&o, 0.0)), a * (1.0 - e), 1e-9));
    CHECK(near(dvec3_length(kepler_position(&o, 1800.0)), a * (1.0 + e), 1e-9));
    CHECK(dvec3_distance(kepler_position(&o, 0.0), kepler_point_at_angle(&o, 0.0)) < 1e-9);
    CHECK(dvec3_distance(kepler_position(&o, 1800.0), kepler_point_at_angle(&o, SDL_PI_D)) < 1e-9);
    /* Every place on the way lies on the drawn ellipse: r = a (1 - e^2) / (1 + e cos theta)
     * for its angle theta round the focus, which the polar form checks. */
    for (int i = 0; i < 36; i++) {
        const double r = dvec3_length(kepler_position(&o, (double)i * 100.0));
        CHECK(r >= a * (1.0 - e) - 1e-9 && r <= a * (1.0 + e) + 1e-9);
    }
    /* Kepler's second law: equal areas in equal times. |p x v| is twice the
     * area swept a second: the same everywhere on the orbit. */
    double first = 0.0;
    for (int i = 0; i < 24; i++) {
        const DVec3 p = kepler_position(&o, (double)i * 150.0);
        const DVec3 v = kepler_velocity(&o, (double)i * 150.0);
        const DVec3 c = dvec3_cross(p, v);
        if (i == 0) first = dvec3_length(c);
        CHECK(near(dvec3_length(c), first, first * 1e-9));
    }
    /* Faster near the parent than far out. */
    CHECK(dvec3_length(kepler_velocity(&o, 0.0)) > dvec3_length(kepler_velocity(&o, 1800.0)) * 3.0);
    /* The velocity is the derivative of the place (a central difference). */
    for (int i = 0; i < 12; i++) {
        const double t = (double)i * 311.0, h = 1e-3;
        const DVec3 ahead = kepler_position(&o, t + h), behind = kepler_position(&o, t - h);
        const DVec3 diff = dvec3_scale(dvec3_sub(ahead, behind), 1.0 / (2 * h));
        CHECK(dvec3_distance(diff, kepler_velocity(&o, t)) < 1e-6 * dvec3_length(diff));
    }
}

/* A comet: e = 0.97 is the hardest case for the solver, near its nearest point. */
static void test_comet(void)
{
    const double a = 1.0e8;
    const KeplerOrbit o = { .radius = a, .ecc = 0.97, .incline = 0.4, .period = 64800.0 };
    CHECK(near(dvec3_length(kepler_position(&o, 0.0)), a * 0.03, 1e-3));
    for (int i = -50; i <= 50; i++) {
        const double t = (double)i * 0.5;   /* round the nearest point, where it is fastest */
        const double r = dvec3_length(kepler_position(&o, t));
        CHECK(r >= a * 0.03 * (1.0 - 1e-12) && r <= a * 1.97);
    }
}

/* No drift: the place is worked out from the time, never added up, so after
 * a million seconds (or ten thousand turns) a body is exactly where a turn
 * count says. */
static void test_no_drift(void)
{
    const KeplerOrbit o = { .radius = 1.5e8, .ecc = 0.3, .incline = 0.2, .node = 0.7, .periapsis = 2.1,
                            .period = 100.0, .phase = 0.1 };
    const DVec3 start = kepler_position(&o, 12.5);
    CHECK(dvec3_distance(kepler_position(&o, 12.5 + 100.0 * 10000.0), start) < 1e-3);   /* a metre in 150 million km */
    CHECK(dvec3_distance(kepler_position(&o, 12.5 - 100.0 * 777.0), start) < 1e-3);      /* time before 0 as well */
    /* The same time asked twice: the same answer to the bit. */
    const DVec3 again = kepler_position(&o, 12.5);
    CHECK(start.x == again.x && start.y == again.y && start.z == again.z);
}

/* The third law, both ways, and an orbit made from it closing its turn. */
static void test_third_law(void)
{
    const double mu = 752.0, a = 14.0;
    const double period = kepler_period_for(a, mu);
    CHECK(near(period, 2.0 * SDL_PI_D * SDL_sqrt(a * a * a / mu), 1e-12));
    const KeplerOrbit o = { .radius = a, .ecc = 0.4, .period = period };
    CHECK(near(kepler_mu_for(&o), mu, 1e-9));
    /* Circular speed sqrt(mu / a) for a circle on that law. */
    const KeplerOrbit c = { .radius = a, .period = period };
    CHECK(near(dvec3_length(kepler_velocity(&c, 3.0)), SDL_sqrt(mu / a), 1e-9));
    CHECK(kepler_period_for(a, 0.0) == 0.0 && kepler_period_for(0.0, mu) == 0.0);
    const KeplerOrbit still = { .radius = a };
    CHECK(kepler_mu_for(&still) == 0.0);
}

static void test_points(void)
{
    const KeplerOrbit o = { .radius = 10.0, .ecc = 0.5, .incline = 0.3, .period = 10.0 };
    DVec3 pts[64];
    CHECK(kepler_points(&o, pts, 64) == 64);
    CHECK(near(dvec3_length(pts[0]), 5.0, 1e-12));    /* starts at the nearest point */
    CHECK(near(dvec3_length(pts[32]), 15.0, 1e-12));  /* the farthest halfway round */
    CHECK(kepler_points(&o, pts, 0) == 0 && kepler_points(&o, NULL, 4) == 0);
    const KeplerOrbit none = { .period = 10.0 };
    CHECK(kepler_points(&none, pts, 8) == 0);
}

static Renderer *collecting_renderer(void)
{
    static Renderer r;
    static Vertex vertices[RENDERER_MAX_VERTICES];
    renderer_begin_collect(&r, vertices, RENDERER_MAX_VERTICES);
    return &r;
}

static bool finite_d(DVec3 p)
{
    return SDL_isinf(p.x) == 0 && SDL_isnan(p.x) == 0 && SDL_isinf(p.y) == 0 && SDL_isnan(p.y) == 0 &&
           SDL_isinf(p.z) == 0 && SDL_isnan(p.z) == 0;
}

/* An eccentricity that is no ellipse's (1: a parabola, more: a hyperbola,
 * below 0, not a number) is treated as an orbit of no radius: the body sits
 * on its parent, no point is not a finite number, and no ring is drawn. */
static void test_bad_eccentricity(void)
{
    static const double BAD[] = { 1.0, 1.0000001, 1.5, 40.0, -0.2, (double)NAN, (double)INFINITY };
    const Vec2 screen = { 1920.0f, 1080.0f }, middle = { 960.0f, 540.0f };
    const Color c = { 1, 1, 1, 1 };
    View3 v;
    View3R vr;
    view3_init(&v, vec3(0.0f, 60.0f, -100.0f), 0.0f, 0.5f, 1.2f, screen, middle, 0.5f);
    view3r_from_view3(&vr, &v);
    for (size_t k = 0; k < SDL_arraysize(BAD); k++) {
        const KeplerOrbit o = { .radius = 30.0, .ecc = BAD[k], .incline = 0.2, .period = 10.0, .phase = 0.3 };
        DVec3 pts[16];
        for (int i = 0; i < 16; i++) {
            const double t = (double)i * 0.77;
            CHECK(dvec3_length(kepler_position(&o, t)) == 0.0 && dvec3_length(kepler_velocity(&o, t)) == 0.0);
            CHECK(dvec3_length(kepler_point_at_angle(&o, t)) == 0.0);   /* the far end of a hyperbola included (1 + e cos = 0) */
            const double e = kepler_eccentric_anomaly(t, BAD[k]);
            CHECK(SDL_isnan(e) == 0 && SDL_isinf(e) == 0 && e == t);
        }
        CHECK(kepler_points(&o, pts, 16) == 0 && kepler_mu_for(&o) == 0.0);
        Renderer *r = collecting_renderer();
        CHECK(kepler_draw_orbit(r, &v, &o, vec3(0.0f, 0.0f, 0.0f), 64, 2.0f, c) == 0);
        CHECK(kepler_draw_orbit_r(r, &vr, &o, vec3(0.0f, 0.0f, 0.0f), 64, 2.0f, c) == 0);
        CHECK(r->vertex_count == 0);
    }
    /* Just below 1 is still an ellipse: every point of the ring is a finite number. */
    const KeplerOrbit thin = { .radius = 30.0, .ecc = 0.999999, .period = 10.0 };
    DVec3 pts[64];
    CHECK(kepler_points(&thin, pts, 64) == 64);
    for (int i = 0; i < 64; i++) CHECK(finite_d(pts[i]));
    CHECK(finite_d(kepler_position(&thin, 0.01)) && finite_d(kepler_velocity(&thin, 0.01)));
}

static void test_draw(void)
{
    const Vec2 screen = { 1920.0f, 1080.0f }, middle = { 960.0f, 540.0f };
    View3 v;
    /* Above the system, looking down on it from 100 units south: the whole ring is in front. */
    view3_init(&v, vec3(0.0f, 60.0f, -100.0f), 0.0f, 0.5f, 1.2f, screen, middle, 0.5f);
    const KeplerOrbit o = { .radius = 30.0, .ecc = 0.3, .incline = 0.2, .period = 10.0 };
    const Color c = { 1, 1, 1, 1 };
    Renderer *r = collecting_renderer();
    CHECK(kepler_draw_orbit(r, &v, &o, vec3(0.0f, 0.0f, 0.0f), 64, 2.0f, c) == 64);
    CHECK(r->vertex_count > 0);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(r, 0, r->vertex_count, &lo, &hi) && lo.x > 0.0f && hi.x < 1920.0f);
    /* Pieces are clamped to 3..KEPLER_MAX_SEGMENTS. */
    CHECK(kepler_draw_orbit(r, &v, &o, vec3(0.0f, 0.0f, 0.0f), 1, 2.0f, c) == 3);
    CHECK(kepler_draw_orbit(r, &v, &o, vec3(0.0f, 0.0f, 0.0f), 100000, 1.0f, c) == KEPLER_MAX_SEGMENTS);
    /* The camera inside the ring, level: the part behind is cut away, the
     * pieces beside it shortened; some show, not all. */
    View3 inside;
    view3_init(&inside, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 1.2f, screen, middle, 0.5f);
    const KeplerOrbit flat = { .radius = 30.0, .period = 10.0 };
    r = collecting_renderer();
    const int shown = kepler_draw_orbit(r, &inside, &flat, vec3(0.0f, 0.0f, 0.0f), 64, 2.0f, c);
    CHECK(shown > 16 && shown < 64);
    /* Behind the camera altogether: nothing. A centre that is not a number: nothing. */
    r = collecting_renderer();
    CHECK(kepler_draw_orbit(r, &inside, &flat, vec3(0.0f, 0.0f, -500.0f), 64, 2.0f, c) == 0 && r->vertex_count == 0);
    CHECK(kepler_draw_orbit(r, &inside, &flat, vec3(NAN, 0.0f, 0.0f), 64, 2.0f, c) == 0);
    /* Through a rolling camera, unrolled, the same pieces show. */
    View3R vr;
    view3r_init_angles(&vr, vec3(0.0f, 60.0f, -100.0f), 0.0f, 0.5f, 0.0f, 1.2f, screen, middle, 0.5f);
    r = collecting_renderer();
    CHECK(kepler_draw_orbit_r(r, &vr, &o, vec3(0.0f, 0.0f, 0.0f), 64, 2.0f, c) == 64);
}

static void test_wells(void)
{
    const KeplerWell star = { .centre = { 0, 0, 0 }, .radius = 100.0, .surface = 3.0, .mu = 900.0 };
    DVec3 pull;
    const DVec3 p = { 30.0, 0.0, 0.0 };
    CHECK(kepler_well_pull(&star, p, &pull));
    CHECK(near(pull.x, -900.0 / 900.0, 1e-12) && pull.y == 0.0 && pull.z == 0.0);   /* mu / d^2, towards the centre */
    /* Outside the radius: no pull at all. */
    const DVec3 far = { 0.0, 0.0, 150.0 };
    CHECK(!kepler_well_pull(&star, far, &pull) && pull.x == 0.0 && pull.y == 0.0 && pull.z == 0.0);
    /* Inside the body: the pull stops growing at its surface. */
    const DVec3 deep = { 0.0, 1.0, 0.0 };
    CHECK(kepler_well_pull(&star, deep, &pull) && near(pull.y, -100.0, 1e-12));
    /* At the very centre: inside, but no direction to pull in. */
    CHECK(kepler_well_pull(&star, star.centre, &pull) && dvec3_length(pull) == 0.0);
    CHECK(kepler_well_pull(&star, p, NULL));
    /* Nested wells: a moon's inside its planet's inside the star's; the innermost is found. */
    const KeplerWell wells[3] = {
        { .centre = { 40, 0, 0 }, .radius = 8.0, .surface = 1.0, .mu = 20.0 },   /* the planet */
        { .centre = { 0, 0, 0 }, .radius = 100.0, .surface = 3.0, .mu = 900.0 },  /* the star */
        { .centre = { 44, 0, 0 }, .radius = 1.5, .surface = 0.3, .mu = 1.0 },    /* its moon */
    };
    const DVec3 by_moon = { 44.5, 0.0, 0.0 }, by_planet = { 38.0, 0.0, 0.0 }, open = { 0.0, 0.0, 60.0 };
    CHECK(kepler_well_find(wells, 3, by_moon) == 2);
    CHECK(kepler_well_find(wells, 3, by_planet) == 0);
    CHECK(kepler_well_find(wells, 3, open) == 1);
    CHECK(kepler_well_find(wells, 3, far) == -1);
    CHECK(kepler_well_find(wells, 0, by_moon) == -1);
}

int main(void)
{
    printf("test_kepler\n");
    test_kepler_equation();
    test_circle();
    test_ellipse();
    test_comet();
    test_no_drift();
    test_third_law();
    test_points();
    test_draw();
    test_bad_eccentricity();
    test_wells();
    return test_finish();
}
