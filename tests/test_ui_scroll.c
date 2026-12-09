/* =============================================================================
 * tests/test_ui_scroll.c: panels whose rows scroll (ui/ui_scroll.h), and
 * the renderer's clips under them (render/layer.h: renderer_set_clip)
 *
 * With no window and no GPU: a collecting renderer records the runs and
 * their clips, and UiInput values made by hand drive the ticks, as
 * tests/test_ui.c does. What is checked:
 *   - CLIPS: a clip set, put back, written over; a change of clip starts a
 *     run; a full table cuts nothing;
 *   - a panel that FITS is drawn with no clip and has no scroll bar;
 *   - a LONG PARAGRAPH (far past the old 24 lines) is laid out whole: the
 *     panel is its room tall, its range is the rest, its rows are cut to the
 *     view and the lines out of sight are not drawn at all;
 *   - the WHEEL scrolls, eases to where it was asked and stops at the ends;
 *     a frame's pass changes nothing that lasts;
 *   - ui_scroll_to and the KEYS bring a piece into view; a piece scrolled
 *     out of sight is not hot under the pointer; the BAR dragged scrolls;
 *   - a FOOT stays at the panel's bottom while the rows scroll;
 *   - wrapped lines fit the panel's width, and a long word breaks after its
 *     slash; the soft SHADOW lies just round and under the panel.
 *
 * The names start with uis_ (UIS_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/layer.h"
#include "render/renderer.h"
#include "render/renderer_patch.h"
#include "render/sdffont.h"
#include "ui/ui.h"
#include "ui/ui_scroll.h"
#include "ui/ui_teach.h"

static Renderer g_uis_r;
static Vertex   g_uis_batch[RENDERER_MAX_VERTICES];

static const float UIS_DT = 1.0f / 60.0f;
static const float UIS_X = 200.0f, UIS_Y = 100.0f, UIS_W = 460.0f, UIS_H = 400.0f;
enum { UIS_ITEMS = 40 };

/* A paragraph of 'lines' short sentences, each on its own line. */
static char g_uis_text[8192];
static const char *uis_long_text(int lines)
{
    g_uis_text[0] = '\0';
    for (int i = 0; i < lines; i++) {
        char line[64];
        SDL_snprintf(line, sizeof line, "Line %d of the long read.\n", i + 1);
        SDL_strlcat(g_uis_text, line, sizeof g_uis_text);
    }
    return g_uis_text;
}

/* What one pass of the test's interface found. */
typedef struct UisSeen {
    UiRect target;       /* the box of the piece called 'target' */
    UiRect foot;         /* the foot's button */
    UiScrollView view;   /* the panel, as it closed */
    int    clicks;
} UisSeen;

/* The interface: one panel at a point with a fixed room, holding either a
 * paragraph or UIS_ITEMS buttons, with an optional foot. */
typedef struct UisCase {
    const char *text;     /* a paragraph; NULL: the buttons */
    const char *target;   /* a button looked for (its box noted) */
    const char *scroll_to;
    bool        foot;
} UisCase;

static UisSeen uis_pieces(Ui *ui, const UisCase *c)
{
    UisSeen seen;
    SDL_zero(seen);
    if (c->scroll_to != NULL) ui_scroll_to(ui, c->scroll_to);
    ui_panel_begin_at(ui, vec2(UIS_X, UIS_Y), UIS_W, "LONG");
    ui_panel_max_height(ui, UIS_H);
    if (c->text != NULL) {
        ui_paragraph(ui, c->text);
    } else {
        for (int i = 0; i < UIS_ITEMS; i++) {
            char label[32];
            SDL_snprintf(label, sizeof label, "ITEM %d", i);
            if (ui_button(ui, label)) seen.clicks++;
            if (c->target != NULL && SDL_strcmp(label, c->target) == 0) seen.target = ui_last_box(ui);
        }
    }
    if (c->foot) {
        ui_panel_footer(ui);
        (void)ui_button(ui, "FOOT");
        seen.foot = ui_last_box(ui);
    }
    ui_panel_end(ui);
    seen.view = ui_last_panel(ui);
    return seen;
}

/* One tick's pass with 'in'. */
static UisSeen uis_tick(Ui *ui, const UisCase *c, const UiInput *in)
{
    ui_begin(ui, NULL, in, UIS_DT);
    const UisSeen seen = uis_pieces(ui, c);
    ui_end(ui);
    return seen;
}

