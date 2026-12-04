/* =============================================================================
 * systems/route.h: routes of waypoints, followed cheaply far away and
 * steered close by (traffic, patrols, convoys, buses round a town)
 *
 * A Route is a fixed array of waypoints (Vec3), either a LOOP (the last
 * point leads back to the first) or ONE-WAY (it ends at the last point),
 * with an optional wait at each point (a stop, a dock). A RouteFollower is
 * where one mover is along a route: the segment it is on, how far along it,
 * and the seconds it still waits.
 *
 * NEAR AND FAR. A world with many movers cannot steer them all, and need
 * not: one nobody is near is moved EXACTLY along the polyline by time
 * (route_far_update: no steering, no physics, a pure function of the
 * distance and the waits, so the same time gives the same place however it
 * is cut into ticks). One near the player is FLOWN (route_near_update): a
 * body with a place and a velocity turns at a limited rate towards the next
 * waypoint (render3d/math3d.h's vec3_steer_set_speed), cuts corners the way
 * a real craft would and slows to a stop where the route stops. The two
 * hand over without a jump: route_to_near starts the body at the far
 * place, heading along the path; route_to_far puts the follower at the
 * nearest point of the route around where it was. RouteLod decides which
 * movers are near: by distance with a band of hysteresis (so a mover on the
 * edge does not flip every tick) and a budget of near movers per tick (the
 * nearest win).
 *
 * The pattern, every tick, for each mover:
 *     wants near?  (route_lod_update over all of them, after the distances)
 *     far -> near: route_to_near(route, &f, speed, &pos, &vel)
 *     near -> far: route_to_far(route, &f, pos)
 *     near: route_near_update(route, &f, &steer, &pos, &vel, dt)
 *     far:  route_far_update(route, &f, speed, dt); pos = route_follower_pos(route, &f)
 *
 * Ownership: every struct here is plain data, fixed in size (no pointer, no
 * allocation): keep Routes in a table or the World, a RouteFollower in each
 * mover. The functions borrow what they are handed for the call only. Pure:
 * no clock, no randomness, no drawing, so the World's tests run them
 * headless. Part: core (it needs only the Vec3 maths, so a 2D game can use
 * it with y = 0).
 *
 * Units are the game's own (metres, km, pixels); seconds of game time.
 * Floats: a game with places far from its origin keeps its routes local to
 * a frame (a planet, a sector) and adds the frame's place when drawing.
 *
 * Example (as the removed ROUTES lab did it):
 *     route_lod_update(&s->lod, dist, near, LAB_ROUTES_MOVERS);
 *     ...   // then, for each mover, near: this tick's mode
 *     if (near && !m->near) {
 *         route_to_near(rt, &m->follow, m->speed, &m->pos, &m->vel);
 *     } else if (!near && m->near) {
 *         s->max_snap = SDL_max(s->max_snap, route_to_far(rt, &m->follow, m->pos));
 *     }
 *     m->near = near ? 1 : 0;
 *     if (m->near) {
 *         RouteSteer steer = STEER;
 *         steer.speed = m->speed;
 *         route_near_update(rt, &m->follow, &steer, &m->pos, &m->vel, dt);
 *     } else {
 *         route_far_update(rt, &m->follow, m->speed, dt);
 *         m->pos = route_follower_pos(rt, &m->follow);
 *         m->vel = route_follower_vel(rt, &m->follow, m->speed);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* The most waypoints a route has (the arrays' size). */
enum { ROUTE_MAX_POINTS = 32 };

/* A path through waypoints. Fill it with route_init (and route_set_wait):
 * the segment lengths are worked out there, once. Segment i runs from
 * points[i] to points[i + 1] (for a loop, the last one back to points[0]). */
typedef struct Route {
    Vec3  points[ROUTE_MAX_POINTS];
    float wait[ROUTE_MAX_POINTS];      /* seconds a mover stops at each point (0: passes through) */
    float seg_len[ROUTE_MAX_POINTS];   /* the length of segment i (route_init) */
    float length;                      /* the sum of seg_len: once round a loop, end to end one-way */
    float wait_total;                  /* the sum of the waits a mover makes once round a loop */
    int   count;                       /* waypoints in use, 0..ROUTE_MAX_POINTS */
    int   loop;                        /* 1: a loop; 0: one-way (an int, not a bool: no padding before the end) */
} Route;

/* Where one mover is along its route. Fill it with route_follower_start. */
/* 'along' and 'wait_left' are doubles on purpose: a far mover adds a tick's
 * distance to 'along' every tick, and in floats the rounding of each sum
 * (a few millionths of a unit at 100) adds up to a visible lag after an
 * hour; in doubles it is a billion times smaller. */
typedef struct RouteFollower {
    double along;       /* how far along its segment, 0..seg_len */
    double wait_left;   /* seconds it still waits at the segment's start point (0: moving) */
    int    segment;     /* the segment it is on */
    int    done;        /* 1: a one-way route's end reached (an int: no padding) */
} RouteFollower;

/* How a NEAR mover is flown (route_near_update). */
typedef struct RouteSteer {
    float speed;         /* the cruise speed, units a second */
    float turn_rate;     /* how fast it turns: a share rate x dt of the way a tick (vec3_turn_towards) */
    float arrive_dist;   /* within this of a waypoint it counts as passed */
    float lookahead;     /* it steers for the point this far ahead along the route (0: the next waypoint itself) */
    float arrive_rate;   /* towards a stop the wanted speed is distance x this (it eases in) */
    float min_speed;     /* ... but never below this while moving on, so it does arrive */
    float speed_ease;    /* a share of the way to the wanted speed each second (1/s) */
} RouteSteer;

