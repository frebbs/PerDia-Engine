/* =============================================================================
 * systems/traffic_cars.c: the vehicles: lanes, following, junctions,
 * parking, the gates and the demand (see systems/traffic.h)
 *
 * ONE STEP, in this order (each part deterministic, in index order):
 *   1. each vehicle FULL or COARSE by its distance from the eye;
 *   2. the LANES: the driving vehicles sorted into their lanes (a counting
 *      sort by lane, then by 's', front first), and each lane's rearmost
 *      vehicle (its TAIL: where a vehicle turning in must stay behind);
 *   3. the CLAIMS: the vehicles near the lines of the junctions of three or
 *      more roads ask to cross; the best first (the bigger road, then the
 *      longest wait), each granted when it has room beyond and its way
 *      crosses no one's crossing now. A vehicle stopped at a line long
 *      (DIVERT) behind a full lane takes another way with room, and is
 *      routed again from there: queues round a block never lock for good;
 *   4. the MOVES, lane by lane and front first, so a follower sees where
 *      its leader went (a vehicle only ever moves forward, so a leader not
 *      yet moved is only nearer: never an overlap);
 *   5. the route searches (a budget a step, round robin), the parked
 *      vehicles that leave, and new vehicles as the demand asks: out of
 *      the lots' drives and yards, and in at the gates.
 * ============================================================================= */

#include "systems/traffic_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"

/* The intelligent driver's numbers: the gap kept standing (metres) and in
 * time (seconds), a car's comfortable acceleration and braking (m/s^2). */
static const float GAP_STILL = 2.0f, GAP_TIME = 1.2f, ACCEL = 1.6f, BRAKE = 2.5f, HARD_BRAKE = 9.0f;
static const float HEAVY_ACCEL = 0.9f;        /* buses and lorries */
static const float TURN_GENTLE = 7.0f, TURN_SHARP = 4.5f, TURN_BACK = 3.0f;   /* through a junction, m/s */
static const float SPAWN_SPEED = 8.0f;
static const float STUCK = 240.0f;            /* seconds stopped before a vehicle (not kept) is taken off */
static const float HOLD_STUCK = 20.0f;        /* seconds a crossing vehicle may stand before its claim goes */
static const float HYSTERESIS = 1.1f;         /* a coarse vehicle turns full this much nearer than the radius */
static const float RANK_SCORE = 30.0f;        /* a claim's score: a rank is worth this many seconds of waiting */
static const float CLAIM_REACH = 30.0f;       /* metres before the line a vehicle claims, at most */
static const float CLEARANCE = 2.2f;          /* metres two ways through a junction keep apart */
static const float LOT_SHARE = 0.6f;          /* the share of new vehicles that come out of the town's lots (the rest at the gates) */
static const float DIVERT = 15.0f;            /* seconds stopped at a line before a vehicle takes another way with room */
static const float PARK_GAP = 1.0f;           /* between parked vehicles, metres */

/* What a vehicle does at the end of its lane. */
typedef enum EndKind { END_NEXT, END_EXIT, END_ARRIVE } EndKind;

typedef struct NextMove {
    EndKind kind;
    int     lane;        /* END_NEXT: the lane it turns into */
    int     junction;    /* the junction at the end of its lane */
    float   turn;        /* the curve's length into the next lane */
    float   turn_speed;  /* how fast it takes the curve */
    float   arrive;      /* END_ARRIVE: the 's' it stops at */
    bool    claim;       /* the junction is crossed one vehicle at a time */
} NextMove;

/* The straightest way on at junction j for a vehicle coming along 'way'
 * by 'road' (a U-turn only at a dead end). */
static int wander(const Traffic *t, int j, int road, Vec2 way)
{
    const TrafficJunction *jn = &t->junctions[j];
    int best = -1;
    float best_dot = -2.0f;
    for (int k = jn->first; k < jn->first + jn->count; k++) {
        const int r = t->links[k];
        const TrafficRoad *rd = &t->roads[r];
        if (rd->limit <= 0.0f || (r == road && jn->degree > 1)) continue;
        const Vec2 out = rd->a == j ? rd->dir : vec2_scale(rd->dir, -1.0f);
        const float dot = r == road ? -1.5f : vec2_dot(out, way);
        if (dot > best_dot) {
            best_dot = dot;
            best = tr_step(r, rd->a == j ? 0 : 1);
        }
    }
    return best;
}

/* True when lane 'step' has room at its start for a vehicle of 'length' (its tail far enough in). */
static bool lane_has_room(const Traffic *t, int step, float length)
{
    return t->lane_tail[step] >= TR_FAR || t->lane_tail[step] - t->lane_tail_len[step] * 0.5f >= length + 1.0f;
}

