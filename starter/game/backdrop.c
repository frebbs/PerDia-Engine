/* =============================================================================
 * game/backdrop.c: lights drifting in the dark behind the menus (see backdrop.h)
 *
 * The engine's drifting lights (render/backdrop_lights.h) in their default
 * style. A game with its own look changes the style's numbers here.
 * ============================================================================= */

#include "game/backdrop.h"

#include "render/backdrop_lights.h"

void backdrop_draw_title(Renderer *r, const Art *art, Uint64 tick, float alpha)
{
    (void)r; (void)art; (void)tick; (void)alpha;   /* nothing under the lights */
}

void backdrop_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength, const Color *lights)
{
    /* The style is a small struct returned BY VALUE (a copy): nothing to keep or free. */
    const BackdropLights style = backdrop_lights_default();
    backdrop_lights_draw(r, art, tick, alpha, strength, lights, &style);
}
