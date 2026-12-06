/* =============================================================================
 * systems/traffic.c: the streets made from a plan, the clock, the lanes'
 * geometry, the poses and the route search (see systems/traffic.h)
 *
 * traffic_init copies what the traffic needs from the plan into its own
 * arrays (so the plan is only read during the call): each road's ends,
 * way, length, limit and give-way rank; each junction's roads (a counting
 * sort by junction, so the order is the same every run), how far from its
 * middle the lanes stop (wide junctions further) and where the pavements'
 * corners are; each lot's door and where its front meets its road; the
 * lists of homes, workplaces and shops; and the GATES, the ends of the main
 * roads at the town's edge. Then traffic_cars.c and traffic_people.c fill
 * the pools.
 *
 * THE ROUTE SEARCH is Dijkstra's (by time for vehicles: each road's length
 * at its limit, and a little more for each vehicle in its lane at the last
 * step, so routes spread round the queues): the cheapest junction first, out of a
 * binary heap of (cost, junction) pairs held in the Traffic (a junction may
 * be pushed more than once; a stale pair is skipped when it comes out).
 * 'seen' marks the junctions this search has touched, so nothing is
 * cleared between searches.
 * ============================================================================= */

#include "systems/traffic_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"

/* Each road kind's speed limit (metres a second: 30, 20, 20, 15 and 25 mph)
 * and give-way rank; a footpath takes no vehicles. */
static const float KIND_LIMIT[CITYPLAN_ROAD_KIND_COUNT] = { 13.4f, 9.0f, 9.0f, 6.7f, 11.2f, 0.0f };
static const int KIND_RANK[CITYPLAN_ROAD_KIND_COUNT] = { 3, 2, 1, 0, 2, 0 };

/* The bodies' sizes, metres (TrafficVehicleKind order). */
static const float BODY_LENGTH[TRAFFIC_VEHICLE_KIND_COUNT] = { 3.9f, 4.6f, 4.7f, 5.3f, 10.6f, 9.5f };
static const float BODY_WIDTH[TRAFFIC_VEHICLE_KIND_COUNT] = { 1.72f, 1.8f, 1.8f, 2.0f, 2.5f, 2.5f };
static const char *const BODY_NAME[TRAFFIC_VEHICLE_KIND_COUNT] = { "HATCH", "SALOON", "ESTATE", "VAN", "BUS", "LORRY" };

static const float LANE_MIN = 2.0f;        /* a lane is never trimmed shorter than this, where the road allows */
static const float WALK_SPEED = 1.35f;     /* a person's pace on a footpath's cost, metres a second */
static const float GATE_SHARE = 0.55f;     /* a gate is at least this share of the town's radius out */
static const float QUEUE_COST = 2.0f;      /* seconds a route search counts for each vehicle in a lane */

TrafficDesc traffic_desc_default(Uint64 seed)
{
    TrafficDesc d = {
        .seed = seed,
        .drive = TRAFFIC_DRIVE_RIGHT,
        .vehicles = 600,
        .parked = 300,
        .people = 3000,
        .time_of_day = 8.0f * 3600.0f,
        .time_scale = 1.0f,
        .full_radius = 400.0f,
        .searches = 24,
        .spawn_rate = 6.0f,
    };
    /* Quiet nights, the morning's rush at 8, a busy day, the evening's rush at 17. */
    static const float CURVE[TRAFFIC_HOURS] = { 0.08f, 0.05f, 0.04f, 0.04f, 0.05f, 0.12f, 0.35f, 0.8f, 1.0f, 0.75f, 0.55f, 0.55f,
                                                0.6f,  0.58f, 0.55f, 0.65f, 0.85f, 1.0f, 0.8f, 0.55f, 0.4f, 0.3f, 0.2f, 0.12f };
    SDL_memcpy(d.demand, CURVE, sizeof CURVE);   /* sizeof an array: all its bytes */
    return d;
}

float traffic_demand_at(const float demand[TRAFFIC_HOURS], float day_time)
{
    float h = SDL_fmodf(day_time, TRAFFIC_DAY) / 3600.0f;
    if (h < 0.0f) h += (float)TRAFFIC_HOURS;
    const int i = SDL_clamp((int)h, 0, TRAFFIC_HOURS - 1);
    const float f = h - (float)i;
    return demand[i] + (demand[(i + 1) % TRAFFIC_HOURS] - demand[i]) * f;
}

