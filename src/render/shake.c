/* =============================================================================
 * render/shake.c: screen shake from "trauma" (see shake.h)
 *
 * The arithmetic here is copied exactly from the games it came from (same
 * order of operations, same float functions), so a game moving to it draws
 * and replays exactly as before.
 * ============================================================================= */

#include "render/shake.h"

#include <SDL3/SDL_stdinc.h>   /* SDL_min, SDL_max, SDL_sinf, SDL_cosf */

void shake_add(Shake *s, float amount, float cap)
{
    const float t = s->trauma + amount;
    s->trauma = s->floor_zero ? clampf(t, 0.0f, cap) : SDL_min(cap, t);
}

void shake_decay(Shake *s, float rate, float dt)
{
    /* (Some games wrote SDL_max(trauma - rate * dt, 0.0f): the same value,
     * apart from the sign of a zero, which squaring hides.) */
    s->trauma = SDL_max(0.0f, s->trauma - rate * dt);
}

float shake_amount(const Shake *s, float max_offset, float strength)
{
    return s->trauma * s->trauma * max_offset * strength;
}

Vec2 shake_offset(const Shake *s, float max_offset, float strength, float t)
{
    const float amount = shake_amount(s, max_offset, strength);
    if (amount <= 0.0f) return vec2(0.0f, 0.0f);
    if (s->wobble == SHAKE_WOBBLE_LAYERED) {
        /* Two sine waves per axis at unrelated frequencies: a jittery wobble
         * that does not repeat. Their sum reaches 1.5 at most, hence / 1.5. */
        const float x = SDL_sinf(t * 47.0f) + 0.5f * SDL_sinf(t * 93.0f + 1.3f);
        const float y = SDL_sinf(t * 53.0f + 2.1f) + 0.5f * SDL_sinf(t * 101.0f + 0.7f);
        return vec2(x * amount / 1.5f, y * amount / 1.5f);
    }
    return vec2(SDL_sinf(t * 91.0f) * amount, SDL_cosf(t * 73.0f) * amount);
}
