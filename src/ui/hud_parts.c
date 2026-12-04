/* =============================================================================
 * ui/hud_parts.c: the pieces of a drawn display (see ui/hud_parts.h)
 *
 * Everything here is a few lines and triangles added to the Renderer
 * (renderer_line, renderer_triangle, renderer_rect); none of it keeps state.
 * ============================================================================= */
#include "ui/hud_parts.h"

#include <SDL3/SDL.h>

/* 'c' with its alpha set to 'alpha' (a colour is copied into the call: the caller's is unchanged). */
static Color faded(Color c, float alpha)
{
    c.a = alpha;
    return c;
}

void hud_strokes(Renderer *r, const float (*rows)[4], int count, Vec2 centre, float half, float width, Color c)
{
    for (int i = 0; i < count; i++) {
        renderer_line(r, vec2(centre.x + rows[i][0] * half, centre.y + rows[i][1] * half),
                      vec2(centre.x + rows[i][2] * half, centre.y + rows[i][3] * half), width, c);
    }
}

float hud_stroke_width(float half)
{
    return SDL_max(2.0f, half * 0.09f);
}

void hud_fill(Renderer *r, HudBox b, Color c)
{
    if (b.w > 0.0f && b.h > 0.0f) renderer_rect(r, vec2(b.x + b.w * 0.5f, b.y + b.h * 0.5f), b.w, b.h, c);   /* renderer_rect takes the middle */
}

void hud_plate(Renderer *r, HudBox b, float cut, bool cut_left, Color fill, Color edge)
{
    cut = SDL_min(cut, SDL_min(b.w, b.h));
    /* The box without its cut corner: a strip beside the cut, the rest below it, and a triangle in the corner. */
    hud_fill(r, (HudBox){ cut_left ? b.x + cut : b.x, b.y, b.w - cut, cut }, fill);
    hud_fill(r, (HudBox){ b.x, b.y + cut, b.w, b.h - cut }, fill);
    const float cx = cut_left ? b.x : b.x + b.w;            /* the corner that is cut off */
    const float in = cut_left ? b.x + cut : b.x + b.w - cut;
    renderer_triangle(r, vec2(in, b.y), vec2(cx, b.y + cut), vec2(in, b.y + cut), fill);
    /* The bright line along the cut, and a short one down the far side. */
    renderer_line(r, vec2(in, b.y), vec2(cx, b.y + cut), 2.0f, edge);
    const float far = cut_left ? b.x + b.w : b.x;
    renderer_line(r, vec2(far, b.y), vec2(far, b.y + b.h), 2.0f, faded(edge, 0.55f));
}

void hud_segment_bar(Renderer *r, HudBox b, float share, int segments, Color color)
{
    segments = SDL_max(segments, 1);
    share = SDL_clamp(share, 0.0f, 1.0f);
    const float gap = b.h * 0.22f, lean = b.h * 0.4f;                 /* between two segments; how far each leans */
    const float seg = (b.w - lean - gap * (float)(segments - 1)) / (float)segments;
    const float lit = share * (float)segments;                        /* 6.5: six whole segments and half of the seventh */
    for (int i = 0; i < segments; i++) {
        const float x = b.x + (float)i * (seg + gap);
        const float part = SDL_clamp(lit - (float)i, 0.0f, 1.0f);     /* how much of this segment is lit */
        for (int pass = 0; pass < 2; pass++) {                        /* the dark segment, then its lit part over it */
            const float w = pass == 0 ? seg : seg * part;
            if (w <= 0.0f) continue;
            const Color c = pass == 0 ? faded(color, 0.15f) : color;
            /* A leaning box: its top edge is 'lean' to the right of its bottom edge. Two triangles. */
            const Vec2 bl = vec2(x, b.y + b.h), br = vec2(x + w, b.y + b.h), tl = vec2(x + lean, b.y), tr = vec2(x + w + lean, b.y);
            renderer_triangle(r, bl, br, tr, c);
            renderer_triangle(r, bl, tr, tl, c);
        }
    }
}

void hud_meter(Renderer *r, HudBox b, float share, Color color)
{
    hud_fill(r, b, faded(color, 0.18f));
    hud_fill(r, (HudBox){ b.x, b.y, b.w * SDL_clamp(share, 0.0f, 1.0f), b.h }, color);
}

void hud_outline(Renderer *r, HudBox b, float width, Color c)
{
    renderer_line(r, vec2(b.x, b.y), vec2(b.x + b.w, b.y), width, c);
    renderer_line(r, vec2(b.x + b.w, b.y), vec2(b.x + b.w, b.y + b.h), width, c);
    renderer_line(r, vec2(b.x + b.w, b.y + b.h), vec2(b.x, b.y + b.h), width, c);
    renderer_line(r, vec2(b.x, b.y + b.h), vec2(b.x, b.y), width, c);
}

void hud_corners(Renderer *r, HudBox b, float len, float width, Color c)
{
    for (int k = 0; k < 4; k++) {
        const float sx = (k & 1) != 0 ? -1.0f : 1.0f, sy = (k & 2) != 0 ? -1.0f : 1.0f;   /* which way this corner's marks run */
        const Vec2 corner = vec2(sx > 0.0f ? b.x : b.x + b.w, sy > 0.0f ? b.y : b.y + b.h);
        renderer_line(r, corner, vec2(corner.x + sx * len, corner.y), width, c);
        renderer_line(r, corner, vec2(corner.x, corner.y + sy * len), width, c);
    }
}

void hud_tick_box(Renderer *r, float x, float y, float side, bool done, Color color)
{
    hud_outline(r, (HudBox){ x, y, side, side }, 2.0f, color);
    if (!done) return;
    renderer_line(r, vec2(x + side * 0.2f, y + side * 0.55f), vec2(x + side * 0.42f, y + side * 0.8f), 3.0f, color);
    renderer_line(r, vec2(x + side * 0.42f, y + side * 0.8f), vec2(x + side * 0.85f, y + side * 0.18f), 3.0f, color);
}
