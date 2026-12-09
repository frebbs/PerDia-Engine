/* =============================================================================
 * render/formula_layout.c: a formula's tree laid out as items with places
 * (render/formula.h)
 *
 * BOXES ON A BASELINE. Every node of the tree is laid out by one function
 * that adds the node's items with its left edge at x = 0 and its baseline
 * at y = 0, and returns its BOX: how wide, how far above the baseline, how
 * far below. Whoever asked then MOVES those items to where the node belongs
 * (formula_shift): a row puts its children one after the other, a fraction
 * puts one above the bar and one below, a power lifts what is raised. The
 * same few rules, used inside each other, set any formula.
 *
 * THE MATHS AXIS is the height of the minus sign's middle: the fraction's
 * bar lies on it, the big signs and tall brackets are centred on it, so a
 * fraction stands level with the + and = beside it.
 *
 * SIZES. What is raised or lowered is SCRIPT_SCALE the size of its base,
 * and never smaller than half the formula's own size (a power of a power
 * of a power stays readable). A fraction on the formula's top level keeps
 * the full size above and below; one inside another thing is smaller.
 *
 * A moved item keeps its size: positions are added, never scaled, so a
 * formula laid out at twice the size has every number doubled exactly
 * (formula_layout relies on it to make one fit a width).
 * ============================================================================= */

#include "render/formula_internal.h"

#include <SDL3/SDL.h>
#include "render/sdffont.h"

static const float SCRIPT_SCALE = 0.70f;   /* a power's or an index's size, of its base's */
static const float SPACE_THIN = 0.23f;     /* after a comma, a function's name, a big sign (shares of the size) */
static const float SPACE_BIN = 0.30f;      /* each side of + - x */
static const float SPACE_REL = 0.40f;      /* each side of = < > */
static const float LINE_GAP = 0.55f;       /* between the lines of a broken formula */
static const float LINE_INDENT = 1.2f;     /* how far its later lines start in */
static const float FIT_SHRINK = 1.25f;     /* up to this much too wide, a formula is made smaller, not broken */

/* One child of the outermost row, noted so the row can be broken. */
typedef struct RowChild {
    FormulaMark mark;     /* where its items and parts start */
    float start, end;     /* its left edge (after the space before it) and its right edge */
    float asc, desc;
    bool  breakable;      /* a line may start with it: a = < > + - between two things */
} RowChild;

enum { ROW_CHILDREN = 96 };

static FormulaBoxed lay_node(FormulaLay *l, int n, float size, int level);

static float script_size(const FormulaLay *l, float size)
{
    return SDL_max(size * SCRIPT_SCALE, l->min_size);
}

/* The next node of the row after 'n' that is not a space, or -1. */
static int next_thing(const FormulaParse *p, int n)
{
    int next = p->nodes[n].next;
    while (next >= 0 && p->nodes[next].kind == FN_SPACE) next = p->nodes[next].next;
    return next;
}

/* The class 'n' is spaced by in its row: a + or - with nothing to its left
 * to add to (the start of a row, after = or another sign) or nothing to
 * its right is a SIGN of what follows, and stands close to it. */
static FormulaClass class_in_row(const FormulaParse *p, int n, FormulaClass before)
{
    const FormulaClass cls = (FormulaClass)p->nodes[n].cls;
    if (cls != FC_BIN) return cls;
    const bool alone = before != FC_ORD || next_thing(p, n) < 0;
    return alone ? FC_ORD : FC_BIN;
}

/* The space between a thing of class 'before' and the next of class 'cls',
 * as a share of the size. */
static float space_between(const FormulaParse *p, int n, FormulaClass before, FormulaClass cls, int level)
{
    if (before == FC_NONE) return 0.0f;
    const float tight = level >= 2 ? 0.45f : 1.0f;   /* in a power the signs stand closer */
    if (cls == FC_REL || before == FC_REL) return SPACE_REL * tight;
    if (cls == FC_BIN || before == FC_BIN) return SPACE_BIN * tight;
    if (before == FC_PUNCT || before == FC_BIGOP) return SPACE_THIN;
    if (before == FC_FUNC) return p->nodes[n].kind == FN_FENCE ? 0.0f : SPACE_THIN;   /* "sin x" but "sin(x)" */
    if (cls == FC_FUNC || cls == FC_BIGOP) return SPACE_THIN;
    return 0.0f;
}

