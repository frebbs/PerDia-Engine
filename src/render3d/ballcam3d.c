/* =============================================================================
 * render3d/ballcam3d.c: the surface camera (ballcam3d.h)
 *
 * The maths. A pose's heading, ground x heading and ground, taken as the
 * columns of a matrix, are a right-handed orthonormal frame, a rotation:
 * so two poses are two rotations, and the way between them is the
 * quaternions' slerp, the shortest turn, even in angle. The height goes even in its logarithm
 * (each second the same factor nearer), the tilt even in itself.
 *
 * Where the view's middle meets the ball: the eye E = (1 + h) g, the look
 * f; the points E + t f on the unit sphere solve t^2 + 2 (E.f) t + |E|^2 - 1
 * = 0, the nearer root (the far one is the ball's back).
 *
 * A pose looking at a surface point P with tilt tau from height h: in the
 * triangle centre, eye, P the sides are 1 + h and 1 and the angle at the eye
 * is tau, so (the sine rule) the angle at P is pi - asin((1 + h) sin tau)
 * (the nearer meeting: obtuse) and the arc from the ground under the eye to
 * P is alpha = asin((1 + h) sin tau) - tau. Grazing (the view's middle
 * touching the surface at P) is (1 + h) sin tau = 1.
 * ============================================================================= */
#include <SDL3/SDL.h>
#include "render3d/ballcam3d.h"

/* ---- Small pieces of arithmetic --------------------------------------------- */

static DVec3 unit_or(DVec3 v, DVec3 fallback)
{
    return dvec3_normalise(v, fallback);
}

/* 'v' turned by 'angle' round the unit 'axis' (Rodrigues). */
static DVec3 turned(DVec3 v, DVec3 axis, double angle)
{
    const double c = SDL_cos(angle), s = SDL_sin(angle);
    return dvec3_add(dvec3_add(dvec3_scale(v, c), dvec3_scale(dvec3_cross(axis, v), s)), dvec3_scale(axis, dvec3_dot(axis, v) * (1.0 - c)));
}

/* Any unit vector square to the unit 'n'. */
static DVec3 square_to(DVec3 n)
{
    const DVec3 a = SDL_fabs(n.x) < 0.9 ? dvec3(1, 0, 0) : dvec3(0, 1, 0);
    return unit_or(dvec3_cross(n, a), dvec3(0, 0, 1));
}

/* The pose made sound: the ground unit, the heading unit and square to it, the height and the tilt in bounds. */
static void sound(BallCam3Pose *p, double lowest, double highest)
{
    p->ground = unit_or(p->ground, dvec3(0, 0, 1));
    DVec3 h = dvec3_sub(p->heading, dvec3_scale(p->ground, dvec3_dot(p->heading, p->ground)));
    p->heading = dvec3_length(h) > 1e-12 ? dvec3_scale(h, 1.0 / dvec3_length(h)) : square_to(p->ground);
    if (!(p->height > lowest)) p->height = lowest;   /* (a NaN too) */
    if (p->height > highest) p->height = highest;
    if (!(p->tilt > 0.0)) p->tilt = 0.0;
    p->tilt = SDL_min(p->tilt, ballcam3_tilt_most(p->height));
}

/* ---- Rotations as quaternions (doubles) ---------------------------------------- */

typedef struct Quat4 {
    double w, x, y, z;
} Quat4;