float traffic_vehicle_length(TrafficVehicleKind kind)
{
    return kind >= 0 && kind < TRAFFIC_VEHICLE_KIND_COUNT ? BODY_LENGTH[kind] : 4.5f;
}

float traffic_vehicle_width(TrafficVehicleKind kind)
{
    return kind >= 0 && kind < TRAFFIC_VEHICLE_KIND_COUNT ? BODY_WIDTH[kind] : 1.8f;
}

const char *traffic_vehicle_kind_name(TrafficVehicleKind kind)
{
    return kind >= 0 && kind < TRAFFIC_VEHICLE_KIND_COUNT ? BODY_NAME[kind] : "?";
}

float tr_hash01(Uint32 seed, int salt, int k)
{
    return hash_01(seed ^ ((Uint32)salt * 0x9E3779B9u), (Uint32)k * 0x85EBCA6Bu + (Uint32)salt);
}

/* ---- The lanes' geometry ---------------------------------------------------------- */

float tr_lane_len(const Traffic *t, int road)
{
    const TrafficRoad *r = &t->roads[road];
    return SDL_max(r->lane_to - r->lane_from, 0.0f);
}

/* How far a lane's middle is from the road's centre line: a quarter of the
 * carriageway (a little less on the narrow streets, where cars keep in). */
static float lane_offset(const TrafficRoad *r)
{
    return r->width * (r->kind == CITYPLAN_ROAD_RESIDENTIAL || r->kind == CITYPLAN_ROAD_LANE ? 0.2f : 0.25f);
}

Vec2 tr_lane_at(const Traffic *t, int step, float s, Vec2 *dir)
{
    const TrafficRoad *r = &t->roads[tr_step_road(step)];
    const bool back = tr_step_dir(step) == 1;
    const Vec2 way = back ? vec2_scale(r->dir, -1.0f) : r->dir;
    const float along = back ? r->lane_to - s : r->lane_from + s;
    const Vec2 right = vec2(way.y, -way.x);   /* the right of the way (x east, y north) */
    const float off = lane_offset(r) * (t->desc.drive == TRAFFIC_DRIVE_LEFT ? -1.0f : 1.0f);
    if (dir != NULL) *dir = way;
    return vec2_add(vec2_add(r->start, vec2_scale(r->dir, along)), vec2_scale(right, off));
}

Vec2 tr_bezier(Vec2 p0, Vec2 c, Vec2 p1, float u, Vec2 *dir)
{
    u = SDL_clamp(u, 0.0f, 1.0f);
    const float a = (1.0f - u) * (1.0f - u), b = 2.0f * (1.0f - u) * u, e = u * u;
    if (dir != NULL) {
        const Vec2 d = vec2_add(vec2_scale(vec2_sub(c, p0), 2.0f * (1.0f - u)), vec2_scale(vec2_sub(p1, c), 2.0f * u));
        *dir = vec2_normalise(d, vec2_normalise(vec2_sub(p1, p0), vec2(0.0f, 1.0f)));
    }
    return vec2_add(vec2_add(vec2_scale(p0, a), vec2_scale(c, b)), vec2_scale(p1, e));
}

float tr_turn(const Traffic *t, int from, int to, Vec2 *p0, Vec2 *c, Vec2 *p1)
{
    Vec2 d0, d1;
    *p0 = tr_lane_at(t, from, tr_lane_len(t, tr_step_road(from)), &d0);
    *p1 = tr_lane_at(t, to, 0.0f, &d1);
    const Vec2 w = vec2_sub(*p1, *p0);
    const float span = vec2_length(w);
    const float den = vec2_cross(d0, d1);
    *c = vec2_scale(vec2_add(*p0, *p1), 0.5f);
    if (vec2_dot(d0, d1) < -0.8f) {
        *c = vec2_add(*c, vec2_scale(d0, SDL_max(span, 2.0f) * 0.8f));   /* a U-turn: round out ahead */
    } else if (SDL_fabsf(den) > 0.2f) {
        const float x = vec2_cross(w, d1) / den, y = vec2_cross(d0, w) / den;   /* p0 + d0 x + d1 y = p1 */
        if (x > 0.0f && y > 0.0f && x < 40.0f && y < 40.0f) *c = vec2_add(*p0, vec2_scale(d0, x));
    }
    const float len = (vec2_length(vec2_sub(*c, *p0)) + vec2_length(vec2_sub(*p1, *c)) + span) * 0.5f;
    return SDL_max(len, 0.5f);
}

