/* =============================================================================
 * systems/links3d.c: the link table (see systems/links3d.h)
 *
 * A signal (a source's kind and index) goes to every link listening to it;
 * a link counts it, and once it has its count it FIRES: its act is decided
 * (a toggle's turn), then done now or queued for its delay. Doing an act on
 * a LINK target is a signal to that link, so a chain is a recursion, at
 * most LINKS3_MAX deep: every link fires at most once a tick (fired_tick),
 * so no signal is passed on twice by one link in one tick and the recursion
 * ends.
 * ============================================================================= */
#include "systems/links3d.h"

#include <SDL3/SDL.h>

/* ---- Sets ----------------------------------------------------------------- */

void link3_set_add(Link3Set *s, int i)
{
    if (i >= 0 && i < LINK3_SET_BITS) s->bits[i / 64] |= (Uint64)1 << (i % 64);
}

bool link3_set_has(const Link3Set *s, int i)
{
    return i >= 0 && i < LINK3_SET_BITS && (s->bits[i / 64] & ((Uint64)1 << (i % 64))) != 0;
}

int link3_set_size(const Link3Set *s)
{
    int n = 0;
    for (int i = 0; i < LINK3_SET_BITS; i++) n += link3_set_has(s, i) ? 1 : 0;
    return n;
}

/* ---- The table -------------------------------------------------------------- */

Link3 link3_make(Link3From from, int source, Link3To to, int target, Link3Act act)
{
    Link3 l = { .from = from, .any_source = source < 0, .count = 1, .to = to, .act = act, .mode = LINK3_ONCE };
    link3_set_add(&l.sources, source);
    link3_set_add(&l.targets, target);
    return l;
}

void links3_init(Links3 *ls)
{
    SDL_memset(ls, 0, sizeof *ls);   /* sizeof *ls: the whole table, every array in it */
}

int links3_add(Links3 *ls, const Link3 *l)
{
    if (ls->count >= LINKS3_MAX) {
        ls->dropped++;
        return -1;
    }
    Link3 *n = &ls->links[ls->count];
    *n = *l;   /* a struct copy: the sets' words come along */
    n->active = true;
    n->enabled = true;
    n->spent = n->flipped = false;
    n->counted = 0;
    n->clock = n->waiting = 0.0f;
    n->fired_tick = 0;
    n->fired = 0;
    return ls->count++;
}

void links3_signal(Links3 *ls, Link3From from, int index)
{
    if (ls->signal_count >= LINKS3_SIGNALS) {
        ls->dropped++;
        return;
    }
    ls->signals[ls->signal_count++] = (Link3Signal){ from, index };
}

Link3Act link3_opposite(Link3Act act)
{
    if (act == LINK3_ON) return LINK3_OFF;
    if (act == LINK3_OFF) return LINK3_ON;
    return act;
}

static void signal_link(Links3 *ls, const Links3World *w, int k);

static void note(Links3 *ls, int link, Link3To to, int index, Link3Act act)
{
    if (ls->event_count >= LINKS3_EVENTS) {
        ls->dropped++;
        return;
    }
    ls->events[ls->event_count++] = (Link3Event){ link, to, index, act, ls->links[link].value };
}

/* ---- The acts, one target kind each ----------------------------------------------- */

static void act_door(Doors3 *ds, int i, Link3Act act, int value)
{
    if (ds == NULL || i >= ds->count) return;
    Door3Hold hold = DOOR3_FREE;
    switch (act) {
    case LINK3_ON:     hold = DOOR3_HELD_OPEN; break;
    case LINK3_OFF:    hold = DOOR3_HELD_SHUT; break;
    case LINK3_TOGGLE: hold = ds->doors[i].held == DOOR3_HELD_OPEN ? DOOR3_HELD_SHUT : DOOR3_HELD_OPEN; break;
    case LINK3_SET:    hold = (Door3Hold)SDL_clamp(value, 0, 2); break;
    case LINK3_FREE:
    default:           hold = DOOR3_FREE; break;
    }
    doors3_set_hold(ds, i, hold);
}

static void act_lift(Lifts3 *lf, int i, Link3Act act, int value)
{
    if (lf == NULL || i >= lf->count) return;
    const int last = lf->items[i].stop_count - 1;
    switch (act) {
    case LINK3_ON:     lifts3_go(lf, i, last); break;
    case LINK3_OFF:    lifts3_go(lf, i, 0); break;
    case LINK3_TOGGLE: lifts3_go(lf, i, lifts3_target(lf, i) == 0 ? last : 0); break;
    case LINK3_SET:    lifts3_go(lf, i, value); break;
    case LINK3_FREE:
    default:           lifts3_hold(lf, i, false); break;
    }
}