/* The rotation whose columns are a pose's (heading, ground x heading, ground). */
static Quat4 frame_quat(const BallCam3Pose *p)
{
    const DVec3 X = p->heading, Z = p->ground, Y = dvec3_cross(Z, X);
    const double m00 = X.x, m01 = Y.x, m02 = Z.x, m10 = X.y, m11 = Y.y, m12 = Z.y, m20 = X.z, m21 = Y.z, m22 = Z.z;
    const double trace = m00 + m11 + m22;
    Quat4 q;
    if (trace > 0.0) {
        const double s = 2.0 * SDL_sqrt(trace + 1.0);
        q = (Quat4){ 0.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s };
    } else if (m00 > m11 && m00 > m22) {
        const double s = 2.0 * SDL_sqrt(1.0 + m00 - m11 - m22);
        q = (Quat4){ (m21 - m12) / s, 0.25 * s, (m01 + m10) / s, (m02 + m20) / s };
    } else if (m11 > m22) {
        const double s = 2.0 * SDL_sqrt(1.0 + m11 - m00 - m22);
        q = (Quat4){ (m02 - m20) / s, (m01 + m10) / s, 0.25 * s, (m12 + m21) / s };
    } else {
        const double s = 2.0 * SDL_sqrt(1.0 + m22 - m00 - m11);
        q = (Quat4){ (m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25 * s };
    }
    return q;
}

/* 'v' turned by the unit quaternion 'q': v + 2 w (u x v) + 2 u x (u x v), u its vector part. */
static DVec3 quat_turn(Quat4 q, DVec3 v)
{
    const DVec3 u = dvec3(q.x, q.y, q.z), t = dvec3_scale(dvec3_cross(u, v), 2.0);
    return dvec3_add(dvec3_add(v, dvec3_scale(t, q.w)), dvec3_cross(u, t));
}

/* The shortest turn 's' of the way from 'a' to 'b' (slerp; straight and normalised where they nearly agree). */
static Quat4 quat_between(Quat4 a, Quat4 b, double s)
{
    double d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0.0) {
        b = (Quat4){ -b.w, -b.x, -b.y, -b.z };
        d = -d;
    }
    double ka = 1.0 - s, kb = s;
    if (d < 0.9995) {
        const double theta = SDL_acos(d), sin_theta = SDL_sin(theta);
        ka = SDL_sin((1.0 - s) * theta) / sin_theta;
        kb = SDL_sin(s * theta) / sin_theta;
    }
    Quat4 q = { ka * a.w + kb * b.w, ka * a.x + kb * b.x, ka * a.y + kb * b.y, ka * a.z + kb * b.z };
    const double n = SDL_sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return (Quat4){ q.w / n, q.x / n, q.y / n, q.z / n };
}

/* ---- Between two poses ---------------------------------------------------------- */

/* The pose 's' of the way from 'a' to 'b' (0 .. 1), with a flight's HOP when 'hop'. */
static BallCam3Pose between(const BallCam3Pose *a, const BallCam3Pose *b, double s, bool hop)
{
    const Quat4 q = quat_between(frame_quat(a), frame_quat(b), s);
    BallCam3Pose p;
    p.ground = quat_turn(q, dvec3(0, 0, 1));
    p.heading = quat_turn(q, dvec3(1, 0, 0));
    const double la = SDL_log(a->height), lb = SDL_log(b->height);
    double lh = la + (lb - la) * s;
    if (hop) {
        /* Over a long way the eye rises to BALLCAM3_HOP times the arc at the middle (a parabola in the logarithm). */
        const double arc = SDL_acos(SDL_clamp(dvec3_dot(a->ground, b->ground), -1.0, 1.0));
        const double top = SDL_log(SDL_max(BALLCAM3_HOP * arc, 1e-12)), mid = 0.5 * (la + lb);
        lh += 4.0 * s * (1.0 - s) * SDL_max(top - mid, 0.0);
    }
    p.height = SDL_exp(lh);
    p.tilt = a->tilt + (b->tilt - a->tilt) * s;
    return p;
}

/* A flight's length, seconds: longer for a longer way round and a larger change of height. */
static double flight_length(const BallCam3Pose *a, const BallCam3Pose *b)
{
    const double arc = SDL_acos(SDL_clamp(dvec3_dot(a->ground, b->ground), -1.0, 1.0));
    const double rise = SDL_fabs(SDL_log(b->height / a->height));
    return SDL_clamp(1.5 + 0.8 * arc + 0.2 * rise, 1.5, 4.5);
}

/* The smooth step in time a flight is eased by (6 t^5 - 15 t^4 + 10 t^3: still at both ends, and not jerked). */
static double eased(double t)
{
    t = SDL_clamp(t, 0.0, 1.0);
    return t * t * t * (t * (6.0 * t - 15.0) + 10.0);
}

/* ---- The camera ------------------------------------------------------------------ */

double ballcam3_tilt_most(double height)
{
    const double horizon = SDL_asin(1.0 / (1.0 + SDL_max(height, 0.0)));   /* from straight down to the horizon's line */
    return SDL_min(BALLCAM3_TILT_MOST, horizon + BALLCAM3_SKY);
}

