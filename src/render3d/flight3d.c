/* =============================================================================
 * render3d/flight3d.c: the flight assist and the autopilot (see flight3d.h)
 *
 * One step of flight3_update, in order:
 *   1. the turn rates eased towards the stick's;
 *   2. the turn applied to the attitude about the craft's own axes, then
 *      auto-level's roll about the nose, then (assist on) the frame's spin
 *      about the world's axes;
 *   3. the thrusters: towards the velocity the sticks ask for (assist on,
 *      or the brake), or the sticks' acceleration as it is (assist off);
 *   4. the move.
 * Then the autopilot, and the way round obstacles: a straight way sampled
 * against the caller's distance callback, and a detour chosen among
 * candidate points.
 * Generalised from the orbit example's fighter (orbit/game/flight.c),
 * which flies with drag instead of an assist.
 * ============================================================================= */

#include "render3d/flight3d.h"

#include <SDL3/SDL.h>
#include "core/math.h"

/* Roll sticks smaller than this count as "let go" for auto-level. */
static const float LEVEL_DEADZONE = 0.1f;
/* The autopilot aims to stop this share of 'arrive' inside it: room for the
 * thrusters, which follow the braking curve a step behind. */
static const float ARRIVE_AIM = 0.5f;
/* It flies ahead only when facing the target this well (the cosine of the
 * angle off the nose), at full speed from FACING_FULL. */
static const float FACING_START = 0.5f;
static const float FACING_FULL = 1.0f;

Flight3Tune flight3_tune_default(void)
{
    return (Flight3Tune){
        .thrust = 30.0f, .strafe = 15.0f,
        .max_speed = 60.0f, .strafe_speed = 20.0f,
        .boost_speed = 120.0f, .boost_thrust = 30.0f,
        .turn_rate = 1.4f, .roll_rate = 2.5f,
        .turn_ease = 5.0f, .level_rate = 1.5f,
    };
}

void flight3_init(Flight3 *f, Vec3 pos, Quat q)
{
    SDL_memset(f, 0, sizeof *f);   /* every field, the padding too: two inits compare equal byte for byte */
    f->pos = f->prev_pos = pos;
    f->q = f->prev_q = quat_normalise(q);
    f->assist = FLIGHT3_ASSIST_ON;
}

Flight3Frame flight3_frame_still(void)
{
    Flight3Frame f;
    SDL_memset(&f, 0, sizeof f);   /* every field zero, the padding too */
    return f;
}

Vec3 flight3_frame_velocity(const Flight3Frame *frame, Vec3 point)
{
    if (frame == NULL || frame->weight == 0.0f) return vec3(0.0f, 0.0f, 0.0f);
    const Vec3 v = vec3_add(frame->vel, vec3_cross(frame->spin, vec3_sub(point, frame->centre)));
    return vec3_scale(v, frame->weight);
}

float flight3_frame_weight(float distance, float near, float far)
{
    if (distance <= near) return 1.0f;
    if (distance >= far) return 0.0f;
    const float x = (distance - near) / (far - near);   /* 0..1 across the fade; far > near here */
    return 1.0f - x * x * (3.0f - 2.0f * x);             /* one minus a smoothstep: flat at both ends */
}

Basis3 flight3_basis(const Flight3 *f)
{
    return quat_to_basis(f->q);
}

Vec3 flight3_pos_at(const Flight3 *f, float alpha)
{
    return vec3_lerp(f->prev_pos, f->pos, alpha);
}

Basis3 flight3_basis_at(const Flight3 *f, float alpha)
{
    return quat_to_basis(quat_nlerp(f->prev_q, f->q, alpha));
}

static float clamp1(float v)
{
    return clampf(v, -1.0f, 1.0f);
}

/* The share of the way an ease goes in one step (core/math.h's
 * ease_share: the same feel at any step length), but a rate of 0 or less
 * means "at once" here, not "never". */
static float ease_or_snap(float rate, float dt)
{
    return rate > 0.0f ? ease_share(rate, dt) : 1.0f;
}

/* Step 1: the turn rates (rad/s) eased towards the stick's. */
static void ease_turn(Flight3 *f, const Flight3Input *in, const Flight3Tune *t, float dt)
{
    const Vec3 want = vec3(clamp1(in->yaw) * t->turn_rate, clamp1(in->pitch) * t->turn_rate,
                           clamp1(in->roll) * t->roll_rate);
    const float k = ease_or_snap(t->turn_ease, dt);
    f->turn = vec3_add(f->turn, vec3_scale(vec3_sub(want, f->turn), k));
}

