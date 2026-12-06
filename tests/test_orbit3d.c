/* =============================================================================
 * tests/test_orbit3d.c: bodies stepped under one planet's gravity, the
 * locked frame and the planet's shadow (render3d/orbit3d.h), and their
 * agreement with kepler.h, headless
 *
 * The laws first: the third law and a circle's speed, the pull towards the
 * centre (one sum, kepler_pull, for a well and for the integrator).
 * Velocity Verlet keeps a circular orbit's radius and energy over twenty
 * orbits; the locked frame's axes; a point left at rest in that frame
 * drifts as Hill's equations say; the shadow's lit, dark and soft parts.
 * Then the two halves agree: a body placed by kepler.h's clock and stepped
 * by Verlet for a whole orbit stays where the clock says it is, and the
 * elements found from a moved body's place and velocity give it back.
 * The numbers are those of an orbit 37.9 km from a planet's centre that
 * takes ten minutes, stepped at the engine's tick.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/kepler.h"
#include "render3d/orbit3d.h"

static const double RADIUS = 37900.0;   /* metres */
static const double PERIOD = 600.0;     /* seconds */

static bool near_d(double a, double b, double eps)
{
    return SDL_fabs(a - b) <= eps;
}

/* The mu that makes the orbit take ten minutes is 5.97e9 m^3/s^2; the
 * circular speed then is the orbit's length over its period; the pull is
 * towards the centre, and kepler_mu_for and a well's pull are the same sums. */
static void test_laws(void)
{
    const double r = RADIUS, mu = kepler_mu_for_period(r, PERIOD);
    CHECK(near_d(mu, 5.97e9, 0.01e9));
    CHECK(near_d(kepler_circular_speed(r, mu), 2.0 * SDL_PI_D * r / PERIOD, 1e-9));
    CHECK(near_d(kepler_period_for(r, mu), PERIOD, 1e-9));
    CHECK(kepler_mu_for_period(r, 0.0) == 0.0 && kepler_mu_for_period(0.0, PERIOD) == 0.0);
    CHECK(kepler_circular_speed(r, 0.0) == 0.0 && kepler_circular_speed(0.0, mu) == 0.0);
    const KeplerOrbit o = { .radius = r, .period = PERIOD };
    CHECK(kepler_mu_for(&o) == mu);
    const DVec3 g = orbit_gravity(dvec3(0.0, 0.0, -r), mu);
    CHECK(near_d(g.z, mu / (r * r), 1e-12) && g.x == 0.0 && g.y == 0.0);   /* towards the centre */
    CHECK(dvec3_length(orbit_gravity(dvec3(0.0, 0.0, 0.0), mu)) == 0.0);
    const KeplerWell well = { .centre = { 0.0, 0.0, 0.0 }, .radius = 2.0 * r, .surface = 0.0, .mu = mu };
    DVec3 pull;
    CHECK(kepler_well_pull(&well, dvec3(0.0, 0.0, -r), &pull) && pull.z == g.z);
    /* The floor: inside the surface the pull stops growing. */
    const DVec3 deep = kepler_pull(dvec3(0.0, 1.0, 0.0), 900.0, 3.0);
    CHECK(near_d(deep.y, -100.0, 1e-12));
}

/* Twenty orbits of 36,000 ticks each by velocity Verlet, and the radius
 * and the energy hardly move (semi-implicit Euler wobbles the radius about
 * a thousand times more at this tick). */
