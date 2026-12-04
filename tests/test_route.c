/* =============================================================================
 * tests/test_route.c: routes of waypoints, far and near (systems/route.h),
 * headless
 *
 * The geometry (segments, lengths, points on them, the nearest point); far
 * progress is exact: a loop with waits stepped tick by tick for hours lands
 * where one call for the whole time puts it, and where the time worked out
 * by hand says; a one-way route ends and stays ended; by distance, stops
 * are passed through. Near: a steered body passes every waypoint in order,
 * stays close to the path, waits at a stop and settles at the end. The
 * handovers: far to near starts at the far place, moving along the path;
 * near to far snaps onto the nearest point, a small move. RouteLod: the
 * band of hysteresis, the budget (the nearest win, a near one keeps its
 * place against a newcomer in the band, ties by index).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/route.h"

static const float DT = 1.0f / 60.0f;

static bool close_to(Vec3 a, Vec3 b, float tolerance)
{
    return vec3_length(vec3_sub(a, b)) <= tolerance;
}

/* A square of side 100 in the ground plane: (0,0,0) (100,0,0) (100,0,100) (0,0,100). */
static void make_square(Route *rt, bool loop)
{
    const Vec3 pts[4] = { { 0, 0, 0 }, { 100, 0, 0 }, { 100, 0, 100 }, { 0, 0, 100 } };
    route_init(rt, pts, 4, loop);
}

static void test_geometry(void)
{
    static Route rt;
    make_square(&rt, true);
    CHECK(route_segment_count(&rt) == 4 && rt.length == 400.0f);
    CHECK(route_next_point(&rt, 3) == 0 && route_next_point(&rt, 1) == 2);
    CHECK(close_to(route_point_on(&rt, 1, 25.0f), vec3(100, 0, 25), 1e-4f));
    CHECK(close_to(route_point_on(&rt, 3, 500.0f), vec3(0, 0, 0), 1e-4f));   /* clamped to the segment */
    CHECK(close_to(route_segment_dir(&rt, 3), vec3(0, 0, -1), 1e-6f));
    make_square(&rt, false);
    CHECK(route_segment_count(&rt) == 3 && rt.length == 300.0f);
    int seg;
    double along;
    const float d = route_nearest(&rt, vec3(60, 0, -7), &seg, &along);
    CHECK(seg == 0 && SDL_fabs(along - 60.0) < 1e-4 && SDL_fabsf(d - 7.0f) < 1e-4f);
    (void)route_nearest(&rt, vec3(107, 0, 40), &seg, &along);
    CHECK(seg == 1 && SDL_fabs(along - 40.0) < 1e-4);
    /* Too few points: no segments, and nothing breaks. */
    static Route one;
    route_init(&one, rt.points, 1, true);
    RouteFollower f;
    route_follower_start(&one, &f, 0, 0.0f);
    route_far_update(&one, &f, 10.0f, 5.0f);
    CHECK(route_segment_count(&one) == 0 && close_to(route_follower_pos(&one, &f), vec3(0, 0, 0), 0.0f));
}

/* Where a mover on the square loop (speed 10, a 2 s wait at point 1) is at
 * time t from point 0, worked out by hand. */
static Vec3 square_at(float t)
{
    const float cycle = 40.0f + 2.0f;
    t = SDL_fmodf(t, cycle);
    if (t < 10.0f) return vec3(t * 10.0f, 0, 0);
    if (t < 12.0f) return vec3(100, 0, 0);   /* waiting at point 1 */
    t -= 12.0f;
    if (t < 10.0f) return vec3(100, 0, t * 10.0f);
    t -= 10.0f;
    if (t < 10.0f) return vec3(100.0f - t * 10.0f, 0, 100);
    t -= 10.0f;
    return vec3(0, 0, 100.0f - t * 10.0f);
}

