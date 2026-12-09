/* =============================================================================
 * tests/test_formula.c: typeset maths (render/formula.h), with no window and
 * no GPU
 *
 * The parser and the layout are pure, so most of this file only reads the
 * Formula a call fills. What is checked:
 *   - GOOD markup: a list of real equations is read and laid out;
 *   - MALFORMED markup: each is refused with a reason and a place, and its
 *     items are then the markup's own characters as plain text; cut-off and
 *     damaged copies of a long formula, a thousand open braces and a
 *     formula far too long never crash (the test runs under the sanitizers);
 *   - LAYOUT: a fraction's bar lies between its halves; a power is raised
 *     and smaller, an index lowered; a root's roof is over what it covers;
 *     brackets grow round a fraction and not round a letter; a sum's limits
 *     are above and below it; sizes scale exactly; a formula too wide is
 *     made smaller, a much wider one broken into lines that fit;
 *   - NAMED PARTS: their boxes lie inside the whole, in order, hold the
 *     right items, are found under a point (the inner one of two nested)
 *     and by name (one box round every part of a name);
 *   - GLYPHS: every command that names a glyph, and every glyph the layout
 *     uses by itself, is in both baked faces with a picture;
 *   - DRAWING into a collecting renderer: six vertices a glyph, inside the
 *     formula's box, and a lit part's glyphs in the lit colour.
 *
 * The names start with fm_ (FM_): test_common.h brings in a game's headers,
 * whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/formula.h"
#include "render/renderer.h"
#include "render/sdffont.h"
#include "render/sdffont_baked.h"

static const float FM_SIZE = 40.0f;

/* 'static': a Formula is about 16 KB, and tests keep two at once. */
static Formula g_fm_a, g_fm_b;

/* The field's spread round a glyph's ink at the formula's size. */
static float fm_spread(const Formula *f)
{
    return sdffont_field_range(SDFFONT_REGULAR, f->size) * 0.5f;
}

/* Item number 'nth' (from 0) of 'kind', or NULL. */
static const FormulaItem *fm_item(const Formula *f, FormulaItemKind kind, int nth)
{
    for (int i = 0; i < f->item_count; i++) {
        if (f->items[i].kind == kind && nth-- == 0) return &f->items[i];
    }
    return NULL;
}

static int fm_count(const Formula *f, FormulaItemKind kind)
{
    int n = 0;
    for (int i = 0; i < f->item_count; i++) n += f->items[i].kind == kind ? 1 : 0;
    return n;
}

/* Every number of 'f' is finite and inside sensible bounds. */
static void fm_check_sane(const Formula *f)
{
    CHECK(f->width >= 0.0f && f->width < 1.0e6f && f->height >= 0.0f && f->height < 1.0e6f);
    CHECK(f->item_count >= 0 && f->item_count <= FORMULA_MAX_ITEMS);
    CHECK(f->part_count >= 0 && f->part_count <= FORMULA_MAX_PARTS);
    for (int i = 0; i < f->item_count; i++) {
        const FormulaItem *it = &f->items[i];
        CHECK(it->x0 == it->x0 && it->y1 == it->y1);   /* a NaN is the one number not equal to itself */
        CHECK(it->x0 > -1.0e6f && it->x1 < 1.0e6f && it->y0 > -1.0e6f && it->y1 < 1.0e6f);
        CHECK(it->part >= -1 && it->part < f->part_count);
    }
}

/* Equations as a physics host writes them: the markup must cover them. */
static const char *const FM_GOOD[] = {
    "\\frac{P^2}{a^3} = 1",
    "\\vec{a}_i = \\sum_{j \\ne i} \\frac{G m_j (\\vec{x}_j - \\vec{x}_i)}{r_{ij}^3}",
    "\\ddot{\\theta}_1 = f(\\theta_1, \\theta_2, \\omega_1, \\omega_2)",
    "c_s = \\sqrt{\\frac{k T}{\\mu m_p}}",
    "B = \\frac{2 h c^2}{\\lambda^5} \\frac{1}{\\exp(\\frac{h c}{\\lambda k T}) - 1}",
    "\\frac{\\partial u}{\\partial t} = D_u \\nabla^2 u - u v^2 + F (1 - u)",
    "i \\hbar \\frac{\\partial \\Psi}{\\partial t} = -\\frac{\\hbar^2}{2M} (\\frac{\\partial^2}{\\partial x^2} + \\frac{\\partial^2}{\\partial y^2}) \\Psi",
    "\\bold{F} = q (\\bold{E} + \\bold{v} \\times \\bold{B})",
    "\\omega(k) = 2 \\sqrt{\\frac{K}{m}} |\\sin \\frac{k a}{2}|",
    "\\langle x^2 \\rangle = 2 D t, \\quad D = \\frac{k T}{6 \\pi \\eta a}",
    "V(r) = 4 \\epsilon [(\\frac{\\sigma}{r})^{12} - (\\frac{\\sigma}{r})^6]",
    "\\int_0^\\infty e^{-x^2} dx = \\frac{\\sqrt{\\pi}}{2}",
    "\\lim_{x \\to 0} \\frac{\\sin x}{x} = 1, ~ s = \\pm 1, ~ P \\propto e^{-E/T}",
    "x'' - 2y' = \\frac{\\partial \\Omega}{\\partial x} \\text{ and } t \\ll \\frac{m}{\\gamma}",
    "\\left( a \\right) \\le \\{ b \\} \\ge \\hat{r} \\bar{x} \\dot{x} \\sqrt[3]{x} 45\\deg -> 3.5\\% \\equiv \\mp \\gg",
    "\\prod_{i=1}^{n} x_i != 0 <= 1 >= 2 \\approx 3 \\sim 4 \\abs{x} \\ell \\dots \\prime \\leftrightarrow \\implies",
    "\\theta_1'' = f(\\theta_1), \\quad F_+ h_+ + F_\\times h_\\times, \\quad E^*",
    "\\frac{a (1 - e^2)}{e^{12/19} (1 + \\frac{121 e^2}{304})^{870/2299}} = \\text{const}",
    "D \\nabla^4 w + \\rho h w_{tt} = f, \\quad m \\ddot{x}_i = K (x_{i+1} - 2 x_i + x_{i-1})",
    "\\phi = \\frac{|\\sum \\vec{v}|}{\\sum |\\vec{v}|}, \\quad 5.0 \\times 10^{-7} \\text{ rad} \\times 415 = 43'' \\text{ per century}",
    "e = -\\coth(2/T) [1 + (2/\\pi)(2 \\tanh^2(2/T) - 1) K(k)], \\quad p:q = 3:1, \\quad 83.8\\%",
};
enum { FM_GOOD_COUNT = (int)(sizeof(FM_GOOD) / sizeof(FM_GOOD[0])) };