static void test_verlet_keeps_orbit(void)
{
    const double r = RADIUS, mu = kepler_mu_for_period(r, PERIOD);
    DVec3 pos = dvec3(0.0, r, 0.0), vel = dvec3(kepler_circular_speed(r, mu), 0.0, 0.0);
    const double e0 = orbit_energy(pos, vel, mu);
    const int ticks = (int)(PERIOD * (double)GAME_TICK_RATE) * 20;
    double worst_r = 0.0, worst_e = 0.0;
    for (int t = 0; t < ticks; t++) {
        orbit_step(&pos, &vel, dvec3(0.0, 0.0, 0.0), mu, (double)GAME_TICK_DT);
        worst_r = SDL_max(worst_r, SDL_fabs(dvec3_length(pos) - r));
        worst_e = SDL_max(worst_e, SDL_fabs(orbit_energy(pos, vel, mu) - e0));
    }
    CHECK(worst_r < 1e-3);                    /* a millimetre in 38 km */
    CHECK(worst_e < 1e-9 * SDL_fabs(e0));     /* and no creep in the energy */
    CHECK(SDL_fabs(pos.z) < 1e-6);            /* it stays in its plane */
    /* A body's own step keeps its last tick, for drawing between the two. */
    OrbitBody b = orbit_body_at(dvec3(0.0, r, 0.0), dvec3(kepler_circular_speed(r, mu), 0.0, 0.0));
    orbit_body_step(&b, mu, (double)GAME_TICK_DT);
    CHECK(b.prev_pos.y == r && b.pos.x > 0.0);
    const DVec3 mid = orbit_body_pos_at(&b, 0.5f);
    CHECK(near_d(mid.x, 0.5 * b.pos.x, 1e-9) && orbit_body_vel_at(&b, 0.0f).x == b.prev_vel.x);
}

/* The locked frame: up away from the planet, forward along the orbit's
 * axis, right along the motion; at the top of an orbit running east, the
 * world's axes. */
static void test_locked_frame(void)
{
    const Basis3 start = orbit_locked_basis(dvec3(0.0, RADIUS, 0.0), dvec3(400.0, 0.0, 0.0));
    CHECK(start.right.x == 1.0f && start.up.y == 1.0f && start.forward.z == 1.0f);
    const DVec3 pos = dvec3(30000.0, -20000.0, 0.0), vel = dvec3(-200.0, -300.0, 0.0);
    const Basis3 b = orbit_locked_basis(pos, vel);
    const DVec3 up = dvec3_normalise(pos, dvec3(0, 1, 0));
    CHECK(near_d(b.up.x, up.x, 1e-6) && near_d(b.up.y, up.y, 1e-6));
    CHECK(near_d(vec3_dot(b.right, b.up), 0.0, 1e-6) && near_d(vec3_dot(b.right, b.forward), 0.0, 1e-6));
    CHECK(vec3_dot(b.right, dvec3_to_vec3(vel)) > 0.0f);   /* right is the way it moves */
    /* A point fixed in the frame moves with it: spin x d is the frame's turning. */
    const OrbitFrame f = orbit_frame_at(pos, vel, 0.0, dvec3_add(pos, dvec3(0.0, 0.0, 50.0)));
    CHECK(near_d(f.vel.x, vel.x, 1e-9) && near_d(f.vel.y, vel.y, 1e-9));   /* along the axis: no turning */
    /* On a circle the frame turns once an orbit. */
    const double mu = kepler_mu_for_period(RADIUS, PERIOD);
    const DVec3 spin = orbit_spin(dvec3(0.0, RADIUS, 0.0), dvec3(kepler_circular_speed(RADIUS, mu), 0.0, 0.0));
    CHECK(near_d(dvec3_length(spin), 2.0 * SDL_PI_D / PERIOD, 1e-14) && spin.z < 0.0);
}

/* 'p' relative to a body on a circle (at 'pos' moving at 'vel'): how far
 * ahead along the orbit's arc (.x), how much farther from the centre (.y),
 * how far out of its plane (.z). */
static DVec3 on_orbit(DVec3 pos, DVec3 vel, DVec3 p)
{
    const double rs = dvec3_length(pos);
    const Basis3 b = orbit_locked_basis(pos, vel);
    const double ahead = dvec3_dot(p, dvec3_from_vec3(b.right)), up = dvec3_dot(p, dvec3_from_vec3(b.up));
    return dvec3(rs * SDL_atan2(ahead, up), dvec3_length(p) - rs, dvec3_dot(p, dvec3_from_vec3(b.forward)));
}

/* A point 100 m above a body on a circle, left at rest in the body's locked
 * frame, is in a slightly higher, slower orbit: Hill's equations say it
 * rises 300 (1 - cos nt) m more and comes back to 100 m above after an
 * orbit, 12 pi x 100 m (3.77 km) behind along the orbit. */