/* A row: its children one after the other on one baseline. 'kids' (may be
 * NULL) gets one RowChild a child, at most ROW_CHILDREN; '*kid_count' how
 * many the row HAS. */
static FormulaBoxed lay_row(FormulaLay *l, int row, float size, int level, RowChild *kids, int *kid_count)
{
    const FormulaParse *p = l->p;
    FormulaBoxed box = { 0.0f, 0.0f, 0.0f, 0.0f };
    FormulaClass before = FC_NONE;
    int count = 0;
    for (int n = p->nodes[row].first; n >= 0; n = p->nodes[n].next) {
        if (p->nodes[n].kind == FN_SPACE) {
            box.w += (float)p->nodes[n].cp * 0.01f * size;
            continue;
        }
        const FormulaClass cls = class_in_row(p, n, before);
        box.w += space_between(p, n, before, cls, level) * size;
        const FormulaMark mark = formula_mark(l);
        const FormulaBoxed b = lay_node(l, n, size, level);
        formula_shift(l, mark, box.w, 0.0f);
        if (kids != NULL && count < ROW_CHILDREN) {
            kids[count] = (RowChild){ mark, box.w, box.w + b.w, b.asc, b.desc,
                                      count > 0 && (cls == FC_REL || cls == FC_BIN) };
        }
        count++;
        box.w += b.w;
        box.asc = SDL_max(box.asc, b.asc);
        box.desc = SDL_max(box.desc, b.desc);
        box.lean = b.lean;   /* the row leans as its last child does */
        before = cls;
    }
    if (kid_count != NULL) *kid_count = count;
    return box;
}

/* 'first' over 'a' with a bar on the maths axis. */
static FormulaBoxed lay_frac(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    const float child = level == 0 ? size : SDL_max(size * 0.8f, l->min_size);
    const float t = l->rule * size, axis = l->axis * size, gap = 0.20f * size, side = 0.12f * size;
    const FormulaMark m0 = formula_mark(l);
    FormulaBoxed num = lay_node(l, node->first, child, level + 1);
    const FormulaMark m1 = formula_mark(l);
    FormulaBoxed den = lay_node(l, node->a, child, level + 1);
    /* A numerator with no letter below the line (and a denominator of small
     * letters) is treated as having one: the bars of fractions side by
     * side then stand at one distance from their numbers. */
    num.desc = SDL_max(num.desc, 0.18f * child);
    den.asc = SDL_max(den.asc, child);
    const float bar = SDL_max(num.w, den.w) + 0.30f * size;
    const float num_y = -(axis + t * 0.5f + gap + num.desc), den_y = -axis + t * 0.5f + gap + den.asc;
    formula_shift_range(l, m0, m1, side + (bar - num.w) * 0.5f, num_y);
    formula_shift(l, m1, side + (bar - den.w) * 0.5f, den_y);
    formula_add_rule(l, side, -axis - t * 0.5f, side + bar, -axis + t * 0.5f);
    return (FormulaBoxed){ bar + 2.0f * side, -num_y + num.asc, den_y + den.desc, 0.0f };
}

/* The root of 'first', with its degree 'a' on the sign's hook. */
static FormulaBoxed lay_sqrt(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    const FormulaMark m0 = formula_mark(l);
    const FormulaBoxed inner = lay_node(l, node->first, size, level);
    const FormulaMark m1 = formula_mark(l);
    float inner_x = 0.0f, hook_x = 0.0f, hook_y = 0.0f;
    FormulaBoxed box = formula_add_root(l, inner, size, &inner_x, &hook_x, &hook_y);
    formula_shift_range(l, m0, m1, inner_x, 0.0f);
    if (node->a >= 0) {
        const FormulaMark m2 = formula_mark(l);
        const FormulaBoxed degree = lay_node(l, node->a, SDL_max(size * 0.6f, l->min_size), 3);
        formula_shift(l, m2, hook_x - degree.w, hook_y);
        if (degree.w > hook_x) {   /* a wide degree: everything moves right to make room */
            formula_shift(l, m0, degree.w - hook_x, 0.0f);
            box.w += degree.w - hook_x;
        }
        box.asc = SDL_max(box.asc, -hook_y + degree.asc);
    }
    return box;
}