static void test_good_markup(void)
{
    for (int i = 0; i < FM_GOOD_COUNT; i++) {
        const char *error = "unset";
        int at = 0;
        const bool checked = formula_check(FM_GOOD[i], &error, &at);
        if (!checked) fprintf(stderr, "  refused: %s (%s at %d)\n", FM_GOOD[i], error != NULL ? error : "?", at);
        CHECK(checked && error == NULL && at == -1);
        CHECK(formula_layout(&g_fm_a, FM_GOOD[i], FM_SIZE, 0.0f));
        CHECK(g_fm_a.ok && g_fm_a.error == NULL && g_fm_a.error_at == -1 && g_fm_a.lines == 1);
        CHECK(g_fm_a.item_count > 3 && g_fm_a.width > FM_SIZE && g_fm_a.height >= FM_SIZE * 0.9f);
        CHECK(g_fm_a.baseline > 0.0f && g_fm_a.baseline <= g_fm_a.height);
        fm_check_sane(&g_fm_a);
    }
}

static const char *const FM_BAD[] = {
    "\\frac{a}", "{a", "a}", "(a", "a)", "[a)", "\\nosuch{x}", "x^", "^2", "_i", "'", "\\part{}{x}",
    "\\part{a name that is far too long to keep}{x}", "\\part{bad*name}{x}", "\\part{x}", "a\xC3\xA9", "a\tb\x01",
    "\\", "\\}", "|x", "\\sqrt[3{x}", "x^2^3", "x_1_2", "x^2'", "\\text{open", "\\text x", "\\rangle", "\\langle x",
    "\\frac{a}{b", "\\sqrt", "\\left", "x^\\left", "\\{ a", "  ",
};
enum { FM_BAD_COUNT = (int)(sizeof(FM_BAD) / sizeof(FM_BAD[0])) };

static void test_malformed_markup(void)
{
    for (int i = 0; i < FM_BAD_COUNT; i++) {
        const char *error = NULL;
        int at = -5;
        const bool checked = formula_check(FM_BAD[i], &error, &at);
        if (checked) fprintf(stderr, "  accepted: %s\n", FM_BAD[i]);
        CHECK(!checked && error != NULL && at >= 0 && at <= (int)SDL_strlen(FM_BAD[i]));
        CHECK(!formula_layout(&g_fm_a, FM_BAD[i], FM_SIZE, 0.0f));
        CHECK(!g_fm_a.ok && g_fm_a.error != NULL && g_fm_a.part_count == 0 && g_fm_a.lines == 1);
        /* PLAIN TEXT: the very quads the font lays the markup out as. */
        SdfQuad quads[64];
        const int count = sdffont_layout(SDFFONT_REGULAR, FM_BAD[i], vec2(0.0f, 0.0f), FM_SIZE, FONT_ALIGN_LEFT, 0, quads, 64);
        CHECK(g_fm_a.item_count == count && fm_count(&g_fm_a, FORMULA_GLYPH) == count);
        for (int k = 0; k < count && k < g_fm_a.item_count; k++) {
            CHECK(SDL_fabsf(g_fm_a.items[k].x0 - quads[k].x0) < 0.01f && g_fm_a.items[k].u0 == quads[k].u0);
            CHECK(g_fm_a.items[k].lean_top == 0.0f);
        }
        CHECK(SDL_fabsf(g_fm_a.width - sdffont_text_width(SDFFONT_REGULAR, FM_BAD[i], FM_SIZE, 0)) < 0.01f);
        fm_check_sane(&g_fm_a);
    }
    /* No formula at all: refused, and nothing to draw. */
    CHECK(!formula_layout(&g_fm_a, NULL, FM_SIZE, 0.0f) && g_fm_a.item_count == 0 && g_fm_a.error != NULL);
    CHECK(!formula_layout(&g_fm_a, "", FM_SIZE, 0.0f) && g_fm_a.item_count == 0 && g_fm_a.width == 0.0f);
    CHECK(!formula_check(NULL, NULL, NULL));
    /* Plain text too wide for its place is made smaller. */
    CHECK(!formula_layout(&g_fm_a, "\\nosuch command in a long line", FM_SIZE, 200.0f));
    CHECK(g_fm_a.width <= 200.0f && g_fm_a.size < FM_SIZE && g_fm_a.item_count > 20);
}

