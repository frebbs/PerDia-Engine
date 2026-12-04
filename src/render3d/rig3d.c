/* =============================================================================
 * render3d/rig3d.c: the four camera rigs and the blend between them (see
 * rig3d.h)
 *
 * Every kind answers one question, "for this subject and this look, where
 * is the eye and how is it turned?" (a Pose: target_pose). Three of them
 * are pure geometry. THIRD adds a state: the eye does not sit on the end
 * of its boom but FOLLOWS it.
 *
 * THE LAG is a critically damped spring. With x the eye's place, T where
 * it should be (the boom's end) and w the rate, the spring obeys
 *     x'' = -2 w x' - w^2 (x - T)
 * the stiffest pull that never swings past. While T moves in a straight
 * line at velocity V, the answer is known exactly: the eye trails the end
 * by 2 V / w, plus an error e that dies away,
 *     e(t) = (e0 + (v0 + w e0) t) exp(-w t)
 * so a tick of any length is worked out in one step from the formula, not
 * approximated by small steps: that is why 60 and 120 ticks a second give
 * the same motion. Everything is measured FROM THE SUBJECT (x, T and V are
 * the eye's and the boom's end's places beside it), so the subject's own
 * travel is not lagged at all: at 3 km a second the eye is still exactly
 * on its boom, and only a swing (the subject turning, the look) is eased.
 *
 * THE BLEND between two kinds keeps the pose the camera had when the kind
 * changed (its place beside the subject, its turn) and moves from it to
 * the new kind's pose, which keeps moving underneath, by a smoothstep of
 * the time. When the time is up the pose IS the new kind's.
 * ============================================================================= */

#include "render3d/rig3d.h"

#include <SDL3/SDL.h>

/* On purpose: no padding (see the header). A new field keeps doubles,
 * then floats in pairs, then ints in pairs. */
_Static_assert(sizeof(Rig3) == 504, "Rig3 has no padding: equal rigs compare equal byte for byte");
_Static_assert(sizeof(Rig3Kind) == sizeof(int), "Rig3.kind fills four bytes, as the ints beside it");

static const float HALF_TURN = 3.14159265358979f;

/* Where a rig wants the camera. */
typedef struct Pose {
    DVec3  eye;
    Basis3 basis;
} Pose;

Rig3Subject rig3_subject(DVec3 pos, const Basis3 *basis)
{
    return (Rig3Subject){ .pos = pos, .basis = *basis, .frame = basis3_identity() };
}

void rig3_init(Rig3 *r, Rig3Kind kind)
{
    SDL_zerop(r);   /* every byte, so nothing is left to chance in a byte-for-byte comparison */
    r->kind = kind;
    r->p.limit[RIG3_FIRST] = (Rig3Limits){ 0.0, 0.0, HALF_TURN, -1.5f, 1.5f, 1.0f };
    r->p.limit[RIG3_THIRD] = (Rig3Limits){ 2.0, 60.0, HALF_TURN, -0.3f, 1.4f, 0.85f };
    r->p.limit[RIG3_ORBIT] = (Rig3Limits){ 1.0, 1.0e6, HALF_TURN, -1.5f, 1.5f, 0.85f };
    r->p.limit[RIG3_TOP]   = (Rig3Limits){ 5.0, 1.0e6, HALF_TURN, 0.0f, 0.0f, 0.85f };
    r->p.third_pivot_up = 1.5f;
    r->p.third_rate = 8.0f;
    r->look[RIG3_THIRD] = (Rig3Look){ .dist = 12.0, .yaw = 0.0f, .pitch = 0.25f };
    r->look[RIG3_ORBIT] = (Rig3Look){ .dist = 30.0, .yaw = 0.0f, .pitch = 0.4f };
    r->look[RIG3_TOP]   = (Rig3Look){ .dist = 60.0, .yaw = 0.0f, .pitch = 0.0f };
    r->q = r->prev_q = r->third_q = r->from_q = r->to_q = quat_identity();
}

/* rig3_fit's numbers, in subject radii. */
static const double FIT_NEAREST     = 2.0;      /* no view comes nearer the subject's middle than this */
static const double FIT_THIRD       = 5.5;      /* the boom's length */
static const double FIT_THIRD_FAR   = 60.0;
static const double FIT_ORBIT       = 9.0;
static const double FIT_TOP         = 17.0;
static const double FIT_FAR         = 1000.0;   /* the farthest ORBIT and TOP go */
static const double FIT_THIRD_PIVOT = 0.3;      /* the boom's pivot, up from the middle */