/* Auto-level's turn about the nose this step, radians (a positive turn about
 * the craft's own +z: its top towards its left), or 0. The craft's top is
 * brought round towards 'up' with the part of 'up' along the nose taken
 * away: the nearest the top can come without the nose moving. */
static float level_turn(const Flight3 *f, const Flight3Input *in, const Flight3Tune *t, Vec3 up, float dt)
{
    if (f->assist != FLIGHT3_ASSIST_ON || t->level_rate <= 0.0f || SDL_fabsf(in->roll) > LEVEL_DEADZONE) return 0.0f;
    const Basis3 b = flight3_basis(f);
    const Vec3 square = vec3_sub(up, vec3_scale(b.forward, vec3_dot(up, b.forward)));
    if (vec3_dot(square, square) < 1e-8f) return 0.0f;   /* no up given, or the nose along it: nothing to level to */
    const Vec3 want = vec3_normalise(square, b.up);
    /* The signed angle from the top to 'want' about the nose: sin from the
     * cross product along the nose, cos from the dot product. */
    const float angle = SDL_atan2f(vec3_dot(vec3_cross(b.up, want), b.forward), vec3_dot(b.up, want));
    return angle * ease_or_snap(t->level_rate, dt);
}

/* Step 2: this step's turn about the craft's OWN axes (multiplied on the
 * right: orient3d.h), yaw, then pitch, then roll (a NEGATIVE turn about +z
 * banks right), then auto-level; the length put back to 1. */
static void apply_turn(Flight3 *f, float level, float dt)
{
    Quat q = f->q;
    q = quat_mul(q, quat_from_axis_angle(vec3(0.0f, 1.0f, 0.0f), f->turn.x * dt));
    q = quat_mul(q, quat_from_axis_angle(vec3(1.0f, 0.0f, 0.0f), f->turn.y * dt));
    q = quat_mul(q, quat_from_axis_angle(vec3(0.0f, 0.0f, 1.0f), -f->turn.z * dt + level));
    f->q = quat_normalise(q);
}

/* The attitude turned with the frame's spin (times its weight) for this
 * step, about the WORLD's axes (multiplied on the left), so a matched
 * structure keeps its place in the cockpit's view. Assist on only. */
static void turn_with_frame(Flight3 *f, const Flight3Frame *frame, float dt)
{
    if (f->assist != FLIGHT3_ASSIST_ON || frame == NULL || frame->weight == 0.0f) return;
    const float rate = vec3_length(frame->spin);
    if (rate <= 0.0f) return;
    f->q = quat_normalise(quat_mul(quat_from_axis_angle(frame->spin, rate * frame->weight * dt), f->q));
}

/* The change of velocity the thrusters give this step towards a change
 * 'want' (world): each of the craft's axes limited to its own
 * acceleration ('limit': right, up, forward, m/s^2), never past 'want'. */
static Vec3 thrusters(const Basis3 *b, Vec3 want, Vec3 limit, float dt)
{
    Vec3 l = basis3_to_local(b, want);
    l.x = clampf(l.x, -limit.x * dt, limit.x * dt);
    l.y = clampf(l.y, -limit.y * dt, limit.y * dt);
    l.z = clampf(l.z, -limit.z * dt, limit.z * dt);
    return basis3_to_world(b, l);
}

/* Step 3: the velocity after the thrusters. */
static Vec3 push(const Flight3 *f, const Flight3Input *in, const Flight3Tune *t, const Flight3Frame *frame, float dt)
{
    const Basis3 b = flight3_basis(f);
    const float nose = t->thrust + (in->boost ? t->boost_thrust : 0.0f);
    const Vec3 limit = vec3(t->strafe, t->strafe, nose);
    const Vec3 rel = vec3_sub(f->vel, flight3_frame_velocity(frame, f->pos));   /* the velocity the pilot sees */
    if (in->brake) return vec3_add(f->vel, thrusters(&b, vec3_scale(rel, -1.0f), limit, dt));
    if (f->assist == FLIGHT3_ASSIST_ON) {
        /* The velocity the sticks ask for, in the craft's axes, relative to the frame. */
        const float ahead = in->boost ? t->boost_speed : clamp1(in->forward) * t->max_speed;
        const Vec3 local = vec3(clamp1(in->right) * t->strafe_speed, clamp1(in->up) * t->strafe_speed, ahead);
        const Vec3 want = basis3_to_world(&b, local);
        return vec3_add(f->vel, thrusters(&b, vec3_sub(want, rel), limit, dt));
    }
    /* Assist off: the sticks' acceleration as it is; nothing damps. */
    const float ahead = in->boost ? nose : clamp1(in->forward) * t->thrust;
    const Vec3 acc = basis3_to_world(&b, vec3(clamp1(in->right) * t->strafe, clamp1(in->up) * t->strafe, ahead));
    return vec3_add(f->vel, vec3_scale(acc, dt));
}

