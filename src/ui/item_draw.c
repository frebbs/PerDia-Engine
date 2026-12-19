/* =============================================================================
 * ui/item_draw.c: items, slots and the item screen drawn (see item_draw.h)
 *
 * Only reads what it draws. Shapes are filled triangles and thick lines of
 * the 2D batch (render/renderer.h), words the vector face (render/font.h);
 * the layer is set for the call and put back as it was.
 * ============================================================================= */
#include "ui/item_draw.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/layer.h"

ItemDrawStyle item_draw_style(const UiStyle *ui)
{
    ItemDrawStyle st;
    SDL_zero(st);
    st.slot = color_mix(ui->panel, (Color){ 0.0f, 0.0f, 0.0f, 1.0f }, 0.35f);   /* darker than the panel: light items and counts stand out */
    st.slot.a = 0.92f;
    st.slot_edge = ui->panel_edge;
    st.panel = ui->panel;
    st.panel.a *= ui->panel_opacity;
    st.panel_edge = ui->panel_edge;
    st.title = ui->heading;
    st.count = ui->text;
    st.cursor = ui->focus;
    st.wear = ui->bar_fill;
    st.worn = ui->warn;
    st.text = ui->text;
    st.line = SDL_max(ui->edge_width, 1.5f);
    st.title_size = ui->text_body;
    st.count_size = 0.26f;
    st.name_size = ui->text_body;
    st.padding = ui->padding;
    st.in_scene = ui->in_scene;
    return st;
}

/* ---- Shapes ------------------------------------------------------------------------------ */

/* A filled convex polygon of 'n' corners round 'c' (a fan of triangles). */
static void fill_poly(Renderer *r, const Vec2 *p, int n, Color color)
{
    for (int i = 1; i + 1 < n; i++) renderer_triangle(r, p[0], p[i], p[i + 1], color);
}

/* A regular polygon of 'n' corners, 'radius' from its centre to a corner, turned by 'turn'. */
static void fill_ngon(Renderer *r, Vec2 c, float radius, int n, float turn, Color color)
{
    Vec2 p[12];
    n = SDL_clamp(n, 3, 12);
    for (int i = 0; i < n; i++) {
        const float a = turn + (float)i * 2.0f * SDL_PI_F / (float)n;
        p[i] = vec2(c.x + radius * SDL_cosf(a), c.y + radius * SDL_sinf(a));
    }
    fill_poly(r, p, n, color);
}

/* The four lines round a box at 'corner', 'w' x 'h'. */
static void frame(Renderer *r, Vec2 corner, float w, float h, float width, Color color)
{
    const Vec2 a = corner, b = vec2(corner.x + w, corner.y), c = vec2(corner.x + w, corner.y + h), d = vec2(corner.x, corner.y + h);
    renderer_line(r, a, b, width, color);
    renderer_line(r, b, c, width, color);
    renderer_line(r, c, d, width, color);
    renderer_line(r, d, a, width, color);
}

/* A handle from bottom-left to top-right, 'head' across its top end ('blade': along it instead). */
static void draw_tool(Renderer *r, const ItemKind *k, Vec2 c, float s, bool blade)
{
    const Vec2 lo = vec2(c.x - s * 0.32f, c.y + s * 0.32f), hi = vec2(c.x + s * 0.26f, c.y - s * 0.26f);
    if (blade) {
        const Vec2 guard = vec2(c.x - s * 0.14f, c.y + s * 0.14f);
        renderer_line(r, lo, guard, s * 0.1f, k->color);
        renderer_line(r, guard, vec2(c.x + s * 0.34f, c.y - s * 0.34f), s * 0.12f, k->accent);
        renderer_line(r, vec2(guard.x - s * 0.12f, guard.y - s * 0.12f), vec2(guard.x + s * 0.12f, guard.y + s * 0.12f), s * 0.07f, k->accent);
        return;
    }
    renderer_line(r, lo, hi, s * 0.09f, k->color);
    renderer_line(r, vec2(hi.x - s * 0.24f, hi.y - s * 0.12f), vec2(hi.x + s * 0.12f, hi.y + s * 0.24f), s * 0.14f, k->accent);
}

