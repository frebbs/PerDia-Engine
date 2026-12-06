/* =============================================================================
 * systems/traffic_internal.h: what the traffic's files share, and no one else
 *
 * traffic.c         the description, traffic_init (the roads, junctions,
 *                   lanes, doors and gates copied from the plan), the step's
 *                   clock, the lanes' geometry, the poses and the route
 *                   search (Dijkstra over the junctions);
 * traffic_cars.c    the vehicles: lanes, following, junctions, parking,
 *                   the gates and the demand;
 * traffic_people.c  the people: their routines, their walks.
 * Everything here works on the caller's Traffic (borrowed for the call).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "systems/traffic.h"

/* An "infinite" position: a lane with no vehicle in it has its tail there. */
#define TR_FAR 1.0e9f

/* One end of a route search: a junction, the cost of reaching it from the
 * agent (a source) or of going on from it to the destination (a target),
 * and the lane step walked or driven between (-1: none). */
typedef struct TrafficEnd {
    int   junction;
    float cost;
    int   step;   /* road * 2 + dir */
} TrafficEnd;

/* A lane step's road and direction, and the junctions it starts and ends at. */
static inline int tr_step_road(int step) { return step >> 1; }
static inline int tr_step_dir(int step) { return step & 1; }
static inline int tr_step(int road, int dir) { return road * 2 + dir; }
static inline int tr_step_start(const Traffic *t, int step)
{
    const TrafficRoad *r = &t->roads[step >> 1];
    return (step & 1) == 0 ? r->a : r->b;
}
static inline int tr_step_end(const Traffic *t, int step)
{
    const TrafficRoad *r = &t->roads[step >> 1];
    return (step & 1) == 0 ? r->b : r->a;
}

/* True when a vehicle is crossing junction j (people wait at its crossings). */
static inline bool tr_junction_busy(const Traffic *t, int j)
{
    return t->holder[j][0] >= 0;
}

/* A number in 0..1 from a seed, a salt and a count: the same every call. */
float tr_hash01(Uint32 seed, int salt, int k);

/* The lanes' geometry (traffic.c). The lane's length; the point 's' along
 * its middle line (out: its way); the point of the lane where it starts (s
 * = 0) and ends (its length). */
float tr_lane_len(const Traffic *t, int road);
Vec2  tr_lane_at(const Traffic *t, int step, float s, Vec2 *dir);

/* The curve through a junction from the end of lane 'from' to the start of
 * lane 'to' (a quadratic Bezier: out 'p0', control 'c', 'p1'); returns its
 * length, metres. */
float tr_turn(const Traffic *t, int from, int to, Vec2 *p0, Vec2 *c, Vec2 *p1);

/* A point of a quadratic Bezier at 'u' (0..1), and its way (out: 'dir', length 1). */
Vec2 tr_bezier(Vec2 p0, Vec2 c, Vec2 p1, float u, Vec2 *dir);

/* The pavement line of 'road' on 'side' (0: left going a to b) at 'along'
 * metres from a, 'lane' of the way across the pavement; and the pavement's
 * corner at junction 'j' (one of the road's ends). */
Vec2 tr_pavement_at(const Traffic *t, int road, int side, float along, float lane);
Vec2 tr_corner(const Traffic *t, int road, int side, int j, float lane);

/* THE ROUTE SEARCH: the cheapest way (by time for vehicles, by length for
 * people) from one of 'src' to one of 'dst', each with its cost. Writes the
 * steps into 'out' (room 'max'): the source's step (if any), the roads
 * between, the target's step (if any). Returns how many were written, or
 * -1: no way. '*more' (out) is true when the way had more steps than 'max'
 * (the first 'max' are written). 'cars': only the roads vehicles use; the
 * first road out of a source may not be 'ban' (-1: none: a U-turn). */
int tr_search(Traffic *t, const TrafficEnd *src, int src_count, const TrafficEnd *dst, int dst_count, bool cars, int ban, Sint16 *out,
              int max, bool *more);

/* The vehicles (traffic_cars.c): placed at the start; one step. */
void tr_vehicles_init(Traffic *t);
void tr_vehicles_step(Traffic *t, float dt, Vec2 eye);

/* The people (traffic_people.c): placed at the start; one step. */
void tr_people_init(Traffic *t);
void tr_people_step(Traffic *t, float dt, Vec2 eye);
