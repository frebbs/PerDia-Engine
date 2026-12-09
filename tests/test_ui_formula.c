/* =============================================================================
 * tests/test_ui_formula.c: the interface's formula pieces (ui/ui_formula.h),
 * with no window and no GPU
 *
 * Interaction from UiInput values made by hand, one a tick; drawing read
 * back from the renderer's COLLECTING mode, as tests/test_ui_teach.c does.
 * What is checked:
 *   - IN A PANEL: the formula takes a row of its own height, centred,
 *     inside the panel; the tick's pass and the frame's place it the same;
 *     the piece after it lands below it;
 *   - PARTS: every named part's box is inside the formula's; found by name;
 *   - HOVER: the pointer on a part names it in the tick's pass, and never
 *     in a frame's; off the parts, none;
 *   - LIT: the frame's pass draws more (the soft box) when a part is lit;
 *   - A TIP for one part: the card comes after the pointer has rested on
 *     that part, stands by the part's box, and not when it rests elsewhere;
 *   - TOO WIDE for the panel: it still fits; MALFORMED: ok is false and
 *     its plain text is drawn;
 *   - AT A PLACE: the three alignments, and the interface's scale;
 *   - a frame's pass writes nothing of the Ui's that lasts.
 *
 * The names start with uif_ (UIF_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_formula.h"
#include "ui/ui_teach.h"

static Renderer g_uif_r;
static Vertex   g_uif_batch[RENDERER_MAX_VERTICES];

static const float UIF_DT = 1.0f / 60.0f;
static const float UIF_X = 100.0f, UIF_Y = 100.0f, UIF_W = 520.0f;
static const char *const UIF_KEPLER = "\\part{period}{P^2} = \\part{distance}{a^3}";
static const char *const UIF_TIP = "How far the planet is from the Sun.";

typedef struct UifState {
    const char *markup;
    const char *lit;
    UiFormula   found;
    UiRect      before, after;   /* the pieces above and below the formula */
} UifState;

static void uif_hud(Ui *ui, UifState *s)
{
    ui_panel_begin_at(ui, vec2(UIF_X, UIF_Y), UIF_W, "PANEL");
    ui_label(ui, "Kepler's third law");
    s->before = ui_last_box(ui);
    ui_formula(ui, s->markup, s->lit, &s->found);
    ui_formula_tip(ui, &s->found, "distance", UIF_TIP);
    ui_label(ui, "after");
    s->after = ui_last_box(ui);
    ui_panel_end(ui);
}

static UiInput uif_pointer(float x, float y)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    return in;
}

static void uif_tick(Ui *ui, UifState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, UIF_DT);
    uif_hud(ui, s);
    ui_end(ui);
}

/* A frame's pass on a copy of the Ui; the vertices it drew. '*drawn' gets
 * the state as that pass filled it, '*after' the Ui's copy. */
static Uint32 uif_frame(const Ui *ui, const UifState *s, UifState *drawn, Ui *after)
{
    *after = *ui;
    *drawn = *s;
    renderer_begin_collect(&g_uif_r, g_uif_batch, RENDERER_MAX_VERTICES);
    ui_begin(after, &g_uif_r, NULL, 0.0f);
    uif_hud(after, drawn);
    ui_end(after);
    Uint32 count = 0;
    (void)renderer_collected(&g_uif_r, &count);
    return count;
}

/* The pointer brought to (x, y) from far off (a pointer must move to
 * wake, ui.h), then held there for 'ticks'. */
static void uif_rest(Ui *ui, UifState *s, float x, float y, int ticks)
{
    UiInput in = uif_pointer(x - 300.0f, y);
    uif_tick(ui, s, &in);
    in.pointer_x = x;
    for (int i = 0; i < ticks; i++) uif_tick(ui, s, &in);
}

static bool uif_inside(UiRect inner, UiRect outer, float slack)
{
    return inner.x >= outer.x - slack && inner.y >= outer.y - slack &&
           inner.x + inner.w <= outer.x + outer.w + slack && inner.y + inner.h <= outer.y + outer.h + slack;
}