/* The straightest way on at junction j with room for 'length' (no U-turn), or -1. */
static int wander_room(const Traffic *t, int j, int road, Vec2 way, float length)
{
    const TrafficJunction *jn = &t->junctions[j];
    int best = -1;
    float best_dot = -2.0f;
    for (int k = jn->first; k < jn->first + jn->count; k++) {
        const int r = t->links[k];
        const TrafficRoad *rd = &t->roads[r];
        const int step = tr_step(r, rd->a == j ? 0 : 1);
        if (rd->limit <= 0.0f || r == road || !lane_has_room(t, step, length)) continue;
        const float dot = vec2_dot(rd->a == j ? rd->dir : vec2_scale(rd->dir, -1.0f), way);
        if (dot > best_dot) {
            best_dot = dot;
            best = step;
        }
    }
    return best;
}

/* Where 'dest_along' of road 'road' is in lane 'step', kept a half length off the lane's ends. */
static float arrive_s(const Traffic *t, const TrafficVehicle *v, int step)
{
    const TrafficRoad *r = &t->roads[tr_step_road(step)];
    const float L = tr_lane_len(t, tr_step_road(step));
    const float s = tr_step_dir(step) == 0 ? v->dest_along - r->lane_from : r->lane_to - v->dest_along;
    const float half = SDL_min(v->length * 0.5f, L * 0.5f);
    return SDL_clamp(s, half, L - half);
}

/* What vehicle v does at the end of its lane. */
static NextMove next_move(const Traffic *t, TrafficVehicle *v)
{
    const int step = tr_step(v->road, v->dir);
    NextMove m = { .kind = END_NEXT, .lane = -1, .junction = tr_step_end(t, step), .turn_speed = TURN_GENTLE };
    const bool done = v->route_pos >= v->route_len && !v->route_more && !v->want_route;
    if (done && !v->exiting && v->dest_road == v->road) {
        m.kind = END_ARRIVE;
        m.arrive = arrive_s(t, v, step);
        return m;
    }
    if (done && v->exiting && m.junction == v->gate) {
        m.kind = END_EXIT;
        return m;
    }
    Vec2 way;
    (void)tr_lane_at(t, step, 0.0f, &way);
    if (v->route_pos < v->route_len) {
        m.lane = v->route[v->route_pos];
        if (tr_step_start(t, m.lane) != m.junction) {   /* off its route (it went straight on while it waited): search again */
            v->route_len = v->route_pos = 0;
            v->want_route = true;
            m.lane = -1;
        }
    }
    if (m.lane >= 0 && v->wait > DIVERT && !lane_has_room(t, m.lane, v->length)) {   /* a jam ahead: go round it */
        const int other = wander_room(t, m.junction, v->road, way, v->length);
        if (other >= 0) {
            m.lane = other;
            v->route_len = v->route_pos = 0;
            v->want_route = true;
        }
    }
    if (m.lane < 0) m.lane = wander(t, m.junction, v->road, way);
    if (m.lane < 0) {   /* nowhere on (a road on its own): stop at the end */
        m.kind = END_ARRIVE;
        m.arrive = SDL_max(tr_lane_len(t, v->road) - v->length * 0.5f, v->s);
        return m;
    }
    Vec2 p0, c, p1, way1;
    m.turn = tr_turn(t, step, m.lane, &p0, &c, &p1);
    (void)tr_lane_at(t, m.lane, 0.0f, &way1);
    const float cosine = vec2_dot(way, way1);
    m.turn_speed = cosine > 0.9f ? 1.0e3f : cosine > 0.3f ? TURN_GENTLE : cosine > -0.8f ? TURN_SHARP : TURN_BACK;
    m.claim = t->junctions[m.junction].degree >= 3;
    return m;
}

/* The intelligent driver's acceleration behind a leader 'gap' metres ahead going 'lead_speed'. */
static float idm(float v, float v0, float accel, float gap, float lead_speed)
{
    if (gap <= 0.1f) return -HARD_BRAKE;
    const float want = GAP_STILL + v * GAP_TIME + v * (v - lead_speed) / (2.0f * SDL_sqrtf(accel * BRAKE));
    const float r = v / SDL_max(v0, 0.1f);
    const float k = SDL_max(want, 0.0f) / gap;
    return SDL_max(accel * (1.0f - r * r * r * r - k * k), -HARD_BRAKE);
}

/* ---- Taking vehicles off and parking them ------------------------------------------------ */

/* Takes v's claim off its junction (the places after it move up one). */
static void release_hold(Traffic *t, TrafficVehicle *v)
{
    const int j = v->holding, self = (int)(v - t->vehicles);
    v->holding = -1;
    if (j < 0) return;
    int k = 0;
    while (k < TRAFFIC_HOLDS && t->holder[j][k] != self) k++;
    for (; k + 1 < TRAFFIC_HOLDS; k++) {
        t->holder[j][k] = t->holder[j][k + 1];
        t->hold_from[j][k] = t->hold_from[j][k + 1];
        t->hold_to[j][k] = t->hold_to[j][k + 1];
    }
    if (k < TRAFFIC_HOLDS) t->holder[j][k] = -1;
}