/* Markup that is hostile by size or by damage: never a crash, always a
 * Formula that can be drawn. */
static void test_never_crashes(void)
{
    static char text[6000];
    /* A thousand open braces, and a thousand commands each the other's argument. */
    SDL_memset(text, '{', 1000);
    text[1000] = '\0';
    CHECK(!formula_layout(&g_fm_a, text, FM_SIZE, 300.0f));
    text[0] = '\0';
    for (int i = 0; i < 1000; i++) SDL_strlcat(text, "\\sqrt", sizeof text);
    CHECK(!formula_layout(&g_fm_a, text, FM_SIZE, 300.0f));
    SDL_memset(text, '(', 500);
    SDL_memset(text + 500, ')', 500);
    text[1000] = '\0';
    CHECK(!formula_layout(&g_fm_a, text, FM_SIZE, 300.0f));
    /* Too long for the fixed buffers: well formed, refused, plain text. */
    text[0] = '\0';
    for (int i = 0; i < 400; i++) SDL_strlcat(text, "x^2+", sizeof text);
    SDL_strlcat(text, "1", sizeof text);
    CHECK(!formula_layout(&g_fm_a, text, FM_SIZE, 0.0f) && !g_fm_a.ok && g_fm_a.error != NULL);
    fm_check_sane(&g_fm_a);
    SDL_strlcpy(text, "\\frac{1}{2}", sizeof text);
    for (int i = 0; i < 30; i++) SDL_strlcat(text, "\\part{p}{x}", sizeof text);   /* more parts than there is room for */
    CHECK(!formula_layout(&g_fm_a, text, FM_SIZE, 0.0f) && g_fm_a.part_count == 0);
    /* Every cut-off copy of each good formula, and every copy with one
     * byte replaced: whatever is decided, it is laid out sanely. */
    static const char DAMAGE[] = { '{', '}', '\\', '^', '(', '|', '\'', (char)0x80, ' ' };
    for (int i = 0; i < FM_GOOD_COUNT; i++) {
        const int len = (int)SDL_strlen(FM_GOOD[i]);
        for (int cut = 0; cut < len; cut++) {
            SDL_strlcpy(text, FM_GOOD[i], (size_t)cut + 1);
            (void)formula_layout(&g_fm_a, text, FM_SIZE, 400.0f);
            fm_check_sane(&g_fm_a);
            SDL_strlcpy(text, FM_GOOD[i], sizeof text);
            text[cut] = DAMAGE[(cut + i) % (int)sizeof DAMAGE];
            const bool ok = formula_layout(&g_fm_a, text, FM_SIZE, 400.0f);
            CHECK(ok == g_fm_a.ok && ok == (g_fm_a.error == NULL));
            fm_check_sane(&g_fm_a);
        }
    }
}

static void test_fraction(void)
{
    REQUIRE(formula_layout(&g_fm_a, "\\frac{a}{b}", FM_SIZE, 0.0f));
    const float spread = fm_spread(&g_fm_a);
    const FormulaItem *top = fm_item(&g_fm_a, FORMULA_GLYPH, 0), *bottom = fm_item(&g_fm_a, FORMULA_GLYPH, 1);
    const FormulaItem *bar = fm_item(&g_fm_a, FORMULA_RULE, 0);
    REQUIRE(top != NULL && bottom != NULL && bar != NULL && g_fm_a.item_count == 3);
    /* The bar between its halves: a's ink ends above it, b's starts below. */
    CHECK(top->y1 - spread < bar->y0 && bottom->y0 + spread > bar->y1);
    CHECK(bar->y1 > bar->y0 && bar->y1 - bar->y0 < FM_SIZE * 0.15f);
    /* ...as wide as the formula nearly is, and both halves centred on it. */
    CHECK(bar->x0 >= 0.0f && bar->x1 <= g_fm_a.width && bar->x1 - bar->x0 > g_fm_a.width * 0.7f);
    const float mid = (bar->x0 + bar->x1) * 0.5f;
    CHECK(top->x0 < mid && top->x1 > mid && bottom->x0 < mid && bottom->x1 > mid);
    /* The bar is on the maths axis: where a minus sign beside it lies. */
    REQUIRE(formula_layout(&g_fm_b, "\\frac{a}{b} - c", FM_SIZE, 0.0f));
    const FormulaItem *bar2 = fm_item(&g_fm_b, FORMULA_RULE, 0), *minus = fm_item(&g_fm_b, FORMULA_GLYPH, 2);
    REQUIRE(bar2 != NULL && minus != NULL);
    CHECK(SDL_fabsf((bar2->y0 + bar2->y1) * 0.5f - (minus->y0 + minus->y1) * 0.5f) < 0.5f);
    /* A fraction inside a fraction is smaller. */
    REQUIRE(formula_layout(&g_fm_b, "\\frac{\\frac{a}{b}}{c}", FM_SIZE, 0.0f));
    const FormulaItem *inner = fm_item(&g_fm_b, FORMULA_GLYPH, 0), *outer = fm_item(&g_fm_b, FORMULA_GLYPH, 2);
    REQUIRE(inner != NULL && outer != NULL);
    CHECK(inner->y1 - inner->y0 < (outer->y1 - outer->y0) * 0.95f);
}

