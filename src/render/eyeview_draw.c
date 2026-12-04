/* =============================================================================
 * render/eyeview_draw.c: the eye-view's line drawn as a band of light
 *
 * See eyeview.h (EyeViewStrip, eyeview_draw_strip). The picture, from the
 * back to the front (the background under it is the caller's):
 *   - the horizon: a faint line through the middle, where the plane is;
 *   - a faint halo round each shape's nearest point (where it is brightest);
 *   - the LINE OF LIGHT: for each column of the cast, a soft vertical glow
 *     brightest on the horizon and fading up and down, in the colour of
 *     what the column meets, as bright as the fog lets it be; a thin neon
 *     core along the horizon on top, so the bloom makes it shine.
 *     Neighbouring columns blend into each other (each quad has this
 *     column's colour on its left corners and the next one's on its right);
 *     the two ends of the field fade out (the edge of sight);
 *   - two pairs of small chevrons at the middle: straight ahead.
 *
 * Contrast: the brightness is raised to strip->contrast before it is drawn
 * (over 1 deepens the shading), a drawing choice only: rules and bots read
 * the cast's own numbers. Drawing only: reads its arguments, keeps nothing.
 * ============================================================================= */

#include "render/eyeview.h"

#include <SDL3/SDL_stdinc.h>
#include "render/neon.h"

/* The most shapes that get a halo: a shape whose index is at or past this
 * is drawn in the line but has no halo (a bound on the work, not memory). */
enum { HALO_SHAPES_MAX = 64 };

EyeViewStrip eyeview_strip_default(float x0, float x1, float cy, float half)
{
    EyeViewStrip s;
    s.x0 = x0;
    s.x1 = x1;
    s.cy = cy;
    s.half = half;
    s.contrast = 1.0f;
    s.edge_fade = 0.06f;
    s.line_width = 3.0f;
    s.color = (Color){ 0.35f, 0.5f, 1.0f, 1.0f };
    s.horizon = (Color){ 0.25f, 0.35f, 0.65f, 0.35f };
    s.ahead = (Color){ 0.5f, 0.85f, 1.0f, 0.7f };
    s.halo = 0.3f;
    return s;
}

/* The colour of shape 'shape': its own, or the strip's when it has none. */
static Color shape_color(const EyeViewStrip *st, int shape, const Color *colors, int color_count)
{
    return (colors != NULL && shape < color_count) ? colors[shape] : st->color;
}

/* The colour column 'i' shows: what it meets, as bright as the fog (and the
 * contrast) let it be, fading at the two ends of the field. Black for nothing. */
static Color column_color(const EyeViewStrip *st, const EyeColumn *cols, int n, int i, const Color *colors,
                          int color_count)
{
    const EyeColumn *c = &cols[i];
    if (c->shape < 0 || c->brightness <= 0.0f) return (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    float edge = 1.0f;
    if (st->edge_fade > 0.0f) {
        /* 0 at the ends, 1 once 'edge_fade' of the width in. */
        edge = smoothstepf(clampf((float)SDL_min(i, n - 1 - i) / ((float)n * st->edge_fade), 0.0f, 1.0f));
    }
    const float v = SDL_powf(c->brightness, st->contrast) * edge;
    return color_scale(shape_color(st, c->shape, colors, color_count), v);
}

/* The line of light: a soft glow per column, blended into its neighbour,
 * and the neon core along the horizon. */
static void draw_line_of_light(Renderer *r, const EyeViewStrip *st, const EyeColumn *cols, int n,
                               const Color *colors, int color_count)
{
    const float cw = (st->x1 - st->x0) / (float)n;
    Color here = column_color(st, cols, n, 0, colors, color_count);
    for (int i = 0; i < n; i++) {
        const Color next = i + 1 < n ? column_color(st, cols, n, i + 1, colors, color_count) : here;
        const float xa = st->x0 + (float)i * cw;
        const float xb = xa + cw;
        if (here.r + here.g + here.b + next.r + next.g + next.b > 0.003f) {
            /* Corners in the order top-left, top-right, bottom-right, bottom-left. */
            const Color up[4] = { color_with_alpha(here, 0.0f), color_with_alpha(next, 0.0f), next, here };
            const Color down[4] = { here, next, color_with_alpha(next, 0.0f), color_with_alpha(here, 0.0f) };
            renderer_rect_gradient(r, vec2(xa, st->cy - st->half), vec2(xb, st->cy), up);
            renderer_rect_gradient(r, vec2(xa, st->cy), vec2(xb, st->cy + st->half), down);
            neon_line(r, vec2(xa, st->cy), vec2(xb, st->cy), st->line_width, here);
        }
        here = next;
    }
}

/* A faint halo where each shape in sight is nearest (and so brightest).
 * Behind the line, at a low alpha: a halo, not a spot. */
static void draw_halos(Renderer *r, const EyeViewStrip *st, const EyeViewEye *eye, const EyeColumn *cols, int n,
                       const Color *colors, int color_count)
{
    int top = -1;   /* the highest shape index any column shows */
    for (int i = 0; i < n; i++) top = SDL_max(top, cols[i].shape);
    top = SDL_min(top, HALO_SHAPES_MAX - 1);
    const float cw = (st->x1 - st->x0) / (float)n;
    for (int k = 0; k <= top; k++) {
        EyeProfile p;
        if (!eyeview_profile(eye, cols, n, k, &p) || p.peak_brightness <= 0.0f) continue;
        const float a = st->halo * SDL_powf(p.peak_brightness, st->contrast);
        const Color c = color_with_alpha(shape_color(st, k, colors, color_count), a);
        renderer_glow(r, vec2(st->x0 + ((float)p.nearest + 0.5f) * cw, st->cy), st->half * 1.4f, c);
    }
}

/* The straight-ahead chevrons: one pair above the glow pointing down at the
 * horizon, one below pointing up. */
static void draw_ahead(Renderer *r, const EyeViewStrip *st)
{
    const float mid = (st->x0 + st->x1) * 0.5f;
    const float tick = st->half * 0.18f;
    const float gap = st->half * 1.05f;
    for (int side = -1; side <= 1; side += 2) {
        const float tip = st->cy + (float)side * gap;
        const float back = tip + (float)side * tick;
        neon_line(r, vec2(mid - tick, back), vec2(mid, tip), 2.0f, st->ahead);
        neon_line(r, vec2(mid + tick, back), vec2(mid, tip), 2.0f, st->ahead);
    }
}

void eyeview_draw_strip(Renderer *r, const EyeViewStrip *strip, const EyeViewEye *eye, const EyeColumn *cols,
                        int count, const Color *shape_colors, int color_count)
{
    if (count <= 0 || strip->x1 <= strip->x0) return;
    if (strip->horizon.a > 0.0f) {
        renderer_line(r, vec2(strip->x0, strip->cy), vec2(strip->x1, strip->cy), 1.5f, strip->horizon);
    }
    if (strip->halo > 0.0f) draw_halos(r, strip, eye, cols, count, shape_colors, color_count);
    draw_line_of_light(r, strip, cols, count, shape_colors, color_count);
    if (strip->ahead.a > 0.0f) draw_ahead(r, strip);
}
