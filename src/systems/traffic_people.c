/* =============================================================================
 * systems/traffic_people.c: the people: their routines and their walks
 * (see systems/traffic.h)
 *
 * A DAY'S TRIPS come from the person's seed, worked out when asked (nothing
 * stored): a worker goes to work between 6:30 and 9:00 and comes home
 * eight to nine and a half hours later, a third of them by a shop; someone
 * with no work goes to a shop once in the day and home again. Inside, a
 * person waits for its next trip's hour; then it asks for a route, and
 * when it has one it walks it.
 *
 * A WALK is a chain of straight LEGS: out of the door down to the pavement;
 * along each road's pavement to the corner at the next junction; across
 * to the next road's pavement (to the nearer of its two sides, or to the
 * destination's side for the last road: crossing the road there if need
 * be); along the last pavement to the destination's front; in at its door.
 * A route is a list of roads walked (road * 2 + 0 towards b, 1 towards a),
 * searched from both ends of the starting road to both ends of the last.
 * ============================================================================= */

#include "systems/traffic_internal.h"

#include <SDL3/SDL.h>

static const float HOUR = 3600.0f;
static const float JUST_LEFT = 1200.0f;       /* seconds: at the start, a trip begun this recently is walked */
static const float CROSS_WAIT = 12.0f;        /* seconds a person waits at most for a crossing vehicle */
static const float CROSS_LONG = 3.0f;         /* metres: a crossing this long crosses a carriageway */
static const float WORKERS = 0.65f;           /* the share of people with a workplace */

/* Trip 'k' of person p's day: its hour (out 'time', seconds after
 * midnight) and the lot it goes to (out 'lot'); false: no such trip. */
static bool trip(const TrafficPerson *p, int k, float *time, int *lot)
{
    const float h0 = tr_hash01(p->look, 10, 0), h1 = tr_hash01(p->look, 11, 0), h2 = tr_hash01(p->look, 12, 0);
    const float h3 = tr_hash01(p->look, 13, 0);
    if (p->work >= 0) {
        const float leave = 6.5f * HOUR + 2.5f * HOUR * h0, back = leave + 8.0f * HOUR + 1.5f * HOUR * h1;
        const bool shopper = h2 < 0.35f && p->shop >= 0;
        const float times[3] = { leave, back, back + 0.5f * HOUR + 0.5f * HOUR * h3 };
        const int lots[3] = { p->work, shopper ? p->shop : p->home, p->home };
        if (k < 0 || k >= (shopper ? 3 : 2)) return false;
        *time = times[k];
        *lot = lots[k];
        return true;
    }
    if (p->shop < 0 || k < 0 || k > 1) return false;
    const float out = 9.0f * HOUR + 9.0f * HOUR * h0;
    *time = k == 0 ? out : out + 0.6f * HOUR + HOUR * h1;
    *lot = k == 0 ? p->shop : p->home;
    return true;
}

/* ---- The start --------------------------------------------------------------------- */

void tr_people_init(Traffic *t)
{
    if (t->home_count == 0) return;
    for (int n = 0; n < t->desc.people; n++) {
        TrafficPerson *p = &t->people[n];
        p->look = rng_u32(&t->rng);
        p->home = t->homes[rng_range(&t->rng, 0, t->home_count)];
        p->work = t->work_count > 0 && rng_float01(&t->rng) < WORKERS ? t->works[rng_range(&t->rng, 0, t->work_count)] : -1;
        p->shop = t->shop_count > 0 ? t->shops[rng_range(&t->rng, 0, t->shop_count)] : -1;
        p->pace = 1.1f + 0.45f * tr_hash01(p->look, 2, 0);
        p->lane = 0.3f + 0.45f * tr_hash01(p->look, 3, 0);
        p->state = TRAFFIC_PERSON_INSIDE;
        p->at = p->home;
        p->road = p->junction = -1;
        float time;
        int lot, prev = p->home;
        for (int k = 0; trip(p, k, &time, &lot) && time <= t->day_time; k++) {   /* where the day has taken it */
            if (t->day_time - time < JUST_LEFT) {   /* it left just now: it is on its way */
                p->at = prev;
                p->task = k;
                break;
            }
            prev = lot;
            p->at = lot;
            p->task = k + 1;
        }
    }
}

