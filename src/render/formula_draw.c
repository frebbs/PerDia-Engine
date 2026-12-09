/* =============================================================================
 * render/formula_draw.c: a laid-out formula pushed through the renderer
 * (render/formula.h)
 *
 * The layout is done (formula_layout.c): what is left is to draw each item
 * where it stands, moved to the caller's corner. Three kinds, three calls:
 *   a GLYPH   two textured triangles of the font's atlas, in a run of the
 *             DISTANCE kind (render/layer.h), which cuts the field at the
 *             letter's outline over one pixel. Triangles, not the font's
 *             own rectangle call, because a slanted letter's box is a
 *             parallelogram: its top edge pushed right, its bottom left.
 *             The shader measures the field's change from pixel to pixel
 *             (fwidth), so a slanted or stretched glyph keeps a sharp edge;
 *   a RULE    a filled rectangle;
 *   a STROKE  a capsule (a line with round ends), smoothed by the renderer.
 * Each kind is drawn in one go, so the batch changes run as seldom as it can.
 *
 * LIGHTING A PART: a soft round box behind every part of the name, then
 * that part's items in the lit colour (FormulaPart says which items).
 * ============================================================================= */

#include "render/formula.h"

#include <SDL3/SDL.h>
#include "render/layer.h"
#include "render/sdffont.h"

/* How far the lit box reaches past a part's own box, and how round its
 * corners are (shares of the formula's size); how strong its colour is. */
static const float LIT_PAD = 0.16f;
static const float LIT_ROUND = 0.22f;
static const float LIT_BOX_ALPHA = 0.20f;
/* Nothing is drawn thinner than this many units: a thinner line would
 * vanish between pixels on a small interface. */
static const float THINNEST = 1.0f;

/* Is item 'index' inside a part called 'lit'? */
static bool item_lit(const Formula *f, int index, const char *lit)
{
    if (lit == NULL) return false;
    for (int i = formula_part_find(f, lit, -1); i >= 0; i = formula_part_find(f, lit, i)) {
        if (index >= f->parts[i].first && index < f->parts[i].first + f->parts[i].count) return true;
    }
    return false;
}

static void draw_glyph(Renderer *r, const FormulaItem *it, Vec2 at, Color color)
{
    const Texture *atlas = &r->font_atlas[it->face < SDFFONT_FACE_COUNT ? it->face : SDFFONT_REGULAR];
    /* The four corners, clockwise from the top left, and the atlas's. */
    const Vec2 a = vec2(at.x + it->x0 + it->lean_top, at.y + it->y0), b = vec2(at.x + it->x1 + it->lean_top, at.y + it->y0);
    const Vec2 c = vec2(at.x + it->x1 + it->lean_bottom, at.y + it->y1), d = vec2(at.x + it->x0 + it->lean_bottom, at.y + it->y1);
    const Vec2 ta = vec2(it->u0, it->v0), tb = vec2(it->u1, it->v0), tc = vec2(it->u1, it->v1), td = vec2(it->u0, it->v1);
    renderer_textured_triangle(r, atlas, a, b, c, ta, tb, tc, color);
    renderer_textured_triangle(r, atlas, a, c, d, ta, tc, td, color);
}

static void draw_rule(Renderer *r, const FormulaItem *it, Vec2 at, Color color)
{
    float w = it->x1 - it->x0, h = it->y1 - it->y0;
    w = SDL_max(w, THINNEST);
    h = SDL_max(h, THINNEST);
    renderer_rect(r, vec2(at.x + (it->x0 + it->x1) * 0.5f, at.y + (it->y0 + it->y1) * 0.5f), w, h, color);
}

void formula_draw(Renderer *r, const Formula *f, Vec2 top_left, Color color, const char *lit, Color lit_color)
{
    if (r == NULL || f == NULL || f->item_count <= 0) return;
    if (!sdffont_renderer_use(r, SDFFONT_REGULAR) || !sdffont_renderer_use(r, SDFFONT_SEMIBOLD)) return;
    /* Behind everything: the lit parts' boxes. */
    const float pad = LIT_PAD * f->size;
    for (int i = formula_part_find(f, lit, -1); i >= 0; i = formula_part_find(f, lit, i)) {
        const FormulaPart *p = &f->parts[i];
        Color box = lit_color;
        box.a *= LIT_BOX_ALPHA;
        renderer_round_rect(r, vec2(top_left.x + p->x + p->w * 0.5f, top_left.y + p->y + p->h * 0.5f),
                            p->w + 2.0f * pad, p->h + 2.0f * pad, LIT_ROUND * f->size, box);
    }
    for (int i = 0; i < f->item_count; i++) {
        const FormulaItem *it = &f->items[i];
        const Color c = item_lit(f, i, lit) ? lit_color : color;
        if (it->kind == FORMULA_RULE) {
            draw_rule(r, it, top_left, c);
        } else if (it->kind == FORMULA_STROKE) {
            renderer_capsule(r, vec2(top_left.x + it->x0, top_left.y + it->y0), vec2(top_left.x + it->x1, top_left.y + it->y1),
                             SDL_max(it->thickness, THINNEST), c);
        }
    }
    /* The glyphs last and together: one run a face while nothing else is drawn between. */
    const RenderKind before = renderer_set_kind(r, RENDER_KIND_DISTANCE);
    for (int i = 0; i < f->item_count; i++) {
        if (f->items[i].kind == FORMULA_GLYPH) {
            draw_glyph(r, &f->items[i], top_left, item_lit(f, i, lit) ? lit_color : color);
        }
    }
    renderer_set_kind(r, before);
}