/* A bucket: a body narrower at its foot, and a rim. */
static void draw_pot(Renderer *r, const ItemKind *k, Vec2 c, float s)
{
    const Vec2 body[4] = { { c.x - s * 0.3f, c.y - s * 0.22f }, { c.x + s * 0.3f, c.y - s * 0.22f },
                           { c.x + s * 0.22f, c.y + s * 0.3f }, { c.x - s * 0.22f, c.y + s * 0.3f } };
    fill_poly(r, body, 4, k->color);
    renderer_line(r, vec2(c.x - s * 0.34f, c.y - s * 0.24f), vec2(c.x + s * 0.34f, c.y - s * 0.24f), s * 0.08f, k->accent);
}

void item_shape_draw(Renderer *r, const ItemKind *kind, Vec2 centre, float side)
{
    if (kind == NULL) return;
    const float s = side, h = side * 0.3f;
    switch (kind->shape) {
    case ITEM_SHAPE_DISC:
        fill_ngon(r, centre, h, 10, 0.0f, kind->color);
        fill_ngon(r, vec2(centre.x - h * 0.3f, centre.y - h * 0.3f), h * 0.35f, 8, 0.0f, kind->accent);
        break;
    case ITEM_SHAPE_DIAMOND:
        fill_ngon(r, centre, h * 1.15f, 4, SDL_PI_F * 0.5f, kind->color);
        fill_ngon(r, centre, h * 0.5f, 4, SDL_PI_F * 0.5f, kind->accent);
        break;
    case ITEM_SHAPE_ROD:
        renderer_line(r, vec2(centre.x - s * 0.3f, centre.y + s * 0.3f), vec2(centre.x + s * 0.3f, centre.y - s * 0.3f), s * 0.12f, kind->color);
        renderer_line(r, vec2(centre.x + s * 0.2f, centre.y - s * 0.2f), vec2(centre.x + s * 0.3f, centre.y - s * 0.3f), s * 0.12f, kind->accent);
        break;
    case ITEM_SHAPE_TOOL:  draw_tool(r, kind, centre, s, false); break;
    case ITEM_SHAPE_BLADE: draw_tool(r, kind, centre, s, true); break;
    case ITEM_SHAPE_POT:   draw_pot(r, kind, centre, s); break;
    default:   /* ITEM_SHAPE_BLOCK, and a shape out of range */
        renderer_rect(r, centre, h * 2.0f, h * 2.0f, kind->color);
        renderer_rect(r, vec2(centre.x, centre.y - h * 0.7f), h * 2.0f, h * 0.6f, kind->accent);
        break;
    }
}

/* ---- A slot ------------------------------------------------------------------------------- */

/* The item of 'stack' and its count and wear, over a slot at 'corner' (no box). */
static void draw_stack(Renderer *r, const ItemDrawStyle *style, const ItemKinds *kinds, ItemStack stack, Vec2 corner, float side)
{
    const ItemKind *k = item_kind(kinds, stack.kind);
    if (k == NULL || stack.count <= 0) return;
    const Vec2 mid = vec2(corner.x + side * 0.5f, corner.y + side * 0.5f);
    if (style->draw_item != NULL) style->draw_item(r, k, stack, mid, side, style->user);
    else item_shape_draw(r, k, mid, side);
    if (stack.count > 1) {
        char text[16];   /* snprintf never writes past 'sizeof text' bytes */
        snprintf(text, sizeof text, "%d", stack.count);
        const float size = side * style->count_size;
        font_draw_text(r, text, vec2(corner.x + side - side * 0.08f, corner.y + side - size - side * 0.08f), size, FONT_ALIGN_RIGHT, style->count);
    }
    if (k->wear > 0 && stack.wear > 0) {
        const float left = 1.0f - (float)stack.wear / (float)k->wear;
        const Color c = color_lerp(style->worn, style->wear, left);
        const float w = side * 0.76f;
        renderer_rect(r, vec2(corner.x + side * 0.12f + w * left * 0.5f, corner.y + side * 0.9f), w * left, side * 0.06f, c);
    }
}

void item_slot_draw(Renderer *r, const ItemDrawStyle *style, const ItemKinds *kinds, ItemStack stack, Vec2 corner, float side, bool lit)
{
    renderer_rect(r, vec2(corner.x + side * 0.5f, corner.y + side * 0.5f), side, side, style->slot);
    frame(r, corner, side, side, lit ? style->line * 2.0f : style->line, lit ? style->cursor : style->slot_edge);
    draw_stack(r, style, kinds, stack, corner, side);
}

