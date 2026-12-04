/* =============================================================================
 * render3d/orbit3d.c: gravity, velocity Verlet, the way to and from
 * kepler.h, the locked frame, the planet's shadow (see orbit3d.h)
 *
 * Every function is a few lines of vector arithmetic in doubles. A double
 * keeps about 16 digits: 38 km from a planet's centre that is a place to
 * well under a micrometre, so ten thousand orbits of rounding stay
 * invisible. The laws themselves (the pull, the third law, a circle's
 * speed) are kepler.h's: this file calls them and writes none of its own.
 * ============================================================================= */

#include "render3d/orbit3d.h"

#include <SDL3/SDL.h>

DVec3 orbit_gravity(DVec3 pos, double mu)
{
    return kepler_pull(pos, mu, 0.0);
}

void orbit_step(DVec3 *pos, DVec3 *vel, DVec3 push, double mu, double dt)
{
    const double half = 0.5 * dt;
    /* Kick: half a tick of the pull here (and the push). */
    *vel = dvec3_add(*vel, dvec3_scale(dvec3_add(orbit_gravity(*pos, mu), push), half));
    /* Drift: a whole tick at that half-way velocity. */
    *pos = dvec3_add(*pos, dvec3_scale(*vel, dt));
    /* Kick: half a tick of the pull at the new place. */
    *vel = dvec3_add(*vel, dvec3_scale(dvec3_add(orbit_gravity(*pos, mu), push), half));
}

OrbitBody orbit_body_at(DVec3 pos, DVec3 vel)
{
    return (OrbitBody){ .pos = pos, .prev_pos = pos, .vel = vel, .prev_vel = vel };
}

void orbit_body_step(OrbitBody *b, double mu, double dt)
{
    b->prev_pos = b->pos;
    b->prev_vel = b->vel;
    orbit_step(&b->pos, &b->vel, dvec3(0.0, 0.0, 0.0), mu, dt);
}

DVec3 orbit_body_pos_at(const OrbitBody *b, float alpha)
{
    return dvec3_lerp(b->prev_pos, b->pos, (double)alpha);
}

DVec3 orbit_body_vel_at(const OrbitBody *b, float alpha)
{
    return dvec3_lerp(b->prev_vel, b->vel, (double)alpha);
}

double orbit_energy(DVec3 pos, DVec3 vel, double mu)
{
    const double r = dvec3_length(pos);
    return 0.5 * dvec3_dot(vel, vel) - (r > 0.0 ? mu / r : 0.0);
}

/* ---- to and from kepler.h ------------------------------------------------- */

OrbitBody orbit_body_from_kepler(const KeplerOrbit *o, double t)
{
    return orbit_body_at(kepler_position(o, t), kepler_velocity(o, t));
}

/* kepler.h turns a point of the orbit's own plane into space in three
 * steps (kepler.c, orbit_to_space): the periapsis round the orbit's axis,
 * the incline about the x axis, the node round y. Without the periapsis
 * turn, the plane's +x lands on the HINGE h = (cos node, 0, sin node) and
 * its +z on q = (-cos i sin node, sin i, cos i cos node); a body going from
 * h towards q has r x v along h x q = (-sin node sin i, -cos i, cos node sin i).
 * So the orbit's axis n (r x v, made length 1) gives cos i = -n.y, and
 * sin i sin node = -n.x, sin i cos node = n.z. */
static void plane_of(DVec3 n, KeplerOrbit *o, DVec3 *h, DVec3 *q)
{
    const double flat = SDL_sqrt(n.x * n.x + n.z * n.z);   /* sin i, never negative: i in 0..pi */
    o->incline = SDL_atan2(flat, -n.y);
    /* No tilt (or turned right over): the hinge is anywhere; x is chosen. */
    o->node = flat > 1e-12 ? SDL_atan2(-n.x, n.z) : 0.0;
    const double ci = SDL_cos(o->incline), si = SDL_sin(o->incline);
    const double cn = SDL_cos(o->node), sn = SDL_sin(o->node);
    *h = dvec3(cn, 0.0, sn);
    *q = dvec3(-ci * sn, si, ci * cn);
}