void ballcam3_init(BallCam3 *f, const BallCam3Pose *at, double lowest, double highest)
{
    SDL_zerop(f);
    f->lowest = lowest > 0.0 ? lowest : 1e-6;
    f->highest = SDL_max(highest, f->lowest);
    ballcam3_place(f, at);
}

void ballcam3_place(BallCam3 *f, const BallCam3Pose *at)
{
    f->now = *at;
    sound(&f->now, f->lowest, f->highest);
    f->before = f->now;
    f->height_goal = f->now.height;
    f->flying = false;
}

void ballcam3_go(BallCam3 *f, const BallCam3Pose *to)
{
    f->from = f->now;
    f->to = *to;
    sound(&f->to, f->lowest, f->highest);
    f->clock = 0.0;
    f->length = flight_length(&f->from, &f->to);
    f->flying = true;
}

void ballcam3_retarget(BallCam3 *f, const BallCam3Pose *to)
{
    if (!f->flying) return;
    f->to = *to;
    sound(&f->to, f->lowest, f->highest);
}

/* The eye moved over the surface: 'right' and 'forward' radians of arc along the view's right and its heading. */
static void slide(BallCam3Pose *p, double right, double forward)
{
    const DVec3 side = dvec3_cross(p->heading, p->ground);   /* the view's right along the surface */
    const DVec3 way = dvec3_add(dvec3_scale(side, right), dvec3_scale(p->heading, forward));
    const double arc = dvec3_length(way);
    if (!(arc > 0.0)) return;
    const DVec3 axis = unit_or(dvec3_cross(p->ground, way), side);
    p->ground = turned(p->ground, axis, arc);
    p->heading = turned(p->heading, axis, arc);   /* (carried along the great circle) */
}

void ballcam3_tick(BallCam3 *f, const BallCam3Input *in, double dt)
{
    f->before = f->now;
    const bool moved = in != NULL && (in->slide_x != 0.0 || in->slide_y != 0.0 || in->turn_x != 0.0 || in->turn_y != 0.0 ||
                                      in->move_x != 0.0 || in->move_y != 0.0 || in->wheel != 0.0);
    if (f->flying && moved) {   /* a move ends the flight where it had got to */
        f->flying = false;
        f->height_goal = f->now.height;
    }
    if (f->flying) {
        f->clock += SDL_max(dt, 0.0);
        if (f->clock >= f->length) {
            f->now = f->to;
            f->flying = false;
        } else {
            f->now = between(&f->from, &f->to, eased(f->clock / f->length), true);
        }
        sound(&f->now, f->lowest, f->highest);
        f->height_goal = f->now.height;
        return;
    }
    if (in != NULL) {
        double distance = f->now.height;
        (void)ballcam3_look_point(&f->now, NULL, &distance);
        /* SLIDE: the ground follows the pointer (a pixel: the ground's width of a pixel where the view looks). */
        const double per_pixel = SDL_min(distance * in->pixel_angle, BALLCAM3_SLIDE_MOST);
        slide(&f->now, -in->slide_x * per_pixel, in->slide_y * per_pixel);
        const double keys = SDL_min(BALLCAM3_KEYS * distance, BALLCAM3_KEYS_MOST) * SDL_max(dt, 0.0);
        slide(&f->now, SDL_clamp(in->move_x, -1.0, 1.0) * keys, SDL_clamp(in->move_y, -1.0, 1.0) * keys);
        /* TURN AND TILT: the scene follows the pointer round the upright; up tilts towards the horizon. */
        f->now.heading = turned(f->now.heading, f->now.ground, in->turn_x * BALLCAM3_TURN);
        f->now.tilt -= in->turn_y * BALLCAM3_TURN;
        /* HEIGHT: a notch's goal, eased to. */
        if (in->wheel != 0.0) f->height_goal *= SDL_pow(BALLCAM3_STEP, -in->wheel);
        if (!(f->height_goal == f->height_goal)) f->height_goal = f->now.height;   /* (a NaN wheel: no goal) */
    }
    f->height_goal = SDL_clamp(f->height_goal, f->lowest, f->highest);
    const double ease = 1.0 - SDL_exp(-BALLCAM3_EASE * SDL_max(dt, 0.0));
    f->now.height = SDL_exp(SDL_log(f->now.height) + (SDL_log(f->height_goal) - SDL_log(f->now.height)) * ease);
    sound(&f->now, f->lowest, f->highest);
}