Vec2 tr_pavement_at(const Traffic *t, int road, int side, float along, float lane)
{
    const TrafficRoad *r = &t->roads[road];
    const Vec2 out = side == 0 ? vec2(-r->dir.y, r->dir.x) : vec2(r->dir.y, -r->dir.x);   /* away from the middle */
    const float lat = r->pavement > 0.0f ? r->width * 0.5f + r->pavement * lane : r->width * (0.1f + 0.2f * lane);
    return vec2_add(vec2_add(r->start, vec2_scale(r->dir, SDL_clamp(along, 0.0f, r->length))), vec2_scale(out, lat));
}

Vec2 tr_corner(const Traffic *t, int road, int side, int j, float lane)
{
    const TrafficRoad *r = &t->roads[road];
    const float c = SDL_min(t->junctions[j].corner, r->length * 0.5f);
    return tr_pavement_at(t, road, side, j == r->a ? c : r->length - c, lane);
}

float traffic_lane_length(const Traffic *t, int road)
{
    if (t == NULL || road < 0 || road >= t->road_count || t->roads[road].limit <= 0.0f) return 0.0f;
    return tr_lane_len(t, road);
}

Vec2 traffic_lane_point(const Traffic *t, int road, int dir, float s, Vec2 *dir_out)
{
    if (t == NULL || road < 0 || road >= t->road_count) return vec2(0.0f, 0.0f);
    return tr_lane_at(t, tr_step(road, dir != 0 ? 1 : 0), s, dir_out);
}

/* ---- Making the streets ------------------------------------------------------------- */

/* The roads, copied, with their limits and ranks. */
static void copy_roads(Traffic *t, const CityPlan *plan)
{
    t->road_count = plan->road_count;
    for (int i = 0; i < plan->road_count; i++) {
        const CityRoad *pr = &plan->roads[i];
        TrafficRoad *r = &t->roads[i];
        const int kind = SDL_clamp((int)pr->kind, 0, CITYPLAN_ROAD_KIND_COUNT - 1);
        r->a = pr->a;
        r->b = pr->b;
        r->kind = pr->kind;
        r->width = pr->width;
        r->pavement = pr->pavement;
        r->start = plan->junctions[pr->a].pos;
        const Vec2 ab = vec2_sub(plan->junctions[pr->b].pos, r->start);
        r->length = vec2_length(ab);
        r->dir = vec2_normalise(ab, vec2(0.0f, 1.0f));
        r->limit = KIND_LIMIT[kind];
        r->rank = KIND_RANK[kind];
    }
}

/* Each junction's roads (by a counting sort: junction by junction, roads in
 * their order), and how many vehicles use. */
static void link_junctions(Traffic *t, const CityPlan *plan)
{
    t->junction_count = plan->junction_count;
    for (int j = 0; j < t->junction_count; j++) {
        t->junctions[j] = (TrafficJunction){ .pos = plan->junctions[j].pos };
    }
    for (int i = 0; i < t->road_count; i++) {
        t->junctions[t->roads[i].a].count++;
        t->junctions[t->roads[i].b].count++;
    }
    int first = 0;
    for (int j = 0; j < t->junction_count; j++) {
        t->junctions[j].first = first;
        first += t->junctions[j].count;
        t->junctions[j].count = 0;
    }
    for (int i = 0; i < t->road_count; i++) {
        const int ends[2] = { t->roads[i].a, t->roads[i].b };
        for (int e = 0; e < 2; e++) {
            TrafficJunction *j = &t->junctions[ends[e]];
            t->links[j->first + j->count++] = i;
            if (t->roads[i].limit > 0.0f) j->degree++;
        }
    }
}

