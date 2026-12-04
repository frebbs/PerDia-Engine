/* =============================================================================
 * systems/events3d.c: the world toolset's events through a game's table (see events3d.h)
 *
 * Each system's list is read entry by entry; an entry is first copied into
 * the common shape (Events3Event, on the stack: a few numbers and pointers),
 * then every row of the table is tried against it. Nothing is kept.
 * ============================================================================= */
#include "systems/events3d.h"

#include <stddef.h>

/* The row's value for this event (before the act). */
static int row_value(const Events3Row *row, const Events3Event *ev)
{
    switch (row->value) {
    case EVENTS3_VALUE_TYPE:   return ev->type;
    case EVENTS3_VALUE_AMOUNT: return ev->amount;
    case EVENTS3_VALUE_INDEX:  return ev->index;
    case EVENTS3_VALUE_ZERO:   break;
    }
    return 0;
}

int events3_route(const Events3Map *map, const Events3Event *ev)
{
    int matched = 0;
    for (int i = 0; i < map->count; i++) {
        const Events3Row *row = &map->rows[i];   /* borrowed: points into the game's table */
        if (row->source != ev->source || row->kind != ev->kind) continue;
        if (row->type != EVENTS3_ANY && row->type != ev->type) continue;
        matched++;
        int value = row_value(row, ev);
        if (row->act != NULL) value = row->act(map->user, ev, value);
        if (row->event != EVENTS3_NONE && map->emit != NULL) map->emit(map->user, row->event, value, ev->pos);
    }
    return matched;
}

int events3_doors(const Events3Map *map, const Doors3 *doors)
{
    int matched = 0;
    for (int e = 0; e < doors->event_count; e++) {
        const Door3Event *d = &doors->events[e];
        const Events3Event ev = {
            .source = EVENTS3_DOORS, .kind = (int)d->kind, .index = d->door, .type = d->key, .amount = d->key,
            .body = d->body, .pos = doors->doors[d->door].mover.shape.mins, .door = d,
        };
        matched += events3_route(map, &ev);
    }
    return matched;
}

int events3_pickups(const Events3Map *map, const Pickups3 *pickups)
{
    int matched = 0;
    for (int e = 0; e < pickups->event_count; e++) {
        const Pickup3Event *p = &pickups->events[e];
        const Events3Event ev = {
            .source = EVENTS3_PICKUPS, .kind = (int)p->kind, .index = p->pickup, .type = p->type,
            .amount = p->amount, .body = p->body, .pos = p->pos, .pickup = p,
        };
        matched += events3_route(map, &ev);
    }
    return matched;
}

int events3_hazards(const Events3Map *map, const Hazards3 *hazards)
{
    int matched = 0;
    for (int e = 0; e < hazards->event_count; e++) {
        const Hazard3Event *h = &hazards->events[e];
        const bool barrel = h->barrel >= 0 && h->barrel < HAZARDS3_MAX;
        const Events3Event ev = {
            .source = EVENTS3_HAZARDS, .kind = (int)h->kind, .index = h->barrel,
            .type = barrel ? hazards->barrels[h->barrel].kind : -1,
            .amount = (int)h->blast.damage, .body = h->blast.source, .pos = h->blast.pos, .hazard = h,
        };
        matched += events3_route(map, &ev);
    }
    return matched;
}

int events3_walkers(const Events3Map *map, const Walkers3 *walkers)
{
    int matched = 0;
    for (int e = 0; e < walkers->event_count; e++) {
        const Walker3Event *k = &walkers->events[e];
        const Events3Event ev = {
            .source = EVENTS3_WALKERS, .kind = (int)k->kind, .index = k->walker, .type = k->type,
            .amount = k->damage, .body = -1, .pos = k->pos, .walker = k,
        };
        matched += events3_route(map, &ev);
    }
    return matched;
}

int events3_units(const Events3Map *map, const Units3 *units)
{
    int matched = 0;
    for (int e = 0; e < units->event_count; e++) {
        const Unit3Event *k = &units->events[e];
        const Events3Event ev = {
            .source = EVENTS3_UNITS, .kind = (int)k->kind, .index = k->unit, .type = k->type,
            .amount = k->damage, .body = -1, .pos = k->pos, .unit = k,
        };
        matched += events3_route(map, &ev);
    }
    return matched;
}