void rig3_fit(Rig3 *r, double subject_radius)
{
    if (!(subject_radius > 0.0)) return;   /* written this way round so a NaN changes nothing either */
    const double R = subject_radius;
    r->p.limit[RIG3_THIRD].dist_min = FIT_NEAREST * R;
    r->p.limit[RIG3_THIRD].dist_max = FIT_THIRD_FAR * R;
    r->p.limit[RIG3_ORBIT].dist_min = FIT_NEAREST * R;
    r->p.limit[RIG3_ORBIT].dist_max = FIT_FAR * R;
    r->p.limit[RIG3_TOP].dist_min = FIT_NEAREST * R;
    r->p.limit[RIG3_TOP].dist_max = FIT_FAR * R;
    r->p.third_pivot_up = (float)(FIT_THIRD_PIVOT * R);
    r->p.orbit_radius = R;
    /* Only the distances: each look keeps the angles it had. */
    r->look[RIG3_THIRD].dist = FIT_THIRD * R;
    r->look[RIG3_ORBIT].dist = FIT_ORBIT * R;
    r->look[RIG3_TOP].dist = FIT_TOP * R;
}

/* ---- The look ---------------------------------------------------------------- */

/* 'yaw' within the limit: wrapped into half a turn each way when free,
 * clamped otherwise. */
static float limit_yaw(float yaw, float limit)
{
    if (limit < HALF_TURN) return clampf(yaw, -limit, limit);
    /* A whole number of turns taken off: the nearest, so the result is
     * within half a turn of zero whatever came in. */
    return yaw - 2.0f * HALF_TURN * SDL_floorf((yaw + HALF_TURN) / (2.0f * HALF_TURN));
}

/* Keeps a kind's look inside its limits. */
static void limit_look(Rig3 *r, Rig3Kind kind)
{
    const Rig3Limits *lim = &r->p.limit[kind];
    Rig3Look *l = &r->look[kind];
    l->yaw = limit_yaw(l->yaw, lim->yaw_limit);
    l->pitch = clampf(l->pitch, lim->pitch_min, lim->pitch_max);
    l->dist = SDL_clamp(l->dist, lim->dist_min, lim->dist_max);
}

void rig3_set_look(Rig3 *r, Rig3Kind kind, float yaw, float pitch, double dist)
{
    r->look[kind] = (Rig3Look){ .dist = dist, .yaw = yaw, .pitch = pitch };
    limit_look(r, kind);
}

void rig3_orbit_set(Rig3 *r, float lat, float lon, double dist)
{
    /* The camera looks AT the target from the eye: the other way from the
     * eye's own direction, so its yaw is the longitude half a turn on. */
    rig3_set_look(r, RIG3_ORBIT, lon + HALF_TURN, lat, dist);
}

void rig3_set_boom_clear(Rig3 *r, double clear)
{
    r->boom_clear = clear > 0.0 ? clear : 0.0;
}

/* The controls of one tick, added to the look of the kind in use. */
static void take_input(Rig3 *r, const Rig3Input *in)
{
    Rig3Look *l = &r->look[r->kind];
    if (in != NULL) {
        l->yaw += in->yaw;
        l->pitch += in->pitch;
        if (in->zoom != 0.0f) {
            /* The wheel scales the height above the orbit's target (the
             * whole distance for the others): a notch is the same share
             * of it near or far. */
            const double base = r->kind == RIG3_ORBIT ? r->p.orbit_radius : 0.0;
            const double step = (double)r->p.limit[r->kind].zoom_step;
            if (step > 0.0) l->dist = base + (l->dist - base) * SDL_pow(step, (double)in->zoom);
        }
    }
    limit_look(r, r->kind);   /* also when nothing was asked: the host may have changed the limits */
}

/* ---- Where each kind wants the camera ------------------------------------------ */

/* 'p' moved 'dist' along the float direction 'dir', in doubles. */
static DVec3 along(DVec3 p, Vec3 dir, double dist)
{
    return dvec3_add(p, dvec3_scale(dvec3_from_vec3(dir), dist));
}

/* The basis 'frame' turned by a yaw and then a pitch about ITS axes. */
static Basis3 turned(const Basis3 *frame, float yaw, float pitch)
{
    const Basis3 local = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    return (Basis3){ .right = basis3_to_world(frame, local.right), .up = basis3_to_world(frame, local.up),
                     .forward = basis3_to_world(frame, local.forward) };
}

/* TOP: looking along the frame's down; the picture's up is north, or the
 * subject's heading over the ground, turned by the look's yaw. */