static void test_scripts(void)
{
    REQUIRE(formula_layout(&g_fm_a, "x^2", FM_SIZE, 0.0f));
    const FormulaItem *x = fm_item(&g_fm_a, FORMULA_GLYPH, 0), *two = fm_item(&g_fm_a, FORMULA_GLYPH, 1);
    REQUIRE(x != NULL && two != NULL && g_fm_a.item_count == 2);
    CHECK(two->y1 < x->y1 - FM_SIZE * 0.3f);            /* raised: its foot well above the base's */
    CHECK(two->y0 < x->y0);                             /* ...and its head above the base's head */
    CHECK(two->y1 - two->y0 < FM_SIZE * 1.1f);          /* smaller than a full-size digit's box */
    CHECK(two->x0 + fm_spread(&g_fm_a) > x->x1 - fm_spread(&g_fm_a) - 1.0f);   /* to the right of it */
    CHECK(x->lean_top > 0.0f && x->lean_bottom < x->lean_top && two->lean_top == 0.0f);   /* a variable slants, a digit does not */
    REQUIRE(formula_layout(&g_fm_b, "x_i", FM_SIZE, 0.0f));
    const FormulaItem *base = fm_item(&g_fm_b, FORMULA_GLYPH, 0), *index = fm_item(&g_fm_b, FORMULA_GLYPH, 1);
    REQUIRE(base != NULL && index != NULL);
    CHECK(index->y1 > base->y1 + FM_SIZE * 0.1f);       /* lowered */
    /* Both: the raised one above the lowered one, and the raised one first in the markup or not. */
    REQUIRE(formula_layout(&g_fm_a, "r_{ij}^3", FM_SIZE, 0.0f));
    REQUIRE(formula_layout(&g_fm_b, "r^3_{ij}", FM_SIZE, 0.0f));
    CHECK(g_fm_a.item_count == 4 && SDL_fabsf(g_fm_a.width - g_fm_b.width) < 0.01f);
    /* "x^12" raises the whole number; "x^ab" raises the a alone. */
    REQUIRE(formula_layout(&g_fm_a, "x^12", FM_SIZE, 0.0f));
    CHECK(SDL_fabsf(g_fm_a.items[1].y1 - g_fm_a.items[2].y1) < 0.01f);
    REQUIRE(formula_layout(&g_fm_a, "x^ab", FM_SIZE, 0.0f));
    CHECK(g_fm_a.items[2].y1 > g_fm_a.items[1].y1 + FM_SIZE * 0.3f);
    /* In "x^a_b" the b is the x's index, not the a's. */
    REQUIRE(formula_layout(&g_fm_a, "x^a_b", FM_SIZE, 0.0f));
    CHECK(g_fm_a.items[2].y1 > g_fm_a.items[0].y1);
    /* A prime is raised beside its letter. */
    REQUIRE(formula_layout(&g_fm_a, "x''", FM_SIZE, 0.0f));
    CHECK(g_fm_a.item_count == 3 && g_fm_a.items[1].x0 > g_fm_a.items[0].x0 && g_fm_a.items[2].x0 > g_fm_a.items[1].x0);
    /* A power of a power of a power stops shrinking at half the size. */
    REQUIRE(formula_layout(&g_fm_a, "a^{b^{c^{d^{e}}}}", FM_SIZE, 0.0f));
    const FormulaItem *d = fm_item(&g_fm_a, FORMULA_GLYPH, 3), *e = fm_item(&g_fm_a, FORMULA_GLYPH, 4);
    REQUIRE(d != NULL && e != NULL);
    CHECK(SDL_fabsf((e->x1 - e->x0) - (d->x1 - d->x0)) < FM_SIZE * 0.2f && e->y1 - e->y0 > FM_SIZE * 0.4f);
}

