/* =============================================================================
 * systems/doors3d.c: doors and keys (see systems/doors3d.h)
 *
 * Each tick, for every door: who is near it, measured from its SHUT slab to
 * each body's box, so a door that has slid away still knows who stands in
 * its doorway. A near body that may pass holds it open for cfg.hold_time
 * more; then it moves towards open or shut at cfg.speed metres a second. A
 * closing door that would touch any body stops, waits half a hold, and
 * opens again.
 * ============================================================================= */
#include "systems/doors3d.h"

#include <SDL3/SDL.h>
#include "systems/nav3d.h"   /* nav3d_relink_box: doors3_relink */

Doors3Config doors3_config_default(void)
{
    return (Doors3Config){ .speed = 4.0f, .hold_time = 2.0f, .trigger_range = 1.5f, .lock_range = 1.2f };
}

void doors3_init(Doors3 *ds, const Doors3Config *cfg)
{
    SDL_memset(ds, 0, sizeof *ds);   /* sizeof *ds: the whole Doors3, not the pointer */
    ds->cfg = cfg != NULL ? *cfg : doors3_config_default();
}

int doors3_add(Doors3 *ds, Vec3 mins, Vec3 maxs, Vec3 slide, int key, int material)
{
    if (ds->count >= DOORS3_MAX) {
        ds->dropped++;
        return -1;
    }
    Door3 *d = &ds->doors[ds->count];
    *d = (Door3){ .active = true, .slide = slide, .key = SDL_clamp(key, 0, DOORS3_KEYS - 1), .material = material };
    Brush3 slab;
    brush3_box(&slab, mins, maxs, material);
    mover3_init(&d->mover, &slab);
    return ds->count++;
}

bool doors3_may_pass(const Doors3 *ds, int k, Keys3 keys)
{
    return k >= 0 && k < ds->count && keys3_has(keys, ds->doors[k].key);
}

float doors3_open_between(const Doors3 *ds, int k, float alpha)
{
    if (k < 0 || k >= ds->count) return 0.0f;
    const Door3 *d = &ds->doors[k];
    return d->prev_open + (d->open - d->prev_open) * SDL_clamp(alpha, 0.0f, 1.0f);
}

Vec3 doors3_offset(const Doors3 *ds, int k)
{
    if (k < 0 || k >= ds->count) return vec3(0, 0, 0);
    return ds->doors[k].mover.offset;
}

/* How far apart two boxes are (0 when they touch or overlap). */
static float box_gap(Vec3 alo, Vec3 ahi, Vec3 blo, Vec3 bhi)
{
    const float dx = SDL_max(0.0f, SDL_max(alo.x - bhi.x, blo.x - ahi.x));
    const float dy = SDL_max(0.0f, SDL_max(alo.y - bhi.y, blo.y - ahi.y));
    const float dz = SDL_max(0.0f, SDL_max(alo.z - bhi.z, blo.z - ahi.z));
    return SDL_sqrtf(dx * dx + dy * dy + dz * dz);
}

static float body_gap(const Door3 *d, const Door3Body *b, Vec3 offset)
{
    return box_gap(b->lo, b->hi, vec3_add(d->mover.shape.mins, offset), vec3_add(d->mover.shape.maxs, offset));
}

static void emit(Doors3 *ds, Door3EventKind kind, int door, int body)
{
    if (ds->event_count >= DOORS3_EVENTS) {
        ds->dropped++;
        return;
    }
    ds->events[ds->event_count++] = (Door3Event){ kind, door, ds->doors[door].key, body };
}

/* Whether door k should be held open this tick (the first body that wants it in *opener); tells
 * a told body about a locked one once per visit. */
static bool wanted_open(Doors3 *ds, int k, const Door3Body *bodies, int count, int *opener)
{
    Door3 *d = &ds->doors[k];
    if (d->held == DOOR3_HELD_OPEN) {   /* a link holds it open: nobody is refused */
        d->refused = false;
        return true;
    }
    const Vec3 shut = vec3(0, 0, 0);
    bool want = false, told_near = false, told_far = true;
    for (int i = 0; i < count; i++) {
        const Door3Body *b = &bodies[i];
        if (!(b->flags & (DOOR3_BODY_OPENS | DOOR3_BODY_TOLD))) continue;
        const float gap = body_gap(d, b, shut);
        const bool may = d->held == DOOR3_FREE && keys3_has(b->keys, d->key);   /* held shut: locked to all */
        if (may && (b->flags & DOOR3_BODY_OPENS) && gap <= ds->cfg.trigger_range && !want) {
            want = true;
            *opener = b->id;
        }
        if (!(b->flags & DOOR3_BODY_TOLD)) continue;
        if (gap <= ds->cfg.lock_range + 1.0f) told_far = false;   /* walked away beyond this: the next visit is told again */
        if (!may && gap <= ds->cfg.lock_range && !d->refused) {
            told_near = true;
            d->refused = true;
            emit(ds, DOOR3_EV_LOCKED_BUMP, k, b->id);
        }
    }
    if (told_far && !told_near) d->refused = false;
    return want;
}

