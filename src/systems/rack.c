/* =============================================================================
 * systems/rack.c: a rack of weapons with ammo and levels (see rack.h)
 * ============================================================================= */

#include "systems/rack.h"

#include <SDL3/SDL.h>

static bool valid(const Rack *r, int s)
{
    return s >= 0 && s < r->count;
}

void rack_init(Rack *r, int count, int max_level, int fallback)
{
    SDL_memset(r, 0, sizeof *r);
    r->count = SDL_clamp(count, 0, RACK_MAX);
    r->max_level = SDL_max(max_level, 1);
    for (int s = 0; s < r->count; s++) r->level[s] = 1;
    r->fallback = valid(r, fallback) ? fallback : 0;
    r->selected = r->fallback;
}

bool rack_ready(const Rack *r, int s)
{
    return valid(r, s) && (r->unlimited[s] || r->ammo[s] > 0);
}

bool rack_select(Rack *r, int s)
{
    if (!rack_ready(r, s)) return false;
    r->selected = s;
    return true;
}

void rack_cycle(Rack *r, int step)
{
    for (int k = 1; k < r->count; k++) {
        const int s = ((r->selected + step * k) % r->count + r->count) % r->count;
        if (rack_select(r, s)) return;
    }
}

int rack_add(Rack *r, int s, int rounds)
{
    if (!valid(r, s) || r->unlimited[s] || rounds <= 0) return 0;
    const int before = r->ammo[s];
    r->ammo[s] = SDL_min(before + rounds, r->capacity[s]);
    return SDL_max(r->ammo[s] - before, 0);
}

bool rack_upgrade(Rack *r, int s)
{
    if (!valid(r, s) || r->level[s] >= r->max_level) return false;
    r->level[s]++;
    return true;
}

bool rack_spend(Rack *r)
{
    const int s = r->selected;
    if (!valid(r, s) || r->unlimited[s]) return false;
    if (r->ammo[s] > 0) r->ammo[s]--;
    if (r->ammo[s] > 0) return false;
    r->selected = r->fallback;
    return true;
}

void rack_set_slot(Rack *r, int s, int capacity, bool unlimited)
{
    if (s < 0 || s >= r->count) return;
    r->capacity[s] = SDL_max(capacity, 0);
    r->unlimited[s] = unlimited;
}