static void test_root_brackets_and_sum(void)
{
    /* The roof is a rule over the x, the sign three strokes to its left. */
    REQUIRE(formula_layout(&g_fm_a, "\\sqrt{x}", FM_SIZE, 0.0f));
    const float spread = fm_spread(&g_fm_a);
    const FormulaItem *x = fm_item(&g_fm_a, FORMULA_GLYPH, 0), *roof = fm_item(&g_fm_a, FORMULA_RULE, 0);
    REQUIRE(x != NULL && roof != NULL);
    CHECK(fm_count(&g_fm_a, FORMULA_STROKE) == 3);
    CHECK(roof->y1 < x->y0 + spread && roof->x0 < x->x0 + spread && roof->x1 > x->x1 - spread);
    for (int i = 0; i < 3; i++) {
        const FormulaItem *stroke = fm_item(&g_fm_a, FORMULA_STROKE, i);
        REQUIRE(stroke != NULL);
        CHECK(stroke->x0 < x->x0 + spread && stroke->thickness > 0.5f && stroke->x0 >= 0.0f);
    }
    /* A degree makes the root taller or wider, never loses a glyph. */
    REQUIRE(formula_layout(&g_fm_b, "\\sqrt[3]{x}", FM_SIZE, 0.0f));
    CHECK(fm_count(&g_fm_b, FORMULA_GLYPH) == 2 && g_fm_b.width >= g_fm_a.width);
    /* Brackets: as the font has them round a letter, taller round a fraction. */
    REQUIRE(formula_layout(&g_fm_a, "(a)", FM_SIZE, 0.0f));
    REQUIRE(formula_layout(&g_fm_b, "(\\frac{a}{b})", FM_SIZE, 0.0f));
    const FormulaItem *small = fm_item(&g_fm_a, FORMULA_GLYPH, 1), *tall = fm_item(&g_fm_b, FORMULA_GLYPH, 2);
    REQUIRE(small != NULL && tall != NULL);
    CHECK(tall->y1 - tall->y0 > (small->y1 - small->y0) * 1.5f);
    CHECK(tall->y0 >= -spread * 3.0f && tall->y1 <= g_fm_b.height + spread * 3.0f);
    CHECK(SDL_fabsf(small->y1 - small->y0 - (g_fm_a.items[2].y1 - g_fm_a.items[2].y0)) < 0.01f);
    /* Bars and angle brackets are drawn, and grow the same way. */
    REQUIRE(formula_layout(&g_fm_a, "|\\frac{a}{b}| \\langle x \\rangle", FM_SIZE, 0.0f));
    CHECK(fm_count(&g_fm_a, FORMULA_RULE) == 3 && fm_count(&g_fm_a, FORMULA_STROKE) == 4);
    const FormulaItem *bar = fm_item(&g_fm_a, FORMULA_RULE, 1);
    REQUIRE(bar != NULL);
    CHECK(bar->y1 - bar->y0 > FM_SIZE * 2.0f && bar->x1 - bar->x0 < FM_SIZE * 0.2f);
    /* A sum: n above the sign, j below it, each centred on it. */
    REQUIRE(formula_layout(&g_fm_a, "\\sum_j^n", FM_SIZE, 0.0f));
    const FormulaItem *sign = fm_item(&g_fm_a, FORMULA_GLYPH, 0), *above = fm_item(&g_fm_a, FORMULA_GLYPH, 1);
    const FormulaItem *below = fm_item(&g_fm_a, FORMULA_GLYPH, 2);
    REQUIRE(sign != NULL && above != NULL && below != NULL);
    CHECK(above->y1 - spread <= sign->y0 + spread && below->y0 + spread >= sign->y1 - spread);
    CHECK(SDL_fabsf((above->x0 + above->x1) * 0.5f - (sign->x0 + sign->x1) * 0.5f) < FM_SIZE * 0.2f);
    CHECK(sign->y1 - sign->y0 > FM_SIZE * 1.4f);   /* the sign itself is drawn large */
    /* An integral's limits stand beside it. */
    REQUIRE(formula_layout(&g_fm_a, "\\int_a^b", FM_SIZE, 0.0f));
    CHECK(g_fm_a.items[1].x0 > g_fm_a.items[0].x0 + FM_SIZE * 0.2f && g_fm_a.items[1].y1 < g_fm_a.items[2].y1);
    /* The signs made here: a nabla is the delta upside down. */
    REQUIRE(formula_layout(&g_fm_a, "\\nabla \\Delta", FM_SIZE, 0.0f));
    CHECK(g_fm_a.items[0].v0 > g_fm_a.items[0].v1 && g_fm_a.items[1].v0 < g_fm_a.items[1].v1);
    CHECK(g_fm_a.items[0].u0 == g_fm_a.items[1].u0);
    REQUIRE(formula_layout(&g_fm_a, "\\equiv", FM_SIZE, 0.0f));
    CHECK(fm_count(&g_fm_a, FORMULA_RULE) == 3 && g_fm_a.item_count == 3);
}

static void test_spacing_and_text(void)
{
    /* Spaces in the markup mean nothing. */
    REQUIRE(formula_layout(&g_fm_a, "a+b=c", FM_SIZE, 0.0f));
    REQUIRE(formula_layout(&g_fm_b, "  a  +  b  =  c ", FM_SIZE, 0.0f));
    CHECK(g_fm_a.width == g_fm_b.width && g_fm_a.item_count == 5);
    /* A sign between two things has room each side; a sign of one thing stands close. */
    REQUIRE(formula_layout(&g_fm_a, "a-b", FM_SIZE, 0.0f));
    REQUIRE(formula_layout(&g_fm_b, "-b", FM_SIZE, 0.0f));
    const float between = g_fm_a.items[2].x0 - g_fm_a.items[1].x1, alone = g_fm_b.items[1].x0 - g_fm_b.items[0].x1;
    CHECK(between > alone + FM_SIZE * 0.2f);
    /* \text keeps its spaces and stands upright; a function's name too. */
    REQUIRE(formula_layout(&g_fm_a, "\\text{a b}", FM_SIZE, 0.0f));
    CHECK(g_fm_a.item_count == 2 && g_fm_a.items[0].lean_top == 0.0f);
    CHECK(SDL_fabsf(g_fm_a.width - sdffont_text_width(SDFFONT_REGULAR, "a b", FM_SIZE, 0)) < 0.01f);
    REQUIRE(formula_layout(&g_fm_a, "\\sin x", FM_SIZE, 0.0f));
    CHECK(g_fm_a.item_count == 4 && g_fm_a.items[0].lean_top == 0.0f && g_fm_a.items[3].lean_top > 0.0f);
    /* Bold is the other face, upright. */
    REQUIRE(formula_layout(&g_fm_a, "\\bold{F} F", FM_SIZE, 0.0f));
    CHECK(g_fm_a.items[0].face == SDFFONT_SEMIBOLD && g_fm_a.items[0].lean_top == 0.0f);
    CHECK(g_fm_a.items[1].face == SDFFONT_REGULAR && g_fm_a.items[1].lean_top > 0.0f);
    /* The marks over a letter are above it. */
    static const char *const MARKED[] = { "\\dot{x}", "\\ddot{x}", "\\vec{x}", "\\hat{x}", "\\bar{x}" };
    for (int i = 0; i < 5; i++) {
        REQUIRE(formula_layout(&g_fm_a, MARKED[i], FM_SIZE, 0.0f));
        const FormulaItem *x = fm_item(&g_fm_a, FORMULA_GLYPH, 0);
        REQUIRE(x != NULL && g_fm_a.item_count >= 2);
        for (int k = 0; k < g_fm_a.item_count; k++) {
            const FormulaItem *it = &g_fm_a.items[k];
            if (it->kind != FORMULA_GLYPH) CHECK(SDL_max(it->y0, it->y1) < x->y0 + fm_spread(&g_fm_a) + FM_SIZE * 0.4f);
            if (it->kind != FORMULA_GLYPH) CHECK(SDL_min(it->y0, it->y1) >= -0.01f);   /* inside the formula's box */
        }
    }
}

