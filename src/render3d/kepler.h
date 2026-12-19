/* =============================================================================
 * render3d/kepler.h: bodies on orbits worked out from the clock, the orbits
 * drawn as rings in 3D, and gravity wells
 *
 * A planet, a moon or a satellite on an orbit is never MOVED tick by tick:
 * its place is worked out from the time alone (Kepler's way). Nothing is
 * added up over the ticks, so nothing drifts, a test can ask where any body
 * is at any moment, a replay is exact, and the time may run at any speed
 * (a thousand times faster costs nothing more).
 *
 * An orbit is an ellipse round its parent (a circle when 'ecc' is 0), the
 * parent sitting at one FOCUS of the ellipse. It is given by its ELEMENTS:
 *   radius     the semi-major axis: half the ellipse's long width
 *   ecc        the eccentricity, 0 (a circle) up to below 1 (a long thin
 *              ellipse; a comet's 0.97). Nearest the parent the body is
 *              radius x (1 - ecc) away, farthest radius x (1 + ecc).
 *              Below 0, 1 or more (no closed orbit) or not a number: the
 *              orbit is treated as one of no radius, see each function.
 *   incline    the tilt out of the flat plane y = 0 (the system's plane)
 *   node       which way the tilt's hinge line points, a turn round y
 *   periapsis  where the nearest point lies, a turn inside the orbit's plane
 *   period     seconds for one whole turn (<= 0: the body never moves)
 *   phase      0..1: how far round (in time) the body is at t = 0
 * Angles in radians. Any unit of length (kilometres, metres, the units of a
 * lab) as long as it is the same everywhere. Axes as the rest of render3d:
 * x east, y up, z north; with no tilt a body goes round anticlockwise seen
 * from above (from +x towards +z).
 *
 * The maths is in DOUBLES: a system is far bigger than a float can place to
 * the metre. Places come back as a DVec3 (render3d/dvec3.h: three doubles,
 * relative to whatever the caller says; for an orbit, to its parent); a game keeps
 * them in doubles, makes them relative to its camera and narrows to a Vec3
 * only then (kepler_draw_orbit does this for the ring: the parent's centre
 * is handed in already relative to the view).
 *
 * A gravity WELL is a ball round a body inside which its pull counts: the
 * pull is mu / d^2 towards its centre (mu = G x the body's mass; d the
 * distance, never less than the body's own radius). Outside the ball there
 * is no pull at all. Wells inside wells (a moon's inside its planet's,
 * inside the star's) are the usual case; kepler_well_find names the
 * innermost one that holds a point, the body whose neighbourhood it is in.
 *
 * A body that is MOVED tick by tick instead (a craft under thrust) is
 * render3d/orbit3d.h's: velocity Verlet round one planet. The two share
 * the laws below (kepler_mu_for_period, kepler_circular_speed, kepler_pull)
 * and the units (seconds, any length); orbit3d.h hands a body placed here to
 * its integrator (orbit_body_from_kepler) and finds the elements of a moved
 * body's orbit (orbit_kepler_from_state). The one difference: an orbit here
 * with no tilt lies in y = 0 and runs from +x towards +z (r x v points
 * down, -y), while orbit3d.h takes any plane its place and velocity give.
 *
 * Ownership: everything is small values the caller owns (an orbit in its
 * World or a static const table) read through 'const' pointers. Nothing is
 * kept between calls and nothing is allocated. Pure functions of their
 * arguments: the same numbers in, the same numbers out, on every machine.
 *
 * Used by labs/ (the KEPLER lab). Moved here from a projected-3D space game
 * (its orbit maths and its orbit rings).
 *
 * Example (from labs/game/lab_kepler.c):
 *     // a body's place: its orbit's plus its parents', at the clock's time
 *     for (int b = id; b >= 0; b = BODIES[b].parent) p = dvec3_add(p, kepler_position(&s->orbits[b], t));
 *     // its orbit as a ring round its parent's place
 *     kepler_draw_orbit(r, &v, &s->orbits[i], parent, RING_SEGMENTS, RING_WIDTH, color_scale(BODIES[i].color, 0.35f));
 *     // the probe: pulled by every well it is in, named by the innermost
 *     if (kepler_well_pull(&wells[i], s->probe, &pull)) {
 *     const int well = kepler_well_find(wells, LAB_KEPLER_BODIES, s->probe);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"
#include "render3d/dvec3.h"
#include "render3d/math3d.h"
#include "render3d/orient3d.h"
#include "render3d/view3d.h"

/* The most pieces kepler_draw_orbit cuts a ring into. */
enum { KEPLER_MAX_SEGMENTS = 512 };