void flight3_update(Flight3 *f, const Flight3Input *in, const Flight3Tune *t, Vec3 up, const Flight3Frame *frame,
                    float dt)
{
    f->prev_pos = f->pos;
    f->prev_q = f->q;
    ease_turn(f, in, t, dt);
    apply_turn(f, level_turn(f, in, t, up, dt), dt);
    turn_with_frame(f, frame, dt);
    f->vel = push(f, in, t, frame, dt);
    f->pos = vec3_add(f->pos, vec3_scale(f->vel, dt));
}

/* The autopilot's turn gain: stick per radian off the target. With the turn
 * eased (a lag of 1 / turn_ease) a gain of turn_ease / (2 turn_rate) comes
 * round with little overshoot (damping about 0.7); at once, a firm 2. */
static float turn_gain(const Flight3Tune *t)
{
    if (t->turn_ease <= 0.0f || t->turn_rate <= 0.0f) return 2.0f;
    return clampf(t->turn_ease / (2.0f * t->turn_rate), 0.5f, 4.0f);
}

bool flight3_autopilot(const Flight3 *f, const Flight3Tune *t, Vec3 target, const Flight3Frame *frame, float arrive,
                       Flight3Input *out)
{
    SDL_memset(out, 0, sizeof *out);
    const Basis3 b = flight3_basis(f);
    const Vec3 to = vec3_sub(target, f->pos);
    const float dist = vec3_length(to);
    const Vec3 dir = vec3_normalise(to, b.forward);
    /* Turn: the target's angle off the nose to the right (yaw) and below it
     * (pitch), in the craft's own axes; a proportional stick, clamped. */
    const Vec3 local = basis3_to_local(&b, dir);
    const float k = turn_gain(t);
    out->yaw = clamp1(k * SDL_atan2f(local.x, local.z));
    out->pitch = clamp1(k * SDL_atan2f(-local.y, SDL_sqrtf(local.x * local.x + local.z * local.z)));
    if (dist <= arrive) {
        out->brake = true;   /* hold still relative to the target */
        return true;
    }
    /* The speed that can still stop in time: v^2 = 2 a s (a = thrust), aimed
     * a little inside 'arrive', never above max_speed; flown only when the
     * nose is near the target. */
    const float s = SDL_max(0.0f, dist - arrive * ARRIVE_AIM);
    const float v = SDL_min(t->max_speed, SDL_sqrtf(2.0f * t->thrust * s));
    const float facing = clampf((vec3_dot(b.forward, dir) - FACING_START) / (FACING_FULL - FACING_START), 0.0f, 1.0f);
    /* The target's own motion relative to the frame the assist holds here:
     * none in a fully matched frame; with the match faded (weight < 1) the
     * part of the structure's motion the assist no longer follows, which
     * the sticks then add, so the craft keeps up with it. */
    Vec3 follow = vec3(0.0f, 0.0f, 0.0f);
    if (frame != NULL) {
        Flight3Frame whole = *frame;
        whole.weight = 1.0f;
        follow = basis3_to_local(&b, vec3_sub(flight3_frame_velocity(&whole, target), flight3_frame_velocity(frame, f->pos)));
    }
    const float ahead = v * facing + follow.z;
    out->forward = t->max_speed > 0.0f ? clamp1(ahead / t->max_speed) : 0.0f;
    out->right = t->strafe_speed > 0.0f ? clamp1(follow.x / t->strafe_speed) : 0.0f;
    out->up = t->strafe_speed > 0.0f ? clamp1(follow.y / t->strafe_speed) : 0.0f;
    return false;
}

float flight3_closing_time(const Flight3 *f, Vec3 target, const Flight3Frame *frame)
{
    const Vec3 to = vec3_sub(target, f->pos);
    const float dist = vec3_length(to);
    if (dist < 1e-6f) return 0.0f;   /* there already */
    const float closing = vec3_dot(vec3_sub(f->vel, flight3_frame_velocity(frame, target)), vec3_scale(to, 1.0f / dist));
    return closing > 1e-4f ? dist / closing : -1.0f;
}