static void test_sizes_and_width(void)
{
    const char *markup = FM_GOOD[1];
    /* Twice the size, every number doubled. */
    REQUIRE(formula_layout(&g_fm_a, markup, 20.0f, 0.0f));
    REQUIRE(formula_layout(&g_fm_b, markup, 40.0f, 0.0f));
    CHECK(g_fm_a.item_count == g_fm_b.item_count);
    CHECK(SDL_fabsf(g_fm_b.width - 2.0f * g_fm_a.width) < 0.02f && SDL_fabsf(g_fm_b.height - 2.0f * g_fm_a.height) < 0.02f);
    for (int i = 0; i < g_fm_a.item_count; i++) {
        CHECK(SDL_fabsf(g_fm_b.items[i].x0 - 2.0f * g_fm_a.items[i].x0) < 0.02f);
        CHECK(SDL_fabsf(g_fm_b.items[i].y1 - 2.0f * g_fm_a.items[i].y1) < 0.02f);
    }
    /* The same call, the same bytes (the struct is zeroed whole first). */
    REQUIRE(formula_layout(&g_fm_a, markup, 40.0f, 0.0f));
    CHECK(same_bytes(&g_fm_a, &g_fm_b, sizeof g_fm_a));
    /* A little too wide: smaller, on one line, and it fits. */
    const float natural = g_fm_b.width;
    REQUIRE(formula_layout(&g_fm_a, markup, 40.0f, natural * 0.9f));
    CHECK(g_fm_a.lines == 1 && g_fm_a.width <= natural * 0.9f && g_fm_a.size < 40.0f && g_fm_a.size > 34.0f);
    /* Much too wide: broken at its outermost signs, each line inside the width, the size kept. */
    const char *sum = "\\part{left}{y} = a + b + c + \\part{mid}{d + e} + f + g + h + i + j + k";
    REQUIRE(formula_layout(&g_fm_b, sum, 40.0f, 0.0f));
    REQUIRE(formula_layout(&g_fm_a, sum, 40.0f, g_fm_b.width * 0.4f));
    CHECK(g_fm_a.lines >= 3 && g_fm_a.width <= g_fm_b.width * 0.4f && g_fm_a.size == 40.0f);
    CHECK(g_fm_a.height > g_fm_b.height * 2.5f && g_fm_a.item_count == g_fm_b.item_count);
    for (int i = 0; i < g_fm_a.item_count; i++) {
        CHECK(g_fm_a.items[i].x1 <= g_fm_a.width + fm_spread(&g_fm_a) + 1.0f && g_fm_a.items[i].y1 <= g_fm_a.height + 40.0f);
    }
    /* A named part is never split: it keeps its natural size. */
    FormulaBox whole, broken;
    REQUIRE(formula_part_box(&g_fm_b, "mid", &whole) && formula_part_box(&g_fm_a, "mid", &broken));
    CHECK(SDL_fabsf(whole.w - broken.w) < 0.01f && SDL_fabsf(whole.h - broken.h) < 0.01f);
    /* One thing that cannot be broken: everything smaller until it fits. */
    REQUIRE(formula_layout(&g_fm_a, "\\frac{a + b + c + d + e + f + g}{2}", 40.0f, 150.0f));
    CHECK(g_fm_a.lines == 1 && g_fm_a.width <= 150.0f && g_fm_a.size < 30.0f);
}