static void despawn(Traffic *t, TrafficVehicle *v)
{
    release_hold(t, v);
    SDL_memset(v, 0, sizeof *v);
    v->holding = -1;
    t->stats.despawned++;
}

/* True when a parked vehicle of 'length' fits at 's' beside lane 'step' (no other parked one there). */
static bool kerb_free(const Traffic *t, int step, float s, float length, int self)
{
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const TrafficVehicle *o = &t->vehicles[i];
        if (i == self || (o->state != TRAFFIC_VEHICLE_PARKED && o->state != TRAFFIC_VEHICLE_ARRIVED)) continue;
        if (tr_step(o->road, o->dir) == step && SDL_fabsf(o->s - s) < (o->length + length) * 0.5f + PARK_GAP) return false;
    }
    return true;
}

/* How long a vehicle parked now stays, seconds: the night through, a working day, or an errand. */
static float dwell(Traffic *t)
{
    const float h = t->day_time / 3600.0f;
    if (h >= 18.0f || h < 6.0f) return 3600.0f * (6.0f + rng_float_range(&t->rng, 0.0f, 6.0f));
    return 3600.0f * rng_float_range(&t->rng, 0.3f, 6.0f);
}

/* Vehicle v reached its destination: kept ones stop, the rest park at the kerb on a street or are gone into the lot. */
static void arrive(Traffic *t, TrafficVehicle *v)
{
    release_hold(t, v);
    v->trips++;
    v->speed = 0.0f;
    if (v->keep) {
        v->state = TRAFFIC_VEHICLE_ARRIVED;
        return;
    }
    const TrafficRoad *r = &t->roads[v->road];
    const bool street = r->kind == CITYPLAN_ROAD_RESIDENTIAL || r->kind == CITYPLAN_ROAD_LANE;
    if (street && v->kind != TRAFFIC_BUS && v->kind != TRAFFIC_LORRY && kerb_free(t, tr_step(v->road, v->dir), v->s, v->length, (int)(v - t->vehicles))) {
        v->state = TRAFFIC_VEHICLE_PARKED;
        v->until = (float)t->clock + dwell(t);
        return;
    }
    despawn(t, v);
}

/* ---- Moving one vehicle ------------------------------------------------------------------ */

/* Turns vehicle v into lane m->lane, 's' already past its own lane's end. */
static void enter_lane(Traffic *t, TrafficVehicle *v, const NextMove *m, float L)
{
    v->from_road = v->road;
    v->from_dir = v->dir;
    v->s -= L + m->turn;
    v->turn = m->turn;
    v->road = tr_step_road(m->lane);
    v->dir = (Uint8)tr_step_dir(m->lane);
    if (v->route_pos < v->route_len && v->route[v->route_pos] == m->lane) v->route_pos++;
    if (v->route_pos >= v->route_len && v->route_more) v->want_route = true;
    t->lane_tail[m->lane] = v->s;
    t->lane_tail_len[m->lane] = v->length;
    t->lane_tail_speed[m->lane] = v->speed;
}