/* An orbit's elements (see the top of this file). All doubles, so a whole
 * struct has no padding; a zeroed one is a body sitting on its parent. */
typedef struct KeplerOrbit {
    double radius;      /* the semi-major axis; 0: sits on its parent */
    double ecc;         /* eccentricity, 0 (a circle) .. below 1; outside that: as no radius */
    double incline;     /* tilt out of the plane y = 0, radians */
    double node;        /* the tilt's hinge line, turned round y, radians */
    double periapsis;   /* the nearest point, turned inside the orbit's plane, radians */
    double period;      /* seconds for one turn; <= 0: never moves */
    double phase;       /* 0..1: how far round (in time) at t = 0 */
} KeplerOrbit;

/* A gravity well: a ball of 'radius' round 'centre' inside which a pull of
 * mu / d^2 draws towards the centre. 'surface' is the body's own radius:
 * the pull stops growing there (d is never taken as less). */
typedef struct KeplerWell {
    DVec3 centre;
    double radius;      /* where the pull stops: outside, none */
    double surface;     /* the body's radius: d is at least this in mu / d^2 */
    double mu;          /* G x the mass: the pull at distance d is mu / d^2 */
} KeplerWell;

/* ---- the orbit from the clock --------------------------------------------- */

/* Solves Kepler's equation E - ecc sin E = mean for E, the ECCENTRIC
 * anomaly, for any 'mean' (radians) and 0 <= ecc < 1. Newton's method with a
 * fixed number of steps: the same cost every call and the same answer on
 * every machine; good to the last digits of a double up to ecc 0.97. The
 * whole turns in 'mean' are kept: E - ecc sin E is 'mean' itself. An 'ecc'
 * outside 0 <= ecc < 1 (or not a number) has no such answer: 'mean' itself
 * is returned, a finite number. */
double kepler_eccentric_anomaly(double mean, double ecc);

/* The body's place relative to its parent at time 't' (seconds). (0, 0, 0)
 * for an orbit of no radius or no period, or an 'ecc' outside 0 <= ecc < 1. */
DVec3 kepler_position(const KeplerOrbit *o, double t);

/* Its velocity relative to its parent at time 't', length units a second.
 * Worked out exactly (the derivative of kepler_position), not by stepping.
 * (0, 0, 0) where kepler_position gives (0, 0, 0). */
DVec3 kepler_velocity(const KeplerOrbit *o, double t);

/* The point of the orbit at the angle 'theta' round the parent (the TRUE
 * anomaly: 0 at the nearest point, pi at the farthest). For drawing.
 * (0, 0, 0) for no radius or an 'ecc' outside 0 <= ecc < 1. */
DVec3 kepler_point_at_angle(const KeplerOrbit *o, double theta);

/* Fills 'out' (an array of 'count' the caller owns) with points along the
 * whole orbit at even steps of the angle round the parent, starting at the
 * nearest point; the last does not repeat the first. Returns how many were
 * written: 'count', or 0 for no radius, an 'ecc' outside 0 <= ecc < 1 or
 * count < 1. */
int kepler_points(const KeplerOrbit *o, DVec3 *out, int count);

/* The period of an orbit of semi-major axis 'radius' round a parent of
 * 'mu' (Kepler's third law: 2 pi sqrt(radius^3 / mu)). 0 if mu <= 0. */
double kepler_period_for(double radius, double mu);

/* The parent's mu that an orbit's radius and period imply (the third law
 * the other way round: 4 pi^2 radius^3 / period^2, kepler_mu_for_period).
 * 0 for no period, no radius or an 'ecc' outside 0 <= ecc < 1. */
double kepler_mu_for(const KeplerOrbit *o);

/* The same for bare numbers: the mu that makes an orbit of semi-major axis
 * 'radius' take 'period' seconds, (2 pi / period)^2 radius^3. 0 for a
 * period or a radius <= 0. */
double kepler_mu_for_period(double radius, double period);

/* The speed of a circular orbit of 'radius' round a parent of 'mu':
 * sqrt(mu / radius). 0 for a radius or a mu <= 0. */
double kepler_circular_speed(double radius, double mu);

/* The pull at 'offset' from a body's centre: mu / d^2 towards the centre,
 * with d at least 'surface' (0: no floor; inside the body the pull stops
 * growing). (0, 0, 0) at the centre itself (no direction) or for a mu of
 * 0. A gravity well's pull (kepler_well_pull) and orbit3d.h's
 * (orbit_gravity) are this one sum. */
