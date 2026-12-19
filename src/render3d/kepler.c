/* =============================================================================
 * render3d/kepler.c: bodies on orbits from the clock, orbit rings, gravity
 * wells (see kepler.h)
 *
 * Where a body is at time t, Kepler's way, in three steps:
 *   1. The MEAN anomaly M: how far round the orbit the body would be if it
 *      went at an even pace. It grows evenly with time: 2 pi per period.
 *   2. The ECCENTRIC anomaly E, from Kepler's equation E - e sin E = M. It
 *      has no closed-form answer, so Newton's method finds it, always with
 *      the same number of steps (KEPLER_STEPS): the cost never changes and
 *      every machine does the same sums in the same order.
 *   3. The point on the ellipse for E, in the orbit's own flat plane, then
 *      turned into the system: periapsis round the orbit's own axis, the
 *      tilt (incline) about the hinge line, and the hinge (node) round y.
 *
 * Nothing here is stored or changed: each function reads its arguments
 * (the orbits through 'const' pointers: this file never writes to them)
 * and returns or fills what the caller owns.
 * ============================================================================= */

#include "render3d/kepler.h"

#include <SDL3/SDL.h>
#include "render3d/clip3d.h"

/* Newton steps on Kepler's equation. Started from E = pi (see
 * kepler_eccentric_anomaly) the steps move steadily towards the answer for
 * any eccentricity below 1; the slowest case, a comet (e = 0.97) just past
 * its nearest point, needs about ten to reach the last digit of a double.
 * 16 leaves a margin. */
enum { KEPLER_STEPS = 16 };

static const double TWO_PI = 2.0 * SDL_PI_D;

/* An ellipse: 0 <= ecc < 1. At 1 and above (a parabola, a hyperbola: no
 * closed orbit) the sums below divide by 0 or take the root of a negative
 * number; a NaN fails both comparisons, so it is refused too. */
static bool ecc_ok(double ecc)
{
    return ecc >= 0.0 && ecc < 1.0;
}

/* An orbit with a size and a shape these functions can place a point on. */
static bool orbit_has_shape(const KeplerOrbit *o)
{
    return o->radius > 0.0 && ecc_ok(o->ecc);
}

static bool orbit_moves(const KeplerOrbit *o)
{
    return o->period > 0.0 && orbit_has_shape(o);
}

/* Kepler's equation is symmetric: the answer for -M is minus the answer for
 * M. So M is folded into 0..pi first and the sign put back at the end. On
 * 0..pi, f(E) = E - e sin E - M rises and curves upward, and f(pi) >= 0:
 * Newton's method started at E = pi then slides down to the root from the
 * right without ever overshooting it, however close e is to 1. */
double kepler_eccentric_anomaly(double mean, double ecc)
{
    if (!ecc_ok(ecc)) return mean;   /* not an ellipse: Newton's slope below could be 0. A circle's answer, a finite one */
    const double whole = TWO_PI * SDL_floor(mean / TWO_PI);   /* the whole turns in 'mean' */
    double m = mean - whole;   /* 0 .. 2 pi */
    double sign = 1.0;
    double base = whole;       /* what goes back on at the end */
    if (m > SDL_PI_D) {
        m = TWO_PI - m;   /* the mirror image: 0 .. pi */
        sign = -1.0;
        base += TWO_PI;   /* -E solves the mirrored equation one turn short */
    }
    double big_e = SDL_PI_D;
    for (int i = 0; i < KEPLER_STEPS; i++) {
        const double f = big_e - ecc * SDL_sin(big_e) - m;
        const double slope = 1.0 - ecc * SDL_cos(big_e);   /* never below 1 - e > 0 */
        big_e -= f / slope;
    }
    /* Put back the whole turns folded away, so E - e sin E is 'mean' itself
     * (E grows with M: they agree at the nearest and farthest points). */
    return base + sign * big_e;
}

/* A point or a velocity (px, pz) in the orbit's own plane (periapsis along
 * +x, the body going round towards +z) turned into the system's axes. The
 * turn is a rotation: the same for places and velocities. */
static DVec3 orbit_to_space(const KeplerOrbit *o, double px, double pz)
{
    /* Periapsis: turn round the orbit's own axis. */
    const double cw = SDL_cos(o->periapsis), sw = SDL_sin(o->periapsis);
    const double x1 = px * cw - pz * sw;
    const double z1 = px * sw + pz * cw;
    /* Incline: tilt about the x axis (the hinge, before it is turned). */
    const double ci = SDL_cos(o->incline), si = SDL_sin(o->incline);
    const double y2 = z1 * si;
    const double z2 = z1 * ci;
    /* Node: turn the tilted orbit round y. */
    const double cn = SDL_cos(o->node), sn = SDL_sin(o->node);
    return dvec3(x1 * cn - z2 * sn, y2, x1 * sn + z2 * cn);
}