/* 'first' between two brackets as tall as it is. */
static FormulaBoxed lay_fence(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    const float axis = l->axis * size;
    const FormulaMark m0 = formula_mark(l);
    const FormulaBoxed inner = lay_node(l, node->first, size, level);
    const FormulaMark m1 = formula_mark(l);
    /* The brackets are centred on the axis: they must reach as far from it
     * as the content does on its taller side. */
    const float half = SDL_max(inner.asc - axis, inner.desc + axis) + 0.05f * size;
    const FormulaBoxed open = formula_add_fence(l, node->open, false, half, size);
    formula_shift_range(l, m0, m1, open.w, 0.0f);
    const FormulaMark m2 = formula_mark(l);
    const FormulaBoxed close = formula_add_fence(l, node->close, true, half, size);
    formula_shift(l, m2, open.w + inner.w, 0.0f);
    return (FormulaBoxed){ open.w + inner.w + close.w, SDL_max(inner.asc, SDL_max(open.asc, close.asc)),
                           SDL_max(inner.desc, SDL_max(open.desc, close.desc)), 0.0f };
}

/* A big sign: drawn larger, its middle on the maths axis. */
static FormulaBoxed lay_bigop(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    const bool integral = node->cp == 0x222B;
    const float scale = level == 0 ? (integral ? 1.9f : 1.5f) : (integral ? 1.4f : 1.15f);
    const FormulaMark mark = formula_mark(l);
    FormulaBoxed box = formula_add_glyph(l, node->cp, size * scale, 0);
    const float lift = l->axis * size - (box.asc - box.desc) * 0.5f;
    formula_shift(l, mark, 0.0f, -lift);
    box.asc += lift;
    box.desc -= lift;
    return box;
}

/* A sum's or a limit's 'above' and 'below' (-1: none), centred over and
 * under the base, whose items start at 'm0' and end at the mark now. */
static FormulaBoxed lay_limits(FormulaLay *l, FormulaMark m0, FormulaBoxed base, int above, int below, float size)
{
    const float small = script_size(l, size), gap = 0.14f * size;
    const FormulaMark m1 = formula_mark(l);
    FormulaBoxed up = { 0.0f, 0.0f, 0.0f, 0.0f }, down = up;
    if (above >= 0) up = lay_node(l, above, small, 2);
    const FormulaMark m2 = formula_mark(l);
    if (below >= 0) down = lay_node(l, below, small, 2);
    down.asc = below >= 0 ? SDL_max(down.asc, 0.75f * small) : 0.0f;
    const float w = SDL_max(base.w, SDL_max(up.w, down.w));
    formula_shift_range(l, m0, m1, (w - base.w) * 0.5f, 0.0f);
    formula_shift_range(l, m1, m2, (w - up.w) * 0.5f, -(base.asc + gap + up.desc));
    formula_shift(l, m2, (w - down.w) * 0.5f, base.desc + gap + down.asc);
    return (FormulaBoxed){ w, base.asc + (above >= 0 ? gap + up.desc + up.asc : 0.0f),
                           base.desc + (below >= 0 ? gap + down.asc + down.desc : 0.0f), 0.0f };
}