/* Which movers are flown near (route_lod_update). */
typedef struct RouteLod {
    float near_dist;     /* closer than this: becomes near */
    float far_dist;      /* further than this: becomes far again (>= near_dist; between them nothing changes) */
    int   budget;        /* at most this many near at once (each tick); the nearest win */
    int   near_count;    /* after an update: how many are near */
    int   refused;       /* after an update: how many wanted near but were over the budget */
} RouteLod;

/* Fills 'rt' with 'count' points copied from 'points' (clamped to 0..
 * ROUTE_MAX_POINTS), no waits, a loop if 'loop', and works out the
 * segment lengths. */
void route_init(Route *rt, const Vec3 *points, int count, bool loop);

/* A mover stops 'seconds' at waypoint 'index' (ignored out of range). On
 * purpose: a one-way route's last point needs no wait (the mover is done
 * there), and its first counts only for a follower started there. */
void route_set_wait(Route *rt, int index, float seconds);

/* How many segments it has: count for a loop, count - 1 one-way (0 if
 * fewer than two points). */
int route_segment_count(const Route *rt);

/* The waypoint at the end of segment 'segment' (wrapping round a loop). */
int route_next_point(const Route *rt, int segment);

/* The point 'along' units along segment 'segment' (clamped to it). */
Vec3 route_point_on(const Route *rt, int segment, float along);

/* The direction of segment 'segment', length 1 (+z for a segment of no
 * length). */
Vec3 route_segment_dir(const Route *rt, int segment);

/* Puts 'f' at the start of segment 'segment', 'along' units in (clamped),
 * waiting there for the point's wait if 'along' is 0. */
void route_follower_start(const Route *rt, RouteFollower *f, int segment, float along);

/* Where the follower is: a point on the route. */
Vec3 route_follower_pos(const Route *rt, const RouteFollower *f);

/* Its velocity on the route at 'speed': along its segment, zero while it
 * waits or is done. */
Vec3 route_follower_vel(const Route *rt, const RouteFollower *f, float speed);

/* FAR: moves the follower 'dt' seconds along the route at 'speed', exactly:
 * through as many segments and waits as the time covers (a loop's whole
 * rounds are taken off first, so a long time costs no more than a short
 * one). Stops at a one-way route's end (done). */
void route_far_update(const Route *rt, RouteFollower *f, float speed, float dt);

/* FAR, by distance: moves 'dist' units along, ignoring waits (a stop
 * reached is passed through). For a game that moves its far movers by a
 * distance of its own. */
void route_far_advance(const Route *rt, RouteFollower *f, float dist);

/* NEAR: one tick of a flown body (place 'pos', velocity 'vel', both
 * changed) following the route: it steers at steer->speed, turning at
 * steer->turn_rate, for the point steer->lookahead further along the
 * route (round corners, so it cuts each one a little on the inside and
 * stays near the line); it passes a waypoint within arrive_dist, beyond
 * it, or nearer the next segment; towards a stop (a wait, or a one-way end)
 * it slows, settles on the point, waits there, then goes on. The follower's segment
 * and 'along' (the body's place projected on the segment) are kept up, so
 * a hand back to far finds it. */
void route_near_update(const Route *rt, RouteFollower *f, const RouteSteer *steer, Vec3 *pos, Vec3 *vel, float dt);

/* Far to near: the body starts where the follower is ('pos'), moving along
 * the path at 'speed' ('vel'; zero while it waits or is done). No jump. */
void route_to_near(const Route *rt, const RouteFollower *f, float speed, Vec3 *pos, Vec3 *vel);

/* Near to far: the follower is put at the point of the route nearest to
 * 'pos', looked for on its own segment and the one before and after (not
 * the whole route: a crossing segment far along it is not where the mover
 * is). Returns how far that point is from 'pos': the distance the mover
 * moves at the handover, small when the steering keeps it on the path, and
 * on purpose taken at the far edge of the near band, where it is not seen. */
float route_to_far(const Route *rt, RouteFollower *f, Vec3 pos);

/* The nearest point of the whole route to 'pos': its segment and 'along'
 * through the pointers, and the distance as the result. */
float route_nearest(const Route *rt, Vec3 pos, int *segment, double *along);

/* A RouteLod with these distances and budget (near_count and refused 0). */
RouteLod route_lod_make(float near_dist, float far_dist, int budget);

/* Hysteresis for one mover: near if closer than near_dist, far if further
 * than far_dist, as it was ('was_near') in between. */
bool route_lod_wants_near(const RouteLod *lod, bool was_near, float dist);

/* Decides which of 'count' movers are near this tick. 'dist[i]' is mover
 * i's distance from the viewer; 'near[i]' is in: last tick's, out: this
 * tick's. Each wants near by route_lod_wants_near; if more want it than
 * the budget, the nearest win, a mover already near counted as nearer by
 * the band (far_dist - near_dist), so two at the edge do not swap every
 * tick; ties go to the lower index. Fills lod->near_count and lod->refused
 * and returns near_count. No allocation: a selection over the array,
 * count x budget steps. */
int route_lod_update(RouteLod *lod, const float *dist, bool *near, int count);