/* Where the lanes stop short of each junction, and the pavements' corners. */
static void clear_junctions(Traffic *t)
{
    for (int j = 0; j < t->junction_count; j++) {
        TrafficJunction *jn = &t->junctions[j];
        float widest = 0.0f, reach = 0.0f;
        Vec2 ways[2] = { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
        int n = 0;
        for (int k = jn->first; k < jn->first + jn->count; k++) {
            const TrafficRoad *r = &t->roads[t->links[k]];
            reach = SDL_max(reach, r->width * 0.5f + r->pavement);
            if (r->limit <= 0.0f) continue;
            widest = SDL_max(widest, r->width * 0.5f);
            if (n < 2) ways[n] = r->a == j ? r->dir : vec2_scale(r->dir, -1.0f);
            n++;
        }
        if (jn->degree >= 3) {
            jn->clear = widest + 1.5f;
        } else if (jn->degree == 2) {
            jn->clear = vec2_dot(ways[0], ways[1]) < -0.95f ? 0.5f : widest * 0.8f + 0.5f;   /* straight on, or a bend */
        } else {
            jn->clear = widest + 1.0f;   /* a dead end: room to turn round */
        }
        jn->corner = jn->count >= 3 ? SDL_max(jn->clear, reach) + 0.3f : SDL_max(jn->clear, 0.5f);
    }
}

/* Each road's lanes, trimmed short of both junctions (never below LANE_MIN where the road is longer). */
static void trim_lanes(Traffic *t)
{
    for (int i = 0; i < t->road_count; i++) {
        TrafficRoad *r = &t->roads[i];
        float ca = t->junctions[r->a].clear, cb = t->junctions[r->b].clear;
        if (r->length - ca - cb < LANE_MIN) {
            const float k = SDL_max(r->length - LANE_MIN, 0.0f) / SDL_max(ca + cb, 0.001f);
            ca *= SDL_min(k, 1.0f);
            cb *= SDL_min(k, 1.0f);
        }
        r->lane_from = ca;
        r->lane_to = SDL_max(r->length - cb, ca);
    }
}

/* A lot's place: the road it fronts, where along it, and its building's door. */
static void make_place(Traffic *t, const CityPlan *plan, int l)
{
    const CityLot *lot = &plan->lots[l];
    TrafficPlace *p = &t->places[l];
    p->road = -1;
    if (lot->road < 0 || lot->road >= t->road_count || lot->corner_count < 3) return;
    const TrafficRoad *r = &t->roads[lot->road];
    const Vec2 mid = vec2_scale(vec2_add(lot->corners[0], lot->corners[1]), 0.5f);
    const Vec2 edge = vec2_normalise(vec2_sub(lot->corners[1], lot->corners[0]), r->dir);
    const Vec2 in = vec2(-edge.y, edge.x);   /* anticlockwise: the lot is on the front edge's left */
    const float deep = cityplan_lot_depth(lot);
    const float set = cityplan_use_has_building(lot->use) ? SDL_min(lot->setback + 0.3f, deep * 0.5f) : SDL_min(1.5f, deep * 0.5f);
    p->road = lot->road;
    p->side = lot->side;
    p->along = SDL_clamp(vec2_dot(vec2_sub(mid, r->start), r->dir), 0.0f, r->length);
    p->door = vec2_add(mid, vec2_scale(in, set));
    p->use = lot->use;
}

/* How many of a use's people live (or work) on one lot of it, as list entries. */
static int home_weight(CityLotUse use)
{
    switch (use) {
    case CITYPLAN_USE_DETACHED: case CITYPLAN_USE_SEMI: case CITYPLAN_USE_TERRACE: case CITYPLAN_USE_SHOP: return 1;
    case CITYPLAN_USE_APARTMENTS: return 4;
    default: return 0;
    }
}
static int work_weight(CityLotUse use)
{
    switch (use) {
    case CITYPLAN_USE_SHOP: case CITYPLAN_USE_HALL: case CITYPLAN_USE_WAREHOUSE: return 1;
    case CITYPLAN_USE_SCHOOL: case CITYPLAN_USE_LIGHT_INDUSTRY: return 2;
    case CITYPLAN_USE_OFFICE: case CITYPLAN_USE_HEAVY_INDUSTRY: return 3;
    default: return 0;
    }
}

/* The places, and the lists of homes, workplaces and shops. */
static void make_places(Traffic *t, const CityPlan *plan)
{
    for (int l = 0; l < plan->lot_count; l++) {
        make_place(t, plan, l);
        if (t->places[l].road < 0) continue;
        const CityLotUse use = plan->lots[l].use;
        for (int k = 0; k < home_weight(use) && t->home_count < CITYPLAN_MAX_LOTS; k++) t->homes[t->home_count++] = l;
        for (int k = 0; k < work_weight(use) && t->work_count < CITYPLAN_MAX_LOTS; k++) t->works[t->work_count++] = l;
        if (use == CITYPLAN_USE_SHOP && t->shop_count < CITYPLAN_MAX_LOTS) t->shops[t->shop_count++] = l;
    }
}

/* The gates: dead ends of main roads far out (the farthest first), or, in a
 * town with none, its farthest main-road junctions. */
static void find_gates(Traffic *t, const CityPlan *plan)
{
    t->town_radius = SDL_max(plan->town_radius, plan->radius * 0.5f);
    for (int pass = 0; pass < 2 && t->gate_count == 0; pass++) {
        for (int n = 0; n < TRAFFIC_MAX_GATES; n++) {
            int best = -1;
            float best_d = pass == 0 ? t->town_radius * GATE_SHARE : 0.0f;
            for (int j = 0; j < t->junction_count; j++) {
                const TrafficJunction *jn = &t->junctions[j];
                bool arterial = false, taken = false;
                for (int k = jn->first; k < jn->first + jn->count; k++) arterial |= t->roads[t->links[k]].kind == CITYPLAN_ROAD_ARTERIAL;
                for (int g = 0; g < t->gate_count; g++) taken |= t->gates[g] == j;
                const float d = vec2_length(jn->pos);
                if (!arterial || taken || (pass == 0 && jn->degree != 1) || (pass == 1 && jn->degree < 1) || d <= best_d) continue;
                best = j;
                best_d = d;
            }
            if (best < 0 || (pass == 1 && n >= 4)) break;
            t->gates[t->gate_count++] = best;
        }
    }
}

/* False (logged) for a description out of range. */
static bool desc_ok(const TrafficDesc *d)
{
    const bool ok = d->vehicles >= 0 && d->parked >= 0 && d->vehicles + d->parked <= TRAFFIC_MAX_VEHICLES && d->people >= 0 &&
                    d->people <= TRAFFIC_MAX_PEOPLE && d->time_of_day >= 0.0f && d->time_of_day <= TRAFFIC_DAY && d->time_scale >= 0.0f &&
                    d->full_radius >= 0.0f && d->searches >= 1 && d->spawn_rate >= 0.0f;
    if (!ok) SDL_Log("traffic: a description out of range (vehicles and parked at most %d, people %d, searches 1 or more)",
                     TRAFFIC_MAX_VEHICLES, TRAFFIC_MAX_PEOPLE);
    return ok;
}

bool traffic_init(Traffic *t, const CityPlan *plan, const TrafficDesc *desc)
{
    if (t == NULL) return false;
    SDL_memset(t, 0, sizeof *t);
    if (plan == NULL || desc == NULL || !desc_ok(desc)) return false;
    t->desc = *desc;
    t->day_time = desc->time_of_day;
    rng_seed(&t->rng, desc->seed, 0x7A4Full);
    copy_roads(t, plan);
    link_junctions(t, plan);
    clear_junctions(t);
    trim_lanes(t);
    make_places(t, plan);
    find_gates(t, plan);
    for (int j = 0; j < CITYPLAN_MAX_JUNCTIONS; j++) {
        for (int k = 0; k < TRAFFIC_HOLDS; k++) t->holder[j][k] = -1;
    }
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) t->vehicles[i].holding = -1;
    t->made = true;
    tr_vehicles_init(t);
    tr_people_init(t);
    return true;
}