/* 'first' with 'a' raised, 'b' lowered and 'open' primes. */
static FormulaBoxed lay_scripts(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    const FormulaNode *base_node = &l->p->nodes[node->first];
    const FormulaMark m0 = formula_mark(l);
    const FormulaBoxed base = lay_node(l, node->first, size, level);
    if ((base_node->flags & FNF_LIMITS) != 0 && (base_node->kind == FN_BIGOP || base_node->kind == FN_TEXT)) {
        return lay_limits(l, m0, base, node->a, node->b, size);
    }
    const float small = script_size(l, size);
    const bool integral = base_node->kind == FN_BIGOP;
    FormulaBoxed box = base;
    /* Raised: the primes first (the font's prime already sits high, so it
     * is set on the base's own line, lifted only over a tall base), then
     * the power. */
    float x = base.w + (integral ? 0.02f * size : base.lean * 0.45f);
    for (int i = 0; i < node->open; i++) {
        const FormulaMark m = formula_mark(l);
        const FormulaBoxed prime = formula_add_glyph(l, 0x2032, size, 0);
        const float lift = SDL_max(0.0f, base.asc - size);
        formula_shift(l, m, x, -lift);
        x += prime.w * 0.8f;
        box.asc = SDL_max(box.asc, prime.asc + lift);
    }
    float sup_foot = -1.0e9f;   /* the lowest point of what is raised, as a y (downwards) */
    if (node->a >= 0) {
        const FormulaMark m = formula_mark(l);
        const FormulaBoxed sup = lay_node(l, node->a, small, SDL_max(level, 1) + 1);
        const float up = SDL_max(0.52f * size, base.asc - 0.55f * small);
        formula_shift(l, m, x, -up);
        x += sup.w;
        box.asc = SDL_max(box.asc, up + sup.asc);
        sup_foot = -up + sup.desc;
    }
    box.w = SDL_max(box.w, x);
    if (node->b >= 0) {
        const FormulaMark m = formula_mark(l);
        const FormulaBoxed sub = lay_node(l, node->b, small, SDL_max(level, 1) + 1);
        float down = SDL_max(0.26f * size, base.desc + 0.12f * small);
        /* Raised and lowered together keep a clear gap between them. */
        down = SDL_max(down, sup_foot + 0.12f * size + sub.asc);
        const float sub_x = base.w + (integral ? -0.22f * base.w : 0.02f * size);
        formula_shift(l, m, sub_x, down);
        box.w = SDL_max(box.w, sub_x + sub.w);
        box.desc = SDL_max(box.desc, down + sub.desc);
    }
    box.w += 0.05f * size;
    box.lean = 0.0f;
    return box;
}

/* 'first' under a name: laid out as it is, its box and items remembered. */
static FormulaBoxed lay_part(FormulaLay *l, const FormulaNode *node, float size, int level)
{
    Formula *f = l->out;
    if (f->part_count >= FORMULA_MAX_PARTS) {
        l->full = true;
        return lay_node(l, node->first, size, level);
    }
    /* The part takes its number BEFORE what is inside is laid out, so a
     * part inside it gets a later one, and whoever moves this node's items
     * (everything from a mark taken before now) moves this part with them. */
    const int index = f->part_count++;
    FormulaPart *part = &f->parts[index];
    SDL_zerop(part);
    SDL_memcpy(part->name, l->p->src + node->cp, (size_t)node->len);   /* len < FORMULA_NAME_BYTES: the parser checked */
    part->first = f->item_count;
    const FormulaBoxed box = lay_node(l, node->first, size, level);
    part->count = f->item_count - part->first;
    part->x = 0.0f;
    part->y = -box.asc;
    part->w = box.w;
    part->h = box.asc + box.desc;
    for (int i = part->first; i < f->item_count; i++) {
        if (f->items[i].part < 0) f->items[i].part = (signed char)index;   /* an inner part named its items first */
    }
    return box;
}

/* One sign or letter. */
static FormulaBoxed lay_sym(FormulaLay *l, const FormulaNode *node, float size)
{
    if (node->cp >= FS_PROPTO) return formula_add_made(l, node->cp, size);
    const FormulaMark mark = formula_mark(l);
    FormulaBoxed box = formula_add_glyph(l, node->cp, size, node->flags);
    if (node->cp == 0xB7) {
        /* The font's middle dot sits at the small letters' middle; as a
         * multiplication sign it belongs on the maths axis, with + and -. */
        const float lift = l->axis * size - (box.asc - box.desc) * 0.5f;
        formula_shift(l, mark, 0.0f, -lift);
        box.asc += lift;
        box.desc = SDL_max(0.0f, box.desc - lift);
    }
    return box;
}