static void test_in_a_panel(void)
{
    Ui ui, after;
    ui_init(&ui, NULL);
    UifState s = { .markup = UIF_KEPLER }, drawn;
    UiInput none;
    SDL_zero(none);
    uif_tick(&ui, &s, &none);
    const UiFormula *f = &s.found;
    CHECK(f->ok && f->parts == 2 && f->hover == -1 && f->box.w > 60.0f && f->box.h > 15.0f);
    CHECK(SDL_fabsf(f->size - ui.style.text_body * UI_FORMULA_SCALE) < 0.01f);
    /* A row of its own between the two labels, centred in the panel. */
    CHECK(f->box.y >= s.before.y + s.before.h && s.after.y >= f->box.y + f->box.h);
    CHECK(f->box.x > UIF_X && f->box.x + f->box.w < UIF_X + UIF_W);
    CHECK(SDL_fabsf((f->box.x + f->box.w * 0.5f) - (s.before.x + s.before.w * 0.5f)) < 0.5f);
    /* The parts: named, inside the whole, in order, found by name. */
    CHECK(SDL_strcmp(f->name[0], "period") == 0 && SDL_strcmp(f->name[1], "distance") == 0);
    CHECK(uif_inside(f->part[0], f->box, 0.01f) && uif_inside(f->part[1], f->box, 0.01f));
    CHECK(f->part[1].x > f->part[0].x + f->part[0].w);
    UiRect box;
    CHECK(ui_formula_part(f, "distance", &box) && box.x == f->part[1].x && SDL_fabsf(box.w - f->part[1].w) < 0.01f);
    CHECK(!ui_formula_part(f, "nothing", &box) && !ui_formula_part(NULL, "distance", &box) && ui_formula_hover(f) == NULL);
    /* The frame's pass: the same place, something drawn, nothing lasting changed. */
    const Uint32 plain = uif_frame(&ui, &s, &drawn, &after);
    CHECK(plain > 0u && same_bytes(&drawn.found.box, &f->box, sizeof f->box));
    CHECK(same_bytes(drawn.found.part, f->part, sizeof f->part) && drawn.after.y == s.after.y);
    CHECK(after.focus == ui.focus && after.tip_id == ui.tip_id && after.hot == ui.hot);
    /* Lit: the soft box is more to draw; an unknown name draws as none. */
    s.lit = "distance";
    CHECK(uif_frame(&ui, &s, &drawn, &after) > plain);
    s.lit = "nothing";
    CHECK(uif_frame(&ui, &s, &drawn, &after) == plain);
    /* No panel open: nothing placed, the result zeroed. */
    UiFormula lone;
    SDL_memset(&lone, 0x55, sizeof lone);
    ui_begin(&ui, NULL, &none, UIF_DT);
    ui_formula(&ui, UIF_KEPLER, NULL, &lone);
    ui_formula(&ui, UIF_KEPLER, NULL, NULL);
    ui_end(&ui);
    CHECK(lone.box.w == 0.0f && lone.parts == 0 && lone.hover == -1 && !lone.ok);
}

static void test_hover_and_tip(void)
{
    Ui ui, after;
    ui_init(&ui, NULL);
    UifState s = { .markup = UIF_KEPLER }, drawn;
    UiInput none;
    SDL_zero(none);
    uif_tick(&ui, &s, &none);
    const UiRect period = s.found.part[0], distance = s.found.part[1];
    /* On "period": named in the tick's pass, never in the frame's. */
    uif_rest(&ui, &s, period.x + period.w * 0.5f, period.y + period.h * 0.5f, 3);
    CHECK(s.found.hover == 0 && ui_formula_hover(&s.found) != NULL);
    CHECK(ui_formula_hover(&s.found) != NULL && SDL_strcmp(ui_formula_hover(&s.found), "period") == 0);
    CHECK(ui.tip_id == 0u);   /* this part has no tip */
    (void)uif_frame(&ui, &s, &drawn, &after);
    CHECK(drawn.found.hover == -1 && ui_formula_hover(&drawn.found) == NULL);
    /* Between the parts (on the equals sign): none. */
    const float gap = (period.x + period.w + distance.x) * 0.5f;
    uif_rest(&ui, &s, gap, period.y + period.h * 0.5f, 3);
    CHECK(s.found.hover == -1);
    /* On "distance": hovered, and its tip's clock runs; the card comes
     * after UI_TIP_DELAY, beside the PART's box, with the part's words. */
    uif_rest(&ui, &s, distance.x + distance.w * 0.5f, distance.y + distance.h * 0.5f, 5);
    CHECK(s.found.hover == 1 && ui.tip_id != 0u && ui.tip_time < UI_TIP_DELAY);
    const Uint32 before = uif_frame(&ui, &s, &drawn, &after);
    CHECK(after.tip_box.w == 0.0f);
    uif_rest(&ui, &s, distance.x + distance.w * 0.5f, distance.y + distance.h * 0.5f, 40);
    CHECK(ui.tip_time >= UI_TIP_DELAY);
    CHECK(uif_frame(&ui, &s, &drawn, &after) > before);
    CHECK(SDL_strcmp(after.tip_text, UIF_TIP) == 0);
    CHECK(after.tip_box.w > 0.0f && uif_inside(distance, after.tip_box, 0.01f) && after.tip_box.w < distance.w * 2.0f);
    /* ui_formula_tip leaves the formula as the last piece. */
    ui_begin(&ui, NULL, &none, UIF_DT);
    ui_panel_begin_at(&ui, vec2(UIF_X, UIF_Y), UIF_W, "PANEL");
    UiFormula f;
    ui_formula(&ui, UIF_KEPLER, NULL, &f);
    const UiRect row = ui_last_box(&ui);
    ui_formula_tip(&ui, &f, "distance", UIF_TIP);
    ui_formula_tip(&ui, &f, "nothing", UIF_TIP);
    ui_formula_tip(&ui, NULL, "distance", UIF_TIP);
    CHECK(same_bytes(&row, &ui.last_box, sizeof row));
    ui_panel_end(&ui);
    ui_end(&ui);
    /* A Ui that is not live points at nothing. */
    ui_set_enabled(&ui, false);
    uif_rest(&ui, &s, period.x + period.w * 0.5f, period.y + period.h * 0.5f, 3);
    CHECK(s.found.hover == -1);
}