void traffic_step(Traffic *t, float dt, Vec2 eye)
{
    if (t == NULL || !t->made) return;
    dt = SDL_clamp(dt, 0.0f, 1.0f);
    const float day_dt = dt * t->desc.time_scale;
    t->clock += (double)day_dt;
    t->day_time += day_dt;
    while (t->day_time >= TRAFFIC_DAY) {
        t->day_time -= TRAFFIC_DAY;
        t->day++;
    }
    t->steps++;
    t->stats.searches = 0;
    t->stats.searches_waiting = 0;
    t->stats.coarse = 0;
    tr_vehicles_step(t, dt, eye);
    tr_people_step(t, dt, eye);
}

/* ---- Poses ------------------------------------------------------------------------- */

bool traffic_vehicle_pose(const Traffic *t, int i, TrafficPose *pose)
{
    if (t == NULL || pose == NULL || i < 0 || i >= TRAFFIC_MAX_VEHICLES) return false;
    const TrafficVehicle *v = &t->vehicles[i];
    if (v->state == TRAFFIC_VEHICLE_FREE) return false;
    const int step = tr_step(v->road, v->dir);
    Vec2 way;
    Vec2 at;
    if (v->state != TRAFFIC_VEHICLE_DRIVING) {   /* at the kerb, half on the pavement */
        const TrafficRoad *r = &t->roads[v->road];
        at = tr_lane_at(t, step, v->s, &way);
        const float kerb = r->width * 0.5f - (r->kind == CITYPLAN_ROAD_RESIDENTIAL ? 0.15f : 0.9f) - lane_offset(r);
        const Vec2 right = vec2(way.y, -way.x);
        at = vec2_add(at, vec2_scale(right, kerb * (t->desc.drive == TRAFFIC_DRIVE_LEFT ? -1.0f : 1.0f)));
    } else if (v->s < 0.0f && v->from_road >= 0) {   /* turning into the lane */
        Vec2 p0, c, p1;
        const float len = tr_turn(t, tr_step(v->from_road, v->from_dir), step, &p0, &c, &p1);
        at = tr_bezier(p0, c, p1, (v->s + len) / len, &way);
    } else {
        at = tr_lane_at(t, step, v->s, &way);
    }
    *pose = (TrafficPose){
        .pos = at, .heading = SDL_atan2f(way.x, way.y), .speed = v->speed, .length = v->length, .kind = v->kind, .look = v->look,
        .surface = TRAFFIC_ON_ROAD, .braking = v->braking,
    };
    return true;
}