/* A frame's pass into the collecting renderer; it must change no lasting byte of the Ui. */
static UisSeen uis_frame(Ui *ui, const UisCase *c)
{
    UiPanelSlot before[UI_MAX_PANELS];
    SDL_memcpy(before, ui->panel_slot, sizeof before);
    renderer_begin_collect(&g_uis_r, g_uis_batch, RENDERER_MAX_VERTICES);
    ui_begin(ui, &g_uis_r, NULL, 0.0f);
    const UisSeen seen = uis_pieces(ui, c);
    ui_end(ui);
    CHECK(SDL_memcmp(before, ui->panel_slot, sizeof before) == 0);
    return seen;
}

static UiInput uis_none(void)
{
    UiInput in;
    SDL_zero(in);
    return in;
}

static UiInput uis_pointer(float x, float y, bool held, float wheel)
{
    UiInput in = uis_none();
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    in.held = held;
    in.wheel = wheel;
    return in;
}

/* Does the run list hold a clipped run, and is every clipped run's box 'view'? */
static int uis_clipped_runs(UiRect view)
{
    int clipped = 0;
    const RendererStats st = renderer_stats(&g_uis_r);
    for (Uint32 i = 0; i < st.runs; i++) {
        RenderClip c;
        if (!renderer_run_clip(&g_uis_r, i, &c)) continue;
        clipped++;
        CHECK(SDL_fabsf(c.y - view.y) < 0.01f && SDL_fabsf(c.h - view.h) < 0.01f && SDL_fabsf(c.x - view.x) < 0.01f);
    }
    return clipped;
}

static bool uis_inside(UiRect in, UiRect box)
{
    return box.y >= in.y - 0.5f && box.y + box.h <= in.y + in.h + 0.5f;
}

/* ---- The renderer's clips ------------------------------------------------------ */

static void test_clips(void)
{
    renderer_begin_collect(&g_uis_r, g_uis_batch, RENDERER_MAX_VERTICES);
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    CHECK(renderer_clip(&g_uis_r) == 0);
    renderer_rect(&g_uis_r, vec2(10.0f, 10.0f), 4.0f, 4.0f, white);
    const Uint8 before = renderer_set_clip(&g_uis_r, (RenderClip){ .x = 5, .y = 6, .w = 7, .h = 8, .fade_top = 2, .on = true });
    CHECK(before == 0 && renderer_clip(&g_uis_r) != 0);
    renderer_rect(&g_uis_r, vec2(10.0f, 10.0f), 4.0f, 4.0f, white);   /* same texture, another clip: a new run */
    const Uint8 cut = renderer_clip(&g_uis_r);
    renderer_put_clip(&g_uis_r, before);
    renderer_rect(&g_uis_r, vec2(10.0f, 10.0f), 4.0f, 4.0f, white);
    CHECK(renderer_stats(&g_uis_r).runs == 3);
    RenderClip c;
    CHECK(!renderer_run_clip(&g_uis_r, 0, NULL) && renderer_run_clip(&g_uis_r, 1, &c) && !renderer_run_clip(&g_uis_r, 2, NULL));
    CHECK(c.x == 5.0f && c.y == 6.0f && c.w == 7.0f && c.h == 8.0f && c.fade_top == 2.0f && c.fade_bottom == 0.0f);
    renderer_rewrite_clip(&g_uis_r, cut, (RenderClip){ .x = 1, .y = 2, .w = 3, .h = 4, .on = true });
    CHECK(renderer_run_clip(&g_uis_r, 1, &c) && c.x == 1.0f && c.h == 4.0f);
    renderer_rewrite_clip(&g_uis_r, cut, (RenderClip){ 0 });   /* off: cuts nothing */
    CHECK(!renderer_run_clip(&g_uis_r, 1, NULL));
    /* A full table cuts nothing, and never writes past its end. */
    for (int i = 0; i < RENDERER_MAX_CLIPS + 4; i++) (void)renderer_set_clip(&g_uis_r, (RenderClip){ .w = 1, .h = 1, .on = true });
    CHECK(renderer_clip(&g_uis_r) == 0);
}

/* ---- Panels ---------------------------------------------------------------------- */

