/* =============================================================================
 * systems/effects.c: named timed effects (see systems/effects.h)
 *
 * Each effect is one float, the seconds it has left: above 0 is on, 0 is off.
 * Every function checks its effect number first, so a bad number is a no-op
 * rather than a write past the array.
 * ============================================================================= */
#include "systems/effects.h"

#include <SDL3/SDL.h>

static bool valid(int id)
{
    return id >= 0 && id < EFFECTS_MAX;
}

void effects_clear(Effects *e)
{
    SDL_memset(e, 0, sizeof *e);
}

bool effects_start(Effects *e, int id, float seconds)
{
    if (!valid(id)) return false;
    const bool began = e->left[id] <= 0.0f && seconds > 0.0f;
    e->left[id] = SDL_max(seconds, 0.0f);
    return began;
}

bool effects_at_least(Effects *e, int id, float seconds)
{
    if (!valid(id)) return false;
    const bool began = e->left[id] <= 0.0f && seconds > 0.0f;
    e->left[id] = SDL_max(e->left[id], seconds);
    return began;
}

bool effects_stop(Effects *e, int id)
{
    if (!valid(id) || e->left[id] <= 0.0f) return false;
    e->left[id] = 0.0f;
    return true;
}

int effects_tick(Effects *e, float dt, int *ended, int max)
{
    int count = 0;
    for (int k = 0; k < EFFECTS_MAX; k++) {
        if (e->left[k] <= 0.0f) continue;
        e->left[k] -= dt;
        if (e->left[k] > 0.0f) continue;
        e->left[k] = 0.0f;   /* ran out in this step */
        if (ended != NULL && count < max) ended[count] = k;
        count++;
    }
    return count;
}

bool effects_on(const Effects *e, int id)
{
    return valid(id) && e->left[id] > 0.0f;
}

float effects_left(const Effects *e, int id)
{
    return valid(id) ? SDL_max(e->left[id], 0.0f) : 0.0f;
}

int effects_count_on(const Effects *e)
{
    int n = 0;
    for (int k = 0; k < EFFECTS_MAX; k++) n += e->left[k] > 0.0f ? 1 : 0;
    return n;
}