static void act_lamp(Lamps3 *lm, int i, Link3Act act, int value)
{
    if (lm == NULL || i >= lm->count) return;
    if (act == LINK3_ON) lamps3_set(lm, i, true);
    else if (act == LINK3_OFF) lamps3_set(lm, i, false);
    else if (act == LINK3_TOGGLE) lamps3_set(lm, i, !lm->items[i].on);
    else if (act == LINK3_SET) lamps3_set_pattern(lm, i, (Lamp3Pattern)value);
}

static void act_switch(Switches3 *ss, int i, Link3Act act, int value)
{
    if (ss == NULL || i >= ss->count) return;
    if (act == LINK3_ON) switches3_set(ss, i, true);
    else if (act == LINK3_OFF) switches3_set(ss, i, false);
    else if (act == LINK3_TOGGLE) switches3_set(ss, i, !ss->items[i].on);
    else if (act == LINK3_FREE) switches3_lock(ss, i, false);
    else if (act == LINK3_SET) switches3_lock(ss, i, value != 0);
}

static void act_walker(Walkers3 *ws, int i, Link3Act act)
{
    if (ws == NULL || i >= WALKERS3_MAX) return;
    if (act == LINK3_ON) walkers3_wake(ws, i);
    else if (act == LINK3_OFF) walkers3_hold(ws, i, true);
    else if (act == LINK3_FREE) walkers3_hold(ws, i, false);
}

static void act_link(Links3 *ls, const Links3World *w, int i, Link3Act act)
{
    if (i >= ls->count) return;
    Link3 *l = &ls->links[i];
    switch (act) {
    case LINK3_ON:     signal_link(ls, w, i); break;
    case LINK3_OFF:    l->enabled = false; break;
    case LINK3_TOGGLE: l->enabled = !l->enabled; break;
    case LINK3_FREE:
        l->enabled = true;
        l->spent = l->flipped = false;
        l->counted = 0;
        l->clock = l->waiting = 0.0f;
        break;
    default: break;
    }
}

/* Link k's act on every one of its targets, in index order. */
static void apply(Links3 *ls, const Links3World *w, int k, Link3Act act)
{
    /* Copied: a chained act may change ls->links[k]'s state (not its rule) while this runs. */
    const Link3 l = ls->links[k];
    for (int i = 0; i < LINK3_SET_BITS; i++) {
        if (!link3_set_has(&l.targets, i)) continue;
        note(ls, k, l.to, i, act);
        switch (l.to) {
        case LINK3_TO_DOOR:   act_door(w->doors, i, act, l.value); break;
        case LINK3_TO_LIFT:   act_lift(w->lifts, i, act, l.value); break;
        case LINK3_TO_LAMP:   act_lamp(w->lamps, i, act, l.value); break;
        case LINK3_TO_SWITCH: act_switch(w->switches, i, act, l.value); break;
        case LINK3_TO_WALKER: act_walker(w->walkers, i, act); break;
        case LINK3_TO_LINK:   act_link(ls, w, i, act); break;
        case LINK3_TO_GAME:
        default:              break;   /* the event says it */
        }
    }
}

static void delay_act(Links3 *ls, int k, Link3Act act)
{
    for (int p = 0; p < LINKS3_PENDING; p++) {
        if (ls->pending[p].active) continue;
        ls->pending[p] = (Link3Pending){ true, k, act, ls->links[k].delay, ls->tick };
        return;
    }
    ls->dropped++;
}

static void fire(Links3 *ls, const Links3World *w, int k)
{
    Link3 *l = &ls->links[k];
    l->fired_tick = ls->tick;
    l->fired++;
    if (l->mode == LINK3_ONCE) l->spent = true;
    l->waiting = l->wait;
    Link3Act act = l->act;
    if (l->mode == LINK3_TOGGLES) {
        if (l->flipped) act = link3_opposite(act);
        l->flipped = !l->flipped;
    }
    if (l->delay > 0.0f) delay_act(ls, k, act);
    else apply(ls, w, k, act);
}

/* One signal reaching link k. */
static void signal_link(Links3 *ls, const Links3World *w, int k)
{
    Link3 *l = &ls->links[k];
    if (!l->active || !l->enabled || l->spent || l->waiting > 0.0f) return;
    if (l->fired_tick == ls->tick && ls->tick != 0) return;   /* once a tick: a cycle stops here */
    if (++l->counted < SDL_max(l->count, 1)) return;
    l->counted = 0;
    fire(ls, w, k);
}

/* One signal of 'from' for index 'index', to every link listening, in the table's order. */
static void signal_all(Links3 *ls, const Links3World *w, Link3From from, int index)
{
    for (int k = 0; k < ls->count; k++) {
        const Link3 *l = &ls->links[k];
        if (l->active && l->from == from && (l->any_source || link3_set_has(&l->sources, index))) signal_link(ls, w, k);
    }
}