/* One vehicle's move: 'leader' the vehicle ahead in its lane at the step's start (-1: none). */
static void move_vehicle(Traffic *t, int i, int leader, float dt)
{
    TrafficVehicle *v = &t->vehicles[i];
    const float L = tr_lane_len(t, v->road);
    const NextMove m = next_move(t, v);
    const bool heavy = v->kind == TRAFFIC_BUS || v->kind == TRAFFIC_LORRY;
    const float accel = heavy ? HEAVY_ACCEL : ACCEL;
    float v0 = t->roads[v->road].limit * v->pace * (heavy ? 0.85f : 1.0f);
    float hard = TR_FAR, gap = TR_FAR, lead_speed = 0.0f;
    const TrafficVehicle *lead = leader >= 0 ? &t->vehicles[leader] : NULL;
    if (lead != NULL && lead->state == TRAFFIC_VEHICLE_DRIVING && lead->road == v->road && lead->dir == v->dir) {
        gap = lead->s - v->s - (lead->length + v->length) * 0.5f;
        lead_speed = lead->speed;
        hard = lead->s - (lead->length + v->length) * 0.5f - TRAFFIC_MIN_GAP;
    } else if (m.kind == END_NEXT && t->lane_tail[m.lane] < TR_FAR) {
        const float behind = t->lane_tail[m.lane] + L + m.turn - (t->lane_tail_len[m.lane] + v->length) * 0.5f;
        gap = behind - v->s;
        lead_speed = t->lane_tail_speed[m.lane];
        hard = behind - TRAFFIC_MIN_GAP;
    }
    const float to_end = SDL_max(L - v->length * 0.5f - v->s, 0.0f);
    bool blocked = false;
    if (m.kind == END_NEXT) {
        blocked = m.claim && !v->coarse && v->holding != m.junction;
        v0 = SDL_min(v0, SDL_sqrtf(m.turn_speed * m.turn_speed + 2.0f * BRAKE * to_end));
        if (blocked && to_end < gap) {
            gap = to_end + 0.3f;
            lead_speed = 0.0f;
            hard = SDL_min(hard, L - v->length * 0.5f);
        }
    } else if (m.kind == END_ARRIVE) {
        const float left = m.arrive - v->s;
        v0 = SDL_min(v0, SDL_sqrtf(1.0f + 2.0f * BRAKE * SDL_max(left, 0.0f)));
        hard = SDL_min(hard, m.arrive);
    }
    const float old = v->speed;
    if (v->coarse) {
        v->speed = SDL_clamp((gap - GAP_STILL) / GAP_TIME, 0.0f, v0);
    } else {
        const float a = gap < TR_FAR ? idm(v->speed, v0, accel, gap, lead_speed) : idm(v->speed, v0, accel, TR_FAR, 0.0f);
        v->speed = SDL_clamp(v->speed + a * dt, 0.0f, SDL_max(v0, 0.0f) * 1.05f + 0.5f);
    }
    float s = v->s + v->speed * dt;
    if (s > hard) {
        s = SDL_max(v->s, hard);
        v->speed = dt > 0.0f ? (s - v->s) / dt : 0.0f;
    }
    v->braking = v->speed < old - 0.5f * dt;
    v->s = s;
    v->wait = v->speed < 0.3f ? v->wait + dt : 0.0f;
    if (v->holding >= 0 && tr_step_start(t, tr_step(v->road, v->dir)) == v->holding && v->s >= v->length * 0.5f) release_hold(t, v);
    if (v->holding >= 0 && v->wait > HOLD_STUCK) release_hold(t, v);
    if (m.kind == END_ARRIVE && v->s >= m.arrive - 0.3f) {
        arrive(t, v);
    } else if (m.kind == END_EXIT && v->s >= L) {
        despawn(t, v);
    } else if (m.kind == END_NEXT && v->s > L) {
        enter_lane(t, v, &m, L);
    } else if (v->wait > STUCK && !v->keep) {
        despawn(t, v);   /* towed: a jam that never cleared */
    }
}

/* ---- The lanes and the claims -------------------------------------------------------------- */

/* Each driving vehicle into its lane, front first; each lane's tail. */
static void sort_lanes(Traffic *t)
{
    const int lanes = 2 * t->road_count;   /* the lanes in use: the rest of the arrays is never read */
    SDL_memset(t->lane_first, 0, sizeof t->lane_first[0] * (size_t)(lanes + 1));
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const TrafficVehicle *v = &t->vehicles[i];
        if (v->state == TRAFFIC_VEHICLE_DRIVING) t->lane_first[tr_step(v->road, v->dir) + 1]++;
    }
    for (int l = 0; l < lanes; l++) t->lane_first[l + 1] += t->lane_first[l];
    /* Place each vehicle at its lane's cursor (lane_first[l] moves to the
     * lane's end as it fills), then shift the starts back one lane. */
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const TrafficVehicle *v = &t->vehicles[i];
        if (v->state == TRAFFIC_VEHICLE_DRIVING) t->lane_items[t->lane_first[tr_step(v->road, v->dir)]++] = i;
    }
    for (int l = lanes; l > 0; l--) t->lane_first[l] = t->lane_first[l - 1];
    t->lane_first[0] = 0;
    for (int l = 0; l < lanes; l++) {   /* each lane by s, largest (the front) first: an insertion sort, lanes are short */
        for (int k = t->lane_first[l] + 1; k < t->lane_first[l + 1]; k++) {
            const int item = t->lane_items[k];
            int at = k;
            while (at > t->lane_first[l] && t->vehicles[t->lane_items[at - 1]].s < t->vehicles[item].s) {
                t->lane_items[at] = t->lane_items[at - 1];
                at--;
            }
            t->lane_items[at] = item;
        }
    }
    for (int l = 0; l < lanes; l++) {
        t->lane_tail[l] = TR_FAR;
        if (t->lane_first[l + 1] > t->lane_first[l]) {
            const TrafficVehicle *v = &t->vehicles[t->lane_items[t->lane_first[l + 1] - 1]];
            t->lane_tail[l] = v->s;
            t->lane_tail_len[l] = v->length;
            t->lane_tail_speed[l] = v->speed;
        }
    }
}

/* True when the ways through a junction from lane 'f0' into 't0' and from
 * 'f1' into 't1' cross: into one lane, or their curves come within
 * CLEARANCE (sampled). Two from one lane follow each other: no crossing. */
static bool ways_cross(const Traffic *t, int f0, int t0, int f1, int t1)
{
    if (f0 == f1) return false;
    if (t0 == t1) return true;
    Vec2 a0, ac, a1, b0, bc, b1;
    (void)tr_turn(t, f0, t0, &a0, &ac, &a1);
    (void)tr_turn(t, f1, t1, &b0, &bc, &b1);
    enum { SAMPLES = 7 };
    for (int i = 0; i <= SAMPLES; i++) {
        const Vec2 p = tr_bezier(a0, ac, a1, (float)i / (float)SAMPLES, NULL);
        for (int k = 0; k <= SAMPLES; k++) {
            if (vec2_length(vec2_sub(p, tr_bezier(b0, bc, b1, (float)k / (float)SAMPLES, NULL))) < CLEARANCE) return true;
        }
    }
    return false;
}

