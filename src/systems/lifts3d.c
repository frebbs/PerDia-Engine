/* =============================================================================
 * systems/lifts3d.c: lifts and moving platforms (see systems/lifts3d.h)
 *
 * Each tick, for every lift in the pool's order: count its riders, decide
 * whether it sets off (its mode), then take one step towards its stop. A
 * step is first TESTED against every body (a rider must fit where it is
 * carried; any other body must not be in the moved brush); a body in the
 * way stops the step (reverse or crush), else the offset moves and the
 * riders get the step as their carry.
 * ============================================================================= */
#include "systems/lifts3d.h"

#include <SDL3/SDL.h>
#include "systems/nav3d.h"

/* Metres: a body's bottom this far below to this far above the lift's top stands on it. */
static const float RIDE_BELOW = 0.1f, RIDE_ABOVE = 0.2f;
/* Metres: a body must be this deep inside the moved brush to be in the way (touching is not). */
static const float IN_WAY = 0.02f;
/* Metres: a stop's barrier for the walking map, over its top. */
static const float BARRIER_LOW = 0.05f, BARRIER_HIGH = 0.5f;

void lifts3_init(Lifts3 *ls)
{
    SDL_memset(ls, 0, sizeof *ls);   /* sizeof *ls: the whole pool */
}

int lifts3_add(Lifts3 *ls, Vec3 mins, Vec3 maxs, int material)
{
    if (ls->count >= LIFTS3_MAX) {
        ls->dropped++;
        return -1;
    }
    Lift3 *l = &ls->items[ls->count];
    *l = (Lift3){ .active = true, .stop_count = 1, .mode = LIFT3_CALLED, .blocked = LIFT3_REVERSE, .speed = 2.0f,
                  .wait = 2.0f, .crush = 10, .at = 0 };
    Brush3 slab;
    brush3_box(&slab, mins, maxs, material);
    mover3_init(&l->mover, &slab);   /* copied: 'slab' goes at the end of this call */
    return ls->count++;
}

int lifts3_add_stop(Lifts3 *ls, int k, Vec3 offset)
{
    if (k < 0 || k >= ls->count || ls->items[k].stop_count >= LIFTS3_STOPS) {
        ls->dropped++;
        return -1;
    }
    Lift3 *l = &ls->items[k];
    l->stops[l->stop_count] = offset;
    return l->stop_count++;
}

static void emit(Lifts3 *ls, Lift3EventKind kind, int k, int stop, int body, int amount)
{
    if (ls->event_count >= LIFTS3_EVENTS) {
        ls->dropped++;
        return;
    }
    const Lift3 *l = &ls->items[k];
    const Vec3 lo = vec3_add(l->mover.shape.mins, l->mover.offset), hi = vec3_add(l->mover.shape.maxs, l->mover.offset);
    const Vec3 top = vec3((lo.x + hi.x) * 0.5f, hi.y, (lo.z + hi.z) * 0.5f);
    ls->events[ls->event_count++] = (Lift3Event){ kind, k, stop, body, amount, top };
}

/* True if the body's box overlaps the lift's brush at 'offset' across, by more than 'by' on x and z. */
static bool over(const Lift3 *l, const Lift3Body *b, Vec3 offset, float by)
{
    const Vec3 lo = vec3_add(l->mover.shape.mins, offset), hi = vec3_add(l->mover.shape.maxs, offset);
    return b->hi.x - lo.x > by && hi.x - b->lo.x > by && b->hi.z - lo.z > by && hi.z - b->lo.z > by;
}

/* True if the body stands on the lift's top at 'offset' (see the header: RIDERS). */
static bool rides(const Lift3 *l, const Lift3Body *b, Vec3 offset, bool going_up)
{
    if (!over(l, b, offset, 0.0f)) return false;
    const float gap = b->lo.y - (l->mover.shape.maxs.y + offset.y);
    return gap >= -RIDE_BELOW && gap <= RIDE_ABOVE && (b->grounded || going_up);
}

/* True if the body is inside the lift's brush at 'offset', deeper than IN_WAY on every axis. */
static bool in_way(const Lift3 *l, const Lift3Body *b, Vec3 offset)
{
    const Vec3 lo = vec3_add(l->mover.shape.mins, offset), hi = vec3_add(l->mover.shape.maxs, offset);
    return over(l, b, offset, IN_WAY) && b->hi.y - lo.y > IN_WAY && hi.y - b->lo.y > IN_WAY;
}

/* True if a rider's box fits where the step 'delta' carries it (the game's trace says). */
static bool rider_fits(const PmoveWorld *world, const Lift3Body *b, Vec3 delta)
{
    if (world == NULL || world->trace == NULL) return true;
    const Vec3 half = vec3_scale(vec3_sub(b->hi, b->lo), 0.5f);
    /* Raised a little off the top, so the lift under it (not yet moved) is not met. */
    const Vec3 start = vec3_add(vec3_scale(vec3_add(b->lo, b->hi), 0.5f), vec3(0, 0.02f, 0));
    Trace3 t;
    world->trace(world->user, start, vec3_add(start, delta), half, &t);
    return !t.start_solid && t.fraction >= 0.999f;
}