static void test_hill_drift(void)
{
    const double mu = kepler_mu_for_period(RADIUS, PERIOD), dt = (double)GAME_TICK_DT;
    DVec3 pos = dvec3(0.0, RADIUS, 0.0), vel = dvec3(kepler_circular_speed(RADIUS, mu), 0.0, 0.0);
    DVec3 p = dvec3_add(pos, dvec3(0.0, 100.0, 0.0));
    DVec3 v = orbit_frame_at(pos, vel, mu, p).vel;
    const DVec3 none = dvec3(0.0, 0.0, 0.0);
    for (int t = 0; t < GAME_TICK_RATE * 10; t++) {
        orbit_step(&pos, &vel, none, mu, dt);
        orbit_step(&p, &v, none, mu, dt);
    }
    const DVec3 early = on_orbit(pos, vel, p);
    const double nt = 2.0 * SDL_PI_D * 10.0 / PERIOD;
    CHECK(SDL_fabs(early.x) < 1.0 && near_d(early.y, 100.0 + 300.0 * (1.0 - SDL_cos(nt)), 0.2));   /* slowly */
    for (int t = GAME_TICK_RATE * 10; t < (int)(PERIOD * (double)GAME_TICK_RATE); t++) {
        orbit_step(&pos, &vel, none, mu, dt);
        orbit_step(&p, &v, none, mu, dt);
    }
    const DVec3 d = on_orbit(pos, vel, p);
    CHECK(near_d(d.x, -12.0 * SDL_PI_D * 100.0, 0.03 * 12.0 * SDL_PI_D * 100.0));
    CHECK(near_d(d.y, 100.0, 5.0) && SDL_fabs(d.z) < 1.0);
    printf("  Hill's drift: %.0f m along, %.1f m up after an orbit\n", d.x, d.y);
}

/* The shadow: sunlit on the sun's side and beside the shadow, dark in it,
 * half the sun at its edge, the soft edge as wide as the sun's size there. */
static void test_shadow(void)
{
    const DVec3 sun = dvec3(5.0, 0.0, 0.0);   /* towards +x; any length */
    const double R = 1000.0, a = 0.01;          /* the planet's radius, the sun's angular radius */
    CHECK(orbit_sunlight(dvec3(2000.0, 0.0, 0.0), sun, R, a) == 1.0f);
    CHECK(orbit_sunlight(dvec3(-2000.0, 0.0, 0.0), sun, R, a) == 0.0f);
    CHECK(orbit_sunlight(dvec3(-2000.0, 0.0, 1500.0), sun, R, a) == 1.0f);   /* behind, but beside the shadow */
    /* 2000 m behind, the edge is 2000 x 0.01 = 20 m wide each way. */
    CHECK(near_d(orbit_sunlight(dvec3(-2000.0, 1000.0, 0.0), sun, R, a), 0.5, 1e-6));
    CHECK(orbit_sunlight(dvec3(-2000.0, 1021.0, 0.0), sun, R, a) == 1.0f);
    CHECK(orbit_sunlight(dvec3(-2000.0, 979.0, 0.0), sun, R, a) == 0.0f);
    const float in = orbit_sunlight(dvec3(-2000.0, 990.0, 0.0), sun, R, a);
    const float out = orbit_sunlight(dvec3(-2000.0, 1010.0, 0.0), sun, R, a);
    CHECK(in > 0.0f && in < 0.5f && out > 0.5f && out < 1.0f && near_d(in + out, 1.0, 1e-5));   /* symmetric */
    CHECK(orbit_sunlight(dvec3(-2000.0, 1000.0, 0.0), sun, R, 0.0) == 1.0f);   /* a point sun: a sharp edge */
}

/* A tilted ellipse placed by kepler.h's clock, handed to the integrator at
 * t = 0 and stepped a whole period at the engine's tick: it stays within
 * 1e-5 of its semi-major axis (0.38 m in 37.9 km) of where the clock puts
 * it, all the way round. Verlet's error over an orbit is about
 * (2 pi dt / period)^2: some 1e-7 of the radius here, more near the
 * nearest point, where the body is fastest. */