/* Claims compared for sort_array: the higher score first, then the lower vehicle number. */
static int claim_order(const void *a, const void *b)
{
    const TrafficClaim *x = (const TrafficClaim *)a, *y = (const TrafficClaim *)b;
    if (x->score != y->score) return x->score > y->score ? -1 : 1;
    return (x->vehicle > y->vehicle) - (x->vehicle < y->vehicle);
}

/* Grants claim c when the junction has a free place and no way crossing it. */
static void grant(Traffic *t, const TrafficClaim *c)
{
    const int j = c->junction;
    int k = 0;
    for (; k < TRAFFIC_HOLDS && t->holder[j][k] >= 0; k++) {
        if (ways_cross(t, c->from, c->to, t->hold_from[j][k], t->hold_to[j][k])) return;
    }
    if (k == TRAFFIC_HOLDS) return;
    t->holder[j][k] = c->vehicle;
    t->hold_from[j][k] = c->from;
    t->hold_to[j][k] = c->to;
    t->vehicles[c->vehicle].holding = j;
}

/* The claims: the front vehicle of each lane near its line asks for its
 * junction; the best claims are granted first, each when it crosses no one. */
static void claim_junctions(Traffic *t)
{
    int n = 0;
    for (int l = 0; l < 2 * t->road_count; l++) {
        if (t->lane_first[l + 1] == t->lane_first[l]) continue;
        const int i = t->lane_items[t->lane_first[l]];
        TrafficVehicle *v = &t->vehicles[i];
        if (v->coarse || v->holding >= 0) continue;
        const NextMove m = next_move(t, v);
        if (m.kind != END_NEXT || !m.claim) continue;
        const float to_end = tr_lane_len(t, v->road) - v->length * 0.5f - v->s;
        if (to_end > SDL_min(SDL_max(10.0f, v->speed * v->speed / (2.0f * BRAKE) + 6.0f), CLAIM_REACH)) continue;
        if (!lane_has_room(t, m.lane, v->length)) continue;
        t->claims[n++] = (TrafficClaim){
            .score = (float)t->roads[v->road].rank * RANK_SCORE + SDL_min(v->wait, 600.0f) - to_end * 0.01f,
            .vehicle = i, .junction = m.junction, .from = l, .to = m.lane,
        };
    }
    sort_array(t->claims, (size_t)n, sizeof t->claims[0], claim_order);
    for (int k = 0; k < n; k++) grant(t, &t->claims[k]);
}

/* ---- New vehicles, routes and the demand ------------------------------------------------- */

/* A destination for vehicle v by the time of day: a gate (through traffic) or a lot. */
static void choose_destination(Traffic *t, TrafficVehicle *v, int from_gate)
{
    const float h = t->day_time / 3600.0f, r = rng_float01(&t->rng);
    v->dest_road = -1;
    v->dest_lot = -1;
    v->exiting = false;
    const int *list = t->homes;
    int count = t->home_count;
    if (h >= 6.0f && h < 11.0f && t->work_count > 0) {
        list = t->works;
        count = t->work_count;
    } else if ((h < 15.0f || h >= 20.0f) && r < 0.5f && t->shop_count > 0) {
        list = t->shops;
        count = t->shop_count;
    }
    if ((r < 0.3f || count == 0) && t->gate_count > 1) {   /* through the town, out by another gate */
        int g = rng_range(&t->rng, 0, t->gate_count);
        if (t->gates[g] == from_gate) g = (g + 1) % t->gate_count;
        v->exiting = true;
        v->gate = t->gates[g];
        return;
    }
    if (count == 0) {
        if (t->gate_count == 0) return;
        v->exiting = true;
        v->gate = t->gates[rng_range(&t->rng, 0, t->gate_count)];
        return;
    }
    const int lot = list[rng_range(&t->rng, 0, count)];
    v->dest_lot = lot;
    v->dest_road = t->places[lot].road;
    v->dest_along = t->places[lot].along;
}

/* A body for a vehicle going where v goes. */
static TrafficVehicleKind choose_kind(Traffic *t, const TrafficVehicle *v)
{
    const float r = rng_float01(&t->rng);
    const bool industry = v->dest_lot >= 0 && cityplan_use_is_industry(t->places[v->dest_lot].use);
    if (industry && r < 0.55f) return TRAFFIC_LORRY;
    if (v->exiting && r < 0.07f) return TRAFFIC_BUS;
    if (r < 0.2f) return TRAFFIC_VAN;
    return (TrafficVehicleKind)rng_range(&t->rng, TRAFFIC_HATCH, TRAFFIC_ESTATE + 1);
}