static void set_off(Lifts3 *ls, int k, int to)
{
    Lift3 *l = &ls->items[k];
    if (to < 0 || to >= l->stop_count || (l->at == to)) return;
    if (l->at >= 0) {
        emit(ls, LIFT3_EV_LEFT, k, l->at, -1, 0);
        l->from = l->at;
        l->relink = true;
    }
    /* Moving already: it turns to the new stop from where it is; 'from' stays. */
    l->at = -1;
    l->to = to;
}

/* Counts the riders resting on lift k and lets its mode send it off. */
static void decide(Lifts3 *ls, int k, const Lift3Body *bodies, int count, float dt)
{
    Lift3 *l = &ls->items[k];
    int riders = 0;
    for (int i = 0; i < count; i++) riders += rides(l, &bodies[i], l->mover.offset, false) ? 1 : 0;
    if ((riders > 0) != (l->riders > 0)) {   /* someone stepped on, or the last one off: the clock starts again */
        l->timer = 0.0f;
        l->boarded = riders > 0;
    }
    l->riders = riders;
    if (l->at < 0) return;
    l->timer += dt;
    if (l->held) return;
    const int last = l->stop_count - 1;
    if (l->mode == LIFT3_RIDE && l->timer >= l->wait) {
        if (riders > 0 && l->boarded) set_off(ls, k, l->at == last ? 0 : last);
        else if (riders == 0 && l->at != 0) set_off(ls, k, 0);
    } else if (l->mode == LIFT3_LOOP && l->timer >= l->wait && l->stop_count > 1) {
        set_off(ls, k, (l->at + 1) % l->stop_count);
    }
}

/* The first body in the way of lift k's step to 'next' (riders: carried into a solid), -1 none. */
static int blocker(const Lift3 *l, const Lift3Body *bodies, int count, const PmoveWorld *world, Vec3 next)
{
    const Vec3 delta = vec3_sub(next, l->mover.offset);
    const bool up = delta.y > 0.0f;
    for (int i = 0; i < count; i++) {
        const Lift3Body *b = &bodies[i];
        if (b->on >= 0) continue;   /* carried by a lift before this one: that lift's business */
        if (rides(l, b, l->mover.offset, up)) {
            if ((up || delta.x != 0.0f || delta.z != 0.0f) && !rider_fits(world, b, delta)) return i;
        } else if (in_way(l, b, next)) {
            return i;
        }
    }
    return -1;
}

/* One step of a moving lift k. */
static void step(Lifts3 *ls, int k, Lift3Body *bodies, int count, const PmoveWorld *world, float dt)
{
    Lift3 *l = &ls->items[k];
    const Vec3 target = l->stops[l->to], gap = vec3_sub(target, l->mover.offset);
    const float dist = vec3_length(gap), stride = l->speed * dt;
    const bool arrives = dist <= stride;
    const Vec3 next = arrives ? target : vec3_add(l->mover.offset, vec3_scale(gap, stride / dist));
    const int in = blocker(l, bodies, count, world, next);
    if (in >= 0) {
        if (l->blocked == LIFT3_REVERSE) {
            const int back = l->from;
            l->from = l->to;
            l->to = back;
            emit(ls, LIFT3_EV_BLOCKED, k, -1, bodies[in].id, 0);
        } else {
            l->crush_clock -= dt;
            if (l->crush_clock <= 0.0f) {
                emit(ls, LIFT3_EV_CRUSH, k, -1, bodies[in].id, l->crush);
                l->crush_clock += LIFTS3_CRUSH_PERIOD;
            }
        }
        return;
    }
    l->crush_clock = 0.0f;
    const Vec3 delta = vec3_sub(next, l->mover.offset);
    const bool up = delta.y > 0.0f;
    for (int i = 0; i < count; i++) {
        Lift3Body *b = &bodies[i];
        if (b->on < 0 && rides(l, b, l->mover.offset, up)) {
            b->carry = delta;
            b->on = k;
        }
    }
    l->mover.offset = next;
    if (arrives) {
        l->at = l->to;
        l->timer = 0.0f;
        l->boarded = false;   /* who came along did not step on here */
        l->relink = true;
        emit(ls, LIFT3_EV_ARRIVED, k, l->at, -1, 0);
    }
}

void lifts3_tick(Lifts3 *ls, Lift3Body *bodies, int count, const PmoveWorld *world, float dt)
{
    ls->event_count = 0;
    if (bodies == NULL) count = 0;
    for (int i = 0; i < count; i++) {
        bodies[i].carry = vec3(0, 0, 0);
        bodies[i].on = -1;
    }
    for (int k = 0; k < ls->count; k++) {
        Lift3 *l = &ls->items[k];
        if (!l->active) continue;
        l->prev_offset = l->mover.offset;
        decide(ls, k, bodies, count, dt);
        if (l->at < 0 && !l->paused) step(ls, k, bodies, count, world, dt);
        else {
            for (int i = 0; i < count; i++) {   /* resting: its riders stand on it, carried nowhere */
                if (bodies[i].on < 0 && rides(l, &bodies[i], l->mover.offset, false)) bodies[i].on = k;
            }
        }
    }
}