static Pose top_pose(const Rig3 *r, const Rig3Subject *s)
{
    const Rig3Look *l = &r->look[RIG3_TOP];
    const Vec3 up = s->frame.up;
    Vec3 ahead = s->frame.forward;
    if (r->p.top_heading_up != 0) {
        /* The subject's forward with its part along 'up' taken out: its
         * heading over the ground. Pointing straight up or down it has
         * none, and north stands in. */
        const Vec3 f = s->basis.forward;
        ahead = vec3_normalise(vec3_sub(f, vec3_scale(up, vec3_dot(f, up))), s->frame.forward);
    }
    const Vec3 east = vec3_cross(up, ahead);   /* a quarter turn right of 'ahead', over the ground */
    const Vec3 picture_up = vec3_add(vec3_scale(ahead, SDL_cosf(l->yaw)), vec3_scale(east, SDL_sinf(l->yaw)));
    const Vec3 down = vec3_scale(up, -1.0f);
    return (Pose){ .eye = along(s->pos, up, l->dist),
                   .basis = { .right = vec3_cross(picture_up, down), .up = picture_up, .forward = down } };
}

/* THIRD: where the boom's end is, and how a camera there is turned. This is
 * the place for anything that shortens the boom: 'boom_clear' is a host's
 * answer to "how far is it free" (rig3_set_boom_clear). */
static Pose boom_pose(const Rig3 *r, const Rig3Subject *s)
{
    const Rig3Look *l = &r->look[RIG3_THIRD];
    const Basis3 b = turned(&s->basis, l->yaw, l->pitch);
    const double boom = r->boom_clear > 0.0 ? SDL_min(l->dist, r->boom_clear) : l->dist;
    const DVec3 pivot = along(s->pos, s->basis.up, (double)r->p.third_pivot_up);
    return (Pose){ .eye = along(pivot, b.forward, -boom), .basis = b };
}

/* The pose of the kind in use, with no lag. */
static Pose target_pose(const Rig3 *r, const Rig3Subject *s)
{
    const Rig3Look *l = &r->look[r->kind];
    switch (r->kind) {
    case RIG3_FIRST:
        return (Pose){ .eye = dvec3_add(s->pos, dvec3_from_vec3(basis3_to_world(&s->basis, r->p.first_offset))),
                       .basis = turned(&s->basis, l->yaw, l->pitch) };
    case RIG3_THIRD:
        return boom_pose(r, s);
    case RIG3_ORBIT: {
        const Basis3 b = turned(&s->frame, l->yaw, l->pitch);
        return (Pose){ .eye = along(s->pos, b.forward, -l->dist), .basis = b };
    }
    case RIG3_TOP:
    case RIG3_KINDS:
        break;
    }
    return top_pose(r, s);
}

/* ---- THIRD's lag ------------------------------------------------------------- */

/* One tick of the spring towards 'want' (the boom's end now). Returns the
 * lagging eye; '*q' (the caller's) gets its eased turn. */
static DVec3 third_follow(Rig3 *r, const Rig3Subject *s, const Pose *want, float dt, Quat *q)
{
    const Quat want_q = quat_from_basis(&want->basis);
    const DVec3 end = dvec3_sub(want->eye, s->pos);   /* the boom's end, from the subject: small numbers */
    const double w = (double)r->p.third_rate, h = (double)dt;
    if (r->third_state == 0 || w <= 0.0 || h <= 0.0) {
        /* Not started (or no lag asked): on the boom's end, at rest there. */
        r->third_off = end;
        r->third_vel = dvec3(0.0, 0.0, 0.0);
        r->third_q = want_q;
        r->third_state = 1;
    } else {
        /* The end went from where it was to where it is in a straight line
         * over the tick, at 'end_vel'; the eye trails such an end by 'trail'. */
        const DVec3 end_vel = dvec3_scale(dvec3_sub(end, r->third_end), 1.0 / h);
        const DVec3 trail = dvec3_scale(end_vel, 2.0 / w);
        /* The spring, exactly (see the top of this file): e and its rate v
         * are measured from the trailing place. */
        const DVec3 e0 = dvec3_sub(r->third_off, dvec3_sub(r->third_end, trail));
        const DVec3 v0 = dvec3_sub(r->third_vel, end_vel);
        const DVec3 c = dvec3_add(v0, dvec3_scale(e0, w));
        const double fade = SDL_exp(-w * h);
        const DVec3 e = dvec3_scale(dvec3_add(e0, dvec3_scale(c, h)), fade);
        const DVec3 v = dvec3_scale(dvec3_sub(v0, dvec3_scale(c, w * h)), fade);
        r->third_off = dvec3_add(dvec3_sub(end, trail), e);
        r->third_vel = dvec3_add(end_vel, v);
        /* The turn eases at the same rate: the share 1 - exp(-w dt) of the way. */
        r->third_q = quat_nlerp(r->third_q, want_q, (float)(1.0 - fade));
    }
    r->third_end = end;
    *q = r->third_q;
    return dvec3_add(s->pos, r->third_off);
}

/* ---- The blend --------------------------------------------------------------- */