static void test_named_parts(void)
{
    REQUIRE(formula_layout(&g_fm_a, "\\part{period}{P^2} = \\part{distance}{a^3}", FM_SIZE, 0.0f));
    REQUIRE(g_fm_a.part_count == 2);
    const FormulaPart *period = &g_fm_a.parts[0], *distance = &g_fm_a.parts[1];
    CHECK(SDL_strcmp(period->name, "period") == 0 && SDL_strcmp(distance->name, "distance") == 0);
    for (int i = 0; i < 2; i++) {   /* inside the whole */
        const FormulaPart *p = &g_fm_a.parts[i];
        CHECK(p->x >= 0.0f && p->y >= 0.0f && p->w > FM_SIZE * 0.5f && p->h > FM_SIZE * 0.8f);
        CHECK(p->x + p->w <= g_fm_a.width + 0.01f && p->y + p->h <= g_fm_a.height + 0.01f);
        CHECK(p->count == 2);
    }
    CHECK(distance->x > period->x + period->w && period->first == 0 && distance->first == 3);
    CHECK(g_fm_a.items[0].part == 0 && g_fm_a.items[1].part == 0 && g_fm_a.items[2].part == -1 && g_fm_a.items[4].part == 1);
    /* Each part's glyphs lie in its box (their ink does). */
    const float spread = fm_spread(&g_fm_a);
    for (int i = 0; i < g_fm_a.item_count; i++) {
        const FormulaItem *it = &g_fm_a.items[i];
        if (it->part < 0) continue;
        const FormulaPart *p = &g_fm_a.parts[it->part];
        CHECK(it->x0 + spread >= p->x - 2.0f && it->x1 - spread <= p->x + p->w + FM_SIZE * 0.15f);
        CHECK(it->y0 + spread >= p->y - 1.0f && it->y1 - spread <= p->y + p->h + 1.0f);
    }
    /* Found by name and under a point. */
    CHECK(formula_part_find(&g_fm_a, "distance", -1) == 1 && formula_part_find(&g_fm_a, "distance", 1) == -1);
    CHECK(formula_part_find(&g_fm_a, "nothing", -1) == -1 && formula_part_find(&g_fm_a, NULL, -1) == -1);
    CHECK(formula_part_at(&g_fm_a, distance->x + distance->w * 0.5f, distance->y + distance->h * 0.5f, 0.0f) == 1);
    CHECK(formula_part_at(&g_fm_a, period->x + 1.0f, period->y + 1.0f, 0.0f) == 0);
    const float gap = (period->x + period->w + distance->x) * 0.5f;
    CHECK(formula_part_at(&g_fm_a, gap, g_fm_a.height * 0.5f, 0.0f) == -1);
    CHECK(formula_part_at(&g_fm_a, period->x + period->w + 2.0f, period->y + 5.0f, 4.0f) == 0);   /* 'pad' widens the boxes */
    CHECK(formula_part_at(&g_fm_a, -50.0f, -50.0f, 4.0f) == -1 && formula_part_at(NULL, 0.0f, 0.0f, 0.0f) == -1);
    FormulaBox box;
    CHECK(formula_part_box(&g_fm_a, "period", &box) && box.x == period->x && box.w == period->w);
    CHECK(!formula_part_box(&g_fm_a, "nothing", &box) && formula_part_box(&g_fm_a, "distance", NULL));
    /* Nested: the point finds the inner part; the outer one holds the inner's items too. */
    REQUIRE(formula_layout(&g_fm_a, "\\part{whole}{\\frac{\\part{top}{a}}{b}} + c", FM_SIZE, 0.0f));
    REQUIRE(g_fm_a.part_count == 2);
    const FormulaPart *whole = &g_fm_a.parts[0], *top = &g_fm_a.parts[1];
    CHECK(SDL_strcmp(whole->name, "whole") == 0 && whole->count == 3 && top->count == 1);
    CHECK(top->x >= whole->x && top->x + top->w <= whole->x + whole->w && top->y >= whole->y);
    CHECK(formula_part_at(&g_fm_a, top->x + top->w * 0.5f, top->y + top->h * 0.5f, 0.0f) == 1);
    CHECK(formula_part_at(&g_fm_a, whole->x + whole->w * 0.5f, whole->y + whole->h - 2.0f, 0.0f) == 0);
    CHECK(g_fm_a.items[0].part == 1 && g_fm_a.items[1].part == 0 && g_fm_a.items[2].part == 0);
    /* One name on two parts: one box round both. */
    REQUIRE(formula_layout(&g_fm_a, "\\part{mass}{m} a = \\part{mass}{m} g", FM_SIZE, 0.0f));
    CHECK(formula_part_find(&g_fm_a, "mass", -1) == 0 && formula_part_find(&g_fm_a, "mass", 0) == 1);
    REQUIRE(formula_part_box(&g_fm_a, "mass", &box));
    CHECK(box.x == g_fm_a.parts[0].x && box.x + box.w == g_fm_a.parts[1].x + g_fm_a.parts[1].w);
}

/* A glyph the markup can ask for is baked into both faces, with a picture. */
static void fm_check_glyph(int cp)
{
    const int index = sdffont_baked_index(cp);
    if (index < 0) fprintf(stderr, "  not baked: U+%04X\n", (unsigned)cp);
    REQUIRE(index >= 0);
    CHECK(sdffont_baked_regular.glyphs[index].w > 0 && sdffont_baked_regular.glyphs[index].advance > 0);
    CHECK(sdffont_baked_semibold.glyphs[index].w > 0 && sdffont_baked_semibold.glyphs[index].advance > 0);
}