void lifts3_go(Lifts3 *ls, int k, int stop)
{
    if (k < 0 || k >= ls->count || stop < 0 || stop >= ls->items[k].stop_count) return;
    Lift3 *l = &ls->items[k];
    l->paused = false;
    if (l->at < 0 && l->to == stop) return;
    if (l->at < 0) {   /* turning back mid-way: the stop it heads from is the one it was going to */
        l->from = l->to;
        l->to = stop;
        return;
    }
    set_off(ls, k, stop);
}

void lifts3_hold(Lifts3 *ls, int k, bool held)
{
    if (k < 0 || k >= ls->count) return;
    Lift3 *l = &ls->items[k];
    l->held = held;
    l->paused = held;   /* held while moving: it stops where it is until sent (lifts3_go) or let go */
    l->timer = 0.0f;
}

int lifts3_target(const Lifts3 *ls, int k)
{
    if (k < 0 || k >= ls->count) return -1;
    return ls->items[k].at >= 0 ? ls->items[k].at : ls->items[k].to;
}

Vec3 lifts3_offset_between(const Lifts3 *ls, int k, float alpha)
{
    if (k < 0 || k >= ls->count) return vec3(0, 0, 0);
    return vec3_lerp(ls->items[k].prev_offset, ls->items[k].mover.offset, SDL_clamp(alpha, 0.0f, 1.0f));
}

void lifts3_trace(const Lifts3 *ls, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half)
{
    for (int k = 0; k < ls->count && !t->all_solid; k++) {
        const Lift3 *l = &ls->items[k];
        if (l->active) mover3_clip(t, &l->mover.shape, l->mover.offset, first_hit + k, start, end, half);
    }
}

void lifts3_trace_stops(const Lifts3 *ls, Trace3 *t, int hit, Vec3 start, Vec3 end, Vec3 half)
{
    for (int k = 0; k < ls->count && !t->all_solid; k++) {
        const Lift3 *l = &ls->items[k];
        for (int s = 0; l->active && s < l->stop_count; s++) mover3_clip(t, &l->mover.shape, l->stops[s], hit, start, end, half);
    }
}

bool lifts3_point_solid(const Lifts3 *ls, Vec3 p, float margin)
{
    for (int k = 0; k < ls->count; k++) {
        const Lift3 *l = &ls->items[k];
        if (l->active && mover3_contains(&l->mover.shape, l->mover.offset, p, margin)) return true;
    }
    return false;
}

int lifts3_floors(const Lifts3 *ls, float x, float z, float *tops, int max)
{
    int n = 0;
    for (int k = 0; k < ls->count; k++) {
        const Lift3 *l = &ls->items[k];
        if (!l->active) continue;
        for (int s = 0; s < l->stop_count && n < max; s++) {
            const Vec3 lo = vec3_add(l->mover.shape.mins, l->stops[s]), hi = vec3_add(l->mover.shape.maxs, l->stops[s]);
            if (x >= lo.x && x <= hi.x && z >= lo.z && z <= hi.z) tops[n++] = hi.y;
        }
    }
    return n;
}

int lifts3_barrier_count(void)
{
    return LIFTS3_MAX * LIFTS3_STOPS;
}

bool lifts3_barrier(const Lifts3 *ls, int i, Vec3 *lo, Vec3 *hi)
{
    const int k = i / LIFTS3_STOPS, s = i % LIFTS3_STOPS;
    if (i < 0 || k >= ls->count || !ls->items[k].active || s >= ls->items[k].stop_count) return false;
    const Lift3 *l = &ls->items[k];
    if (l->at == s) return false;   /* resting there: the way across is open */
    const Vec3 a = vec3_add(l->mover.shape.mins, l->stops[s]), b = vec3_add(l->mover.shape.maxs, l->stops[s]);
    *lo = vec3(a.x, b.y + BARRIER_LOW, a.z);
    *hi = vec3(b.x, b.y + BARRIER_HIGH, b.z);
    return true;
}

int lifts3_relink(Lifts3 *ls, struct Nav3d *nav, const struct Nav3dWorld *w)
{
    int relinked = 0;
    for (int k = 0; k < ls->count; k++) {
        Lift3 *l = &ls->items[k];
        if (!l->relink) continue;
        l->relink = false;
        relinked++;
        if (nav == NULL || w == NULL) continue;
        /* The box it travels in: its brush at every stop, and a body's height over the top. */
        Vec3 lo = l->mover.shape.mins, hi = l->mover.shape.maxs;
        for (int s = 0; s < l->stop_count; s++) {
            const Vec3 a = vec3_add(l->mover.shape.mins, l->stops[s]), b = vec3_add(l->mover.shape.maxs, l->stops[s]);
            lo = vec3(SDL_min(lo.x, a.x), SDL_min(lo.y, a.y), SDL_min(lo.z, a.z));
            hi = vec3(SDL_max(hi.x, b.x), SDL_max(hi.y, b.y), SDL_max(hi.z, b.z));
        }
        nav3d_relink_box(nav, w, lo, vec3_add(hi, vec3(0, 2.5f, 0)));
    }
    return relinked;
}