/* ---- The tick ---------------------------------------------------------------- */

/* The delayed acts: aged (not those made this tick), the due ones done. */
static void age_pending(Links3 *ls, const Links3World *w, float dt)
{
    for (int p = 0; p < LINKS3_PENDING; p++) {
        Link3Pending *q = &ls->pending[p];
        if (!q->active || q->born == ls->tick) continue;
        q->left -= dt;
        if (q->left > 1e-6f) continue;   /* a hair over 0 is due: delays are sums of dt, rounded */
        q->active = false;
        apply(ls, w, q->link, q->act);
    }
}

/* The clocks: START on the first tick, TIMER every period, and the waits. */
static void clocks(Links3 *ls, const Links3World *w, float dt)
{
    for (int k = 0; k < ls->count; k++) {
        Link3 *l = &ls->links[k];
        if (!l->active) continue;
        l->waiting = SDL_max(0.0f, l->waiting - dt);
        if (l->from == LINK3_FROM_START && ls->tick == 1) signal_link(ls, w, k);
        if (l->from != LINK3_FROM_TIMER || l->period <= 0.0f) continue;
        l->clock += dt;
        if (l->clock + 1e-6f >= l->period) {
            l->clock = SDL_max(0.0f, l->clock - l->period);
            signal_link(ls, w, k);
        }
    }
}

/* The sources read from the systems' event lists, in the fixed order. */
static void read_systems(Links3 *ls, const Links3World *w)
{
    if (w->switches != NULL) {
        for (int e = 0; e < w->switches->event_count; e++) {
            const Switch3Event *ev = &w->switches->events[e];
            if (ev->kind == SWITCH3_EV_REFUSED) continue;
            signal_all(ls, w, ev->kind == SWITCH3_EV_ON ? LINK3_FROM_SWITCH_ON : LINK3_FROM_SWITCH_OFF, ev->sw);
            signal_all(ls, w, LINK3_FROM_SWITCH_USED, ev->sw);
        }
    }
    if (w->areas != NULL) {
        for (int e = 0; e < w->areas->event_count; e++) {
            const Area3Event *ev = &w->areas->events[e];
            signal_all(ls, w, ev->kind == AREA3_EV_ENTERED ? LINK3_FROM_AREA_ENTERED : LINK3_FROM_AREA_LEFT, ev->area);
        }
    }
    if (w->doors != NULL) {
        for (int e = 0; e < w->doors->event_count; e++) {
            const Door3Event *ev = &w->doors->events[e];
            if (ev->kind == DOOR3_EV_OPENED) signal_all(ls, w, LINK3_FROM_DOOR_OPENED, ev->door);
            if (ev->kind == DOOR3_EV_CLOSED) signal_all(ls, w, LINK3_FROM_DOOR_CLOSED, ev->door);
        }
    }
    if (w->pickups != NULL) {
        for (int e = 0; e < w->pickups->event_count; e++) {
            if (w->pickups->events[e].kind == PICKUP3_EV_TAKEN) signal_all(ls, w, LINK3_FROM_PICKUP_TAKEN, w->pickups->events[e].pickup);
        }
    }
    if (w->walkers != NULL) {
        /* Only the events that were in the list when the last walkers3_tick ended: one made after it
         * (a walkers3_hurt later in the game's tick) stays in the list and is read after the next tick,
         * so every death is counted once (systems/walker3d.h, THE EVENT LIST). */
        const int ticked = SDL_clamp(w->walkers->ticked_events, 0, w->walkers->event_count);
        for (int e = 0; e < ticked; e++) {
            if (w->walkers->events[e].kind == WALKER3_EV_DIED) signal_all(ls, w, LINK3_FROM_WALKER_KILLED, w->walkers->events[e].walker);
        }
    }
    if (w->lifts != NULL) {
        for (int e = 0; e < w->lifts->event_count; e++) {
            if (w->lifts->events[e].kind == LIFT3_EV_ARRIVED) signal_all(ls, w, LINK3_FROM_LIFT_ARRIVED, w->lifts->events[e].lift);
        }
    }
}

void links3_tick(Links3 *ls, const Links3World *w, float dt)
{
    static const Links3World NONE = { 0 };
    if (w == NULL) w = &NONE;
    ls->tick++;
    ls->event_count = 0;
    age_pending(ls, w, dt);
    clocks(ls, w, dt);
    /* The game's signals, queued since the last tick: the queue is emptied as it is read. */
    const int queued = ls->signal_count;
    ls->signal_count = 0;
    for (int s = 0; s < queued; s++) signal_all(ls, w, ls->signals[s].from, ls->signals[s].index);
    read_systems(ls, w);
}