KeplerOrbit orbit_kepler_from_state(DVec3 pos, DVec3 vel, double mu, double t)
{
    KeplerOrbit o = { 0 };
    const double r = dvec3_length(pos);
    const DVec3 spin = dvec3_cross(pos, vel);   /* r x v: the orbit's axis, its length twice the area swept a second */
    const double h_len = dvec3_length(spin);
    const double energy = orbit_energy(pos, vel, mu);
    if (!(mu > 0.0) || !(r > 0.0) || !(h_len > 0.0) || !(energy < 0.0)) return o;   /* no closed orbit */
    DVec3 h, q;
    plane_of(dvec3_scale(spin, 1.0 / h_len), &o, &h, &q);
    /* The eccentricity vector points at the nearest point; its length is ecc. */
    const DVec3 ev = dvec3_sub(dvec3_scale(dvec3_cross(vel, spin), 1.0 / mu), dvec3_scale(pos, 1.0 / r));
    o.ecc = dvec3_length(ev);
    if (o.ecc > 1e-12) {
        o.periapsis = SDL_atan2(dvec3_dot(ev, q), dvec3_dot(ev, h));
    } else {
        o.ecc = 0.0;   /* a circle, to the rounding: no nearest point, the hinge is taken */
    }
    o.radius = -mu / (2.0 * energy);   /* the semi-major axis, from the energy */
    o.period = kepler_period_for(o.radius, mu);
    if (!(o.ecc < 1.0)) return (KeplerOrbit){ 0 };   /* rounding at the very edge of escape */
    /* The plane's own axes with the periapsis turn: P to the nearest point, Q a quarter turn on. */
    const double cw = SDL_cos(o.periapsis), sw = SDL_sin(o.periapsis);
    const DVec3 big_p = dvec3_add(dvec3_scale(h, cw), dvec3_scale(q, sw));
    const DVec3 big_q = dvec3_sub(dvec3_scale(q, cw), dvec3_scale(h, sw));
    /* The angle round from the nearest point (the true anomaly), then the
     * eccentric anomaly E and the mean anomaly M = E - e sin E: M grows
     * evenly with time, so it gives the phase at t. */
    const double nu = SDL_atan2(dvec3_dot(pos, big_q), dvec3_dot(pos, big_p));
    const double big_e = 2.0 * SDL_atan2(SDL_sqrt(1.0 - o.ecc) * SDL_sin(0.5 * nu), SDL_sqrt(1.0 + o.ecc) * SDL_cos(0.5 * nu));
    const double mean = big_e - o.ecc * SDL_sin(big_e);
    double phase = mean / (2.0 * SDL_PI_D) - t / o.period;
    phase -= SDL_floor(phase);
    o.phase = phase;
    return o;
}

/* ---- the locked frame ----------------------------------------------------- */

DVec3 orbit_spin(DVec3 pos, DVec3 vel)
{
    const double r2 = dvec3_dot(pos, pos);
    if (r2 <= 0.0) return dvec3(0.0, 0.0, 0.0);
    return dvec3_scale(dvec3_cross(pos, vel), 1.0 / r2);
}

Basis3 orbit_locked_basis(DVec3 pos, DVec3 vel)
{
    const DVec3 up = dvec3_normalise(pos, dvec3(0.0, 1.0, 0.0));
    const DVec3 forward = dvec3_normalise(dvec3_cross(vel, pos), dvec3(0.0, 0.0, 1.0));
    const DVec3 right = dvec3_cross(up, forward);
    /* The axes are worked out in doubles and only then made floats: each is
     * length 1, where a float is exact to about 1e-7. */
    return (Basis3){ .right = dvec3_to_vec3(right), .up = dvec3_to_vec3(up), .forward = dvec3_to_vec3(forward) };
}

OrbitFrame orbit_frame_at(DVec3 pos, DVec3 vel, double mu, DVec3 at)
{
    const DVec3 spin = orbit_spin(pos, vel);
    const DVec3 d = dvec3_sub(at, pos);   /* the place, from the body */
    const DVec3 turning = dvec3_cross(spin, d);
    return (OrbitFrame){
        .vel = dvec3_add(vel, turning),
        .accel = dvec3_add(orbit_gravity(pos, mu), dvec3_cross(spin, turning)),
        .spin = spin,
    };
}

/* ---- the shadow ----------------------------------------------------------- */

float orbit_sunlight(DVec3 at, DVec3 sun_dir, double radius, double sun_radius)
{
    const DVec3 s = dvec3_normalise(sun_dir, dvec3(0.0, 1.0, 0.0));
    const double along = dvec3_dot(at, s);   /* how far sunwards of the planet's centre */
    if (along >= 0.0) return 1.0f;           /* the planet is not between it and the sun */
    /* Its distance from the shadow's axis (the line through the centre, away from the sun). */
    const double d = dvec3_length(dvec3_sub(at, dvec3_scale(s, along)));
    /* The penumbra's half-width there: the depth behind the planet times the
     * sun's angular radius (a small angle: tan x is taken as x, good to 1
     * part in 100,000 for a sun under half a degree across). */
    const double half = -along * sun_radius;
    if (half <= 0.0) return d >= radius ? 1.0f : 0.0f;
    /* Where the limb crosses the sun's disc, in the disc's radii from its
     * middle: -1 covers it all, +1 none. */
    const double h = (d - radius) / half;
    if (h >= 1.0) return 1.0f;
    if (h <= -1.0) return 0.0f;
    /* The part of a disc of radius 1 beyond a straight edge at h from its
     * middle (a circle's segment): acos(h) - h sqrt(1 - h^2), of pi. */
    const double covered = (SDL_acos(h) - h * SDL_sqrt(1.0 - h * h)) / SDL_PI_D;
    return (float)(1.0 - covered);
}