static void test_fits(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .text = "A short paragraph that fits." };
    const UiInput none = uis_none();
    (void)uis_tick(&ui, &c, &none);
    const UisSeen seen = uis_frame(&ui, &c);
    CHECK(seen.view.range == 0.0f && seen.view.bar == 0u && seen.view.box.h < UIS_H);
    CHECK(uis_clipped_runs(seen.view.view) == 0);
}

static void test_long_paragraph(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .text = uis_long_text(120) };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    CHECK(SDL_fabsf(seen.view.box.h - UIS_H) < 0.01f);   /* the room, not the rows' height */
    const float step = ui.style.text_body * 1.75f;
    CHECK(seen.view.content > 119.0f * step && seen.view.range > 100.0f * step);   /* every line laid out */
    CHECK(seen.view.bar != 0u && seen.view.scroll == 0.0f);
    seen = uis_frame(&ui, &c);
    CHECK(uis_clipped_runs(seen.view.view) > 0);
    /* The lines out of sight are not drawn: far fewer vertices than 120 lines' words. */
    const RendererStats st = renderer_stats(&g_uis_r);
    CHECK(st.vertices < 6u * 25u * 30u && st.dropped == 0);
}

static void test_wheel(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .text = uis_long_text(120) };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    const float mid_x = UIS_X + UIS_W * 0.5f, mid_y = UIS_Y + UIS_H * 0.5f;
    UiInput in = uis_pointer(mid_x, mid_y, false, -1.0f);   /* one notch towards the person: down the text */
    seen = uis_tick(&ui, &c, &in);
    const UiPanelSlot *slot = &ui.panel_slot[0];
    const float asked = slot->scroll;
    CHECK(asked > 40.0f && slot->shown < asked);   /* asked for at once, eased towards */
    in = uis_pointer(mid_x, mid_y, false, 0.0f);
    for (int i = 0; i < 60; i++) seen = uis_tick(&ui, &c, &in);
    CHECK(slot->shown == asked && SDL_fabsf(seen.view.scroll - asked) < 0.01f);
    (void)uis_frame(&ui, &c);   /* writes nothing that lasts (checked inside) */
    in = uis_pointer(mid_x, mid_y, false, -500.0f);   /* far past the end: stops at it */
    seen = uis_tick(&ui, &c, &in);
    in.wheel = 0.0f;
    for (int i = 0; i < 90; i++) seen = uis_tick(&ui, &c, &in);
    CHECK(SDL_fabsf(seen.view.scroll - seen.view.range) < 0.01f);
    in = uis_pointer(mid_x, mid_y, false, 500.0f);   /* and back to the top */
    seen = uis_tick(&ui, &c, &in);
    in.wheel = 0.0f;
    for (int i = 0; i < 90; i++) seen = uis_tick(&ui, &c, &in);
    CHECK(seen.view.scroll == 0.0f);
    /* The wheel away from the panel scrolls nothing. */
    in = uis_pointer(1700.0f, 900.0f, false, -3.0f);
    (void)uis_tick(&ui, &c, &in);
    CHECK(slot->scroll == 0.0f);
}

static void test_scroll_to_and_pointer(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UisCase c = { .target = "ITEM 37" };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    CHECK(seen.view.range > 0.0f && !uis_inside(seen.view.view, seen.target));
    /* A click where ITEM 37 lies, out of sight below the panel, does nothing. */
    const float x = seen.target.x + 20.0f, y = seen.target.y + seen.target.h * 0.5f;
    UiInput in = uis_pointer(x, y, true, 0.0f);
    seen = uis_tick(&ui, &c, &in);
    in = uis_pointer(x, y, false, 0.0f);
    seen = uis_tick(&ui, &c, &in);
    CHECK(seen.clicks == 0 && ui.hot == 0u);
    c.scroll_to = "ITEM 37";
    seen = uis_tick(&ui, &c, &none);
    c.scroll_to = NULL;
    for (int i = 0; i < 60; i++) seen = uis_tick(&ui, &c, &none);
    seen = uis_frame(&ui, &c);
    CHECK(uis_inside(seen.view.view, seen.target));
}

static void test_keys(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .target = "ITEM 30" };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    for (int i = 0; i <= 30; i++) {   /* down, let go, 31 times: the focus walks to ITEM 30 */
        UiInput down = uis_none();
        down.nav_y = 1;
        (void)uis_tick(&ui, &c, &down);
        seen = uis_tick(&ui, &c, &none);
    }
    CHECK(ui.focus == ui_id(&ui, "ITEM 30"));
    for (int i = 0; i < 60; i++) seen = uis_tick(&ui, &c, &none);
    CHECK(uis_inside(seen.view.view, seen.target));
}

