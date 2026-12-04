/* =============================================================================
 * render3d/orbit3d.h: bodies under one planet's gravity stepped tick by
 * tick, a frame locked to an orbit, and the planet's shadow
 *
 * render3d/kepler.h places a body on its orbit from the clock alone and
 * steps nothing. This header is the other half: a body that is MOVED, by a
 * planet's pull and by a push of its own (a thruster), so a craft can be
 * flown on an orbit by hand. The two share their laws (kepler.h:
 * kepler_mu_for_period, kepler_circular_speed, kepler_pull, all used here)
 * and a body can go from one to the other (orbit_body_from_kepler,
 * orbit_kepler_from_state).
 *
 * The planet sits at the ORIGIN of the caller's frame and pulls by Newton's
 * law: an acceleration of mu / r^2 towards the centre (kepler_pull with no
 * surface), where 'mu' is G times the planet's mass, kepler.h's name for it
 * (m^3/s^2 when lengths are metres) and r the distance.
 *
 * STEPPING: VELOCITY VERLET, in its "kick, drift, kick" form: half a tick's
 * pull on the velocity, a whole tick's drift of the place, then half a
 * tick's pull at the NEW place. Second order (the error of a tick shrinks
 * with the cube of the tick, a whole orbit's with its square) and
 * symplectic: an orbit's energy wobbles a little within a tick but does not
 * creep over thousands of orbits. A push (a thruster's acceleration) is
 * taken as constant through the tick and given in both kicks.
 *
 * A LOCKED FRAME: a craft whose nose always points away from the planet
 * turns once an orbit. Its frame's spin is r x v / r^2 (a vector along the
 * orbit's axis; its length the angle a second). A point fixed in that frame
 * at 'd' from the craft moves at v + spin x d and accelerates at the
 * craft's pull plus spin x (spin x d) (the turning's pull inwards). That is
 * what a flight assist holds a second craft to, so it stays put beside the
 * first.
 *
 * THE SHADOW: the sun is so far away that its light is parallel, so the
 * planet's shadow is a cylinder behind it, with a soft edge (the penumbra)
 * that widens with the distance behind the planet, by the sun's own size.
 *
 * CONVENTIONS, and where they differ from kepler.h:
 *   - Units: any length (metres in a game, a lab's own units) and SECONDS,
 *     as kepler.h; a step's 'dt' is seconds too (a tick: GAME_TICK_DT), not
 *     a count of ticks. Angles in radians.
 *   - Axes: the engine's (x east, y up, z north: render3d/orient3d.h).
 *     Cross products are the usual formula (dvec3_cross); a spin vector 'w'
 *     turns a point p at w x p, the same sense as quat_from_axis_angle.
 *   - The plane: here an orbit lies in whatever plane its place and
 *     velocity give; nothing is assumed. kepler.h's orbit with no tilt lies
 *     in y = 0 and runs from +x towards +z, so its r x v points down (-y);
 *     an orbit in the plane z = 0 is a KeplerOrbit with an incline of
 *     +-pi/2. orbit_kepler_from_state finds the elements for any plane.
 *   - Prograde is along the velocity, the same in both.
 *
 * PURE: every function reads only its arguments (or changes only what its
 * pointer arguments name). Nothing allocated, nothing kept: an OrbitBody is
 * a plain value the caller owns.
 *
 * Used by labs/ (the ORBIT 3D lab).
 *
 * Example (from labs/game/lab_orbit3d.c):
 *     // a body placed by kepler.h's clock, handed to the integrator
 *     s->body = orbit_body_from_kepler(&s->ghost, 0.0);
 *     // one tick: the planet's pull and the craft's own push
 *     orbit_step(&s->craft.pos, &s->craft.vel, push, s->mu, dt);
 *     // the orbit the craft is on now, to draw and to read its period
 *     const KeplerOrbit now = orbit_kepler_from_state(s->craft.pos, s->craft.vel, s->mu, 0.0);
 *     // how much of the sun reaches it, 0 .. 1
 *     s->craft_light = orbit_sunlight(s->craft.pos, SUN_DIR, PLANET_RADIUS, SUN_RADIUS);
 * ============================================================================= */
#pragma once