float flight3_speed(const Flight3 *f, const Flight3Frame *frame)
{
    return vec3_length(vec3_sub(f->vel, flight3_frame_velocity(frame, f->pos)));
}

/* ---- The way round obstacles ------------------------------------------- */

bool flight3_way_clear(const Flight3Way *w, Vec3 a, Vec3 b)
{
    if (w->distance == NULL) return true;
    const int n = SDL_max(w->samples, 1);
    const float len = vec3_length(vec3_sub(b, a));
    for (int i = 1; i <= n; i++) {
        const float t = (float)i / (float)n;
        if (t * len < w->start_free) continue;
        if (w->distance(w->user, vec3_lerp(a, b, t), NULL) < w->clearance) return false;
    }
    return true;
}

int flight3_detour_candidates(Vec3 from, Vec3 to, Vec3 box_min, Vec3 box_max, float margin,
                              Vec3 out[FLIGHT3_DETOUR_CANDIDATES])
{
    const Vec3 ends[3] = { vec3_lerp(from, to, 0.5f), from, to };
    int n = 0;
    for (int axis = 0; axis < 3; axis++) {
        for (int hi = 0; hi < 2; hi++) {
            /* The face's plane: just beyond the box on this axis, this side. */
            const float lo_v = axis == 0 ? box_min.x : (axis == 1 ? box_min.y : box_min.z);
            const float hi_v = axis == 0 ? box_max.x : (axis == 1 ? box_max.y : box_max.z);
            const float at = hi ? hi_v + margin : lo_v - margin;
            for (int k = 0; k < 3; k++) {
                Vec3 p = ends[k];
                if (axis == 0) p.x = at;
                else if (axis == 1) p.y = at;
                else p.z = at;
                out[n++] = p;
            }
        }
    }
    return n;   /* 3 axes x 2 sides x 3 points: FLIGHT3_DETOUR_CANDIDATES */
}

/* The length of the way from 'a' to 'b'. */
static float way_len(Vec3 a, Vec3 b)
{
    return vec3_length(vec3_sub(b, a));
}

bool flight3_detour(const Flight3Way *w, Vec3 from, Vec3 to, const Vec3 *candidates, int count, float step_out,
                    Vec3 *via)
{
    count = SDL_min(count, FLIGHT3_DETOUR_LOOKED_AT);
    /* Which candidates can be reached from 'from', and which reach 'to': a
     * bit each in a 64-bit mask (bit i: candidate i), so no array is needed. */
    Uint64 reach = 0, finish = 0;
    int best = -1;
    float best_len = 0.0f;
    for (int i = 0; i < count; i++) {
        if (flight3_way_clear(w, from, candidates[i])) reach |= (Uint64)1 << i;
        if (flight3_way_clear(w, candidates[i], to)) finish |= (Uint64)1 << i;
        const Uint64 both = reach & finish & ((Uint64)1 << i);
        const float len = way_len(from, candidates[i]) + way_len(candidates[i], to);
        if (both != 0 && (best < 0 || len < best_len)) {
            best = i;
            best_len = len;
        }
    }
    if (best >= 0) {   /* one point, clear both ways */
        *via = candidates[best];
        return true;
    }
    /* Two points: reach i, then j, then 'to'; the shortest whole way. The
     * way i to j is checked last, and only when the rest is shorter than
     * the best so far (it is the dear part). */
    for (int i = 0; i < count; i++) {
        if ((reach & ((Uint64)1 << i)) == 0) continue;
        for (int j = 0; j < count; j++) {
            if (j == i || (finish & ((Uint64)1 << j)) == 0) continue;
            const float len = way_len(from, candidates[i]) + way_len(candidates[i], candidates[j]) +
                              way_len(candidates[j], to);
            if (best >= 0 && len >= best_len) continue;
            if (!flight3_way_clear(w, candidates[i], candidates[j])) continue;
            best = i;
            best_len = len;
        }
    }
    if (best >= 0) {   /* the first of the two: from there the next look finds the second */
        *via = candidates[best];
        return false;
    }
    /* Nothing found: straight out from the nearest solid, to look again from there. */
    Vec3 out = vec3(0.0f, 1.0f, 0.0f);
    if (w->distance != NULL) (void)w->distance(w->user, from, &out);
    *via = vec3_add(from, vec3_scale(out, step_out));
    return false;
}