static void test_far_exact(void)
{
    static Route rt;
    make_square(&rt, true);
    route_set_wait(&rt, 1, 2.0f);
    CHECK(rt.wait_total == 2.0f);
    RouteFollower ticked, once;
    route_follower_start(&rt, &ticked, 0, 0.0f);
    route_follower_start(&rt, &once, 0, 0.0f);
    /* An hour of ticks, checked against the hand-worked place now and then. */
    const int ticks = 60 * 60 * 60;
    double t = 0.0;
    float worst = 0.0f;
    for (int i = 1; i <= ticks; i++) {
        route_far_update(&rt, &ticked, 10.0f, DT);
        t += (double)DT;
        if (i % 997 == 0) {
            const float off = vec3_length(vec3_sub(route_follower_pos(&rt, &ticked), square_at((float)SDL_fmod(t, 42.0))));
            worst = SDL_max(worst, off);
        }
    }
    CHECK(worst < 0.01f);   /* rounding only, in doubles */
    route_far_update(&rt, &once, 10.0f, (float)t);
    CHECK(close_to(route_follower_pos(&rt, &once), route_follower_pos(&rt, &ticked), 0.1f));
    CHECK(close_to(route_follower_pos(&rt, &once), square_at((float)SDL_fmod(t, 42.0)), 0.05f));

    /* The wait: 11 s in, it is at point 1, 1 s still to wait, still. */
    RouteFollower w;
    route_follower_start(&rt, &w, 0, 0.0f);
    route_far_update(&rt, &w, 10.0f, 11.0f);
    CHECK(w.segment == 1 && w.along == 0.0 && SDL_fabs(w.wait_left - 1.0) < 1e-5);
    CHECK(close_to(route_follower_vel(&rt, &w, 10.0f), vec3(0, 0, 0), 0.0f));
    route_far_update(&rt, &w, 10.0f, 1.5f);
    CHECK(w.segment == 1 && SDL_fabs(w.along - 5.0) < 1e-4 && w.wait_left == 0.0);
    CHECK(close_to(route_follower_vel(&rt, &w, 10.0f), vec3(0, 0, 10), 1e-5f));

    /* One-way: done at the end, and stays there. */
    make_square(&rt, false);
    RouteFollower o;
    route_follower_start(&rt, &o, 0, 0.0f);
    route_far_update(&rt, &o, 10.0f, 1000.0f);
    CHECK(o.done && close_to(route_follower_pos(&rt, &o), vec3(0, 0, 100), 1e-4f));
    route_far_update(&rt, &o, 10.0f, 5.0f);
    CHECK(o.done && close_to(route_follower_pos(&rt, &o), vec3(0, 0, 100), 1e-4f));

    /* By distance: waits passed through, a loop's rounds taken off. */
    make_square(&rt, true);
    route_set_wait(&rt, 1, 5.0f);
    RouteFollower d;
    route_follower_start(&rt, &d, 0, 0.0f);
    route_far_advance(&rt, &d, 4000.0f + 150.0f);
    CHECK(d.segment == 1 && SDL_fabs(d.along - 50.0) < 1e-3 && d.wait_left == 0.0);
}

/* Steering settings for the near tests. */
static RouteSteer steer_for(float speed)
{
    RouteSteer s;
    s.speed = speed;
    s.turn_rate = 6.0f;
    s.arrive_dist = 4.0f;
    s.lookahead = 12.0f;
    s.arrive_rate = 1.5f;
    s.min_speed = 3.0f;
    s.speed_ease = 3.0f;
    return s;
}

static void test_near_follows(void)
{
    static Route rt;
    make_square(&rt, true);
    const RouteSteer steer = steer_for(20.0f);
    RouteFollower f;
    route_follower_start(&rt, &f, 0, 0.0f);
    Vec3 pos, vel;
    route_to_near(&rt, &f, steer.speed, &pos, &vel);
    /* Two rounds: segments visited in order, never far from the path. */
    int changes = 0, last = f.segment;
    float worst = 0.0f;
    for (int i = 0; i < 60 * 45; i++) {
        route_near_update(&rt, &f, &steer, &pos, &vel, DT);
        if (f.segment != last) {
            CHECK(f.segment == (last + 1) % 4);
            last = f.segment;
            changes++;
        }
        int seg;
        double along;
        worst = SDL_max(worst, route_nearest(&rt, pos, &seg, &along));
        CHECK(vec3_length(vel) <= steer.speed * 1.001f);
    }
    CHECK(changes >= 7);    /* 800 units at 20 a second, less the corners cut */
    CHECK(worst < 12.0f);   /* it cuts the corners, a little */

    /* A one-way route with a stop at point 1: it waits there, then settles at the end. */
    make_square(&rt, false);
    route_set_wait(&rt, 1, 3.0f);
    route_follower_start(&rt, &f, 0, 0.0f);
    route_to_near(&rt, &f, steer.speed, &pos, &vel);
    float still_at_1 = 0.0f;
    for (int i = 0; i < 60 * 40; i++) {
        route_near_update(&rt, &f, &steer, &pos, &vel, DT);
        if (close_to(pos, vec3(100, 0, 0), 0.5f) && vec3_length(vel) < 0.5f) {
            still_at_1 += DT;
        }
    }
    CHECK(still_at_1 > 1.5f && still_at_1 < 3.5f);
    CHECK(f.done && close_to(pos, vec3(0, 0, 100), 0.01f) && vec3_length(vel) == 0.0f);
}