/* ---- Walking -------------------------------------------------------------------------- */

/* Starts the straight leg from where p is (the end of its last leg) to 'to'. */
static void leg_to(TrafficPerson *p, Vec2 to, TrafficWalk walk)
{
    p->from = p->to;
    p->to = to;
    p->walk = (Uint8)walk;
    p->leg = vec2_length(vec2_sub(to, p->from));
}

/* The pavement leg of route step k: to the next corner, or (the last) to the destination's front. */
static void pavement_leg(const Traffic *t, TrafficPerson *p, int k)
{
    const int step = p->route[k];
    p->road = tr_step_road(step);
    if (k == p->route_len - 1) {
        const TrafficPlace *d = &t->places[p->at];
        p->arriving = true;
        leg_to(p, tr_pavement_at(t, p->road, p->side, d->along, p->lane), TRAFFIC_WALK_PAVEMENT);
        return;
    }
    leg_to(p, tr_corner(t, p->road, p->side, tr_step_end(t, step), p->lane), TRAFFIC_WALK_PAVEMENT);
}

/* The crossing at the end of route step p->route_pos onto the next step's road. */
static void crossing_leg(const Traffic *t, TrafficPerson *p)
{
    const int j = tr_step_end(t, p->route[p->route_pos]);
    p->route_pos++;
    const int road = tr_step_road(p->route[p->route_pos]);
    int side;
    if (p->route_pos == p->route_len - 1) {
        side = t->places[p->at].side;   /* the destination's side */
    } else {
        const Vec2 c0 = tr_corner(t, road, 0, j, p->lane), c1 = tr_corner(t, road, 1, j, p->lane);
        side = vec2_length(vec2_sub(c0, p->to)) <= vec2_length(vec2_sub(c1, p->to)) ? 0 : 1;
    }
    p->junction = j;
    p->road = road;
    p->side = (Uint8)side;
    leg_to(p, tr_corner(t, road, side, j, p->lane), TRAFFIC_WALK_CROSSING);
}

/* The leg after the one just finished; false when p went in at its destination's door. */
static bool next_leg(Traffic *t, TrafficPerson *p)
{
    switch ((TrafficWalk)p->walk) {
    case TRAFFIC_WALK_DOOR:
        if (p->arriving) {   /* in at the door */
            p->state = TRAFFIC_PERSON_INSIDE;
            p->arriving = false;
            p->road = p->junction = -1;
            p->trips++;
            p->task++;
            return false;
        }
        pavement_leg(t, p, 0);
        return true;
    case TRAFFIC_WALK_PAVEMENT:
        if (p->arriving) {
            leg_to(p, t->places[p->at].door, TRAFFIC_WALK_DOOR);
            return true;
        }
        crossing_leg(t, p);
        return true;
    case TRAFFIC_WALK_CROSSING:
    default:
        pavement_leg(t, p, p->route_pos);
        return true;
    }
}

/* Walks p on by 'dt' seconds (a crossing waits while a vehicle crosses the junction). */
static void walk(Traffic *t, TrafficPerson *p, float dt)
{
    if (p->walk == TRAFFIC_WALK_CROSSING && p->u == 0.0f && p->leg > CROSS_LONG && !p->coarse && tr_junction_busy(t, p->junction) &&
        p->wait < CROSS_WAIT) {
        p->wait += dt;
        return;
    }
    p->wait = 0.0f;
    p->u += p->pace * dt;
    for (int legs = 0; legs < 8 && p->u >= p->leg; legs++) {   /* a long step may finish short legs */
        const float extra = p->u - p->leg;
        if (!next_leg(t, p)) return;
        p->u = extra;
        if (p->walk == TRAFFIC_WALK_CROSSING && p->leg > CROSS_LONG && !p->coarse && tr_junction_busy(t, p->junction)) {
            p->u = 0.0f;   /* at the kerb: wait for the next step */
            return;
        }
    }
}