static void test_every_glyph_exists(void)
{
    const int count = formula_command_count();
    CHECK(count > 90 && formula_command_name(-1) == NULL && formula_command_name(count) == NULL);
    int glyphs = 0;
    for (int i = 0; i < count; i++) {
        const char *name = formula_command_name(i);
        REQUIRE(name != NULL && name[0] != '\0');
        for (int k = 0; k < i; k++) CHECK(SDL_strcmp(name, formula_command_name(k)) != 0);   /* no name twice */
        const int cp = formula_command_codepoint(i);
        if (cp == 0) continue;
        fm_check_glyph(cp);
        glyphs++;
    }
    CHECK(glyphs > 60);
    /* What the layout draws without being asked by name: the minus, the
     * prime, the infinity sign "proportional to" is cut from, brackets. */
    static const int USED[] = { 0x2212, 0x2032, 0x221E, 0x394, 0xB1, '(', ')', '[', ']', '{', '}', '<', '>', '=', '+', '/' };
    for (int i = 0; i < (int)(sizeof(USED) / sizeof(USED[0])); i++) fm_check_glyph(USED[i]);
    for (int c = 33; c <= 126; c++) fm_check_glyph(c);   /* and every plain character a formula may hold */
    /* A command with a glyph draws THAT glyph: its quad is the font's own. */
    REQUIRE(formula_layout(&g_fm_a, "\\pi", FM_SIZE, 0.0f));
    SdfQuad q;
    CHECK(sdffont_layout(SDFFONT_REGULAR, "\xCF\x80", vec2(0.0f, 0.0f), FM_SIZE, FONT_ALIGN_LEFT, 0, &q, 1) == 1);
    CHECK(g_fm_a.item_count == 1 && g_fm_a.items[0].u0 == q.u0 && g_fm_a.items[0].v1 == q.v1);
}

static Renderer g_fm_r;
static Vertex   g_fm_batch[8192];

static void test_drawing(void)
{
    const Color words = { 1.0f, 1.0f, 1.0f, 1.0f }, lit = { 1.0f, 0.5f, 0.0f, 1.0f };
    const Vec2 at = vec2(300.0f, 200.0f);
    REQUIRE(formula_layout(&g_fm_a, "\\part{period}{P^2} = \\frac{a}{b}", FM_SIZE, 0.0f));
    renderer_begin_collect(&g_fm_r, g_fm_batch, 8192);
    formula_draw(&g_fm_r, &g_fm_a, at, words, NULL, lit);
    Uint32 count = 0;
    const Vertex *v = renderer_collected(&g_fm_r, &count);
    REQUIRE(v != NULL);
    CHECK(count == 5u * 6u + 6u);   /* five glyphs and the bar: two triangles each */
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_fm_r, 0, count, &lo, &hi));
    const float slack = fm_spread(&g_fm_a) + FM_SIZE * 0.2f;   /* the spread round a glyph, and a slanted letter's lean */
    CHECK(lo.x >= at.x - slack && lo.y >= at.y - slack && hi.x <= at.x + g_fm_a.width + slack && hi.y <= at.y + g_fm_a.height + slack);
    for (Uint32 i = 0; i < count; i++) CHECK(v[i].g == 1.0f);   /* nothing lit */
    /* Lit: a soft box behind, and the part's two glyphs in the lit colour. */
    renderer_begin_collect(&g_fm_r, g_fm_batch, 8192);
    formula_draw(&g_fm_r, &g_fm_a, at, words, "period", lit);
    Uint32 with = 0;
    v = renderer_collected(&g_fm_r, &with);
    REQUIRE(v != NULL && with > count);
    int orange = 0, white = 0, soft = 0;
    for (Uint32 i = 0; i < with; i++) {
        if (v[i].a < 0.5f) soft++;
        else if (v[i].g == 0.5f) orange++;
        else white++;
    }
    CHECK(orange == 12 && white == (int)count - 12 && soft == (int)(with - count));
    /* A name the formula has not: drawn as with none. NULL things: nothing, no crash. */
    renderer_begin_collect(&g_fm_r, g_fm_batch, 8192);
    formula_draw(&g_fm_r, &g_fm_a, at, words, "nothing", lit);
    (void)renderer_collected(&g_fm_r, &with);
    CHECK(with == count);
    formula_draw(NULL, &g_fm_a, at, words, NULL, lit);
    formula_draw(&g_fm_r, NULL, at, words, NULL, lit);
    /* Malformed markup is drawn all the same: its plain text. */
    (void)formula_layout(&g_fm_a, "x^", FM_SIZE, 0.0f);
    renderer_begin_collect(&g_fm_r, g_fm_batch, 8192);
    formula_draw(&g_fm_r, &g_fm_a, at, words, NULL, lit);
    (void)renderer_collected(&g_fm_r, &with);
    CHECK(with == 12u);
    /* No rule or stroke thinner than one unit, however small the formula. */
    REQUIRE(formula_layout(&g_fm_a, "\\frac{a}{b}", 4.0f, 0.0f));
    renderer_begin_collect(&g_fm_r, g_fm_batch, 8192);
    formula_draw(&g_fm_r, &g_fm_a, at, words, NULL, lit);
    v = renderer_collected(&g_fm_r, &with);
    REQUIRE(v != NULL && with == 18u);
    CHECK(renderer_vertex_bounds(&g_fm_r, 0, 6, &lo, &hi));   /* the bar is drawn first */
    CHECK(hi.y - lo.y >= 0.999f);
}

int main(void)
{
    test_good_markup();
    test_malformed_markup();
    test_never_crashes();
    test_fraction();
    test_scripts();
    test_root_brackets_and_sum();
    test_spacing_and_text();
    test_sizes_and_width();
    test_named_parts();
    test_every_glyph_exists();
    test_drawing();
    return test_finish();
}