void ballcam3_turn(BallCam3 *f, DVec3 axis, double angle, bool blend)
{
    if (f->flying || angle == 0.0) return;   /* (a flight goes where it was sent) */
    axis = unit_or(axis, dvec3(0, 0, 1));
    f->now.ground = turned(f->now.ground, axis, angle);
    f->now.heading = turned(f->now.heading, axis, angle);
    sound(&f->now, f->lowest, f->highest);
    if (!blend) {
        f->before.ground = turned(f->before.ground, axis, angle);
        f->before.heading = turned(f->before.heading, axis, angle);
        sound(&f->before, f->lowest, f->highest);
    }
}

void ballcam3_pose(const BallCam3 *f, double alpha, BallCam3Pose *out)
{
    *out = between(&f->before, &f->now, SDL_clamp(alpha, 0.0, 1.0), false);
    sound(out, f->lowest, f->highest);
}

void ballcam3_view(const BallCam3Pose *p, BallCam3View *v)
{
    const double c = SDL_cos(p->tilt), s = SDL_sin(p->tilt);
    v->eye = dvec3_scale(p->ground, 1.0 + p->height);
    v->forward = dvec3_add(dvec3_scale(p->ground, -c), dvec3_scale(p->heading, s));
    v->up = dvec3_add(dvec3_scale(p->ground, s), dvec3_scale(p->heading, c));
    v->right = dvec3_cross(v->forward, v->up);
}

bool ballcam3_look_point(const BallCam3Pose *p, DVec3 *at, double *distance)
{
    BallCam3View v;
    ballcam3_view(p, &v);
    const double b = dvec3_dot(v.eye, v.forward), c = dvec3_dot(v.eye, v.eye) - 1.0, disc = b * b - c;
    if (!(b < 0.0) || disc < 0.0) {
        if (at != NULL) *at = p->ground;
        if (distance != NULL) *distance = p->height;
        return false;
    }
    const double t = -b - SDL_sqrt(disc);
    if (at != NULL) *at = unit_or(dvec3_add(v.eye, dvec3_scale(v.forward, t)), p->ground);
    if (distance != NULL) *distance = t;
    return true;
}

BallCam3Pose ballcam3_looking_at(DVec3 point, DVec3 toward, double height, double tilt)
{
    point = unit_or(point, dvec3(0, 0, 1));
    DVec3 t = dvec3_sub(toward, dvec3_scale(point, dvec3_dot(toward, point)));
    t = dvec3_length(t) > 1e-12 ? dvec3_scale(t, 1.0 / dvec3_length(t)) : square_to(point);
    height = SDL_max(height, 1e-12);
    tilt = SDL_clamp(tilt, 0.0, SDL_asin(1.0 / (1.0 + height)));   /* (no more than grazing) */
    const double alpha = SDL_asin(SDL_min((1.0 + height) * SDL_sin(tilt), 1.0)) - tilt;
    BallCam3Pose p;
    p.ground = dvec3_sub(dvec3_scale(point, SDL_cos(alpha)), dvec3_scale(t, SDL_sin(alpha)));
    p.heading = dvec3_add(dvec3_scale(point, SDL_sin(alpha)), dvec3_scale(t, SDL_cos(alpha)));
    p.height = height;
    p.tilt = tilt;
    return p;
}

BallCam3Pose ballcam3_from_view(DVec3 eye, DVec3 forward, DVec3 up)
{
    BallCam3Pose p;
    p.ground = unit_or(eye, dvec3(0, 0, 1));
    p.height = SDL_max(dvec3_length(eye) - 1.0, 1e-12);
    forward = unit_or(forward, dvec3_scale(p.ground, -1.0));
    p.tilt = SDL_acos(SDL_clamp(-dvec3_dot(forward, p.ground), -1.0, 1.0));
    /* The heading: the look's part along the surface, or (looking straight down) the up's. */
    const DVec3 along = p.tilt > 1e-6 ? forward : up;
    p.heading = dvec3_sub(along, dvec3_scale(p.ground, dvec3_dot(along, p.ground)));
    p.heading = unit_or(p.heading, square_to(p.ground));
    return p;
}
