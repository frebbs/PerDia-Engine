/* =============================================================================
 * systems/route.c: routes of waypoints, far and near (see route.h)
 *
 * Three pieces: the Route's geometry (segments, points on them, the nearest
 * point), the two ways to move along it (far: exact by time; near: a body
 * steered), and RouteLod, which picks the near movers. Nothing here keeps
 * state of its own: every function works on the structs it is handed.
 * ============================================================================= */

#include "systems/route.h"

#include <SDL3/SDL_stdinc.h>

/* ---- the geometry --------------------------------------------------------- */

void route_init(Route *rt, const Vec3 *points, int count, bool loop)
{
    /* Zeroed whole first: the unused points and waits are 0, and the bytes
     * are the same every run (a test may compare two Worlds byte for byte). */
    SDL_memset(rt, 0, sizeof *rt);
    rt->count = SDL_clamp(count, 0, (int)ROUTE_MAX_POINTS);
    rt->loop = loop ? 1 : 0;
    for (int i = 0; i < rt->count; i++) {
        rt->points[i] = points[i];
    }
    const int segs = route_segment_count(rt);
    for (int i = 0; i < segs; i++) {
        rt->seg_len[i] = vec3_length(vec3_sub(rt->points[route_next_point(rt, i)], rt->points[i]));
        rt->length += rt->seg_len[i];
    }
}

void route_set_wait(Route *rt, int index, float seconds)
{
    if (index < 0 || index >= rt->count) {
        return;
    }
    rt->wait[index] = SDL_max(0.0f, seconds);
    rt->wait_total = 0.0f;
    for (int i = 0; i < rt->count; i++) {
        rt->wait_total += rt->wait[i];
    }
}

int route_segment_count(const Route *rt)
{
    if (rt->count < 2) {
        return 0;
    }
    return rt->loop ? rt->count : rt->count - 1;
}

int route_next_point(const Route *rt, int segment)
{
    const int next = segment + 1;
    return next >= rt->count ? 0 : next;
}

Vec3 route_segment_dir(const Route *rt, int segment)
{
    if (route_segment_count(rt) == 0) {
        return vec3(0.0f, 0.0f, 1.0f);
    }
    const Vec3 d = vec3_sub(rt->points[route_next_point(rt, segment)], rt->points[segment]);
    return vec3_normalise(d, vec3(0.0f, 0.0f, 1.0f));
}

Vec3 route_point_on(const Route *rt, int segment, float along)
{
    if (rt->count == 0) {
        return vec3(0.0f, 0.0f, 0.0f);
    }
    if (route_segment_count(rt) == 0) {
        return rt->points[0];
    }
    const float len = rt->seg_len[segment];
    const Vec3 a = rt->points[segment];
    if (len <= 0.0f) {
        return a;
    }
    const float share = SDL_clamp(along / len, 0.0f, 1.0f);
    return vec3_lerp(a, rt->points[route_next_point(rt, segment)], share);
}

/* The point of segment 'segment' nearest to 'pos': its 'along' through the
 * pointer, the squared distance as the result (squared: no square root to
 * compare two). */
static float nearest_on_segment(const Route *rt, int segment, Vec3 pos, double *along)
{
    const float len = rt->seg_len[segment];
    float a = 0.0f;
    if (len > 0.0f) {
        a = SDL_clamp(vec3_dot(vec3_sub(pos, rt->points[segment]), route_segment_dir(rt, segment)), 0.0f, len);
    }
    *along = (double)a;
    const Vec3 d = vec3_sub(pos, route_point_on(rt, segment, a));
    return vec3_dot(d, d);
}

float route_nearest(const Route *rt, Vec3 pos, int *segment, double *along)
{
    const int segs = route_segment_count(rt);
    *segment = 0;
    *along = 0.0;
    if (segs == 0) {
        return rt->count > 0 ? vec3_length(vec3_sub(pos, rt->points[0])) : 0.0f;
    }
    float best = -1.0f;
    for (int i = 0; i < segs; i++) {
        double a;
        const float d2 = nearest_on_segment(rt, i, pos, &a);
        if (best < 0.0f || d2 < best) {
            best = d2;
            *segment = i;
            *along = (double)a;
        }
    }
    return SDL_sqrtf(best);
}

/* ---- the follower --------------------------------------------------------- */