bool traffic_person_pose(const Traffic *t, int i, TrafficPose *pose)
{
    if (t == NULL || pose == NULL || i < 0 || i >= TRAFFIC_MAX_PEOPLE) return false;
    const TrafficPerson *p = &t->people[i];
    if (p->state != TRAFFIC_PERSON_WALKING) return false;
    const Vec2 d = vec2_sub(p->to, p->from);
    const float f = p->leg > 0.0f ? SDL_clamp(p->u / p->leg, 0.0f, 1.0f) : 1.0f;
    const Vec2 at = vec2_add(p->from, vec2_scale(d, f));
    TrafficSurface surface = TRAFFIC_ON_PAVEMENT;
    if (p->walk == TRAFFIC_WALK_CROSSING) {
        surface = TRAFFIC_ON_ROAD;
    } else if (p->road >= 0 && p->road < t->road_count) {
        const TrafficRoad *r = &t->roads[p->road];
        const float lat = SDL_fabsf(vec2_cross(r->dir, vec2_sub(at, r->start)));
        if (r->pavement <= 0.0f || lat > r->width * 0.5f + r->pavement) surface = TRAFFIC_ON_LOT;
    }
    *pose = (TrafficPose){
        .pos = at, .heading = SDL_atan2f(d.x, d.y), .speed = p->wait > 0.0f ? 0.0f : p->pace, .look = p->look, .surface = surface,
    };
    return true;
}

/* ---- The route search -------------------------------------------------------------- */

/* The heap: a binary min-heap of (cost, junction). False when full. */
static bool heap_push(Traffic *t, float key, int item)
{
    if (t->heap_count >= TRAFFIC_HEAP) return false;
    int i = t->heap_count++;
    while (i > 0) {
        const int up = (i - 1) / 2;
        if (t->heap_key[up] <= key) break;
        t->heap_key[i] = t->heap_key[up];
        t->heap_item[i] = t->heap_item[up];
        i = up;
    }
    t->heap_key[i] = key;
    t->heap_item[i] = item;
    return true;
}