/* E at time t: the share of a turn done is kept to 0..1 before it becomes
 * an angle, so a large t loses no precision in the sine and cosine. */
static double anomaly_at(const KeplerOrbit *o, double t)
{
    double turns = t / o->period + o->phase;
    turns -= SDL_floor(turns);
    return kepler_eccentric_anomaly(TWO_PI * turns, o->ecc);
}

DVec3 kepler_position(const KeplerOrbit *o, double t)
{
    if (!orbit_moves(o)) return dvec3(0.0, 0.0, 0.0);
    const double e = o->ecc;
    const double big_e = anomaly_at(o, t);
    const double a = o->radius;
    /* The ellipse's centre is a*e from the parent (the focus); b, its half
     * short width, is a * sqrt(1 - e^2). */
    const double px = a * (SDL_cos(big_e) - e);
    const double pz = a * SDL_sqrt(1.0 - e * e) * SDL_sin(big_e);
    return orbit_to_space(o, px, pz);
}

DVec3 kepler_velocity(const KeplerOrbit *o, double t)
{
    if (!orbit_moves(o)) return dvec3(0.0, 0.0, 0.0);
    const double e = o->ecc;
    const double big_e = anomaly_at(o, t);
    const double a = o->radius;
    /* M grows at n = 2 pi / period; from Kepler's equation dM = (1 - e cos E) dE,
     * so E grows at n / (1 - e cos E): fast near the parent, slow far out.
     * The place's derivative is the derivative of its two lines above. */
    const double e_rate = (TWO_PI / o->period) / (1.0 - e * SDL_cos(big_e));
    const double vx = -a * SDL_sin(big_e) * e_rate;
    const double vz = a * SDL_sqrt(1.0 - e * e) * SDL_cos(big_e) * e_rate;
    return orbit_to_space(o, vx, vz);
}

DVec3 kepler_point_at_angle(const KeplerOrbit *o, double theta)
{
    if (!orbit_has_shape(o)) return dvec3(0.0, 0.0, 0.0);
    const double e = o->ecc;
    /* The ellipse in polar form, measured from the parent (its focus). */
    const double r = o->radius * (1.0 - e * e) / (1.0 + e * SDL_cos(theta));
    return orbit_to_space(o, r * SDL_cos(theta), r * SDL_sin(theta));
}

int kepler_points(const KeplerOrbit *o, DVec3 *out, int count)
{
    if (out == NULL || count < 1 || !orbit_has_shape(o)) return 0;
    for (int i = 0; i < count; i++) {
        out[i] = kepler_point_at_angle(o, TWO_PI * (double)i / (double)count);
    }
    return count;
}

double kepler_period_for(double radius, double mu)
{
    if (!(mu > 0.0) || !(radius > 0.0)) return 0.0;
    return TWO_PI * SDL_sqrt(radius * radius * radius / mu);
}

double kepler_mu_for(const KeplerOrbit *o)
{
    if (!orbit_moves(o)) return 0.0;
    return kepler_mu_for_period(o->radius, o->period);
}

double kepler_mu_for_period(double radius, double period)
{
    if (!(period > 0.0) || !(radius > 0.0)) return 0.0;
    const double turn = TWO_PI / period;   /* the angle a second, radians */
    return turn * turn * radius * radius * radius;
}

double kepler_circular_speed(double radius, double mu)
{
    return radius > 0.0 && mu > 0.0 ? SDL_sqrt(mu / radius) : 0.0;
}

DVec3 kepler_pull(DVec3 offset, double mu, double surface)
{
    const double r2 = dvec3_dot(offset, offset);
    if (!(r2 > 0.0) || mu == 0.0) return dvec3(0.0, 0.0, 0.0);
    const double r = SDL_sqrt(r2);
    /* mu / d^2 in the direction -offset / r: -offset times mu / (d^2 r).
     * Off the floor d is r, and d^2 r is r^3, taken as r2 x r. */
    const double cube = r >= surface ? r2 * r : surface * surface * r;
    return dvec3_scale(offset, -mu / cube);
}

/* ---- drawing -------------------------------------------------------------- */

static bool finite3(Vec3 p)
{
    return SDL_isinf(p.x) == 0 && SDL_isnan(p.x) == 0 && SDL_isinf(p.y) == 0 && SDL_isnan(p.y) == 0 &&
           SDL_isinf(p.z) == 0 && SDL_isnan(p.z) == 0;
}

