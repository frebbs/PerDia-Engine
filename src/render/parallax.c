/* =============================================================================
 * render/parallax.c: far hills from a seed (see parallax.h)
 *
 * The crest is VALUE NOISE: a repeatable random height at every whole
 * number along the layer, blended smoothly in between, with two finer
 * copies added on top for detail (OCTAVES). Folding the big one about its
 * middle turns rounded hills into sharp peaks ('jagged').
 *
 * The crest's points sit at fixed places of the LAYER (multiples of
 * 'step'), not of the screen, so the hills slide as a whole and never
 * shimmer while the camera moves.
 * ============================================================================= */

#include "render/parallax.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/hash.h"
#include "core/math.h"   /* smoothstepf */

float parallax_hash01(Uint32 a, Uint32 b)
{
    /* The engine's integer hash (core/hash.h), under the name this header
     * has always given it. */
    return hash_01(a, b);
}

/* Smooth noise in 0..1 at 'x': the hashes of the whole numbers either side,
 * blended by a curve that is flat at both ends (so the joins do not show). */
static float noise1(Uint32 seed, float x)
{
    const float cell = SDL_floorf(x);
    const float t = x - cell;
    const float blend = smoothstepf(t);
    /* The cell as an unsigned number: going through Sint32 first keeps
     * negative places (left of the world's start) well defined. */
    const Uint32 i = (Uint32)(Sint32)cell;
    const float a = parallax_hash01(i, seed), b = parallax_hash01(i + 1u, seed);
    return a + (b - a) * blend;
}

float parallax_ridge_at(const ParallaxRidge *p, float x)
{
    const float u = x / SDL_max(p->wavelength, 1.0f);
    const float jag = SDL_clamp(p->jagged, 0.0f, 1.0f);
    float big = noise1(p->seed, u);
    /* Folded about the middle: 0.5 becomes a peak, 0 and 1 its feet. */
    const float peak = 1.0f - SDL_fabsf(2.0f * big - 1.0f);
    big += (peak - big) * jag;
    const float h = (big + 0.5f * noise1(p->seed + 101u, u * 2.3f) + 0.25f * noise1(p->seed + 211u, u * 5.1f)) / 1.75f;
    return SDL_clamp(h, 0.0f, 1.0f);
}

void parallax_ridge_draw(Renderer *r, const ParallaxRidge *p, float camera_x)
{
    const float step = p->step > 0.0f ? p->step : 16.0f;
    const float scroll = camera_x * p->factor;
    /* The first crest point at or left of the screen's left edge, on the
     * layer's own grid, then one point a step until the right edge. The
     * points are counted in whole steps (an integer): adding a float over
     * and over would drift. */
    const long first_step = (long)SDL_floorf(scroll / step);
    const long steps = (long)SDL_ceilf((float)GAME_WIDTH / step) + 1;
    const float first = (float)first_step * step;
    float x0 = first - scroll;
    float y0 = p->base_y - p->height * parallax_ridge_at(p, first);
    for (long n = 1; n <= steps; n++) {
        const float lx = (float)(first_step + n) * step;
        const float x1 = lx - scroll;
        const float y1 = p->base_y - p->height * parallax_ridge_at(p, lx);
        /* The strip under this piece of the crest: a slanted top, so three
         * triangles (the wedge under the slope, then a rectangle's two). */
        const float top = SDL_max(y0, y1);
        renderer_triangle(r, vec2(x0, y0), vec2(x1, y1), vec2(y0 < y1 ? x0 : x1, top), p->fill);
        renderer_triangle(r, vec2(x0, top), vec2(x1, top), vec2(x1, p->bottom), p->fill);
        renderer_triangle(r, vec2(x0, top), vec2(x1, p->bottom), vec2(x0, p->bottom), p->fill);
        if (p->line.a > 0.0f) renderer_line(r, vec2(x0, y0), vec2(x1, y1), p->line_width, p->line);
        x0 = x1;
        y0 = y1;
    }
}

ParallaxRidge parallax_ridge_default(void)
{
    return (ParallaxRidge){
        .seed = 23, .factor = 0.14f, .base_y = 900.0f, .height = 270.0f, .wavelength = 400.0f, .jagged = 0.5f,
        .fill = { 0.030f, 0.040f, 0.120f, 1.0f }, .line = { 0.35f, 0.60f, 1.0f, 0.50f }, .line_width = 2.5f,
        .bottom = 1080.0f,   /* step: 0, so 16 */
    };
}