/* A free slot of the pool, or -1 (counted). */
static int free_vehicle(Traffic *t)
{
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        if (t->vehicles[i].state == TRAFFIC_VEHICLE_FREE) return i;
    }
    t->stats.pool_full++;
    return -1;
}

/* Starts vehicle 'i' in lane 'step' at 's', its body and destination chosen. */
static void start_vehicle(Traffic *t, int i, int step, float s, float speed, int from_gate, TrafficVehicleKind kind)
{
    TrafficVehicle *v = &t->vehicles[i];
    SDL_memset(v, 0, sizeof *v);
    v->holding = -1;
    v->from_road = -1;
    choose_destination(t, v, from_gate);
    v->kind = (Uint8)(kind < TRAFFIC_VEHICLE_KIND_COUNT ? kind : choose_kind(t, v));
    v->state = TRAFFIC_VEHICLE_DRIVING;
    v->road = tr_step_road(step);
    v->dir = (Uint8)tr_step_dir(step);
    v->s = s;
    v->length = traffic_vehicle_length((TrafficVehicleKind)v->kind);
    v->speed = SDL_min(speed, t->roads[v->road].limit);
    v->look = rng_u32(&t->rng);
    v->pace = 0.85f + 0.25f * tr_hash01(v->look, 1, 0);
    v->want_route = true;
    t->stats.spawned++;
}

/* True when lane 'step' has nobody within 'room' metres of 's' (the driving vehicles, by a scan: set-up and rare events only). */
static bool lane_free(const Traffic *t, int step, float s, float room)
{
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const TrafficVehicle *o = &t->vehicles[i];
        if (o->state == TRAFFIC_VEHICLE_DRIVING && tr_step(o->road, o->dir) == step && SDL_fabsf(o->s - s) < room + o->length * 0.5f) return false;
    }
    return true;
}

/* A vehicle in at a gate, when its lane in has room. */
static void spawn_at_gate(Traffic *t)
{
    if (t->gate_count == 0) return;
    const int gate = t->gates[rng_range(&t->rng, 0, t->gate_count)];
    const TrafficJunction *jn = &t->junctions[gate];
    for (int k = jn->first; k < jn->first + jn->count; k++) {
        const int r = t->links[k];
        if (t->roads[r].limit <= 0.0f) continue;
        const int step = tr_step(r, t->roads[r].a == gate ? 0 : 1);
        if (t->lane_tail[step] < TR_FAR && t->lane_tail[step] - t->lane_tail_len[step] * 0.5f < 12.0f) return;
        const int i = free_vehicle(t);
        if (i < 0) return;
        start_vehicle(t, i, step, 3.0f, SPAWN_SPEED, gate, TRAFFIC_VEHICLE_KIND_COUNT);
        const TrafficVehicle *v = &t->vehicles[i];
        t->lane_tail[step] = v->s;   /* the next one this step queues behind it */
        t->lane_tail_len[step] = v->length;
        t->lane_tail_speed[step] = v->speed;
        return;
    }
}

/* A vehicle out of a lot's drive or yard: a home in the morning, a
 * workplace in the evening, either by day; into the lane on the lot's side. */
static void spawn_at_lot(Traffic *t)
{
    const float h = t->day_time / 3600.0f;
    const bool homes = (h >= 5.0f && h < 12.0f) || t->work_count == 0;
    const int count = homes ? t->home_count : t->work_count;
    if (count == 0) return;
    const int lot = homes ? t->homes[rng_range(&t->rng, 0, count)] : t->works[rng_range(&t->rng, 0, count)];
    const TrafficPlace *p = &t->places[lot];
    if (p->road < 0 || t->roads[p->road].limit <= 0.0f) return;
    const TrafficRoad *r = &t->roads[p->road];
    /* Driving on the right, the lane a to b runs along the road's right (side 1); on the left, along its left. */
    const int dir = (p->side == 1) == (t->desc.drive == TRAFFIC_DRIVE_RIGHT) ? 0 : 1;
    const int step = tr_step(p->road, dir);
    const float L = tr_lane_len(t, p->road);
    const float s = SDL_clamp(dir == 0 ? p->along - r->lane_from : r->lane_to - p->along, 3.0f, SDL_max(L - 3.0f, 3.0f));
    if (!lane_free(t, step, s, 9.0f)) return;
    const int i = free_vehicle(t);
    if (i < 0) return;
    start_vehicle(t, i, step, s, 0.0f, -1, TRAFFIC_VEHICLE_KIND_COUNT);
}