/* The first body the slab moved to 'open' would touch, -1 none. */
static int blocked_at(const Door3 *d, const Door3Body *bodies, int count, float open)
{
    const Vec3 offset = mover3_slide_offset(d->slide, open);
    for (int i = 0; i < count; i++) {
        if (body_gap(d, &bodies[i], offset) <= 0.0f) return i;
    }
    return -1;
}

static void set_open(Door3 *d, float open)
{
    d->open = open;
    d->mover.offset = mover3_slide_offset(d->slide, open);
    d->mover.passable = open >= 1.0f;
}

/* Moves door k a tick's way towards open (or shut). */
static void move_door(Doors3 *ds, int k, bool opening, const Door3Body *bodies, int count, int opener, float dt)
{
    Door3 *d = &ds->doors[k];
    const float length = SDL_max(vec3_length(d->slide), 0.01f);
    const float step = ds->cfg.speed * dt / length;
    if (opening) {
        if (d->open <= 0.0f) emit(ds, DOOR3_EV_OPENED, k, opener);
        set_open(d, SDL_min(1.0f, d->open + step));
        d->state = d->open >= 1.0f ? DOOR3_OPEN : DOOR3_OPENING;
        return;
    }
    if (d->open <= 0.0f) {
        d->state = DOOR3_SHUT;
        return;
    }
    const float next = SDL_max(0.0f, d->open - step);
    const int in_way = blocked_at(d, bodies, count, next);
    if (in_way >= 0) {   /* someone in the way: wait, then open again */
        ds->doors[k].hold = ds->cfg.hold_time * 0.5f;
        emit(ds, DOOR3_EV_BLOCKED, k, bodies[in_way].id);
        d->state = DOOR3_OPENING;
        return;
    }
    set_open(d, next);
    d->state = next <= 0.0f ? DOOR3_SHUT : DOOR3_CLOSING;
    if (next <= 0.0f) emit(ds, DOOR3_EV_CLOSED, k, -1);
}

void doors3_tick(Doors3 *ds, const Door3Body *bodies, int body_count, float dt)
{
    ds->event_count = 0;
    if (bodies == NULL) body_count = 0;
    for (int k = 0; k < ds->count; k++) {
        Door3 *d = &ds->doors[k];
        if (!d->active) continue;
        d->prev_open = d->open;
        int opener = -1;
        if (wanted_open(ds, k, bodies, body_count, &opener)) d->hold = ds->cfg.hold_time;
        else d->hold = SDL_max(0.0f, d->hold - dt);
        move_door(ds, k, d->hold > 0.0f, bodies, body_count, opener, dt);
    }
}

void doors3_trace(const Doors3 *ds, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half)
{
    for (int k = 0; k < ds->count && !t->all_solid; k++) {
        const Door3 *d = &ds->doors[k];
        if (d->active && !d->mover.passable) mover3_clip(t, &d->mover.shape, d->mover.offset, first_hit + k, start, end, half);
    }
}

bool doors3_point_solid(const Doors3 *ds, Vec3 p, float margin)
{
    for (int k = 0; k < ds->count; k++) {
        const Door3 *d = &ds->doors[k];
        if (d->active && !d->mover.passable && mover3_contains(&d->mover.shape, d->mover.offset, p, margin)) return true;
    }
    return false;
}

/* True if door 'd' is a wall to the walking map now. */
static bool is_barrier(const Door3 *d)
{
    return d->active && (d->held == DOOR3_HELD_SHUT || (d->held == DOOR3_FREE && d->key != 0));
}

bool doors3_barrier(const Doors3 *ds, int i, Vec3 *lo, Vec3 *hi)
{
    if (i < 0 || i >= ds->count || !is_barrier(&ds->doors[i])) return false;
    *lo = ds->doors[i].mover.shape.mins;
    *hi = ds->doors[i].mover.shape.maxs;
    return true;
}

void doors3_set_hold(Doors3 *ds, int k, Door3Hold hold)
{
    if (k < 0 || k >= ds->count) return;
    Door3 *d = &ds->doors[k];
    const bool was = is_barrier(d);
    d->held = hold;
    if (is_barrier(d) != was) d->relink = true;
}

int doors3_relink(Doors3 *ds, struct Nav3d *nav, const struct Nav3dWorld *w)
{
    int relinked = 0;
    for (int k = 0; k < ds->count; k++) {
        Door3 *d = &ds->doors[k];
        if (!d->relink) continue;
        d->relink = false;
        relinked++;
        if (nav != NULL && w != NULL) nav3d_relink_box(nav, w, d->mover.shape.mins, d->mover.shape.maxs);
    }
    return relinked;
}