/* A route for p from the lot it is leaving to p->at, and the walk started; false: no way. */
static bool route_person(Traffic *t, TrafficPerson *p)
{
    const TrafficPlace *o = &t->places[p->from_lot], *d = &t->places[p->at];
    if (o->road < 0 || d->road < 0) return false;
    bool more = false;
    if (o->road == d->road && o->side == d->side) {
        p->route[0] = (Sint16)tr_step(o->road, d->along >= o->along ? 0 : 1);
        p->route_len = 1;
    } else {
        const TrafficRoad *ro = &t->roads[o->road], *rd = &t->roads[d->road];
        const TrafficEnd src[2] = { { ro->a, o->along, tr_step(o->road, 1) }, { ro->b, ro->length - o->along, tr_step(o->road, 0) } };
        const TrafficEnd dst[2] = { { rd->a, d->along, tr_step(d->road, 0) }, { rd->b, rd->length - d->along, tr_step(d->road, 1) } };
        const int got = tr_search(t, src, 2, dst, 2, false, -1, p->route, TRAFFIC_ROUTE, &more);
        t->stats.searches++;
        if (got < 2 || more) return false;   /* no way, or too far to walk */
        p->route_len = (Uint16)got;
    }
    p->route_pos = 0;
    p->state = TRAFFIC_PERSON_WALKING;
    p->road = o->road;
    p->side = (Uint8)o->side;
    p->arriving = false;
    p->wait = 0.0f;
    p->u = 0.0f;
    p->to = o->door;
    leg_to(p, tr_pavement_at(t, o->road, o->side, o->along, p->lane), TRAFFIC_WALK_DOOR);
    return true;
}

/* An inside person whose trip's hour has come asks for a route. */
static void wake(const Traffic *t, TrafficPerson *p)
{
    if (p->day < t->day) {   /* a new day: its trips again */
        p->day = t->day;
        p->task = 0;
    }
    float time;
    int lot;
    while (trip(p, p->task, &time, &lot) && t->day_time >= time) {
        if (lot != p->at && lot >= 0) {
            p->from_lot = p->at;
            p->at = lot;
            p->want_route = true;
            return;
        }
        p->task++;   /* already there */
    }
}

/* The waiting people's route searches, round robin, 'budget' at most. */
static void search_people(Traffic *t, int budget)
{
    for (int n = 0; n < t->desc.people; n++) {
        const int i = (t->cursor_person + n) % t->desc.people;
        TrafficPerson *p = &t->people[i];
        if (!p->want_route) continue;
        if (budget <= 0) {
            t->stats.searches_waiting++;
            continue;
        }
        budget--;
        p->want_route = false;
        t->cursor_person = (i + 1) % t->desc.people;
        if (!route_person(t, p)) {   /* no way: the trip is given up; it stays where it was */
            p->at = p->from_lot;
            p->task++;
        }
    }
}

void tr_people_step(Traffic *t, float dt, Vec2 eye)
{
    TrafficStats *st = &t->stats;
    st->walking = st->inside = 0;
    for (int i = 0; i < t->desc.people; i++) {
        TrafficPerson *p = &t->people[i];
        if (p->state == TRAFFIC_PERSON_FREE) continue;
        const Vec2 at = p->state == TRAFFIC_PERSON_WALKING ? p->to : t->places[p->at].door;
        p->coarse = vec2_length(vec2_sub(at, eye)) > t->desc.full_radius;
        st->coarse += p->coarse ? 1 : 0;
        if (!p->coarse || (t->steps + (Uint64)i) % TRAFFIC_COARSE_STEPS == 0) {
            const float pdt = p->coarse ? dt * (float)TRAFFIC_COARSE_STEPS : dt;
            if (p->state == TRAFFIC_PERSON_INSIDE && !p->want_route) {
                wake(t, p);
            } else if (p->state == TRAFFIC_PERSON_WALKING) {
                walk(t, p, pdt);
            }
        }
        st->walking += p->state == TRAFFIC_PERSON_WALKING ? 1 : 0;
        st->inside += p->state == TRAFFIC_PERSON_INSIDE ? 1 : 0;
    }
    search_people(t, SDL_max(t->desc.searches - st->searches, 1));
}