DVec3 kepler_pull(DVec3 offset, double mu, double surface);

/* ---- an orbit's axes, as astronomy gives the elements ----------------------- */

/* An ellipse round its focus by its two AXES: the point at the eccentric
 * anomaly E is  p (cos E - e) + q sin E,  where p is the semi-major axis a
 * times P (the unit vector from the focus to the nearest point) and q is
 * b = a sqrt(1 - e^2) times Q (P turned 90 degrees on in the orbit's plane,
 * the way the body goes). A body's place from the clock is this with E from
 * Kepler's equation (kepler_eccentric_anomaly); an orbit's line is it at
 * evenly spaced E (render3d/kepler_lines3d.h); a GPU cloud of bodies keeps
 * p and q in floats (render3d/kepler_cloud3d.h). A zeroed one is a point. */
typedef struct KeplerAxes {
    DVec3  p;     /* a P: to the nearest point, as long as the semi-major axis */
    DVec3  q;     /* a sqrt(1 - e^2) Q: square to it, the way the body goes */
    double e;     /* the eccentricity, 0 <= e < 1 */
} KeplerAxes;

/* The axes of an orbit given by astronomy's elements: the semi-major axis
 * 'a' (any length unit), the eccentricity 'e', the inclination 'incl', the
 * longitude of the ascending node 'node' and the argument of the nearest
 * point 'peri' (radians), in astronomy's frame: the reference plane is
 * x-y (the ecliptic), z its pole, the node measured from +x towards +y and
 * a body with no tilt going round from +x towards +y. (kepler.h's own
 * KeplerOrbit is in the engine's axes instead, y up; the two differ.)
 *     P = ( cos node cos peri - sin node sin peri cos incl,
 *           sin node cos peri + cos node sin peri cos incl,  sin peri sin incl )
 *     Q = (-cos node sin peri - sin node cos peri cos incl,
 *          -sin node sin peri + cos node cos peri cos incl,  cos peri sin incl )
 * 'turn' (may be NULL: none) then turns both into the caller's axes, a
 * rotation as a matrix of rows: out = turn x v. False, and '*out' zeroed,
 * for an 'a' not above 0 or an 'e' outside 0 <= e < 1 (NaN included). */
bool kepler_axes_from_elements(double a, double e, double incl, double node, double peri, const double turn[3][3],
                               KeplerAxes *out);

/* The point at the eccentric anomaly 'big_e' (radians) of an orbit by its
 * axes, relative to its focus: p (cos E - e) + q sin E. */
DVec3 kepler_axes_at(const KeplerAxes *ax, double big_e);

/* ---- drawing -------------------------------------------------------------- */

/* Draws the orbit as a closed ring of 'segments' straight pieces
 * (3..KEPLER_MAX_SEGMENTS), each cut at the near plane (view3_line,
 * render3d/clip3d.h), 'thickness' screen units wide. 'centre' is the
 * parent's place in the view's own space (already made relative to the
 * camera if the world is big): each point is added to it in doubles and
 * narrowed once. Returns how many pieces showed; 0 too for an orbit of no
 * radius, an 'ecc' outside 0 <= ecc < 1 or a centre that is not a finite
 * number. */
int kepler_draw_orbit(Renderer *r, const View3 *v, const KeplerOrbit *o, Vec3 centre, int segments,
                      float thickness, Color color);

/* kepler_draw_orbit through a camera that can roll (view3r_line). */
int kepler_draw_orbit_r(Renderer *r, const View3R *v, const KeplerOrbit *o, Vec3 centre, int segments,
                        float thickness, Color color);

/* ---- gravity wells -------------------------------------------------------- */

/* True if 'p' is inside the well (closer to its centre than its radius).
 * Then '*pull' (may be NULL) is its pull at p: mu / d^2 towards the centre,
 * with d at least the well's surface; a point exactly at the centre gets no
 * pull (no direction). Otherwise false and '*pull' is set to zero. */
bool kepler_well_pull(const KeplerWell *w, DVec3 p, DVec3 *pull);

/* Which of 'count' wells in 'wells' (an array, read only) holds 'p': the
 * innermost, the one of smallest radius among those it is inside (a moon's
 * well before its planet's, the planet's before the star's). -1 if none. */
int kepler_well_find(const KeplerWell *wells, int count, DVec3 p);