/* A route search for vehicle v from the end of its lane. */
static void route_vehicle(Traffic *t, TrafficVehicle *v)
{
    v->want_route = false;
    v->route_len = v->route_pos = 0;
    v->route_more = false;
    const int step = tr_step(v->road, v->dir);
    if (!v->exiting && v->dest_road == v->road && arrive_s(t, v, step) >= v->s + 1.0f) return;   /* there already: ahead in this lane */
    if (!v->exiting && v->dest_road < 0) return;
    const int j = tr_step_end(t, step);
    const TrafficEnd src = { .junction = j, .cost = 0.0f, .step = -1 };
    TrafficEnd dst[2];
    int n = 0;
    if (v->exiting) {
        dst[n++] = (TrafficEnd){ .junction = v->gate, .cost = 0.0f, .step = -1 };
    } else {
        const TrafficRoad *r = &t->roads[v->dest_road];
        dst[n++] = (TrafficEnd){ .junction = r->a, .cost = v->dest_along / r->limit, .step = tr_step(v->dest_road, 0) };
        dst[n++] = (TrafficEnd){ .junction = r->b, .cost = (r->length - v->dest_along) / r->limit, .step = tr_step(v->dest_road, 1) };
    }
    bool more = false;
    const int ban = t->junctions[j].degree > 1 ? v->road : -1;
    const int got = tr_search(t, &src, 1, dst, n, true, ban, v->route, TRAFFIC_ROUTE, &more);
    t->stats.searches++;
    if (got < 0) {   /* no way there: leave the town instead, or be gone */
        if (!v->keep && v->coarse) {
            despawn(t, v);
        } else if (!v->keep && t->gate_count > 0 && !v->exiting) {
            v->exiting = true;
            v->dest_road = -1;
            v->gate = t->gates[0];
            v->want_route = true;
        }
        return;
    }
    v->route_len = (Uint16)got;
    v->route_more = more;
}

/* The step's route searches, round robin from where the last step stopped. */
static void search_routes(Traffic *t, int budget)
{
    for (int n = 0; n < TRAFFIC_MAX_VEHICLES; n++) {
        const int i = (t->cursor_vehicle + n) % TRAFFIC_MAX_VEHICLES;
        TrafficVehicle *v = &t->vehicles[i];
        if (v->state != TRAFFIC_VEHICLE_DRIVING || !v->want_route) continue;
        if (budget <= 0) {
            t->stats.searches_waiting++;
            continue;
        }
        route_vehicle(t, v);
        budget--;
        t->cursor_vehicle = (i + 1) % TRAFFIC_MAX_VEHICLES;
    }
}

/* Parked vehicles whose time has come leave, while the roads want more; the rest wait on. */
static void leave_parking(Traffic *t, int *driving, int target)
{
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        TrafficVehicle *v = &t->vehicles[i];
        if (v->state != TRAFFIC_VEHICLE_PARKED || (double)v->until > t->clock) continue;
        if (*driving >= target || !lane_free(t, tr_step(v->road, v->dir), v->s, v->length + 4.0f)) {
            v->until = (float)t->clock + rng_float_range(&t->rng, 600.0f, 2400.0f);
            continue;
        }
        const int step = tr_step(v->road, v->dir);
        const float s = v->s;
        const Uint32 look = v->look;   /* the same car drives off */
        start_vehicle(t, i, step, s, 0.0f, -1, (TrafficVehicleKind)v->kind);
        v->look = look;
        v->pace = 0.85f + 0.25f * tr_hash01(look, 1, 0);
        (*driving)++;
    }
}

void tr_vehicles_step(Traffic *t, float dt, Vec2 eye)
{
    TrafficStats *st = &t->stats;
    int driving = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {   /* 1. full or coarse */
        TrafficVehicle *v = &t->vehicles[i];
        if (v->state != TRAFFIC_VEHICLE_DRIVING) continue;
        driving++;
        TrafficPose p;
        (void)traffic_vehicle_pose(t, i, &p);
        const float d = vec2_length(vec2_sub(p.pos, eye));
        v->coarse = v->coarse ? d > t->desc.full_radius : d > t->desc.full_radius * HYSTERESIS;
        if (v->coarse) release_hold(t, v);
        st->coarse += v->coarse ? 1 : 0;
    }
    sort_lanes(t);                                     /* 2. */
    claim_junctions(t);                                /* 3. */
    for (int l = 0; l < 2 * t->road_count; l++) {     /* 4. lane by lane, front first */
        for (int k = t->lane_first[l]; k < t->lane_first[l + 1]; k++) {
            const int i = t->lane_items[k];
            const TrafficVehicle *v = &t->vehicles[i];
            if (v->state != TRAFFIC_VEHICLE_DRIVING) continue;
            if (v->coarse && (t->steps + (Uint64)i) % TRAFFIC_COARSE_STEPS != 0) continue;
            move_vehicle(t, i, k > t->lane_first[l] ? t->lane_items[k - 1] : -1, v->coarse ? dt * (float)TRAFFIC_COARSE_STEPS : dt);
        }
    }
    search_routes(t, SDL_max(t->desc.searches / 2, 1));   /* 5. */
    st->target = (int)SDL_lroundf(traffic_demand_at(t->desc.demand, t->day_time) * (float)t->desc.vehicles);
    driving = 0;
    st->parked = st->arrived = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) {
        const Uint8 s = t->vehicles[i].state;
        driving += s == TRAFFIC_VEHICLE_DRIVING ? 1 : 0;
        st->parked += s == TRAFFIC_VEHICLE_PARKED ? 1 : 0;
        st->arrived += s == TRAFFIC_VEHICLE_ARRIVED ? 1 : 0;
    }
    leave_parking(t, &driving, st->target);
    if (driving < st->target) {
        t->spawn_budget = SDL_min(t->spawn_budget + t->desc.spawn_rate * dt, 4.0f);
        while (t->spawn_budget >= 1.0f && driving < st->target) {
            t->spawn_budget -= 1.0f;
            const int before = st->spawned;
            if (rng_float01(&t->rng) < LOT_SHARE) {
                spawn_at_lot(t);
            } else {
                spawn_at_gate(t);
            }
            if (st->spawned == before) break;
            driving++;
        }
    }
    st->driving = driving;
    st->claims = 0;
    for (int i = 0; i < TRAFFIC_MAX_VEHICLES; i++) st->claims += t->vehicles[i].holding >= 0 ? 1 : 0;
}