static int heap_pop(Traffic *t, float *key)
{
    const int top = t->heap_item[0];
    *key = t->heap_key[0];
    const float k = t->heap_key[--t->heap_count];
    const int item = t->heap_item[t->heap_count];
    int i = 0;
    for (;;) {
        int c = 2 * i + 1;
        if (c >= t->heap_count) break;
        if (c + 1 < t->heap_count && t->heap_key[c + 1] < t->heap_key[c]) c++;
        if (t->heap_key[c] >= k) break;
        t->heap_key[i] = t->heap_key[c];
        t->heap_item[i] = t->heap_item[c];
        i = c;
    }
    t->heap_key[i] = k;
    t->heap_item[i] = item;
    return top;
}

/* Sets junction j's cost (and the road it was reached by) when cheaper; true when it was. */
static bool relax(Traffic *t, int j, float cost, int via)
{
    if (t->seen[j] == t->search_id && t->cost[j] <= cost) return false;
    t->seen[j] = t->search_id;
    t->cost[j] = cost;
    t->via[j] = via;
    return heap_push(t, cost, j);
}

/* Writes the steps from a source to target 'k' (reached at junction 'j'). */
static int write_path(Traffic *t, const TrafficEnd *src, int src_count, const TrafficEnd *dst, int j, Sint16 *out, int max, bool *more)
{
    int n = 0;
    while (t->via[j] >= 0 && n < CITYPLAN_MAX_JUNCTIONS) {   /* back to the source, road by road */
        const int road = t->via[j];
        const int prev = t->roads[road].a == j ? t->roads[road].b : t->roads[road].a;
        t->path[n++] = tr_step(road, t->roads[road].a == prev ? 0 : 1);
        j = prev;
    }
    int written = 0;
    *more = false;
    int first = -1;
    for (int s = 0; s < src_count; s++) {
        if (src[s].junction == j) first = src[s].step;   /* the source the path starts at */
    }
    const int total = (first >= 0 ? 1 : 0) + n + (dst->step >= 0 ? 1 : 0);
    if (first >= 0 && written < max) out[written++] = (Sint16)first;
    for (int k = n - 1; k >= 0 && written < max; k--) out[written++] = (Sint16)t->path[k];
    if (dst->step >= 0 && written < max) out[written++] = (Sint16)dst->step;
    *more = total > written;
    return written;
}

int tr_search(Traffic *t, const TrafficEnd *src, int src_count, const TrafficEnd *dst, int dst_count, bool cars, int ban, Sint16 *out,
              int max, bool *more)
{
    t->search_id++;
    t->heap_count = 0;
    *more = false;
    for (int s = 0; s < src_count; s++) (void)relax(t, src[s].junction, src[s].cost, -1);
    float best = TR_FAR;
    int best_dst = -1, best_j = -1;
    while (t->heap_count > 0) {
        float key;
        const int j = heap_pop(t, &key);
        if (key > t->cost[j] || key >= best) {
            if (key >= best) break;
            continue;   /* a stale pair: j was reached more cheaply since */
        }
        for (int d = 0; d < dst_count; d++) {
            if (dst[d].junction == j && key + dst[d].cost < best) {
                best = key + dst[d].cost;
                best_dst = d;
                best_j = j;
            }
        }
        const TrafficJunction *jn = &t->junctions[j];
        for (int k = jn->first; k < jn->first + jn->count; k++) {
            const int road = t->links[k];
            const TrafficRoad *r = &t->roads[road];
            if (cars && r->limit <= 0.0f) continue;
            if (road == ban && t->via[j] < 0) continue;   /* no U-turn straight out of a source */
            const int other = r->a == j ? r->b : r->a;
            float step_cost = r->length / WALK_SPEED;
            if (cars) {   /* by time, and each vehicle in the lane now adds a little: routes spread out of the queues */
                const int lane = tr_step(road, r->a == j ? 0 : 1);
                step_cost = r->length / r->limit + QUEUE_COST * (float)(t->lane_first[lane + 1] - t->lane_first[lane]);
            }
            (void)relax(t, other, key + step_cost, road);
        }
    }
    if (best_dst < 0) return -1;
    return write_path(t, src, src_count, &dst[best_dst], best_j, out, max, more);
}
