/* =============================================================================
 * render/formula_box.c: the single shapes of a formula (render/formula.h)
 *
 * formula_layout.c arranges boxes; this file MAKES the smallest ones and
 * writes their items: a glyph (upright, slanted, upside down, stretched),
 * a run of words, a rule, a stroke, and the shapes built of those: a root
 * sign, a bracket of any height, a mark over a letter, the signs the font
 * lacks.
 *
 * WHERE A NEW SHAPE STANDS. Every function here adds its items with the
 * shape's left edge at x = 0 and its baseline at y = 0; above the baseline
 * is NEGATIVE y, as on the screen. The caller then moves them
 * (formula_shift) to where the shape belongs. A box's 'asc' and 'desc' are
 * both positive: how far it reaches above and below the baseline.
 *
 * A GLYPH'S INK. The font gives a glyph as a quad of the atlas that is
 * larger than the letter: it holds the distance field's spread all round
 * (render/sdffont.h). The letter's own edges ("the ink") are the quad's,
 * moved in by that spread: what the layout needs to stack things closely.
 *
 * Everything here is pure: the font's measuring and the item array.
 * ============================================================================= */

#include "render/formula_internal.h"

#include <SDL3/SDL.h>
#include "render/sdffont.h"

/* How far a slanted letter leans: the tangent of Inter's own italic angle
 * (about 9.4 degrees). */
static const float SLANT = 0.17f;
/* A slanted glyph turns about this height above the baseline (a share of
 * the size): half the small letters' height, so it leans right at the top
 * and left at the foot and keeps its place in the line. */
static const float SLANT_PIVOT = 0.36f;

FormulaMark formula_mark(const FormulaLay *l)
{
    return (FormulaMark){ l->out->item_count, l->out->part_count };
}

void formula_shift_range(FormulaLay *l, FormulaMark from, FormulaMark to, float dx, float dy)
{
    Formula *f = l->out;
    for (int i = from.items; i < to.items; i++) {
        f->items[i].x0 += dx;
        f->items[i].x1 += dx;
        f->items[i].y0 += dy;
        f->items[i].y1 += dy;
    }
    for (int i = from.parts; i < to.parts; i++) {
        f->parts[i].x += dx;
        f->parts[i].y += dy;
    }
}

void formula_shift(FormulaLay *l, FormulaMark from, float dx, float dy)
{
    formula_shift_range(l, from, formula_mark(l), dx, dy);
}

/* The next free item, zeroed and of 'kind'; NULL (and the layout marked
 * full) when the array is. */
static FormulaItem *new_item(FormulaLay *l, FormulaItemKind kind)
{
    if (l->out->item_count >= FORMULA_MAX_ITEMS) {
        l->full = true;
        return NULL;
    }
    FormulaItem *it = &l->out->items[l->out->item_count++];
    SDL_zerop(it);
    it->kind = (unsigned char)kind;
    it->part = -1;
    return it;
}

void formula_add_rule(FormulaLay *l, float x0, float y0, float x1, float y1)
{
    FormulaItem *it = new_item(l, FORMULA_RULE);
    if (it == NULL) return;
    it->x0 = x0;
    it->y0 = y0;
    it->x1 = x1;
    it->y1 = y1;
}

void formula_add_stroke(FormulaLay *l, float x0, float y0, float x1, float y1, float thickness)
{
    FormulaItem *it = new_item(l, FORMULA_STROKE);
    if (it == NULL) return;
    it->x0 = x0;
    it->y0 = y0;
    it->x1 = x1;
    it->y1 = y1;
    it->thickness = thickness;
}

/* 'cp' as a UTF-8 string in 'out' (5 bytes at least): what the font's
 * layout reads. Code points up to U+FFFF are all the font has. */