/* The ring through either camera: exactly one of 'v' and 'vr' is set. */
static int draw_ring(Renderer *r, const View3 *v, const View3R *vr, const KeplerOrbit *o, Vec3 centre,
                     int segments, float thickness, Color color)
{
    if (r == NULL || o == NULL || !orbit_has_shape(o) || !finite3(centre)) return 0;
    const int n = SDL_clamp(segments, 3, KEPLER_MAX_SEGMENTS);
    int shown = 0;
    Vec3 prev = centre;
    for (int i = 0; i <= n; i++) {
        /* The last point is the first again: the ring closes. */
        const DVec3 off = kepler_point_at_angle(o, TWO_PI * (double)(i % n) / (double)n);
        /* Added in double, narrowed once: the orbit may be far bigger than
         * the gap between the parent and the camera. */
        const Vec3 p = vec3((float)((double)centre.x + off.x), (float)((double)centre.y + off.y),
                            (float)((double)centre.z + off.z));
        /* view3_line cuts each piece at the near plane: a piece behind the
         * camera is skipped, one passing beside it is shortened. */
        if (i > 0) {
            const bool drawn = v != NULL ? view3_line(r, v, prev, p, thickness, color)
                                         : view3r_line(r, vr, prev, p, thickness, color);
            if (drawn) shown++;
        }
        prev = p;
    }
    return shown;
}

int kepler_draw_orbit(Renderer *r, const View3 *v, const KeplerOrbit *o, Vec3 centre, int segments,
                      float thickness, Color color)
{
    if (v == NULL) return 0;
    return draw_ring(r, v, NULL, o, centre, segments, thickness, color);
}

int kepler_draw_orbit_r(Renderer *r, const View3R *v, const KeplerOrbit *o, Vec3 centre, int segments,
                        float thickness, Color color)
{
    if (v == NULL) return 0;
    return draw_ring(r, NULL, v, o, centre, segments, thickness, color);
}

/* ---- gravity wells -------------------------------------------------------- */

bool kepler_well_pull(const KeplerWell *w, DVec3 p, DVec3 *pull)
{
    if (pull != NULL) *pull = dvec3(0.0, 0.0, 0.0);
    const DVec3 offset = dvec3_sub(p, w->centre);   /* the point, from the centre */
    if (!(dvec3_length(offset) < w->radius)) return false;
    /* The same sum as orbit3d.h's planet: mu / d^2 towards the centre, d at
     * least the surface; none at the centre itself. */
    if (pull != NULL) *pull = kepler_pull(offset, w->mu, w->surface);
    return true;
}

int kepler_well_find(const KeplerWell *wells, int count, DVec3 p)
{
    int best = -1;
    for (int i = 0; i < count; i++) {
        if (!kepler_well_pull(&wells[i], p, NULL)) continue;
        if (best < 0 || wells[i].radius < wells[best].radius) best = i;
    }
    return best;
}

/* ---- an orbit's axes, as astronomy gives the elements ----------------------- */

bool kepler_axes_from_elements(double a, double e, double incl, double node, double peri, const double turn[3][3],
                               KeplerAxes *out)
{
    SDL_memset(out, 0, sizeof *out);
    if (!(a > 0.0) || !ecc_ok(e)) return false;   /* '!(a > 0)' is true for a NaN too */
    const double cn = SDL_cos(node), sn = SDL_sin(node);
    const double cw = SDL_cos(peri), sw = SDL_sin(peri);
    const double ci = SDL_cos(incl), si = SDL_sin(incl);
    /* The orbit's frame turned three times: by peri inside its plane, by incl
     * about the node's line, by node round the pole; P and Q are its first
     * two columns. */
    const double pp[3] = { cn * cw - sn * sw * ci, sn * cw + cn * sw * ci, sw * si };
    const double qq[3] = { -cn * sw - sn * cw * ci, -sn * sw + cn * cw * ci, cw * si };
    const double b = a * SDL_sqrt(1.0 - e * e);
    double p[3], q[3];
    for (int i = 0; i < 3; i++) {
        p[i] = turn == NULL ? pp[i] : turn[i][0] * pp[0] + turn[i][1] * pp[1] + turn[i][2] * pp[2];
        q[i] = turn == NULL ? qq[i] : turn[i][0] * qq[0] + turn[i][1] * qq[1] + turn[i][2] * qq[2];
    }
    out->p = dvec3(p[0] * a, p[1] * a, p[2] * a);
    out->q = dvec3(q[0] * b, q[1] * b, q[2] * b);
    out->e = e;
    return true;
}

DVec3 kepler_axes_at(const KeplerAxes *ax, double big_e)
{
    return dvec3_add(dvec3_scale(ax->p, SDL_cos(big_e) - ax->e), dvec3_scale(ax->q, SDL_sin(big_e)));
}
