/* =============================================================================
 * systems/lamps3d.c: lamps with a state and a pattern (see systems/lamps3d.h)
 *
 * The patterns' clock is the pool's tick count times the tick's length: an
 * integer that only ever counts up, so a lamp's light after N ticks is the
 * same whether the game ran them in one go, replayed them or loaded a save.
 * ============================================================================= */
#include "systems/lamps3d.h"

#include <SDL3/SDL.h>
#include "core/hash.h"

void lamps3_init(Lamps3 *ls)
{
    SDL_memset(ls, 0, sizeof *ls);   /* sizeof *ls: the whole pool (about 30 KB) */
}

int lamps3_add(Lamps3 *ls, const Depth3Lamp *lamp, bool on)
{
    if (ls->count >= LAMPS3_MAX) {
        ls->dropped++;
        return -1;
    }
    const float level = on ? 1.0f : 0.0f;
    ls->items[ls->count] = (Lamp3){ .active = true, .lamp = *lamp, .pattern = LAMP3_STEADY, .rate = 1.0f, .depth = 0.5f,
                                    .seed = (Uint32)ls->count, .on = on, .level = level, .prev_level = level };
    return ls->count++;
}

void lamps3_tick(Lamps3 *ls, float dt)
{
    ls->ticks++;
    ls->tick_dt = dt;
    for (int k = 0; k < ls->count; k++) {
        Lamp3 *l = &ls->items[k];
        if (!l->active) continue;
        l->prev_level = l->level;
        const float want = l->on ? 1.0f : 0.0f;
        const float step = l->fade > 0.0f ? dt / l->fade : 1.0f;
        l->level = l->level < want ? SDL_min(want, l->level + step) : SDL_max(want, l->level - step);
    }
}

void lamps3_set(Lamps3 *ls, int k, bool on)
{
    if (k >= 0 && k < ls->count) ls->items[k].on = on;
}

void lamps3_set_pattern(Lamps3 *ls, int k, Lamp3Pattern pattern)
{
    if (k < 0 || k >= ls->count) return;
    ls->items[k].pattern = (pattern >= 0 && pattern < LAMP3_PATTERN_COUNT) ? pattern : LAMP3_STEADY;
}

float lamp3_pattern_at(const Lamp3 *l, float seconds)
{
    const float depth = SDL_clamp(l->depth, 0.0f, 1.0f), rate = SDL_max(l->rate, 0.0f);
    const float phase = hash_01(l->seed, 0x5eedu);   /* where in its cycle this lamp starts: 0..1 */
    const float x = seconds * rate + phase;           /* cycles (or flicker steps) since the start */
    switch (l->pattern) {
    case LAMP3_FLICKER: {
        /* A random level at each whole step, eased between two steps. */
        const float step = SDL_floorf(x), t = x - step;
        const Uint32 i = (Uint32)(Sint32)step;
        const float a = hash_01(l->seed, i), b = hash_01(l->seed, i + 1u);
        const float s = t * t * (3.0f - 2.0f * t);
        return 1.0f - depth * (a + (b - a) * s);
    }
    case LAMP3_PULSE:
        return 1.0f - depth * (0.5f - 0.5f * SDL_cosf(2.0f * SDL_PI_F * x));
    case LAMP3_STROBE:
        return (x - SDL_floorf(x)) < 0.2f ? 1.0f : 1.0f - depth;
    case LAMP3_STEADY:
    default:
        return 1.0f;
    }
}

float lamps3_brightness(const Lamps3 *ls, int k, float alpha)
{
    if (k < 0 || k >= ls->count || !ls->items[k].active) return 0.0f;
    const Lamp3 *l = &ls->items[k];
    const float a = SDL_clamp(alpha, 0.0f, 1.0f);
    const float level = l->prev_level + (l->level - l->prev_level) * a;
    if (level <= 0.0f) return 0.0f;
    /* The clock between the last tick and this one, so a pulse swells smoothly. */
    const float seconds = ((float)ls->ticks - 1.0f + a) * ls->tick_dt;
    return level * lamp3_pattern_at(l, SDL_max(seconds, 0.0f));
}

bool lamps3_lamp(const Lamps3 *ls, int k, float alpha, Depth3Lamp *out)
{
    const float b = lamps3_brightness(ls, k, alpha);
    if (b <= 0.001f) return false;
    *out = ls->items[k].lamp;   /* a copy: the pool's own lamp is never changed */
    out->light.color.r *= b;
    out->light.color.g *= b;
    out->light.color.b *= b;
    return true;
}

int lamps3_feed(const Lamps3 *ls, Depth3 *d, float alpha)
{
    int fed = 0;
    for (int k = 0; k < ls->count; k++) {
        Depth3Lamp lamp;
        if (!lamps3_lamp(ls, k, alpha, &lamp)) continue;
        depth3_add_light(d, &lamp);
        fed++;
    }
    return fed;
}