static FormulaBoxed lay_node(FormulaLay *l, int n, float size, int level)
{
    const FormulaNode *node = &l->p->nodes[n];
    switch ((FormulaNodeKind)node->kind) {
    case FN_ROW:     return lay_row(l, n, size, level, NULL, NULL);
    case FN_SYM:     return lay_sym(l, node, size);
    case FN_TEXT:    return formula_add_text(l, l->p->src + node->cp, node->len, size, (node->flags & FNF_BOLD) != 0);
    case FN_FRAC:    return lay_frac(l, node, size, level);
    case FN_SQRT:    return lay_sqrt(l, node, size, level);
    case FN_FENCE:   return lay_fence(l, node, size, level);
    case FN_BIGOP:   return lay_bigop(l, node, size, level);
    case FN_PART:    return lay_part(l, node, size, level);
    case FN_SCRIPTS: return lay_scripts(l, node, size, level);
    case FN_SPACE:   return (FormulaBoxed){ (float)node->cp * 0.01f * size, 0.0f, 0.0f, 0.0f };
    case FN_ACCENT:  break;
    }
    /* FN_ACCENT: a mark over 'first'. An arrow is never narrower than
     * VEC_MIN: a narrow letter is centred under it. */
    const float vec_min = 0.6f * size;
    const FormulaMark mark = formula_mark(l);
    FormulaBoxed base = lay_node(l, node->first, size, level);
    if (node->open == FA_VEC && base.w < vec_min) {
        formula_shift(l, mark, (vec_min - base.w) * 0.5f, 0.0f);
        base.w = vec_min;
    }
    return formula_add_accent(l, node->open, base, size);
}

/* ---- The whole formula -------------------------------------------------------- */

/* Puts lines of the outermost row's children under each other: a new line
 * starts at a breakable child when the next stretch (up to the breakable
 * child after it) would pass 'max_width'. Sets the formula's box. */
static void break_lines(FormulaLay *l, const RowChild *kids, int count, float size, float max_width)
{
    Formula *f = l->out;
    const FormulaMark end = formula_mark(l);
    float y = 0.0f, widest = 0.0f;
    int lines = 0;
    for (int first = 0; first < count;) {
        const float indent = lines > 0 ? LINE_INDENT * size : 0.0f;
        int last = -1;   /* the line's last child so far (-1: none taken yet) */
        for (int i = first + 1; i <= count; i++) {
            if (i < count && !kids[i].breakable) continue;
            /* Children first .. i - 1 end on a whole stretch: do they fit? */
            const bool fits = indent + kids[i - 1].end - kids[first].start <= max_width;
            if (!fits && last >= 0) break;
            last = i - 1;        /* the first stretch is taken even when too wide: alone on its line */
            if (!fits) break;
        }
        float asc = 0.0f, desc = 0.0f;
        for (int i = first; i <= last; i++) {
            asc = SDL_max(asc, kids[i].asc);
            desc = SDL_max(desc, kids[i].desc);
        }
        if (lines == 0) f->baseline = asc;
        else y += LINE_GAP * size;
        formula_shift_range(l, kids[first].mark, last + 1 < count ? kids[last + 1].mark : end,
                            indent - kids[first].start, y + asc);
        widest = SDL_max(widest, indent + kids[last].end - kids[first].start);
        y += asc + desc;
        lines++;
        first = last + 1;
    }
    f->width = widest;
    f->height = y;
    f->lines = lines;
}

/* Lays the parsed formula out at 'size', broken for 'break_width' (0: one
 * line). Starts '*out' afresh but for its error fields. */
static void lay_formula(FormulaLay *l, float size, float break_width)
{
    Formula *f = l->out;
    f->item_count = f->part_count = 0;
    f->size = size;
    l->min_size = size * 0.5f;
    l->full = false;
    RowChild row[ROW_CHILDREN];
    int count = 0;
    const FormulaBoxed box = lay_row(l, l->p->root, size, 0, row, &count);
    if (break_width > 0.0f && box.w > break_width && count <= ROW_CHILDREN && count > 1) {
        break_lines(l, row, count, size, break_width);
        return;
    }
    formula_shift(l, (FormulaMark){ 0, 0 }, 0.0f, box.asc);
    f->width = box.w;
    f->height = box.asc + box.desc;
    f->baseline = box.asc;
    f->lines = 1;
}

/* The markup itself as one line of plain words, made smaller if it is
 * wider than 'max_width': what a malformed formula shows. */