void route_follower_start(const Route *rt, RouteFollower *f, int segment, float along)
{
    const int segs = route_segment_count(rt);
    f->segment = segs > 0 ? SDL_clamp(segment, 0, segs - 1) : 0;
    f->along = segs > 0 ? (double)SDL_clamp(along, 0.0f, rt->seg_len[f->segment]) : 0.0;
    f->wait_left = (segs > 0 && f->along <= 0.0) ? (double)rt->wait[f->segment] : 0.0;
    f->done = 0;
}

Vec3 route_follower_pos(const Route *rt, const RouteFollower *f)
{
    return route_point_on(rt, f->segment, (float)f->along);
}

Vec3 route_follower_vel(const Route *rt, const RouteFollower *f, float speed)
{
    if (f->done || f->wait_left > 0.0 || route_segment_count(rt) == 0) {
        return vec3(0.0f, 0.0f, 0.0f);
    }
    return vec3_scale(route_segment_dir(rt, f->segment), speed);
}

/* The follower reaches the end of its segment: on to the next one (with the
 * wait of the point it reached), or done at a one-way route's last point. */
static void reach_next_point(const Route *rt, RouteFollower *f)
{
    const int next = route_next_point(rt, f->segment);
    if (!rt->loop && next == rt->count - 1) {
        f->along = (double)rt->seg_len[f->segment];
        f->done = 1;
        return;
    }
    f->segment = next;
    f->along = 0.0;
    f->wait_left = (double)rt->wait[next];
}

/* Enough steps for any time shorter than one round (each segment and each
 * wait once, and a little more); a guard against a bad route, never met. */
enum { FAR_STEPS = 2 * ROUTE_MAX_POINTS + 4 };

void route_far_update(const Route *rt, RouteFollower *f, float speed, float dt)
{
    if (route_segment_count(rt) == 0 || f->done || dt <= 0.0f) {
        return;
    }
    /* In doubles (route.h, RouteFollower): the time left and the distances. */
    double left = (double)dt;
    const double v = (double)speed;
    /* A loop repeats every 'cycle' seconds: whole rounds change nothing, so
     * take them off (a long jump in time costs one round at most). */
    if (rt->loop && speed > 0.0f) {
        const double cycle = (double)rt->length / v + (double)rt->wait_total;
        if (cycle > 0.0 && left > cycle) {
            left = SDL_fmod(left, cycle);
        }
    }
    for (int step = 0; step < FAR_STEPS && left > 0.0 && !f->done; step++) {
        if (f->wait_left > 0.0) {
            const double use = SDL_min(f->wait_left, left);
            f->wait_left -= use;
            left -= use;
            continue;
        }
        if (speed <= 0.0f) {
            return;
        }
        const double rest = (double)rt->seg_len[f->segment] - f->along;
        const double need = rest / v;   /* seconds to the segment's end */
        if (need > left) {
            f->along += v * left;
            return;
        }
        left -= need;
        reach_next_point(rt, f);
    }
}

void route_far_advance(const Route *rt, RouteFollower *f, float dist)
{
    if (route_segment_count(rt) == 0 || f->done || dist <= 0.0f) {
        return;
    }
    double left = (double)dist;
    if (rt->loop && rt->length > 0.0f && left > (double)rt->length) {
        left = SDL_fmod(left, (double)rt->length);
    }
    f->wait_left = 0.0;
    for (int step = 0; step < FAR_STEPS && left > 0.0 && !f->done; step++) {
        const double rest = (double)rt->seg_len[f->segment] - f->along;
        if (rest > left) {
            f->along += left;
            return;
        }
        left -= rest;
        reach_next_point(rt, f);
        f->wait_left = 0.0;   /* by distance, stops are passed through */
    }
}

/* ---- near: a steered body --------------------------------------------------- */

/* True if waypoint 'point' is a stop: it has a wait, or it is a one-way
 * route's end. */
static bool is_stop(const Route *rt, int point)
{
    return rt->wait[point] > 0.0f || (!rt->loop && point == rt->count - 1);
}

/* Has the body passed the end of its segment? Within arrive_dist of the
 * point; or carried beyond it along the segment (so a body that cannot turn
 * tight enough never circles a point it missed); or, at a point it passes
 * through, nearer the next segment than its own (it cut the corner). */