static void test_wide_and_malformed(void)
{
    Ui ui, after;
    ui_init(&ui, NULL);
    UiInput none;
    SDL_zero(none);
    /* Far too wide for the panel: broken into lines, inside the panel's rows. */
    UifState s = { .markup = "E = \\frac{1}{2} m v^2 + \\frac{1}{2} k x^2 + m g h + \\frac{L^2}{2 I} + q V + \\frac{p^2}{2 m} + a + b + c" };
    UifState drawn;
    uif_tick(&ui, &s, &none);
    CHECK(s.found.ok && s.found.box.w <= s.before.w + 0.01f && s.found.box.x >= s.before.x - 0.01f);
    CHECK(s.found.box.h > s.found.size * 4.0f && s.after.y >= s.found.box.y + s.found.box.h);
    /* Malformed: said so, and its plain text drawn, fitted to the panel. */
    s.markup = "\\frac{a}{b + \\nosuch and a long tail of words so that it is wider than the panel";
    uif_tick(&ui, &s, &none);
    CHECK(!s.found.ok && s.found.parts == 0 && s.found.box.w > 100.0f && s.found.box.w <= s.before.w + 0.01f);
    const Uint32 count = uif_frame(&ui, &s, &drawn, &after);
    s.markup = "x";
    CHECK(count > uif_frame(&ui, &s, &drawn, &after) + 6u * 40u);   /* forty glyphs more than an x */
}

static void test_at_a_place(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UiInput in = uif_pointer(5.0f, 5.0f);
    UiFormula left, mid, right, big;
    ui_begin(&ui, NULL, &in, UIF_DT);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 0.0f, 40.0f, UIF_KEPLER, NULL, &left);
    CHECK(same_bytes(&left.box, &ui.last_box, sizeof left.box));
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_CENTER, 0.0f, 40.0f, UIF_KEPLER, NULL, &mid);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_RIGHT, 0.0f, 40.0f, UIF_KEPLER, NULL, &right);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 100.0f, 40.0f, UIF_KEPLER, NULL, &big);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 0.0f, 40.0f, NULL, NULL, NULL);
    ui_end(&ui);
    CHECK(left.ok && left.size == 40.0f && left.box.x == 900.0f && left.box.y == 300.0f && left.parts == 2);
    CHECK(SDL_fabsf(mid.box.x + mid.box.w * 0.5f - 900.0f) < 0.01f && SDL_fabsf(right.box.x + right.box.w - 900.0f) < 0.01f);
    CHECK(mid.box.w == left.box.w && mid.box.y == 300.0f);
    CHECK(big.box.w <= 100.0f && big.size < 40.0f);
    /* The pointer on a part of a formula with no panel. */
    in = uif_pointer(left.part[1].x + left.part[1].w * 0.5f, left.part[1].y + left.part[1].h * 0.5f);
    for (int i = 0; i < 2; i++) {
        ui_begin(&ui, NULL, &in, UIF_DT);
        ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 0.0f, 40.0f, UIF_KEPLER, NULL, &left);
        ui_end(&ui);
    }
    CHECK(left.hover == 1);
    /* The interface's scale: twice the scale, twice the formula. */
    ui_set_scale(&ui, 2.0f);
    ui_begin(&ui, NULL, &in, UIF_DT);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 0.0f, 40.0f, UIF_KEPLER, NULL, &big);
    ui_end(&ui);
    CHECK(big.size == 80.0f && SDL_fabsf(big.box.w - 2.0f * mid.box.w) < 0.05f);
    /* A vector face for the words: the formula is drawn all the same (in the real font). */
    UiStyle neon = ui_style_neon();
    neon.in_scene = false;
    ui_init(&ui, &neon);
    renderer_begin_collect(&g_uif_r, g_uif_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uif_r, NULL, 0.0f);
    ui_formula_at(&ui, vec2(900.0f, 300.0f), FONT_ALIGN_LEFT, 0.0f, 40.0f, "a+b", NULL, &big);
    ui_end(&ui);
    Uint32 count = 0;
    (void)renderer_collected(&g_uif_r, &count);
    CHECK(count == 18u && big.hover == -1);
}

int main(void)
{
    test_in_a_panel();
    test_hover_and_tip();
    test_wide_and_malformed();
    test_at_a_place();
    return test_finish();
}