static void test_handover(void)
{
    static Route rt;
    make_square(&rt, true);
    const RouteSteer steer = steer_for(20.0f);
    RouteFollower f;
    route_follower_start(&rt, &f, 0, 0.0f);
    route_far_update(&rt, &f, 20.0f, 2.7f);   /* 54 along the first side */
    const Vec3 far_pos = route_follower_pos(&rt, &f);

    /* Far to near: no jump, moving along the path, and the first tick moves one tick's worth. */
    Vec3 pos, vel;
    route_to_near(&rt, &f, 20.0f, &pos, &vel);
    CHECK(close_to(pos, far_pos, 0.0f) && close_to(vel, vec3(20, 0, 0), 1e-4f));
    route_near_update(&rt, &f, &steer, &pos, &vel, DT);
    CHECK(close_to(pos, vec3_add(far_pos, vec3(20.0f * DT, 0, 0)), 1e-3f));

    /* Near for a while round the corner, then back to far: a small snap, onto the path. */
    for (int i = 0; i < 60 * 3; i++) {
        route_near_update(&rt, &f, &steer, &pos, &vel, DT);
    }
    const float snap = route_to_far(&rt, &f, pos);
    CHECK(snap < 8.0f);
    CHECK(close_to(route_follower_pos(&rt, &f), pos, snap + 1e-4f));
    CHECK(f.segment == 1);   /* round the first corner */
    const double along = f.along;
    route_far_update(&rt, &f, 20.0f, 0.5f);
    CHECK(f.segment == 1 && SDL_fabs(f.along - (along + 10.0)) < 1e-6);

    /* Off the path to one side: the snap is that distance, on its own segment. */
    route_follower_start(&rt, &f, 2, 30.0f);
    CHECK(SDL_fabsf(route_to_far(&rt, &f, vec3(70, 0, 103)) - 3.0f) < 1e-4f);
    CHECK(f.segment == 2 && SDL_fabs(f.along - 30.0) < 1e-4);
    /* A crossing far away on another segment is not where it goes. */
    route_follower_start(&rt, &f, 0, 50.0f);
    int seg;
    double along_whole;
    CHECK(route_nearest(&rt, vec3(50, 0, 95), &seg, &along_whole) < 6.0f && seg == 2);
    (void)route_to_far(&rt, &f, vec3(50, 0, 95));   /* side 2 is nearest, but not next to side 0 */
    CHECK(f.segment != 2);
}

static void test_lod(void)
{
    RouteLod lod = route_lod_make(100.0f, 150.0f, 3);
    /* Hysteresis. */
    CHECK(route_lod_wants_near(&lod, false, 99.0f) && !route_lod_wants_near(&lod, false, 120.0f));
    CHECK(route_lod_wants_near(&lod, true, 120.0f) && !route_lod_wants_near(&lod, true, 151.0f));

    /* The budget: six want near, the three nearest win. */
    float dist[8] = { 50, 10, 300, 90, 30, 60, 200, 30 };
    bool near[8] = { false };
    CHECK(route_lod_update(&lod, dist, near, 8) == 3 && lod.refused == 3);
    CHECK(near[1] && near[4] && near[7] && !near[0] && !near[3] && !near[5] && !near[2] && !near[6]);
    /* Next tick a newcomer comes a little nearer than one already near:
     * the near one keeps its place (it counts as nearer by the band). */
    dist[0] = 25.0f;
    CHECK(route_lod_update(&lod, dist, near, 8) == 3);
    CHECK(near[1] && near[4] && near[7] && !near[0]);
    /* ... but far nearer, it wins, and the farthest of the near ones gives way (a tie: the higher index). */
    dist[0] = 1.0f;
    dist[1] = 80.0f;   /* key 80 - 50 = 30, as 4 and 7: the tie goes by index */
    dist[4] = 80.0f;
    dist[7] = 80.0f;
    CHECK(route_lod_update(&lod, dist, near, 8) == 3 && lod.refused == 3);
    CHECK(near[0] && near[1] && near[4] && !near[7]);
    /* Under the budget everyone who wants near is near; out past the band, far. */
    lod.budget = 10;
    dist[1] = 149.0f;
    dist[4] = 151.0f;
    route_lod_update(&lod, dist, near, 8);
    CHECK(near[1] && !near[4] && lod.refused == 0);
    lod.budget = 0;
    CHECK(route_lod_update(&lod, dist, near, 8) == 0 && !near[0]);
}

int main(void)
{
    test_geometry();
    test_far_exact();
    test_near_follows();
    test_handover();
    test_lod();
    return test_finish();
}