#include "render3d/dvec3.h"
#include "render3d/kepler.h"
#include "render3d/orient3d.h"

/* A body moving under gravity: its place and velocity now and at the last
 * tick (drawing blends the two). A plain value the caller owns. */
typedef struct OrbitBody {
    DVec3 pos, prev_pos;   /* from the planet's centre */
    DVec3 vel, prev_vel;   /* length units a second */
} OrbitBody;

/* What a frame locked to an orbiting body is doing at one place: the
 * velocity and acceleration a point fixed in the frame there has, and the
 * frame's spin (world axes, radians a second). */
typedef struct OrbitFrame {
    DVec3 vel;
    DVec3 accel;
    DVec3 spin;
} OrbitFrame;

/* The pull at 'pos': mu / r^2 towards the origin (0 at the origin itself).
 * kepler_pull(pos, mu, 0.0): the same sums as a gravity well's. */
DVec3 orbit_gravity(DVec3 pos, double mu);

/* One tick of 'dt' seconds by velocity Verlet: gravity plus 'push' (an
 * acceleration held through the tick) move '*pos' and '*vel'. */
void orbit_step(DVec3 *pos, DVec3 *vel, DVec3 push, double mu, double dt);

/* One tick of a body with no push; keeps the last tick in prev_*. */
void orbit_body_step(OrbitBody *b, double mu, double dt);

/* A body at 'pos' moving at 'vel', its last tick the same (prev_* as now). */
OrbitBody orbit_body_at(DVec3 pos, DVec3 vel);

/* Its place and velocity blended between the last two ticks by 'alpha'. */
DVec3 orbit_body_pos_at(const OrbitBody *b, float alpha);
DVec3 orbit_body_vel_at(const OrbitBody *b, float alpha);

/* Energy a unit of mass: v^2 / 2 - mu / r (constant on a true orbit). */
double orbit_energy(DVec3 pos, DVec3 vel, double mu);

/* ---- to and from kepler.h ------------------------------------------------- */

/* The body a KeplerOrbit places at time 't' (seconds), as a state the
 * integrator can step: its place and velocity relative to its parent
 * (kepler_position, kepler_velocity), the last tick the same. The parent's
 * mu is the one the orbit implies (kepler_mu_for); step it with that. */
OrbitBody orbit_body_from_kepler(const KeplerOrbit *o, double t);

/* The other way: the orbit a body at 'pos' moving at 'vel' round a planet
 * of 'mu' is on (its osculating orbit), as kepler.h's elements, with its
 * phase set so that kepler_position(&o, t) is 'pos' at the time 't'.
 * Elements in kepler.h's ranges: incline 0..pi, node and periapsis -pi..pi,
 * phase 0..1. A zeroed orbit (no radius: it sits on its parent) when there
 * is no closed orbit: mu <= 0, a place at the origin, a velocity straight
 * along the radius (no turning) or the speed of escape or more. */
KeplerOrbit orbit_kepler_from_state(DVec3 pos, DVec3 vel, double mu, double t);

/* ---- the locked frame ----------------------------------------------------- */

/* The spin of a frame locked to a body at 'pos' moving at 'vel': r x v / r^2. */
DVec3 orbit_spin(DVec3 pos, DVec3 vel);

/* The locked frame's axes: up away from the planet, forward along the
 * orbit's axis (v x r: the orbit's "north" when it runs eastwards), right
 * = up x forward (along the velocity on a circular orbit). */
Basis3 orbit_locked_basis(DVec3 pos, DVec3 vel);

/* The frame locked to the body at 'pos' with 'vel', seen at the place 'at'. */
OrbitFrame orbit_frame_at(DVec3 pos, DVec3 vel, double mu, DVec3 at);

/* ---- the shadow ----------------------------------------------------------- */

/* How much of the sun reaches 'at', 0 (in the planet's full shadow) .. 1
 * (in sunlight), for a planet of 'radius' at the origin and a sun towards
 * 'sun_dir' (any length) whose disc's radius is 'sun_radius' radians. In
 * the penumbra, the part of the sun's disc the planet's limb (taken as a
 * straight edge across it) leaves uncovered. */
float orbit_sunlight(DVec3 at, DVec3 sun_dir, double radius, double sun_radius);
