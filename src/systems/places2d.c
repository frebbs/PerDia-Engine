/* =============================================================================
 * systems/places2d.c: places joined by doors, and the fade between them
 *
 * The table is two fixed arrays filled by the add functions; the trip is a
 * small state machine (IDLE, FADE_OUT, DARK, FADE_IN) ticked by dt. See
 * places2d.h for the rules, the re-arm rule above all.
 *
 * The add functions set a new entry's fields one by one rather than
 * assigning a whole struct: the table is plain data a game may compare
 * byte for byte (a replay check), and a whole-struct assignment may leave
 * the padding bytes between fields as anything.
 * ============================================================================= */

#include "systems/places2d.h"

#include <SDL3/SDL.h>
#include "core/config.h"

/* A phase ends when its clock is this close to its length: dt is a float
 * (1/60 is not exact), so fifteen ticks of 1/60 may add up to a hair under
 * 0.25 s. Without it a phase could last one tick longer than it should. */
static const float CLOCK_SLACK = 1e-4f;

/* The least times travel2_start lets through (a fade of 0 s would divide by 0). */
static const float LEAST_FADE = 0.001f;

/* How far past the screen's edges the fade reaches, units (a shaken
 * screen's offset never shows an edge). */
static const float FADE_MARGIN = 64.0f;

void places2_init(Places2 *ps)
{
    SDL_zerop(ps);   /* every entry inactive, every count 0 */
}

int places2_add_place(Places2 *ps, Vec2 lo, Vec2 hi, int map)
{
    if (ps->place_count >= PLACES2_MAX) {
        ps->dropped++;
        return -1;
    }
    const int id = ps->place_count++;
    Place2 *p = &ps->places[id];
    p->active = true;
    p->lo = lo;
    p->hi = hi;
    p->map = map;
    return id;
}

int places2_add_place_map(Places2 *ps, const Tilemap *m, int map)
{
    const Vec2 size = vec2((float)m->cols * m->cell, (float)m->rows * m->cell);
    return places2_add_place(ps, m->origin, vec2_add(m->origin, size), map);
}

/* True if 'place' is a place of the table. */
static bool place_ok(const Places2 *ps, int place)
{
    return place >= 0 && place < ps->place_count && ps->places[place].active;
}

int places2_add_door(Places2 *ps, int place, Vec2 lo, Vec2 hi, int to, Vec2 arrive, Vec2 facing, int key)
{
    if (ps->door_count >= DOORS2_MAX || !place_ok(ps, place) || !place_ok(ps, to)) {
        ps->dropped++;
        return -1;
    }
    const int id = ps->door_count++;
    Door2 *d = &ps->doors[id];
    d->active = true;
    d->place = place;
    d->lo = lo;
    d->hi = hi;
    d->to = to;
    d->arrive = arrive;
    d->facing = facing;
    d->key = key;
    return id;
}

/* True if boxes a and b overlap by more than an edge. */
static bool boxes_overlap(Vec2 a_lo, Vec2 a_hi, Vec2 b_lo, Vec2 b_hi)
{
    return a_lo.x < b_hi.x && b_lo.x < a_hi.x && a_lo.y < b_hi.y && b_lo.y < a_hi.y;
}

/* Bit k of a door set (the doors fit a Uint64: DOORS2_MAX is 64). */
static Uint64 door_bit(int k)
{
    return (Uint64)1 << (unsigned)k;
}

Place2Touch places2_check(const Places2 *ps, int place, Vec2 lo, Vec2 hi, Keys2 keys, Uint64 skip)
{
    Place2Touch locked = { -1, false };   /* the first locked door touched, kept in case no open one is */
    for (int k = 0; k < ps->door_count; k++) {
        const Door2 *d = &ps->doors[k];
        if (!d->active || d->place != place || (skip & door_bit(k)) != 0) continue;
        if (!boxes_overlap(lo, hi, d->lo, d->hi)) continue;
        if (keys2_has(keys, d->key)) return (Place2Touch){ k, false };
        if (locked.door < 0) {
            locked.door = k;
            locked.locked = true;
        }
    }
    return locked;
}

Uint64 places2_doors_touching(const Places2 *ps, int place, Vec2 lo, Vec2 hi)
{
    Uint64 set = 0;
    for (int k = 0; k < ps->door_count; k++) {
        const Door2 *d = &ps->doors[k];
        if (d->active && d->place == place && boxes_overlap(lo, hi, d->lo, d->hi)) set |= door_bit(k);
    }
    return set;
}

/* 'v' kept in lo..hi; the middle of the two if the range is empty. */
static float keep_in(float v, float lo, float hi)
{
    return (lo > hi) ? (lo + hi) * 0.5f : clampf(v, lo, hi);
}

Vec2 places2_keep_inside(const Places2 *ps, int place, Vec2 pos, float half)
{
    if (!place_ok(ps, place)) return pos;
    const Place2 *p = &ps->places[place];
    return vec2(keep_in(pos.x, p->lo.x + half, p->hi.x - half), keep_in(pos.y, p->lo.y + half, p->hi.y - half));
}

Vec2 places2_door_center(const Places2 *ps, int k)
{
    if (k < 0 || k >= ps->door_count) return vec2(0.0f, 0.0f);
    return vec2_scale(vec2_add(ps->doors[k].lo, ps->doors[k].hi), 0.5f);
}

Travel2Config travel2_config_default(void)
{
    return (Travel2Config){ .out_time = 0.25f, .dark_time = 0.1f, .in_time = 0.3f };
}