static void test_verlet_agrees_with_clock(void)
{
    const KeplerOrbit o = { .radius = RADIUS, .ecc = 0.3, .incline = 0.7, .node = 1.1, .periapsis = 2.0,
                            .period = PERIOD, .phase = 0.15 };
    const double mu = kepler_mu_for(&o), dt = (double)GAME_TICK_DT;
    OrbitBody b = orbit_body_from_kepler(&o, 0.0);
    CHECK(dvec3_distance(b.pos, kepler_position(&o, 0.0)) == 0.0 && b.prev_pos.x == b.pos.x);
    const int ticks = (int)SDL_ceil(PERIOD / dt);
    double worst = 0.0;
    for (int t = 1; t <= ticks; t++) {
        orbit_body_step(&b, mu, dt);
        worst = SDL_max(worst, dvec3_distance(b.pos, kepler_position(&o, (double)t * dt)));
    }
    CHECK(worst < 1e-5 * RADIUS);
    CHECK(near_d(orbit_energy(b.pos, b.vel, mu), -mu / (2.0 * RADIUS), 1e-6 * mu / RADIUS));
    printf("  Verlet beside the clock: %.4f m at worst over an orbit\n", worst);
}

/* The elements found from a place and a velocity are the orbit's own: for
 * a tilted ellipse, one with no tilt, one turned right over, and a circle in
 * the plane z = 0 (incline pi/2: the plane kepler.h reaches by a tilt). */
static void test_elements_from_state(void)
{
    const KeplerOrbit cases[] = {
        { .radius = RADIUS, .ecc = 0.3, .incline = 0.7, .node = 1.1, .periapsis = 2.0, .period = PERIOD, .phase = 0.15 },
        { .radius = 50.0, .ecc = 0.6, .periapsis = -1.0, .period = 20.0, .phase = 0.9 },
        { .radius = 50.0, .ecc = 0.1, .incline = SDL_PI_D, .periapsis = 0.5, .period = 20.0, .phase = 0.4 },
    };
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        const KeplerOrbit *o = &cases[i];
        const double t = 0.37 * o->period, mu = kepler_mu_for(o);
        const KeplerOrbit back = orbit_kepler_from_state(kepler_position(o, t), kepler_velocity(o, t), mu, t);
        CHECK(near_d(back.radius, o->radius, 1e-9 * o->radius) && near_d(back.ecc, o->ecc, 1e-9));
        CHECK(near_d(back.period, o->period, 1e-9 * o->period));
        for (int k = 0; k < 8; k++) {   /* the same places all round, at other times */
            const double at = (double)k * 0.13 * o->period;
            CHECK(dvec3_distance(kepler_position(&back, at), kepler_position(o, at)) < 1e-7 * o->radius);
        }
    }
    /* A circle above the centre running east (r x v along -z), in kepler.h's terms. */
    const double mu = kepler_mu_for_period(RADIUS, PERIOD);
    const DVec3 pos = dvec3(0.0, RADIUS, 0.0), vel = dvec3(kepler_circular_speed(RADIUS, mu), 0.0, 0.0);
    const KeplerOrbit c = orbit_kepler_from_state(pos, vel, mu, 0.0);
    CHECK(near_d(c.incline, 0.5 * SDL_PI_D, 1e-12) && c.ecc < 1e-12 && near_d(c.period, PERIOD, 1e-9));
    CHECK(dvec3_distance(kepler_position(&c, 0.0), pos) < 1e-6);
    CHECK(dvec3_distance(kepler_position(&c, PERIOD * 0.5), dvec3_scale(pos, -1.0)) < 1e-6);
    CHECK(dvec3_distance(kepler_velocity(&c, 0.0), vel) < 1e-9);
    /* No closed orbit: escaping, falling straight in, no planet. */
    const double escape = SDL_sqrt(2.0) * vel.x;
    CHECK(orbit_kepler_from_state(pos, dvec3(escape * 1.01, 0.0, 0.0), mu, 0.0).radius == 0.0);
    CHECK(orbit_kepler_from_state(pos, dvec3(0.0, -10.0, 0.0), mu, 0.0).radius == 0.0);
    CHECK(orbit_kepler_from_state(pos, vel, 0.0, 0.0).radius == 0.0);
}

int main(void)
{
    printf("test_orbit3d\n");
    test_laws();
    test_verlet_keeps_orbit();
    test_locked_frame();
    test_hill_drift();
    test_shadow();
    test_verlet_agrees_with_clock();
    test_elements_from_state();
    return test_finish();
}
