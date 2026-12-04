/* =============================================================================
 * render/neon.c: neon line helpers (see neon.h)
 *
 * The circle helpers at the end keep each game's own sums for the angles
 * (see neon.h): do not "tidy" one into another, or a game's shapes move.
 * ============================================================================= */

#include "render/neon.h"

#include <SDL3/SDL.h>

float neon_intensity(const Renderer *r)
{
    return r->layer == 0 ? NEON_INTENSITY : 1.0f;   /* layer 0: the scene (RENDER_LAYER_SCENE, render/layer.h) */
}

void neon_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color)
{
    renderer_line(r, a, b, width, color_scale(color, neon_intensity(r)));   /* bloom does the glow */
}

void neon_dashed_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color, float dash, float gap)
{
    float len = vec2_length(vec2_sub(b, a));
    /* '!(x > 0)' and not 'x <= 0': a NaN fails every comparison, so only
     * the first form turns one away. */
    if (!(len > 0.0f) || !(dash > 0.0f) || SDL_isinff(len)) return;
    /* The loop below ends because each step is longer than 0. A gap of 0 or
     * less would make a step of 0 (it would never end) or dashes that
     * overlap; pieces too short to see would make millions of them. Both
     * are one solid line to the eye, and drawn as one. */
    const float step = dash + gap;
    if (!(gap > 0.0f) || len / step > (float)NEON_DASH_MAX) {
        neon_line(r, a, b, width, color);
        return;
    }
    Vec2 dir = vec2_scale(vec2_sub(b, a), 1.0f / len);   /* unit vector from a to b */
    /* Walk along the line: a dash, then a gap, until the end. */
    for (int k = 0; (float)k * step < len; k++) {
        float s = (float)k * step;
        float e = SDL_min(s + dash, len);
        neon_line(r, vec2_add(a, vec2_scale(dir, s)), vec2_add(a, vec2_scale(dir, e)), width, color);
    }
}

void neon_warning_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color)
{
    if (r->style.colour_aid) {
        neon_dashed_line(r, a, b, width + 1.0f, color, 18.0f, 12.0f);
    } else {
        neon_line(r, a, b, width, color);
    }
}

void neon_panel(Renderer *r, Vec2 center, Vec2 size, Color color, float fill_alpha)
{
    const float hw = size.x * 0.5f, hh = size.y * 0.5f;
    renderer_rect(r, center, size.x, size.y, (Color){ 0.02f, 0.01f, 0.06f, fill_alpha });
    const Vec2 frame[4] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };
    neon_poly(r, frame, 4, center, 1.5f, color_with_alpha(color, color.a * 0.45f));
    /* Corner accents: two short strokes from each corner, brighter. */
    const float len = SDL_min(hw, hh) * 0.18f;
    for (int k = 0; k < 4; k++) {
        float sx = (k == 0 || k == 3) ? -1.0f : 1.0f, sy = (k < 2) ? -1.0f : 1.0f;
        Vec2  c  = vec2(center.x + sx * hw, center.y + sy * hh);
        neon_line(r, c, vec2(c.x - sx * len, c.y), 3.0f, color);
        neon_line(r, c, vec2(c.x, c.y - sy * len), 3.0f, color);
    }
}

void neon_poly(Renderer *r, const Vec2 *points, int count, Vec2 offset, float width, Color color)
{
    for (int i = 0; i < count; i++) {
        /* (i + 1) % count wraps the last point back round to point 0. */
        Vec2 a = vec2_add(points[i], offset);
        Vec2 b = vec2_add(points[(i + 1) % count], offset);
        neon_line(r, a, b, width, color);
    }
}

void neon_ring(Renderer *r, Vec2 c, float radius, int segments, float width, Color color)
{
    const int n = SDL_max(segments, 3);
    for (int k = 0; k < n; k++) {
        const float a0 = (float)k / (float)n * 2.0f * SDL_PI_F;
        const float a1 = (float)(k + 1) / (float)n * 2.0f * SDL_PI_F;
        neon_line(r, vec2(c.x + SDL_cosf(a0) * radius, c.y + SDL_sinf(a0) * radius),
                     vec2(c.x + SDL_cosf(a1) * radius, c.y + SDL_sinf(a1) * radius), width, color);
    }
}

void neon_ring_plain(Renderer *r, Vec2 c, float radius, int segments, float width, Color color)
{
    const int n = SDL_max(segments, 3);
    for (int k = 0; k < n; k++) {
        const float a0 = (float)k / (float)n * 2.0f * SDL_PI_F, a1 = (float)(k + 1) / (float)n * 2.0f * SDL_PI_F;
        renderer_line(r, vec2(c.x + radius * SDL_cosf(a0), c.y + radius * SDL_sinf(a0)), vec2(c.x + radius * SDL_cosf(a1), c.y + radius * SDL_sinf(a1)), width, color);
    }
}

void neon_ngon(Renderer *r, Vec2 c, float radius, int n, float turn, float width, Color color)
{
    /* The corners go in a local array (on the stack, gone when the
     * function returns): neon_poly only reads them during the call. */
    Vec2 pts[NEON_NGON_MAX];
    n = SDL_clamp(n, 3, (int)NEON_NGON_MAX);
    for (int i = 0; i < n; i++) {
        const float a = turn + (float)i * 2.0f * SDL_PI_F / (float)n;
        pts[i] = vec2(SDL_cosf(a) * radius, SDL_sinf(a) * radius);
    }
    neon_poly(r, pts, n, c, width, color);
}

void neon_arc(Renderer *r, Vec2 c, float radius, float fraction, int pieces, float width, Color color)
{
    pieces = SDL_max(pieces, 1);
    const int n = (int)((float)pieces * SDL_clamp(fraction, 0.0f, 1.0f) + 0.5f);
    Vec2 last = vec2(c.x, c.y - radius);
    for (int i = 1; i <= n; i++) {
        /* From the top: sin gives x and -cos gives y, so angle 0 is 12 o'clock. */
        const float a = (float)i / (float)pieces * 2.0f * SDL_PI_F;
        const Vec2 next = vec2(c.x + SDL_sinf(a) * radius, c.y - SDL_cosf(a) * radius);
        neon_line(r, last, next, width, color);
        last = next;
    }
}

void neon_dome(Renderer *r, Vec2 c, float radius, int segments, float width, Color color, bool full)
{
    segments = SDL_max(segments, 1);
    const int steps = full ? 2 * segments : segments;
    Vec2 prev = vec2(c.x - radius, c.y);
    for (int i = 1; i <= steps; i++) {
        const float a = SDL_PI_F * (float)i / (float)segments;   /* 0..pi: left, top, right (then bottom, left) */
        const Vec2 p = vec2(c.x - radius * SDL_cosf(a), c.y - radius * SDL_sinf(a));
        neon_line(r, prev, p, width, color);
        prev = p;
    }
}