static void test_bar(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .text = uis_long_text(120) };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    /* Pressed on the bar's track near its foot: the thumb jumps there. */
    const float x = seen.view.box.x + seen.view.box.w - ui.style.padding * 0.5f;
    const float y = seen.view.view.y + seen.view.view.h - 2.0f;
    UiInput in = uis_pointer(x, y, true, 0.0f);
    seen = uis_tick(&ui, &c, &in);
    CHECK(ui.active == seen.view.bar);
    seen = uis_tick(&ui, &c, &in);
    CHECK(seen.view.scroll > seen.view.range * 0.9f);
    in = uis_pointer(x, seen.view.view.y, true, 0.0f);   /* dragged to the top */
    seen = uis_tick(&ui, &c, &in);
    seen = uis_tick(&ui, &c, &in);
    CHECK(seen.view.scroll < seen.view.range * 0.1f);
}

static void test_foot(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    const UisCase c = { .foot = true };
    const UiInput none = uis_none();
    UisSeen seen = uis_tick(&ui, &c, &none);
    seen = uis_tick(&ui, &c, &none);
    const UiRect foot = seen.foot;
    CHECK(seen.view.range > 0.0f);
    CHECK(foot.y + foot.h <= seen.view.box.y + seen.view.box.h + 0.01f && foot.y >= seen.view.view.y + seen.view.view.h);
    UiInput in = uis_pointer(UIS_X + 50.0f, UIS_Y + 150.0f, false, -4.0f);
    seen = uis_tick(&ui, &c, &in);
    for (int i = 0; i < 60; i++) seen = uis_tick(&ui, &c, &none);
    CHECK(seen.view.scroll > 0.0f && SDL_fabsf(seen.foot.y - foot.y) < 0.01f);   /* the rows moved; the foot did not */
}

/* ---- Words that fit, and the shadow ------------------------------------------------ */

static void test_wrap_fits(void)
{
    static const char TEXT[] = "The density is measured in kg/m^3/K-per-degree-of-something-long, and the words "
                               "that follow are wrapped at the panel's width so that no word runs past its edge.";
    const float width = 220.0f, size = 17.0f;
    SdfSpan lines[16];
    const int n = sdffont_wrap(SDFFONT_REGULAR, TEXT, size, width, SDFFONT_TABULAR, lines, 16);
    CHECK(n > 3 && n <= 16);
    bool broke_after_slash = false;
    for (int i = 0; i < n; i++) {
        char line[256];
        SDL_strlcpy(line, TEXT + lines[i].start, SDL_min((size_t)lines[i].length + 1u, sizeof line));
        CHECK(sdffont_text_width(SDFFONT_REGULAR, line, size, SDFFONT_TABULAR) <= width);
        const char last = line[SDL_strlen(line) - 1];
        if (last == '/' || last == '-') broke_after_slash = true;
    }
    CHECK(broke_after_slash);
}

static void test_shadow(void)
{
    Ui ui;
    ui_init(&ui, NULL);   /* the default look has a shadow */
    CHECK(ui.style.shadow > 0.0f && ui.style.panel_radius > 0.0f);
    const UisCase c = { .text = "A short paragraph." };
    renderer_begin_collect(&g_uis_r, g_uis_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uis_r, NULL, 0.0f);
    const UisSeen seen = uis_pieces(&ui, &c);
    ui_end(&ui);
    Vec2 lo, hi;
    Uint32 count = 0;
    (void)renderer_collected(&g_uis_r, &count);
    CHECK(renderer_vertex_bounds(&g_uis_r, 0, count, &lo, &hi));
    const UiRect b = seen.view.box;
    /* Past the panel on every side, more below than above, and not far. */
    CHECK(lo.x < b.x && hi.x > b.x + b.w && lo.y < b.y && hi.y > b.y + b.h);
    CHECK(hi.y - (b.y + b.h) > b.y - lo.y && hi.y - (b.y + b.h) < 30.0f);
}

int main(void)
{
    test_clips();
    test_fits();
    test_long_paragraph();
    test_wheel();
    test_scroll_to_and_pointer();
    test_keys();
    test_bar();
    test_foot();
    test_wrap_fits();
    test_shadow();
    return test_finish();
}