static void lay_plain(FormulaLay *l, const char *markup, float size, float max_width)
{
    Formula *f = l->out;
    const int len = (int)SDL_min(SDL_strlen(markup), (size_t)FORMULA_MAX_ITEMS);
    FormulaBoxed box = { 0.0f, 0.0f, 0.0f, 0.0f };
    for (int pass = 0; pass < 2; pass++) {
        f->item_count = f->part_count = 0;
        box = formula_add_text(l, markup, len, size, false);
        if (max_width <= 0.0f || box.w <= max_width) break;
        size *= max_width / box.w * 0.999f;
    }
    formula_shift(l, (FormulaMark){ 0, 0 }, 0.0f, box.asc);
    f->size = size;
    f->width = box.w;
    f->height = box.asc + box.desc;
    f->baseline = box.asc;
    f->lines = 1;
    f->ok = false;
}

/* The minus sign measured: where its middle is and how thick it is, as
 * shares of the size (the axis and the weight of every rule and stroke). */
static void measure_minus(FormulaLay *l)
{
    SdfQuad q;
    const float size = 100.0f, spread = sdffont_field_range(SDFFONT_REGULAR, size) * 0.5f;
    l->axis = 0.5f;
    l->rule = 0.08f;
    if (sdffont_layout(SDFFONT_REGULAR, "\xE2\x88\x92", vec2(0.0f, -size), size, FONT_ALIGN_LEFT, 0, &q, 1) == 1) {
        l->axis = -(q.y0 + q.y1) * 0.5f / size;
        l->rule = SDL_clamp((q.y1 - q.y0 - 2.0f * spread) / size, 0.04f, 0.14f);
    }
}

bool formula_layout(Formula *out, const char *markup, float size, float max_width)
{
    SDL_zerop(out);   /* the whole value: two layouts of one formula are the same bytes */
    out->error_at = -1;
    size = SDL_max(size, 1.0f);
    FormulaParse parse;
    FormulaLay l = { .p = &parse, .out = out };
    measure_minus(&l);
    if (!formula_parse(&parse, markup)) {
        out->error = parse.error;
        out->error_at = parse.error_at;
        if (markup != NULL && markup[0] != '\0') lay_plain(&l, markup, size, max_width);
        return false;
    }
    lay_formula(&l, size, 0.0f);
    if (!l.full && max_width > 0.0f && out->width > max_width) {
        if (out->width <= max_width * FIT_SHRINK) {
            lay_formula(&l, size * max_width / out->width * 0.999f, 0.0f);
        } else {
            lay_formula(&l, size, max_width);
            if (out->width > max_width) {   /* a line that cannot be broken: everything smaller, broken the same way */
                const float fit = max_width / out->width * 0.999f;
                lay_formula(&l, size * fit, max_width);
            }
        }
    }
    if (l.full) {
        out->error = "the formula is too long";
        out->error_at = 0;
        lay_plain(&l, markup, size, max_width);
        return false;
    }
    out->ok = true;
    return true;
}

/* ---- Questions about a laid-out formula ---------------------------------------- */

int formula_part_find(const Formula *f, const char *name, int after)
{
    if (f == NULL || name == NULL) return -1;
    for (int i = SDL_max(after + 1, 0); i < f->part_count; i++) {
        if (SDL_strcmp(f->parts[i].name, name) == 0) return i;
    }
    return -1;
}

bool formula_part_box(const Formula *f, const char *name, FormulaBox *out)
{
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    bool found = false;
    for (int i = formula_part_find(f, name, -1); i >= 0; i = formula_part_find(f, name, i)) {
        const FormulaPart *p = &f->parts[i];
        x0 = found ? SDL_min(x0, p->x) : p->x;
        y0 = found ? SDL_min(y0, p->y) : p->y;
        x1 = found ? SDL_max(x1, p->x + p->w) : p->x + p->w;
        y1 = found ? SDL_max(y1, p->y + p->h) : p->y + p->h;
        found = true;
    }
    if (found && out != NULL) *out = (FormulaBox){ x0, y0, x1 - x0, y1 - y0 };
    return found;
}

int formula_part_at(const Formula *f, float x, float y, float pad)
{
    int best = -1;
    float best_area = 0.0f;
    for (int i = 0; f != NULL && i < f->part_count; i++) {
        const FormulaPart *p = &f->parts[i];
        if (x < p->x - pad || x >= p->x + p->w + pad || y < p->y - pad || y >= p->y + p->h + pad) continue;
        const float area = p->w * p->h;
        if (best < 0 || area < best_area) {
            best = i;
            best_area = area;
        }
    }
    return best;
}