static void utf8_of(int cp, char out[5])
{
    int n = 0;
    if (cp < 0x80) {
        out[n++] = (char)cp;
    } else if (cp < 0x800) {
        out[n++] = (char)(0xC0 | (cp >> 6));
        out[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        out[n++] = (char)(0xE0 | ((cp >> 12) & 0x0F));
        out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[n++] = (char)(0x80 | (cp & 0x3F));
    }
    out[n] = '\0';
}

/* Adds the quads of 'text' (one line, the pen at x = 0, the baseline at
 * y = 0) as glyph items and returns the run's box by its ink. */
static FormulaBoxed add_quads(FormulaLay *l, SdfFace face, const char *text, float size)
{
    enum { MAX = 128 };
    SdfQuad quads[MAX];
    const int count = SDL_min(sdffont_layout(face, text, vec2(0.0f, -size), size, FONT_ALIGN_LEFT, 0, quads, MAX), MAX);
    const float spread = sdffont_field_range(face, size) * 0.5f;
    FormulaBoxed box = { sdffont_text_width(face, text, size, 0), 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < count; i++) {
        FormulaItem *it = new_item(l, FORMULA_GLYPH);
        if (it == NULL) break;
        const SdfQuad *q = &quads[i];
        it->x0 = q->x0;
        it->y0 = q->y0;
        it->x1 = q->x1;
        it->y1 = q->y1;
        it->u0 = q->u0;
        it->v0 = q->v0;
        it->u1 = q->u1;
        it->v1 = q->v1;
        it->face = (unsigned char)face;
        box.asc = SDL_max(box.asc, -(q->y0 + spread));
        box.desc = SDL_max(box.desc, q->y1 - spread);
    }
    return box;
}

FormulaBoxed formula_add_glyph(FormulaLay *l, int cp, float size, int flags)
{
    char text[5];
    utf8_of(cp, text);
    const int first = l->out->item_count;
    FormulaBoxed box = add_quads(l, (flags & FNF_BOLD) != 0 ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, text, size);
    if (l->out->item_count == first) return box;   /* a space, or no room */
    FormulaItem *it = &l->out->items[first];
    if ((flags & FNF_FLIP) != 0) {   /* the same box, the picture upside down: swap the atlas's top and bottom */
        const float v = it->v0;
        it->v0 = it->v1;
        it->v1 = v;
    }
    if ((flags & FNF_SLANT) != 0) {
        const float pivot = -SLANT_PIVOT * size;
        it->lean_top = SLANT * (pivot - it->y0);
        it->lean_bottom = SLANT * (pivot - it->y1);
        box.lean = SDL_max(0.0f, SLANT * (box.asc - SLANT_PIVOT * size));
    }
    return box;
}

FormulaBoxed formula_add_stretched(FormulaLay *l, int cp, float size, float sx, float sy, float centre)
{
    const int first = l->out->item_count;
    FormulaBoxed box = formula_add_glyph(l, cp, size, 0);
    if (l->out->item_count == first) return box;
    FormulaItem *it = &l->out->items[first];
    /* The glyph's own middle is half way between its ink's top and bottom;
     * every y is scaled away from it, then the middle is put at 'centre'. */
    const float mid = (box.desc - box.asc) * 0.5f;
    it->x0 *= sx;
    it->x1 *= sx;
    it->y0 = -centre + (it->y0 - mid) * sy;
    it->y1 = -centre + (it->y1 - mid) * sy;
    const float half = (box.asc + box.desc) * 0.5f * sy;
    return (FormulaBoxed){ box.w * sx, centre + half, half - centre, 0.0f };
}

FormulaBoxed formula_add_text(FormulaLay *l, const char *text, int len, float size, bool bold)
{
    char line[128];   /* the font's layout wants a C string: a copy with a '\0' after it */
    FormulaBoxed all = { 0.0f, size, 0.0f, 0.0f };
    for (int done = 0; done < len;) {   /* longer words go in pieces, each after the last */
        const int bytes = SDL_min(len - done, (int)sizeof line - 1);
        SDL_memcpy(line, text + done, (size_t)bytes);
        line[bytes] = '\0';
        const FormulaMark mark = formula_mark(l);
        const FormulaBoxed b = add_quads(l, bold ? SDFFONT_SEMIBOLD : SDFFONT_REGULAR, line, size);
        formula_shift(l, mark, all.w, 0.0f);
        all.w += b.w;
        all.asc = SDL_max(all.asc, b.asc);
        all.desc = SDL_max(all.desc, b.desc);
        done += bytes;
    }
    return all;
}

FormulaBoxed formula_add_made(FormulaLay *l, int sign, float size)
{
    if (sign == FS_PROPTO) {
        /* The infinity sign, its box cut short on the right: the right-hand
         * loop is left open, which is the sign for "proportional to". */
        const int first = l->out->item_count;
        FormulaBoxed box = formula_add_glyph(l, 0x221E, size, 0);
        if (l->out->item_count == first) return box;
        FormulaItem *it = &l->out->items[first];
        const float keep = 0.72f, cut = (it->x1 - it->x0) * (1.0f - keep);
        it->x1 -= cut;
        it->u1 = it->u0 + (it->u1 - it->u0) * keep;
        box.w -= cut;
        return box;
    }
    if (sign == FS_EQUIV) {
        /* Three rules as wide as the equals sign, the middle one on the axis. */
        const float w = sdffont_text_width(SDFFONT_REGULAR, "=", size, 0), side = w * 0.1f;
        const float t = l->rule * size, step = 0.27f * size;
        for (int i = -1; i <= 1; i++) {
            const float y = -l->axis * size + (float)i * step;
            formula_add_rule(l, side, y - t * 0.5f, w - side, y + t * 0.5f);
        }
        return (FormulaBoxed){ w, l->axis * size + step + t, SDL_max(0.0f, step + t - l->axis * size), 0.0f };
    }
    /* Much less / much greater: the sign twice, the second a little after the first. */
    const int cp = sign == FS_LL ? '<' : '>';
    FormulaBoxed box = formula_add_glyph(l, cp, size, 0);
    const FormulaMark mark = formula_mark(l);
    (void)formula_add_glyph(l, cp, size, 0);
    formula_shift(l, mark, box.w * 0.5f, 0.0f);
    box.w *= 1.5f;
    return box;
}

FormulaBoxed formula_add_root(FormulaLay *l, FormulaBoxed inner, float size, float *inner_x, float *hook_x, float *hook_y)
{
    const float t = l->rule * size;
    const float top = SDL_max(inner.asc, 0.7f * size) + 0.16f * size + t;   /* the roof's middle above the baseline */
    const float bottom = SDL_max(inner.desc, 0.04f * size);
    const float height = top + bottom;
    /* The sign, from the left: a short tick up, the thick stroke down to
     * the foot, the long stroke up to the roof. A taller root is a little
     * wider, so the long stroke keeps its steepness. */
    const float y1 = bottom - 0.56f * height, y0 = y1 + 0.09f * size;
    const float x0 = 0.10f * size, x1 = 0.22f * size, x2 = 0.40f * size + 0.03f * height;
    const float x3 = 0.62f * size + 0.10f * height;
    formula_add_stroke(l, x0, y0, x1, y1, t);
    formula_add_stroke(l, x1, y1, x2, bottom, t * 1.7f);
    formula_add_stroke(l, x2, bottom, x3, -top, t);
    const float left = x3 + 0.08f * size, right = left + inner.w + 0.10f * size;
    formula_add_rule(l, x3, -top - t * 0.5f, right, -top + t * 0.5f);
    *inner_x = left;
    *hook_x = x1 + 0.04f * size;
    *hook_y = y1 - 0.16f * size;
    return (FormulaBoxed){ right + 0.06f * size, top + t, bottom + t, 0.0f };
}

/* One bracket drawn of strokes or a rule (the bars and the angle brackets). */
static FormulaBoxed drawn_fence(FormulaLay *l, int fence, bool closing, float half, float size)
{
    const float t = l->rule * size, axis = l->axis * size, side = 0.13f * size;
    if (fence == FF_BAR) {
        formula_add_rule(l, side, -axis - half, side + t, -axis + half);
        return (FormulaBoxed){ 2.0f * side + t, axis + half, half - axis, 0.0f };
    }
    /* An angle bracket: two strokes meeting at the axis, wider when taller. */
    const float w = 0.24f * size + 0.12f * half;
    const float tip = closing ? side + w : side, open = closing ? side : side + w;
    formula_add_stroke(l, open, -axis - half, tip, -axis, t);
    formula_add_stroke(l, tip, -axis, open, -axis + half, t);
    return (FormulaBoxed){ 2.0f * side + w, axis + half, half - axis, 0.0f };
}

FormulaBoxed formula_add_fence(FormulaLay *l, int fence, bool closing, float half, float size)
{
    const float axis = l->axis * size;
    if (fence == FF_BAR || fence == FF_ANGLE) {
        return drawn_fence(l, fence, closing, SDL_max(half, 0.62f * size), size);
    }
    static const char OPEN[] = { 0, '(', '[', '{' }, CLOSE[] = { 0, ')', ']', '}' };
    const int cp = closing ? CLOSE[fence] : OPEN[fence];
    /* The glyph as the font has it, measured: is it tall enough already? */
    const FormulaMark mark = formula_mark(l);
    const FormulaBoxed natural = formula_add_glyph(l, cp, size, 0);
    const float natural_half = (natural.asc + natural.desc) * 0.5f;
    const float grow = natural_half > 0.0f ? half / natural_half : 1.0f;
    if (grow < 1.12f || l->out->item_count == mark.items) return natural;
    /* Taller: the glyph is STRETCHED, mostly upwards and downwards. Its
     * upright strokes keep their weight that way, where a glyph simply
     * drawn bigger would grow fat; a little extra width keeps the curve. */
    l->out->item_count = mark.items;   /* take the measured glyph back */
    const float wider = SDL_min(1.0f + 0.22f * (grow - 1.0f), 1.6f);
    return formula_add_stretched(l, cp, size, wider, grow, axis);
}

FormulaBoxed formula_add_accent(FormulaLay *l, int accent, FormulaBoxed base, float size)
{
    const float t = l->rule * size;
    const float mid = base.w * 0.5f + base.lean * 0.8f;   /* over a slanted letter the mark follows its top */
    const float foot = SDL_max(base.asc, 0.5f * size) + 0.13f * size;   /* the mark's lowest point above the baseline */
    FormulaBoxed all = base;
    if (accent == FA_DOT || accent == FA_DDOT) {
        /* Round dots the width of a bold full stop: a stroke of no length is a disc. */
        const float d = 0.17f * size, gap = 0.30f * size, y = -(foot + d * 0.5f);
        if (accent == FA_DOT) {
            formula_add_stroke(l, mid, y, mid, y, d);
        } else {
            formula_add_stroke(l, mid - gap * 0.5f, y, mid - gap * 0.5f, y, d);
            formula_add_stroke(l, mid + gap * 0.5f, y, mid + gap * 0.5f, y, d);
        }
        all.asc = foot + d;
    } else if (accent == FA_VEC) {
        const float half = SDL_max(base.w * 0.5f, 0.30f * size), head = 0.15f * size, y = -(foot + head * 0.6f);
        formula_add_stroke(l, mid - half, y, mid + half, y, t);
        formula_add_stroke(l, mid + half, y, mid + half - head, y - head * 0.6f, t);
        formula_add_stroke(l, mid + half, y, mid + half - head, y + head * 0.6f, t);
        all.asc = foot + head * 1.2f + t;
    } else if (accent == FA_HAT) {
        const float half = 0.20f * size, rise = 0.15f * size;
        formula_add_stroke(l, mid - half, -foot, mid, -foot - rise, t);
        formula_add_stroke(l, mid, -foot - rise, mid + half, -foot, t);
        all.asc = foot + rise + t;
    } else {   /* FA_BAR */
        const float lean = base.lean * 0.8f;
        formula_add_rule(l, 0.04f * size + lean, -foot - t, base.w - 0.02f * size + lean, -foot);
        all.asc = foot + t;
    }
    return all;
}