static bool passed_point(const Route *rt, const RouteFollower *f, const RouteSteer *steer, Vec3 pos)
{
    const int end = route_next_point(rt, f->segment);
    if (vec3_length(vec3_sub(rt->points[end], pos)) <= steer->arrive_dist) {
        return true;
    }
    const float along = vec3_dot(vec3_sub(pos, rt->points[f->segment]), route_segment_dir(rt, f->segment));
    if (along >= rt->seg_len[f->segment]) {
        return true;
    }
    if (is_stop(rt, end)) {
        return false;
    }
    double unused;
    return nearest_on_segment(rt, end, pos, &unused) < nearest_on_segment(rt, f->segment, pos, &unused);
}

/* The point the body steers for: 'ahead' units further along the route
 * than the follower (into the segments after, round corners), but never
 * past the next stop. Steering for a point that runs ahead on the path,
 * not for the waypoint, keeps the body on the line and cuts each corner
 * on its inside. Its distance along the route to that next stop, up to
 * 'reach' (further: 'reach'), goes out through 'to_stop'. */
static Vec3 look_ahead(const Route *rt, const RouteFollower *f, float ahead, float reach, float *to_stop)
{
    int seg = f->segment;
    double a = ahead > 0.0f ? f->along + (double)ahead : (double)rt->seg_len[seg];
    double before = -f->along;   /* the route's length from the follower to the start of 'seg' */
    Vec3 carrot = rt->points[route_next_point(rt, seg)];
    bool found = false;
    *to_stop = reach;
    for (int k = 0; k < rt->count; k++) {
        const int end = route_next_point(rt, seg);
        const double len = (double)rt->seg_len[seg];
        if (!found && a <= len) {
            carrot = route_point_on(rt, seg, (float)a);
            found = true;
        }
        if (is_stop(rt, end)) {
            if (!found) {
                carrot = rt->points[end];
            }
            *to_stop = (float)SDL_min((double)reach, before + len);
            return carrot;
        }
        if (found && before + len >= (double)reach) {
            return carrot;
        }
        a -= len;
        before += len;
        seg = end;
    }
    return carrot;   /* a loop with no stop, shorter than 'ahead' or 'reach' */
}

void route_near_update(const Route *rt, RouteFollower *f, const RouteSteer *steer, Vec3 *pos, Vec3 *vel, float dt)
{
    if (route_segment_count(rt) == 0 || dt <= 0.0f) {
        return;
    }
    if (!f->done && f->wait_left <= 0.0 && passed_point(rt, f, steer, *pos)) {
        reach_next_point(rt, f);
    }
    /* Holding: waiting at a stop, or done; it settles onto the point. */
    const bool holding = f->done || f->wait_left > 0.0;
    if (f->wait_left > 0.0) {
        f->wait_left = SDL_max(0.0, f->wait_left - (double)dt);
    }
    Vec3 target;
    float want;   /* the wanted speed */
    if (holding) {
        target = f->done ? rt->points[route_next_point(rt, f->segment)] : rt->points[f->segment];
        want = SDL_min(steer->speed, vec3_length(vec3_sub(target, *pos)) * steer->arrive_rate);
    } else {
        /* Cruise; within speed / arrive_rate of a stop, easing in (never
         * below min_speed, so it gets there). */
        const float reach = steer->arrive_rate > 0.0f ? steer->speed / steer->arrive_rate : 0.0f;
        float to_stop;
        target = look_ahead(rt, f, steer->lookahead, reach, &to_stop);
        want = to_stop < reach ? SDL_min(steer->speed, SDL_max(steer->min_speed, to_stop * steer->arrive_rate)) : steer->speed;
    }
    const Vec3 to = vec3_sub(target, *pos);
    const float dist = vec3_length(to);
    const float now = vec3_length(*vel);
    const float speed = now + (want - now) * SDL_min(1.0f, steer->speed_ease * dt);

    if (holding && speed * dt >= dist) {   /* settled: on the point, still */
        *pos = target;
        *vel = vec3(0.0f, 0.0f, 0.0f);
    } else {
        *vel = vec3_steer_set_speed(*vel, to, steer->turn_rate, dt, speed, route_segment_dir(rt, f->segment));
        *pos = vec3_add(*pos, vec3_scale(*vel, dt));
    }
    if (!f->done) {   /* keep 'along' up: the body's place projected on its segment */
        (void)nearest_on_segment(rt, f->segment, *pos, &f->along);
    }
}

