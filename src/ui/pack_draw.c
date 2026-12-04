/* =============================================================================
 * ui/pack_draw.c: the grid of a pack's slots (see pack_draw.h)
 *
 * The geometry is one small function: slot i is at column i % columns, row
 * i / columns; the columns are spread so the first slot's left edge is at
 * the origin and the last column's right edge is at origin + width. Drawing
 * and mouse picking both use it, so they cannot disagree.
 * ============================================================================= */
#include "ui/pack_draw.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "render/font.h"

PackStyle pack_style_default(void)
{
    PackStyle s = { 0 };
    s.slot = 96.0f;
    s.row_gap = 14.0f;
    s.line = 2.0f;
    s.cursor_out = 5.0f;
    s.cursor_len = 28.0f;
    s.cursor_line = 4.0f;
    s.count_size = 20.0f;
    s.count_inset_x = 8.0f;
    s.count_inset_y = 28.0f;
    s.show_cursor = true;
    s.fill = (Color){ 0.03f, 0.05f, 0.12f, 1.0f };
    s.outline_filled = (Color){ 0.3f, 0.9f, 1.0f, 0.7f };
    s.outline_empty = (Color){ 0.3f, 0.9f, 1.0f, 0.25f };
    s.cursor = (Color){ 1.0f, 0.85f, 0.3f, 1.0f };
    s.count = (Color){ 1.0f, 0.85f, 0.3f, 1.0f };
    return s;
}

float pack_grid_height(const PackRules *rules, const PackStyle *style)
{
    const int rows = (rules->slots + rules->columns - 1) / rules->columns;   /* rounded up */
    return (float)rows * (style->slot + style->row_gap) - style->row_gap;
}

/* The top-left corner of slot 'index'. */
static Vec2 slot_corner(const PackRules *rules, const PackStyle *style, Vec2 origin, float width, int index)
{
    const float gap = rules->columns > 1 ? (width - style->slot * (float)rules->columns) / (float)(rules->columns - 1) : 0.0f;
    const int column = index % rules->columns, row = index / rules->columns;   /* whole numbers: the row is the division's floor */
    return vec2(origin.x + (float)column * (style->slot + gap), origin.y + (float)row * (style->slot + style->row_gap));
}

Vec2 pack_slot_center(const PackRules *rules, const PackStyle *style, Vec2 origin, float width, int index)
{
    const Vec2 c = slot_corner(rules, style, origin, width, index);
    return vec2(c.x + style->slot * 0.5f, c.y + style->slot * 0.5f);
}

int pack_slot_at(const PackRules *rules, const PackStyle *style, Vec2 origin, float width, Vec2 p)
{
    for (int i = 0; i < rules->slots; i++) {
        const Vec2 c = slot_corner(rules, style, origin, width, i);
        if (p.x >= c.x && p.x <= c.x + style->slot && p.y >= c.y && p.y <= c.y + style->slot) return i;
    }
    return -1;
}

/* The outline of a square from its top-left corner. */
static void outline(Renderer *r, Vec2 c, float side, float width, Color color)
{
    renderer_line(r, vec2(c.x, c.y), vec2(c.x + side, c.y), width, color);
    renderer_line(r, vec2(c.x + side, c.y), vec2(c.x + side, c.y + side), width, color);
    renderer_line(r, vec2(c.x + side, c.y + side), vec2(c.x, c.y + side), width, color);
    renderer_line(r, vec2(c.x, c.y + side), vec2(c.x, c.y), width, color);
}

/* Four corner marks round a square, each 'len' long. */
static void corners(Renderer *r, Vec2 c, float side, float len, float width, Color color)
{
    for (int k = 0; k < 4; k++) {
        const float sx = (k & 1) != 0 ? -1.0f : 1.0f, sy = (k & 2) != 0 ? -1.0f : 1.0f;   /* which way this corner's marks run */
        const Vec2 corner = vec2(sx > 0.0f ? c.x : c.x + side, sy > 0.0f ? c.y : c.y + side);
        renderer_line(r, corner, vec2(corner.x + sx * len, corner.y), width, color);
        renderer_line(r, corner, vec2(corner.x, corner.y + sy * len), width, color);
    }
}

void pack_draw(Renderer *r, const Pack *pack, const PackRules *rules, const PackStyle *style, Vec2 origin, float width)
{
    const float side = style->slot;
    char text[16];   /* snprintf never writes past 'sizeof text' bytes */
    for (int i = 0; i < rules->slots; i++) {
        const PackSlot *slot = &pack->slots[i];
        const bool filled = slot->kind > 0;
        const Vec2 c = slot_corner(rules, style, origin, width, i);
        const Vec2 mid = vec2(c.x + side * 0.5f, c.y + side * 0.5f);
        renderer_rect(r, mid, side, side, style->fill);
        outline(r, c, side, style->line, filled ? style->outline_filled : style->outline_empty);
        if (!filled) continue;
        if (style->draw_item != NULL) {
            style->draw_item(r, slot, mid, side, style->user);
        } else {
            snprintf(text, sizeof text, "%d", slot->kind);
            font_draw_text(r, text, vec2(mid.x, mid.y - side * 0.15f), side * 0.3f, FONT_ALIGN_CENTER, style->count);
        }
        if (slot->count > 1) {
            snprintf(text, sizeof text, "X%d", slot->count);
            font_draw_text(r, text, vec2(c.x + side - style->count_inset_x, c.y + side - style->count_inset_y), style->count_size,
                           FONT_ALIGN_RIGHT, style->count);
        }
    }
    if (style->show_cursor && pack->cursor >= 0 && pack->cursor < rules->slots) {
        const Vec2 c = slot_corner(rules, style, origin, width, pack->cursor);
        corners(r, vec2(c.x - style->cursor_out, c.y - style->cursor_out), side + 2.0f * style->cursor_out, style->cursor_len,
                style->cursor_line, style->cursor);
    }
}
