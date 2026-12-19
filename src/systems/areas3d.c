/* =============================================================================
 * systems/areas3d.c: boxes that say who came in and who went out (see areas3d.h)
 *
 * Each tick an area counts the bodies inside it now and compares the count
 * with the last tick's: none to some is ENTERED, some to none is LEFT.
 * ============================================================================= */
#include "systems/areas3d.h"

#include <SDL3/SDL.h>

void areas3_init(Areas3 *as)
{
    SDL_memset(as, 0, sizeof *as);   /* sizeof *as: the whole pool */
}

int areas3_add(Areas3 *as, Vec3 a, Vec3 b, int who)
{
    if (as->count >= AREAS3_MAX) {
        as->dropped++;
        return -1;
    }
    const Vec3 lo = vec3(SDL_min(a.x, b.x), SDL_min(a.y, b.y), SDL_min(a.z, b.z));
    const Vec3 hi = vec3(SDL_max(a.x, b.x), SDL_max(a.y, b.y), SDL_max(a.z, b.z));
    as->items[as->count] = (Area3){ .active = true, .lo = lo, .hi = hi, .who = who };
    return as->count++;
}

static bool inside(const Area3 *a, Vec3 p)
{
    return p.x >= a->lo.x && p.x <= a->hi.x && p.y >= a->lo.y && p.y <= a->hi.y && p.z >= a->lo.z && p.z <= a->hi.z;
}

bool areas3_contains(const Areas3 *as, int k, Vec3 p)
{
    return k >= 0 && k < as->count && as->items[k].active && inside(&as->items[k], p);
}

void areas3_tick(Areas3 *as, const Area3Body *bodies, int count)
{
    as->event_count = 0;
    if (bodies == NULL) count = 0;
    for (int k = 0; k < as->count; k++) {
        Area3 *a = &as->items[k];
        if (!a->active) continue;
        int now = 0, first = -1;
        for (int i = 0; i < count; i++) {
            if (a->who != 0 && (bodies[i].flags & a->who) == 0) continue;
            if (!inside(a, bodies[i].pos)) continue;
            if (now++ == 0) first = bodies[i].id;
        }
        /* At most one event an area a tick, so AREAS3_EVENTS always holds them. */
        if (a->inside == 0 && now > 0) as->events[as->event_count++] = (Area3Event){ AREA3_EV_ENTERED, k, first };
        if (a->inside > 0 && now == 0) as->events[as->event_count++] = (Area3Event){ AREA3_EV_LEFT, k, -1 };
        a->inside = now;
    }
}