/* ---- the handovers ---------------------------------------------------------- */

void route_to_near(const Route *rt, const RouteFollower *f, float speed, Vec3 *pos, Vec3 *vel)
{
    *pos = route_follower_pos(rt, f);
    *vel = route_follower_vel(rt, f, speed);
}

float route_to_far(const Route *rt, RouteFollower *f, Vec3 pos)
{
    const int segs = route_segment_count(rt);
    if (segs == 0) {
        return route_nearest(rt, pos, &f->segment, &f->along);
    }
    /* Its own segment first: another wins only if strictly nearer (a body
     * just past a point is as near the end of the last segment as the start
     * of this one). */
    double along;
    float best = nearest_on_segment(rt, f->segment, pos, &along);
    int best_seg = f->segment;
    double best_along = along;
    const int others[2] = { f->segment - 1, f->segment + 1 };
    for (int k = 0; k < 2; k++) {
        int s = others[k];
        if (rt->loop) {
            s = (s + segs) % segs;
        }
        if (s < 0 || s >= segs || s == f->segment || f->done) {
            continue;
        }
        const float d2 = nearest_on_segment(rt, s, pos, &along);
        if (d2 < best) {
            best = d2;
            best_seg = s;
            best_along = along;
        }
    }
    if (best_seg != f->segment) {
        f->wait_left = 0.0;   /* it had left (or not yet reached) the point it waited at */
    }
    f->segment = best_seg;
    f->along = best_along;
    return SDL_sqrtf(best);
}

/* ---- which movers are near ---------------------------------------------- */

RouteLod route_lod_make(float near_dist, float far_dist, int budget)
{
    RouteLod lod;
    SDL_memset(&lod, 0, sizeof lod);
    lod.near_dist = near_dist;
    lod.far_dist = SDL_max(near_dist, far_dist);
    lod.budget = SDL_max(0, budget);
    return lod;
}

bool route_lod_wants_near(const RouteLod *lod, bool was_near, float dist)
{
    return was_near ? dist <= lod->far_dist : dist < lod->near_dist;
}

/* The ranking key of a mover that wants near: its distance, less the band
 * if it is near already (it keeps its place against a newcomer). */
static float lod_key(const RouteLod *lod, bool was_near, float dist)
{
    return was_near ? dist - (lod->far_dist - lod->near_dist) : dist;
}

/* True if (ka, ia) comes before (kb, ib): by key, then by index. */
static bool before(float ka, int ia, float kb, int ib)
{
    return ka < kb || (ka == kb && ia < ib);
}

int route_lod_update(RouteLod *lod, const float *dist, bool *near, int count)
{
    int wanting = 0;
    for (int i = 0; i < count; i++) {
        wanting += route_lod_wants_near(lod, near[i], dist[i]) ? 1 : 0;
    }
    const int take = SDL_min(wanting, lod->budget);
    /* Over the budget: find the take-th mover in the ranking, one pass per
     * place (each finds the first after the one before). 'near' is only read
     * here, so every mover's last-tick mode is still known. */
    float last_key = 0.0f;
    int last_index = -1;
    if (take < wanting) {
        for (int n = 0; n < take; n++) {
            float best_key = 0.0f;
            int best = -1;
            for (int i = 0; i < count; i++) {
                if (!route_lod_wants_near(lod, near[i], dist[i])) {
                    continue;
                }
                const float k = lod_key(lod, near[i], dist[i]);
                if (last_index >= 0 && !before(last_key, last_index, k, i)) {
                    continue;   /* already counted */
                }
                if (best < 0 || before(k, i, best_key, best)) {
                    best_key = k;
                    best = i;
                }
            }
            last_key = best_key;
            last_index = best;
        }
    }
    /* Now write: near if it wants it and ranks within the budget. */
    for (int i = 0; i < count; i++) {
        bool on = route_lod_wants_near(lod, near[i], dist[i]);
        if (on && take < wanting) {
            on = last_index >= 0 && !before(last_key, last_index, lod_key(lod, near[i], dist[i]), i);
        }
        near[i] = on;
    }
    lod->near_count = take;
    lod->refused = wanting - take;
    return take;
}