/* ---- The screen --------------------------------------------------------------------------- */

/* Area 'a''s panel, title and slots ('lit': the slot under the cursor, -1 none). */
static void draw_area(Renderer *r, const ItemScreen *s, const ItemScreenSetup *set, const ItemDrawStyle *style, int a)
{
    float b[4];
    item_area_box(set, a, b);
    if (b[2] <= 0.0f) return;
    const float pad = style->padding;
    const Vec2 corner = vec2(b[0] - pad, b[1] - pad);
    const float w = b[2] + 2.0f * pad, h = b[3] + 2.0f * pad;
    renderer_rect(r, vec2(corner.x + w * 0.5f, corner.y + h * 0.5f), w, h, style->panel);
    frame(r, corner, w, h, style->line, style->panel_edge);
    const ItemArea *A = &set->area[a];
    if (A->title != NULL) font_draw_text(r, A->title, vec2(corner.x, corner.y - style->title_size * 1.6f), style->title_size, FONT_ALIGN_LEFT, style->title);
    const int n = item_area_count(set, a);
    for (int i = 0; i < n; i++) {
        const bool lit = (a == s->area && i == s->slot) || (s->drag != 0 && (s->dragged[a] >> i & 1u) != 0);
        item_slot_draw(r, style, set->kinds, item_area_stack(set, a, i), item_area_slot(set, a, i), set->slot, lit);
    }
    if (A->role == ITEM_AREA_RESULT) {   /* an arrow pointing at the result */
        const Vec2 c = item_area_slot(set, a, 0);
        const float y = c.y + set->slot * 0.5f, x1 = c.x - set->slot * 0.25f, x0 = x1 - set->slot * 0.7f;
        renderer_line(r, vec2(x0, y), vec2(x1, y), style->line * 2.0f, style->title);
        renderer_triangle(r, vec2(x1 + set->slot * 0.12f, y), vec2(x1 - set->slot * 0.12f, y - set->slot * 0.16f),
                          vec2(x1 - set->slot * 0.12f, y + set->slot * 0.16f), style->title);
    }
}

/* The words of the item under the cursor (or in the hand), under the lowest area. */
static void draw_name(Renderer *r, const ItemScreen *s, const ItemScreenSetup *set, const ItemDrawStyle *style)
{
    ItemStack st = item_area_stack(set, s->area, s->slot);
    if (item_stack_empty(st)) st = s->held;
    const ItemKind *k = item_kind(set->kinds, st.kind);
    if (k == NULL || k->words == NULL) return;
    float x0 = 1e30f, x1 = -1e30f, bottom = 0.0f;
    for (int a = 0; a < set->areas; a++) {
        float b[4];
        item_area_box(set, a, b);
        if (b[2] <= 0.0f) continue;
        x0 = SDL_min(x0, b[0]);
        x1 = SDL_max(x1, b[0] + b[2]);
        bottom = SDL_max(bottom, b[1] + b[3]);
    }
    if (x1 < x0) return;
    font_draw_text(r, k->words, vec2((x0 + x1) * 0.5f, bottom + style->padding + style->name_size), style->name_size, FONT_ALIGN_CENTER, style->text);
}

void item_screen_draw(Renderer *r, const ItemScreen *s, const ItemScreenSetup *set, const ItemDrawStyle *style)
{
    if (s == NULL || set == NULL || !s->open) return;
    const RenderLayer before = renderer_set_layer(r, style->in_scene ? RENDER_LAYER_SCENE : RENDER_LAYER_UI);
    for (int a = 0; a < set->areas && a < ITEM_SCREEN_AREAS; a++) draw_area(r, s, set, style, a);
    draw_name(r, s, set, style);
    if (!item_stack_empty(s->held)) {   /* the hand, over everything */
        const float side = set->slot;
        Vec2 corner = item_area_slot(set, s->area, s->slot);
        if (s->pointer_on) corner = vec2(s->pointer_x - side * 0.5f, s->pointer_y - side * 0.5f);
        else corner = vec2(corner.x + side * 0.3f, corner.y - side * 0.3f);
        draw_stack(r, style, set->kinds, s->held, corner, side);
    }
    renderer_set_layer(r, before);
}