/* ---- The start ----------------------------------------------------------------------------- */

/* A random road of 'kinds' (bits of CityRoadKind) that vehicles use, or -1 after a few tries. */
static int random_road(Traffic *t, int kinds)
{
    for (int tries = 0; tries < 32 && t->road_count > 0; tries++) {
        const int r = rng_range(&t->rng, 0, t->road_count);
        if (t->roads[r].limit > 0.0f && (kinds & (1 << t->roads[r].kind)) != 0 && tr_lane_len(t, r) > 8.0f) return r;
    }
    return -1;
}

void tr_vehicles_init(Traffic *t)
{
    for (int n = 0; n < t->desc.parked; n++) {   /* parked along the streets */
        const int r = random_road(t, 1 << CITYPLAN_ROAD_RESIDENTIAL);
        if (r < 0) break;
        const int step = tr_step(r, rng_range(&t->rng, 0, 2));
        const TrafficVehicleKind kind = (TrafficVehicleKind)rng_range(&t->rng, TRAFFIC_HATCH, TRAFFIC_VAN + 1);
        const float len = traffic_vehicle_length(kind), L = tr_lane_len(t, r);
        const float s = rng_float_range(&t->rng, len * 0.5f, SDL_max(L - len * 0.5f, len * 0.5f));
        const int i = free_vehicle(t);
        if (i < 0 || !kerb_free(t, step, s, len, -1)) continue;
        start_vehicle(t, i, step, s, 0.0f, -1, kind);
        TrafficVehicle *v = &t->vehicles[i];
        v->state = TRAFFIC_VEHICLE_PARKED;
        v->want_route = false;
        v->until = rng_float_range(&t->rng, 300.0f, 9.0f * 3600.0f);
        t->stats.spawned--;
    }
    const int target = (int)SDL_lroundf(traffic_demand_at(t->desc.demand, t->day_time) * (float)t->desc.vehicles);
    const int all = ~(1 << CITYPLAN_ROAD_PATH);
    for (int n = 0; n < target; n++) {   /* on the roads, as the hour asks */
        const int r = random_road(t, all);
        if (r < 0) break;
        const int step = tr_step(r, rng_range(&t->rng, 0, 2));
        const float L = tr_lane_len(t, r);
        const float s = rng_float_range(&t->rng, 6.0f, SDL_max(L - 6.0f, 6.0f));
        if (!lane_free(t, step, s, 14.0f)) continue;
        const int i = free_vehicle(t);
        if (i < 0) break;
        start_vehicle(t, i, step, s, t->roads[r].limit * 0.6f, -1, TRAFFIC_VEHICLE_KIND_COUNT);
        t->stats.spawned--;
    }
}

int traffic_add_vehicle(Traffic *t, TrafficVehicleKind kind, int road, int dir, float s, int dest_road, float dest_along)
{
    if (t == NULL || !t->made || kind < 0 || kind >= TRAFFIC_VEHICLE_KIND_COUNT || road < 0 || road >= t->road_count || dest_road < 0 ||
        dest_road >= t->road_count || t->roads[road].limit <= 0.0f || t->roads[dest_road].limit <= 0.0f) {
        return -1;
    }
    const int step = tr_step(road, dir != 0 ? 1 : 0);
    if (!lane_free(t, step, s, traffic_vehicle_length(kind) * 0.5f + TRAFFIC_MIN_GAP)) return -1;
    const int i = free_vehicle(t);
    if (i < 0) return -1;
    start_vehicle(t, i, step, s, 0.0f, -1, kind);
    TrafficVehicle *v = &t->vehicles[i];
    v->keep = true;
    v->exiting = false;
    v->dest_road = dest_road;
    v->dest_lot = -1;
    v->dest_along = SDL_clamp(dest_along, 0.0f, t->roads[dest_road].length);
    return i;
}
