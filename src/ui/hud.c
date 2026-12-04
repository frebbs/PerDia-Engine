/* =============================================================================
 * ui/hud.c: putting things on the screen's edges and corners, the large
 * HUD's sizes, and share bars (see hud.h)
 * ============================================================================= */

#include "ui/hud.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/neon.h"   /* neon_poly, color_with_alpha */

/* The nine anchors are numbered row by row, so the column is a remainder
 * and the row a division by three. The range is checked first: an anchor
 * may come straight from a game's tuning file, and both results index
 * arrays of three below. */
int hud_column(HudAnchor anchor)
{
    return (anchor >= 0 && anchor < HUD_ANCHOR_COUNT) ? (int)anchor % 3 : 0;
}

int hud_row(HudAnchor anchor)
{
    return (anchor >= 0 && anchor < HUD_ANCHOR_COUNT) ? (int)anchor / 3 : 0;
}

Vec2 hud_place(HudAnchor anchor, float margin_x, float margin_y)
{
    const float xs[3] = { margin_x, (float)GAME_WIDTH * 0.5f, (float)GAME_WIDTH - margin_x };
    const float ys[3] = { margin_y, (float)GAME_HEIGHT * 0.5f, (float)GAME_HEIGHT - margin_y };
    return vec2(xs[hud_column(anchor)], ys[hud_row(anchor)]);
}

FontAlign hud_align(HudAnchor anchor)
{
    static const FontAlign ALIGN[3] = { FONT_ALIGN_LEFT, FONT_ALIGN_CENTER, FONT_ALIGN_RIGHT };
    return ALIGN[hud_column(anchor)];
}

void hud_text(Renderer *r, HudAnchor anchor, float margin_x, float margin_y, int line, const char *text, float size, Color color)
{
    Vec2 at = hud_place(anchor, margin_x, margin_y);
    const float step = size * 1.6f * (float)line;
    /* font_draw_text wants the TOP of the letters. From a top anchor lines
     * go down; from a bottom one the first line sits ON the margin and the
     * rest go up; in the middle row the first line is centred on it. */
    switch (hud_row(anchor)) {
    case 0:  at.y += step; break;
    case 2:  at.y -= size + step; break;
    default: at.y += step - size * 0.5f; break;
    }
    font_draw_text(r, text, at, size, hud_align(anchor), color);
}

float hud_size(const Renderer *r, float size, float large_scale)
{
    return r->style.hud_large ? size * large_scale : size;
}

float hud_size_scale(const Renderer *r, float large_scale)
{
    return r->style.hud_large ? large_scale : 1.0f;
}

float hud_grow(float v, float origin, float scale)
{
    return origin + (v - origin) * scale;
}

/* The outline round a bar whose left end is at x = 'left' (offsets from
 * 'at'): four corners, joined by neon_poly. */
static void bar_frame(Renderer *r, Vec2 at, float width, float height, const HudBarStyle *s)
{
    if (s->frame.a <= 0.0f || s->frame_width <= 0.0f) return;
    const float pad = s->frame_pad, top = -height * 0.5f - pad, bottom = height * 0.5f + pad;
    /* The corners are offsets from 'at': for a centred bar they run from
     * -width / 2 to +width / 2, for a left-anchored one from 0 to width. */
    const float x0 = s->centred ? -width * 0.5f - pad : -pad;
    const float x1 = s->centred ? width * 0.5f + pad : width + pad;
    const Vec2 box[4] = { { x0, top }, { x1, top }, { x1, bottom }, { x0, bottom } };
    neon_poly(r, box, 4, at, s->frame_width, s->frame);
}

void hud_bar(Renderer *r, Vec2 at, float width, float height, float share, float time, const HudBarStyle *style)
{
    share = clampf(share, 0.0f, 1.0f);
    /* The left end: for a centred bar half a width left of the middle. */
    const float left = style->centred ? at.x - width * 0.5f : at.x;
    if (style->back.a > 0.0f) {
        const Vec2 mid = style->centred ? at : vec2(at.x + width * 0.5f, at.y);
        renderer_rect(r, mid, width + style->back_grow, height + style->back_grow, style->back);
    }
    if (style->frame_under) bar_frame(r, at, width, height, style);
    Color fill = style->fill;
    if (share < style->low_share) {
        const bool dark = style->blink_period > 0.0f && !r->style.reduce_flashing
                       && SDL_fmodf(time, style->blink_period) < style->blink_period * 0.5f;
        fill = dark ? color_scale(style->low, style->blink_dim) : style->low;
    }
    if (style->fill_alpha > 0.0f) fill = color_with_alpha(fill, style->fill_alpha);
    if (share > 0.0f) renderer_rect(r, vec2(left + width * share * 0.5f, at.y), width * share, height, fill);
    if (!style->frame_under) bar_frame(r, at, width, height, style);
}

HudBarStyle hud_bar_style_default(void)
{
    return (HudBarStyle){ .fill = { 0.3f, 0.9f, 1.0f, 1.0f }, .fill_alpha = 0.75f, .frame = { 0.3f, 0.6f, 0.8f, 0.8f }, .frame_width = 1.5f };
}
