/* =============================================================================
 * input/pointer_stick.c: the pointer as a joystick (see pointer_stick.h)
 *
 * Pure functions of their arguments: nothing is kept between calls, and the
 * style is only read through its 'const' pointer (the caller keeps it).
 * ============================================================================= */

#include "input/pointer_stick.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT */

PointerStickStyle pointer_stick_style_default(void)
{
    /* Returned by value: the caller gets its own copy to change. */
    const PointerStickStyle s = { .dead = 40.0f, .reach = 440.0f, .curve = 1.5f };
    return s;
}

float pointer_stick_amount(float distance, const PointerStickStyle *style)
{
    if (distance <= style->dead) return 0.0f;
    /* The span from the dead zone's edge to a full turn, never 0 (a style
     * with 'reach' at or inside 'dead' then turns fully just past it). */
    const float span = SDL_max(style->reach - style->dead, 1.0f);
    const float past = SDL_min((distance - style->dead) / span, 1.0f);   /* 0..1 */
    return SDL_powf(past, SDL_max(style->curve, 0.1f));                   /* bent: 0..1 still */
}

Vec2 pointer_stick_axes(Vec2 pointer, Vec2 centre, const PointerStickStyle *style)
{
    const float dx = pointer.x - centre.x, dy = pointer.y - centre.y;
    const float len = SDL_sqrtf(dx * dx + dy * dy);
    const float amount = pointer_stick_amount(len, style);
    if (amount <= 0.0f || len <= 0.0f) return vec2(0.0f, 0.0f);
    /* Along the pointer's direction (dx / len, dy / len: length 1), as long
     * as the amount: a diagonal is no stronger than straight on. */
    return vec2(dx / len * amount, dy / len * amount);
}

Vec2 pointer_stick_from_input(const Input *in, const PointerStickStyle *style)
{
    if (!in->mouse_seen) return vec2(0.0f, 0.0f);
    return pointer_stick_axes(vec2(in->mouse_x, in->mouse_y),
                              vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), style);
}
