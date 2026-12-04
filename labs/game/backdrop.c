/* =============================================================================
 * game/backdrop.c: a calm dark field behind the menus (see backdrop.h)
 *
 * Made for the engine's holographic look (ui/theme.h): a dark blue-black
 * gradient, a faint fine grid that does not move, and a slow, faint
 * horizontal band drifting down it: nothing bright, nothing that pulses.
 * ============================================================================= */

#include "game/backdrop.h"

#include <SDL3/SDL.h>
#include "core/config.h"

static const Color SKY_TOP    = { 0.015f, 0.03f, 0.05f, 1.0f };
static const Color SKY_BOTTOM = { 0.0f, 0.006f, 0.012f, 1.0f };
static const Color GRID       = { 0.35f, 0.55f, 0.7f, 1.0f };

void backdrop_draw(Renderer *r, const Art *art, Uint64 tick, float alpha, float strength, const Color *lights)
{
    (void)art;
    (void)lights;
    const float t = ((float)tick + alpha) * GAME_TICK_DT;   /* seconds, between ticks */
    const float step = 96.0f, w = (float)GAME_WIDTH, h = (float)GAME_HEIGHT;
    /* The four corners' colours, in the order renderer_rect_gradient takes
     * them (top-left, top-right, bottom-right, bottom-left). */
    const Color sky[4] = { SKY_TOP, SKY_TOP, SKY_BOTTOM, SKY_BOTTOM };
    renderer_rect_gradient(r, vec2(0.0f, 0.0f), vec2(w, h), sky);
    const Color grid = color_scale(GRID, 0.07f * strength);
    for (int i = 1; (float)i * step < w; i++) renderer_line(r, vec2((float)i * step, 0.0f), vec2((float)i * step, h), 1.0f, grid);
    for (int i = 1; (float)i * step < h; i++) renderer_line(r, vec2(0.0f, (float)i * step), vec2(w, (float)i * step), 1.0f, grid);
    /* A soft band, 40 s from top to bottom. */
    const float y = SDL_fmodf(t / 40.0f, 1.0f) * h;
    renderer_rect(r, vec2(w * 0.5f, y), w, 120.0f, color_scale(GRID, 0.025f * strength));
}

void backdrop_draw_title(Renderer *r, const Art *art, Uint64 tick, float alpha)
{
    (void)r; (void)art; (void)tick; (void)alpha;
}
