/* =============================================================================
 * render3d/vast3d_fly.c: the flight from one target and distance to another
 * (see render3d/vast3d.h, THE FLIGHT, for the path and its source)
 *
 * The path is van Wijk and Nuij's: in the plane of u (metres along the line
 * between the two targets) and w (the view's width), the way that zooms out
 * as it pans and in as it arrives. Its constants come once from the ends
 * (vast3_flight_plan); a point of it from the length flown 's'
 * (vast3_flight_at). The camera flies it on an eased clock, so it leaves and
 * arrives at rest.
 *
 * NUMBERS. For a flight from a planet (w 1e7 m) to a box 1e24 m away, b0 is
 * about 1e17: r = -asinh(b), never ln(-b + sqrt(b^2 + 1)), which takes two
 * equal large numbers from each other and leaves nothing. u is written as
 * one quotient (vast3d.h), and the second half of the way is measured from
 * the far end, so near either end u is as exact as the view there needs.
 * cosh of at most about 130 stays far inside a double (1e56 against 1e308).
 * ============================================================================= */
#include "render3d/vast3d.h"
#include "render3d/vast3d_internal.h"

#include <SDL3/SDL_stdinc.h>

/* The inverse hyperbolic sine, in the form that keeps its digits for large
 * |x| (no difference of nearly equal numbers): sign(x) ln(|x| + sqrt(x^2 + 1)). */
static double arc_sinh(double x)
{
    const double a = SDL_fabs(x);
    const double r = SDL_log(a + SDL_sqrt(a * a + 1.0));
    return x < 0.0 ? -r : r;
}

static double hyp_cosh(double x)
{
    const double e = SDL_exp(x);
    return 0.5 * (e + 1.0 / e);
}

static double hyp_sinh(double x)
{
    /* For a small x, e - 1/e loses its digits: the series' first terms. */
    if (SDL_fabs(x) < 1e-4) return x + x * x * x / 6.0;
    const double e = SDL_exp(x);
    return 0.5 * (e - 1.0 / e);
}

Vast3Flight vast3_flight_plan(Vast3Pos from, double w0, Vast3Pos to, double w1)
{
    Vast3Flight f;
    SDL_memset(&f, 0, sizeof f);
    f.from = from;
    f.to = to;
    f.w0 = SDL_max(w0, 1e-300);
    f.w1 = SDL_max(w1, 1e-300);
    const DVec3 d = vast3_pos_sub(to, from);
    f.u1 = dvec3_length(d);
    const double rho = VAST3_FLIGHT_RHO, rho2 = rho * rho;
    if (f.u1 <= 1e-6 * SDL_min(f.w0, f.w1)) {
        /* No way to pan worth the name: a pure zoom, w = w0 e^(+-rho s). */
        f.length = SDL_fabs(SDL_log(f.w1 / f.w0)) / rho;
        return f;
    }
    f.dir = dvec3_scale(d, 1.0 / f.u1);
    const double ww = f.w1 * f.w1 - f.w0 * f.w0, pan = rho2 * rho2 * f.u1 * f.u1;
    const double b0 = (ww + pan) / (2.0 * f.w0 * rho2 * f.u1);
    const double b1 = (ww - pan) / (2.0 * f.w1 * rho2 * f.u1);
    f.r0 = -arc_sinh(b0);
    f.r1 = -arc_sinh(b1);
    f.length = (f.r1 - f.r0) / rho;
    return f;
}

double vast3_flight_at(const Vast3Flight *f, double s, Vast3Pos *target)
{
    const double rho = VAST3_FLIGHT_RHO, rho2 = rho * rho;
    s = SDL_clamp(s, 0.0, f->length);
    if (f->dir.x == 0.0 && f->dir.y == 0.0 && f->dir.z == 0.0) {
        const double k = f->length > 0.0 ? s / f->length : 1.0;
        *target = vast3_pos_lerp(f->from, f->to, k);
        return k >= 1.0 ? f->w1 : f->w0 * SDL_exp(SDL_log(f->w1 / f->w0) * k);
    }
    if (s <= 0.5 * f->length) {
        const double x = rho * s + f->r0;
        const double u = f->w0 / rho2 * hyp_sinh(rho * s) / hyp_cosh(x);
        *target = vast3_pos_move(f->from, dvec3_scale(f->dir, u));
        return f->w0 * hyp_cosh(f->r0) / hyp_cosh(x);
    }
    /* The second half from the far end: the same path flown backwards starts
     * with r0' = -r1, and 'back' is the length still to go. */
    const double back = f->length - s;
    const double x = rho * back - f->r1;
    const double v = f->w1 / rho2 * hyp_sinh(rho * back) / hyp_cosh(x);
    *target = vast3_pos_move(f->to, dvec3_scale(f->dir, -v));
    return f->w1 * hyp_cosh(f->r1) / hyp_cosh(x);
}

/* The view's width for a distance: 2 d tan(fov / 2). */
static double width_per_metre(const Vast3Camera *c)
{
    return 2.0 * SDL_tan((double)c->fov_x * 0.5);
}

double vast3_camera_fly_to(Vast3Camera *c, Vast3Pos target, double dist, float yaw, float pitch, double speed)
{
    const double k = width_per_metre(c);
    const double end = SDL_clamp(SDL_log(SDL_max(dist, 1e-300)), c->log_min, c->log_max);
    Vast3Flight f = vast3_flight_plan(c->target, SDL_exp(c->log_dist) * k, target, SDL_exp(end) * k);
    f.yaw0 = c->yaw;
    f.pitch0 = c->pitch;
    f.yaw1 = c->yaw + angle_delta(c->yaw, yaw);   /* the short way round */
    f.pitch1 = SDL_clamp(pitch, -VAST3_PITCH_LIMIT, VAST3_PITCH_LIMIT);
    f.duration = SDL_clamp(f.length / (speed > 0.0 ? speed : VAST3_FLIGHT_SPEED), VAST3_FLIGHT_MIN_TIME, VAST3_FLIGHT_MAX_TIME);
    f.active = true;
    c->flight = f;
    c->log_goal = end;   /* where a zoom eases from once it has arrived */
    c->zooming_at = false;
    return f.duration;
}

void vast3_camera_fly_follow(Vast3Camera *c, Vast3Pos target)
{
    if (c->flight.active) c->flight.shift = vast3_pos_sub(target, c->flight.to);
}

void vast3_flight_tick(Vast3Camera *c, float dt)
{
    Vast3Flight *f = &c->flight;
    f->time = SDL_min(f->time + (double)dt, f->duration);
    const double t = f->duration > 0.0 ? f->time / f->duration : 1.0;
    const double e = t * t * (3.0 - 2.0 * t);   /* smoothstep: leaves and arrives at rest */
    Vast3Pos at;
    const double w = vast3_flight_at(f, e * f->length, &at);
    c->target = vast3_pos_move(at, dvec3_scale(f->shift, e));
    c->yaw = f->yaw0 + (f->yaw1 - f->yaw0) * (float)e;
    c->pitch = f->pitch0 + (f->pitch1 - f->pitch0) * (float)e;
    if (t >= 1.0) {
        /* Arrived: exactly on the goal, at exactly the distance asked for. */
        c->target = vast3_pos_move(f->to, f->shift);
        c->log_dist = c->log_goal;
        c->yaw = angle_delta(0.0f, f->yaw1);
        f->active = false;
        return;
    }
    /* The path may zoom out past the farthest the camera may go: held there. */
    c->log_dist = SDL_clamp(SDL_log(w / width_per_metre(c)), c->log_min, c->log_max);
}