static float dot4(Quat a, Quat b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

/* No blend, and nothing left of the last one in the struct's bytes. */
static void blend_clear(Rig3 *r)
{
    r->blending = 0;
    r->blend_t = r->blend_len = 0.0f;
    r->from_off = dvec3(0.0, 0.0, 0.0);
    r->from_q = r->to_q = quat_identity();
}

/* The turn the share 'k' of the way from the blend's start to 'want'.
 * quat_slerp goes the short way round, chosen afresh at every call: with
 * the two turns about half a turn apart and 'want' still moving, the short
 * way could change sides between two ticks and the camera would jump. So
 * the side is chosen ONCE, when the blend starts, and kept: q and -q are
 * the same turn, and each tick's 'want' is taken with the sign nearer the
 * one used the tick before ('to_q'). */
static Quat blend_turn(Rig3 *r, Quat want, float k)
{
    if (dot4(r->to_q, want) < 0.0f) want = (Quat){ -want.x, -want.y, -want.z, -want.w };
    r->to_q = want;
    const float d = clampf(dot4(r->from_q, want), -1.0f, 1.0f);
    const float angle = SDL_acosf(d), sine = SDL_sinf(angle);
    float ka = 1.0f - k, kb = k;   /* nearly the same turn: the plain mix (the even-speed one would divide by ~0) */
    if (sine > 1e-3f) {
        ka = SDL_sinf((1.0f - k) * angle) / sine;
        kb = SDL_sinf(k * angle) / sine;
    }
    const Quat a = r->from_q;
    return quat_normalise((Quat){ a.x * ka + want.x * kb, a.y * ka + want.y * kb, a.z * ka + want.z * kb, a.w * ka + want.w * kb });
}

/* ---- The rig ----------------------------------------------------------------- */

void rig3_set_kind(Rig3 *r, Rig3Kind kind, float blend_seconds)
{
    if (kind == r->kind || (int)kind < 0 || kind >= RIG3_KINDS) return;
    r->kind = kind;
    r->third_state = 0;   /* a boom come back to starts on its end, at rest */
    if (r->placed == 0 || blend_seconds <= 0.0f) {
        blend_clear(r);
        return;
    }
    /* Keep the pose the camera has: its place beside the subject, its turn. */
    r->from_off = dvec3_sub(r->eye, r->subject_pos);
    r->from_q = r->to_q = r->q;   /* 'to_q' starts on the from side: the first tick's way round is the short one */
    r->blend_t = 0.0f;
    r->blend_len = blend_seconds;
    r->blending = 1;
}

void rig3_update(Rig3 *r, const Rig3Subject *s, const Rig3Input *in, float dt)
{
    r->prev_eye = r->eye;
    r->prev_q = r->q;
    take_input(r, in);
    const Pose want = target_pose(r, s);
    DVec3 eye = want.eye;
    Quat q;
    if (r->kind == RIG3_THIRD) eye = third_follow(r, s, &want, dt, &q);
    else q = quat_from_basis(&want.basis);
    if (r->blending != 0) {
        r->blend_t += dt / r->blend_len;
        if (r->blend_t >= 1.0f) {
            blend_clear(r);    /* done: the pose is the new kind's own */
        } else {
            const float k = smoothstepf(r->blend_t);
            const DVec3 off = dvec3_lerp(r->from_off, dvec3_sub(eye, s->pos), (double)k);
            eye = dvec3_add(s->pos, off);
            q = blend_turn(r, q, k);
        }
    }
    r->eye = eye;
    r->q = q;
    r->subject_pos = s->pos;
    if (r->placed == 0) {
        /* The first pose: nothing before it to draw in between from. */
        r->prev_eye = r->eye;
        r->prev_q = r->q;
        r->placed = 1;
    }
}

void rig3_place(Rig3 *r, const Rig3Subject *s)
{
    r->placed = 0;
    blend_clear(r);
    r->third_state = 0;
    rig3_update(r, s, NULL, 0.0f);   /* with no time passed: the pose itself, no lag */
}

DVec3 rig3_eye_at(const Rig3 *r, float alpha)
{
    return dvec3_lerp(r->prev_eye, r->eye, (double)alpha);
}

Basis3 rig3_basis_at(const Rig3 *r, float alpha)
{
    return quat_to_basis(quat_nlerp(r->prev_q, r->q, alpha));
}

void rig3_yaw_pitch(const Basis3 *b, float *yaw, float *pitch)
{
    /* A forward is (sin yaw cos pitch, -sin pitch, cos yaw cos pitch). */
    const Vec3 f = b->forward;
    *pitch = SDL_asinf(clampf(-f.y, -1.0f, 1.0f));
    *yaw = SDL_fabsf(f.x) + SDL_fabsf(f.z) > 1e-6f ? SDL_atan2f(f.x, f.z) : 0.0f;
}