void travel2_start(Travel2 *tr, int place, const Travel2Config *cfg)
{
    SDL_zerop(tr);
    tr->cfg = cfg != NULL ? *cfg : travel2_config_default();
    tr->cfg.out_time = SDL_max(tr->cfg.out_time, LEAST_FADE);
    tr->cfg.dark_time = SDL_max(tr->cfg.dark_time, 0.0f);
    tr->cfg.in_time = SDL_max(tr->cfg.in_time, LEAST_FADE);
    tr->place = place;
    tr->phase = TRAVEL2_IDLE;
    tr->door = -1;
    tr->bumped = -1;
}

/* IDLE: re-arm, then look for a door. */
static Travel2Step tick_idle(Travel2 *tr, const Places2 *ps, Vec2 lo, Vec2 hi, Keys2 keys)
{
    const Place2Touch touch = places2_check(ps, tr->place, lo, hi, keys, tr->disarmed);
    if (touch.door != tr->bumped) tr->bumped = -1;   /* walked away from the door it was told of */
    if (touch.door < 0) return (Travel2Step){ TRAVEL2_NOTHING, -1 };
    if (touch.locked) {
        if (tr->bumped == touch.door) return (Travel2Step){ TRAVEL2_NOTHING, -1 };   /* told already, this visit */
        tr->bumped = touch.door;
        return (Travel2Step){ TRAVEL2_LOCKED, touch.door };
    }
    tr->phase = TRAVEL2_FADE_OUT;
    tr->clock = 0.0f;
    tr->door = touch.door;
    tr->bumped = -1;
    return (Travel2Step){ TRAVEL2_LEAVING, touch.door };
}

/* The end of the fade out: the place is swapped, and the doors a box of
 * this size at the arrival point stands in are disarmed. */
static Travel2Step swap_place(Travel2 *tr, const Places2 *ps, Vec2 lo, Vec2 hi)
{
    const Door2 *d = &ps->doors[tr->door];
    const Vec2 half = vec2_scale(vec2_sub(hi, lo), 0.5f);
    tr->place = d->to;
    tr->disarmed = places2_doors_touching(ps, d->to, vec2_sub(d->arrive, half), vec2_add(d->arrive, half));
    tr->phase = tr->cfg.dark_time > 0.0f ? TRAVEL2_DARK : TRAVEL2_FADE_IN;
    tr->clock = 0.0f;
    tr->fade = 1.0f;
    return (Travel2Step){ TRAVEL2_ARRIVED, tr->door };
}

Travel2Step travel2_tick(Travel2 *tr, const Places2 *ps, Vec2 lo, Vec2 hi, Keys2 keys, float dt)
{
    tr->prev_fade = tr->fade;
    /* Re-arm: a disarmed door the box has left is armed again (the box is
     * in the trip's place now: IDLE, or FADE_IN after the swap). */
    if (tr->phase == TRAVEL2_IDLE || tr->phase == TRAVEL2_FADE_IN) {
        tr->disarmed &= places2_doors_touching(ps, tr->place, lo, hi);
    }
    switch (tr->phase) {
    case TRAVEL2_IDLE:
        return tick_idle(tr, ps, lo, hi, keys);
    case TRAVEL2_FADE_OUT:
        tr->clock += dt;
        tr->fade = SDL_min(tr->clock / tr->cfg.out_time, 1.0f);
        if (tr->clock >= tr->cfg.out_time - CLOCK_SLACK) return swap_place(tr, ps, lo, hi);
        break;
    case TRAVEL2_DARK:
        tr->clock += dt;
        if (tr->clock >= tr->cfg.dark_time - CLOCK_SLACK) {
            tr->phase = TRAVEL2_FADE_IN;   /* still black this tick; the fade in starts with the next */
            tr->clock = 0.0f;
        }
        break;
    case TRAVEL2_FADE_IN:
        tr->clock += dt;
        tr->fade = SDL_max(1.0f - tr->clock / tr->cfg.in_time, 0.0f);
        if (tr->clock >= tr->cfg.in_time - CLOCK_SLACK) {
            const int door = tr->door;
            tr->phase = TRAVEL2_IDLE;
            tr->clock = 0.0f;
            tr->fade = 0.0f;
            tr->door = -1;
            return (Travel2Step){ TRAVEL2_SETTLED, door };
        }
        break;
    }
    return (Travel2Step){ TRAVEL2_NOTHING, -1 };
}

bool travel2_busy(const Travel2 *tr)
{
    return tr->phase != TRAVEL2_IDLE;
}

bool travel2_frozen(const Travel2 *tr)
{
    return tr->phase == TRAVEL2_FADE_OUT || tr->phase == TRAVEL2_DARK;
}

float travel2_fade(const Travel2 *tr, float alpha)
{
    return clampf(lerpf(tr->prev_fade, tr->fade, alpha), 0.0f, 1.0f);
}

void places2_draw_fade(Renderer *r, float fade, Color color)
{
    const float a = clampf(fade, 0.0f, 1.0f) * color.a;
    if (a <= 0.0f) return;
    /* Premultiplied: the colour's red, green and blue go down with its alpha. */
    const Color c = { color.r * a, color.g * a, color.b * a, a };
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f),
                  (float)GAME_WIDTH + 2.0f * FADE_MARGIN, (float)GAME_HEIGHT + 2.0f * FADE_MARGIN, c);
}
