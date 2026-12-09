/* =============================================================================
 * tests/test_ui.c: the interface's pieces (ui/ui.h), with no window and no GPU
 *
 * Drawing is read back from the renderer's COLLECTING mode
 * (render/renderer.h); interaction is driven by UiInput values made by
 * hand, one a tick. What is checked:
 *   - the batch can be patched (render/renderer_patch.h);
 *   - LAYOUT: a panel's background encloses its rows in the very pass it is
 *     first drawn, panels at all nine anchors stay inside the picture, the
 *     large HUD is bigger, a row splits into columns;
 *   - each ACTING piece from the pointer and from the keys; the focus
 *     walking down and up and wrapping; the parked pointer;
 *   - THE TICK AND THE FRAME: a click counts exactly once however many
 *     frames are drawn between ticks, and a frame's pass changes nothing;
 *   - the two ADAPTERS (a host's raw input, a game's actions);
 *   - a typical HUD's vertices stay under a written bound.
 *
 * The names start with uit_ (UIT_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "core/host.h"
#include "input/input.h"
#include "render/renderer.h"
#include "render/layer.h"
#include "render/renderer_patch.h"
#include "ui/ui.h"

/* Big things are static: a Renderer and a vertex array do not belong on the stack. */
static Renderer g_uit_r;
static Vertex   g_uit_batch[RENDERER_MAX_VERTICES];

/* The test's panel: its corner and width, and what the acting pieces change. */
static const float UIT_X = 100.0f, UIT_Y = 100.0f, UIT_W = 500.0f;
static const char *const UIT_ITEMS[3] = { "ORBIT", "MAP", "FIRST PERSON" };
typedef struct UitState {
    int   clicks;      /* how many ticks ui_button returned true */
    bool  assist;
    int   toggles;     /* ...ui_toggle did */
    float thrust;
    int   slides;
    int   crew;
    int   view;
    int   picks;
} UitState;

/* The interface under test: one panel with every acting piece, called from
 * both kinds of pass, as a host would. */
/* An interface in the neon look: the sums of these tests were written for
 * its sizes. (ui_init with NULL takes the holographic look: test_layout_more.) */
static void uit_init(Ui *ui)
{
    const UiStyle neon = ui_style_neon();
    ui_init(ui, &neon);
}

static void uit_hud(Ui *ui, UitState *s)
{
    ui_panel_begin_at(ui, vec2(UIT_X, UIT_Y), UIT_W, NULL);
    if (ui_button(ui, "GO")) s->clicks++;
    if (ui_toggle(ui, "ASSIST", &s->assist)) s->toggles++;
    if (ui_slider(ui, "THRUST", &s->thrust, 0.0f, 1.0f, 0.05f)) s->slides++;
    (void)ui_stepper(ui, "CREW", &s->crew, 1, 9);
    if (ui_list(ui, UIT_ITEMS, 3, &s->view)) s->picks++;
    ui_panel_end(ui);
}

/* One tick's pass with 'in', then 'frames' frame passes (drawn and thrown away). */
static void uit_tick(Ui *ui, UitState *s, const UiInput *in, int frames)
{
    ui_begin(ui, NULL, in, 1.0f / 60.0f);
    uit_hud(ui, s);
    ui_end(ui);
    for (int f = 0; f < frames; f++) {
        renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
        ui_begin(ui, &g_uit_r, NULL, 0.0f);
        uit_hud(ui, s);
        ui_end(ui);
    }
}

/* Where the test panel's rows are, from the neon style's numbers: the four
 * acting rows (0..3: a row each), then the list's three (4..6: a line each). */
static float uit_row_y(int row)
{
    const UiStyle st = ui_style_neon();
    const float act = st.text_body * 2.0f, line = st.text_body * 1.6f;
    float y = UIT_Y + st.padding;
    for (int i = 0; i < row; i++) y += (i < 4 ? act : line) + st.row_gap;
    return y + (row < 4 ? act : line) * 0.5f;   /* the row's middle */
}

/* A tick's input with the pointer at (x, y). */
static UiInput uit_pointer(float x, float y, bool pressed, bool held)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    in.pressed = pressed;
    in.held = held;
    return in;
}

/* A tick's input with only keys. */
static UiInput uit_keys(int nav_x, int nav_y, bool confirm)
{
    UiInput in;
    SDL_zero(in);
    in.nav_x = nav_x;
    in.nav_y = nav_y;
    in.confirm = confirm;
    return in;
}

static Uint32 uit_count(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_uit_r, &n);
    return n;
}

/* ---- The batch patched --------------------------------------------------------- */

static void test_patch(void)
{
    const Color red = { 1.0f, 0.0f, 0.0f, 1.0f }, blue = { 0.0f, 0.0f, 1.0f, 0.5f };
    renderer_begin_collect(&g_uit_r, g_uit_batch, 64);
    CHECK(renderer_mark(&g_uit_r) == 0);
    renderer_rect(&g_uit_r, vec2(10.0f, 10.0f), 4.0f, 4.0f, red);
    const Uint32 mark = renderer_mark(&g_uit_r);
    CHECK(mark == 6);
    renderer_rect(&g_uit_r, vec2(0.0f, 0.0f), 0.0f, 0.0f, red);   /* the placeholder */
    renderer_rect(&g_uit_r, vec2(50.0f, 50.0f), 2.0f, 2.0f, red);
    renderer_rewrite_rect(&g_uit_r, mark, vec2(100.0f, 200.0f), 40.0f, 20.0f, blue);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_uit_r, mark, 6, &lo, &hi));
    CHECK(lo.x == 80.0f && hi.x == 120.0f && lo.y == 190.0f && hi.y == 210.0f);
    CHECK(g_uit_batch[mark].b == 1.0f && g_uit_batch[mark].a == 0.5f && g_uit_batch[mark].r == 0.0f);
    CHECK(g_uit_batch[0].r == 1.0f && g_uit_batch[12].r == 1.0f);   /* its neighbours are as they were */
    CHECK(uit_count() == 18);                                      /* nothing added */

    renderer_shift(&g_uit_r, 12, vec2(5.0f, -3.0f));               /* the last rectangle only */
    CHECK(renderer_vertex_bounds(&g_uit_r, 12, 6, &lo, &hi) && lo.x == 54.0f && lo.y == 46.0f);
    CHECK(renderer_vertex_bounds(&g_uit_r, mark, 6, &lo, &hi) && lo.x == 80.0f);

    renderer_rewrite_rect(&g_uit_r, 13, vec2(0.0f, 0.0f), 1.0f, 1.0f, blue);   /* six from 13 would pass the end: refused */
    CHECK(g_uit_batch[17].r == 1.0f);
    renderer_shift(&g_uit_r, 99, vec2(1.0f, 1.0f));                            /* past the end: nothing */
    CHECK(uit_count() == 18);
}

/* ---- Layout ------------------------------------------------------------------- */

/* Three reading rows in a panel hung from 'anchor'. */
static void uit_readout(Ui *ui, HudAnchor anchor)
{
    ui_panel_begin(ui, anchor, 30.0f, 30.0f, 420.0f, "READOUT");
    ui_value(ui, "SPEED", "212 M/S");
    ui_bar(ui, "FUEL", 0.15f, 0.2f);
    ui_label(ui, "A ROW OF WORDS");
    ui_panel_end(ui);
}

/* How many vertices the panel's background is: the batch's first shape, a
 * round rectangle (a style with a panel_radius) or a plain one. */
static Uint32 uit_back(void)
{
    return renderer_run_kind(&g_uit_r, 0) == RENDER_KIND_CORNER ? (Uint32)RENDERER_ROUND_RECT_VERTICES : 6u;
}

/* True when the first rectangle of the batch (the panel's background)
 * holds every other vertex, and all of it is inside the picture. */
static bool uit_encloses(void)
{
    Vec2 lo, hi;
    const Uint32 n = uit_count();
    if (n <= 30 || !renderer_vertex_bounds(&g_uit_r, 0, uit_back(), &lo, &hi)) return false;
    const float e = 0.01f;
    if (lo.x < -e || lo.y < -e || hi.x > (float)GAME_WIDTH + e || hi.y > (float)GAME_HEIGHT + e) return false;
    for (Uint32 i = uit_back(); i < n; i++) {
        const Vertex *v = &g_uit_batch[i];
        if (v->x < lo.x - e || v->x > hi.x + e || v->y < lo.y - e || v->y > hi.y + e) return false;
    }
    return hi.y - lo.y > 60.0f;   /* and it is a panel, not the empty placeholder */
}

static void test_layout(void)
{
    UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    styles[1].shadow = 0.0f;   /* the soft shadow reaches past the panel on purpose: this is about the panel */
    for (int k = 0; k < 2; k++) {
        for (int a = 0; a < HUD_ANCHOR_COUNT; a++) {
            Ui ui;
            ui_init(&ui, &styles[k]);
            /* The FIRST pass ever: no height is remembered, and the panel
             * must still be whole and in its place. */
            renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
            ui_begin(&ui, &g_uit_r, NULL, 0.0f);
            uit_readout(&ui, (HudAnchor)a);
            ui_end(&ui);
            CHECK(uit_encloses());
            CHECK(ui.panels == 1 && ui.pieces == 4 && ui.acting_pieces == 0);   /* the title is a piece */
            Vec2 lo, hi, lo2, hi2;
            CHECK(renderer_vertex_bounds(&g_uit_r, 0, uit_back(), &lo, &hi));
            if (hud_row((HudAnchor)a) == 2) CHECK(SDL_fabsf(hi.y - ((float)GAME_HEIGHT - 30.0f)) < 0.01f);
            if (hud_row((HudAnchor)a) == 0) CHECK(SDL_fabsf(lo.y - 30.0f) < 0.01f);
            if (hud_column((HudAnchor)a) == 2) CHECK(SDL_fabsf(hi.x - ((float)GAME_WIDTH - 30.0f)) < 0.01f);
            if (hud_column((HudAnchor)a) == 1) CHECK(SDL_fabsf((lo.x + hi.x) * 0.5f - (float)GAME_WIDTH * 0.5f) < 0.01f);
            /* The second pass, with the height remembered, draws the same picture. */
            const Uint32 first_count = uit_count();
            renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
            ui_begin(&ui, &g_uit_r, NULL, 0.0f);
            uit_readout(&ui, (HudAnchor)a);
            ui_end(&ui);
            CHECK(uit_encloses() && uit_count() == first_count);
            CHECK(renderer_vertex_bounds(&g_uit_r, 0, uit_back(), &lo2, &hi2));
            CHECK(SDL_fabsf(lo.y - lo2.y) < 0.01f && SDL_fabsf(hi.y - hi2.y) < 0.01f);
        }
    }
}

/* The large HUD, a panel too wide for the picture, columns, and pieces with no panel. */
static void test_layout_more(void)
{
    Ui ui;
    Vec2 lo, hi, big_lo, big_hi;
    ui_init(&ui, NULL);   /* no style named: the engine's default, the holographic look */
    const UiStyle holo = ui_style_holo();
    CHECK(same_bytes(&ui.style, &holo, sizeof holo) && ui.style.face == UI_FACE_REAL && !ui.style.in_scene);
    uit_init(&ui);
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    uit_readout(&ui, HUD_TOP_LEFT);
    ui_end(&ui);
    CHECK(renderer_vertex_bounds(&g_uit_r, 0, uit_back(), &lo, &hi));

    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    g_uit_r.style.hud_large = true;   /* Settings > Accessibility > HUD SIZE: LARGE */
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    uit_readout(&ui, HUD_TOP_LEFT);
    ui_end(&ui);
    CHECK(uit_encloses());
    CHECK(renderer_vertex_bounds(&g_uit_r, 0, uit_back(), &big_lo, &big_hi));
    CHECK(SDL_fabsf((big_hi.x - big_lo.x) - (hi.x - lo.x) * 1.25f) < 0.01f);
    CHECK(SDL_fabsf((big_hi.y - big_lo.y) - (hi.y - lo.y) * 1.25f) < 0.01f);
    CHECK(ui.large);   /* the pass took it from the renderer */

    /* Wider than the picture and hung outside it: kept in. */
    uit_init(&ui);
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    ui_panel_begin_at(&ui, vec2(1800.0f, 1070.0f), 400.0f, NULL);
    ui_label(&ui, "NEAR THE CORNER");
    ui_panel_end(&ui);
    ui_end(&ui);
    CHECK(uit_encloses());

    /* Three prompts in one row: three boxes side by side at one height. */
    uit_init(&ui);
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    ui_panel_begin(&ui, HUD_BOTTOM_CENTRE, 0.0f, 20.0f, 900.0f, NULL);
    ui_row(&ui, 3);
    const Uint32 first = renderer_mark(&g_uit_r);
    ui_prompt(&ui, "W", "AHEAD");
    const Uint32 second = renderer_mark(&g_uit_r);
    ui_prompt(&ui, "S", "BACK");
    const Uint32 third = renderer_mark(&g_uit_r);
    ui_prompt(&ui, "ESC", "QUIT");
    const float after_row = ui.panel.cursor;
    ui_label(&ui, "BELOW");
    ui_panel_end(&ui);
    ui_end(&ui);
    Vec2 a_lo, a_hi, b_lo, b_hi, c_lo, c_hi;
    CHECK(renderer_vertex_bounds(&g_uit_r, first, 6, &a_lo, &a_hi));    /* each prompt's key box is its first rectangle */
    CHECK(renderer_vertex_bounds(&g_uit_r, second, 6, &b_lo, &b_hi));
    CHECK(renderer_vertex_bounds(&g_uit_r, third, 6, &c_lo, &c_hi));
    CHECK(a_lo.y == b_lo.y && b_lo.y == c_lo.y && a_lo.x < b_lo.x && b_lo.x < c_lo.x);
    CHECK(SDL_fabsf((b_lo.x - a_lo.x) - (c_lo.x - b_lo.x)) < 0.01f);    /* equal columns */
    CHECK(after_row > 0.0f && uit_encloses());

    /* No panel open: a piece does nothing; free text needs none. */
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, NULL, 0.0f);
    ui_label(&ui, "NOWHERE");
    CHECK(!ui_button(&ui, "NOWHERE"));
    CHECK(uit_count() == 0);
    ui_text_at(&ui, HUD_BOTTOM_RIGHT, 30.0f, 30.0f, "FRAME 16.6 MS", UI_ROLE_TEXT);
    ui_end(&ui);
    CHECK(uit_count() > 0 && renderer_vertex_bounds(&g_uit_r, 0, uit_count(), &lo, &hi));
    CHECK(hi.x <= (float)GAME_WIDTH - 29.0f && hi.y <= (float)GAME_HEIGHT - 20.0f && lo.x > 1500.0f && lo.y > 1000.0f);
}

/* ---- The pointer -------------------------------------------------------------- */

static void test_pointer(void)
{
    Ui ui;
    UitState s = { .crew = 3, .thrust = 0.5f };
    uit_init(&ui);
    const float mid = UIT_X + UIT_W * 0.5f;

    /* A click: down on the button, up on it. Exactly one. */
    UiInput in = uit_pointer(mid, uit_row_y(0), true, true);
    uit_tick(&ui, &s, &in, 1);
    CHECK(s.clicks == 0 && ui.active == ui_id(&ui, "GO") && ui.hot == ui.active && ui_wants_pointer(&ui));
    in = uit_pointer(mid, uit_row_y(0), false, false);
    uit_tick(&ui, &s, &in, 1);
    CHECK(s.clicks == 1 && ui.active == 0);
    uit_tick(&ui, &s, &in, 1);
    CHECK(s.clicks == 1);

    /* Down on the button, up somewhere else: none. */
    in = uit_pointer(mid, uit_row_y(0), true, true);
    uit_tick(&ui, &s, &in, 0);
    in = uit_pointer(mid, 900.0f, false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.clicks == 1 && ui.active == 0 && !ui_wants_pointer(&ui));

    /* The toggle, by a click. */
    in = uit_pointer(mid, uit_row_y(1), true, true);
    uit_tick(&ui, &s, &in, 0);
    in = uit_pointer(mid, uit_row_y(1), false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.assist && s.toggles == 1);

    /* The slider: its track is the row's 45% .. 80% (ui_act.c). Down at a
     * quarter of it, dragged to three quarters, let go off the panel. */
    const UiStyle st = ui_style_neon();
    const float inner = UIT_W - 2.0f * st.padding, track_x = UIT_X + st.padding + inner * 0.45f, track_w = inner * 0.35f;
    in = uit_pointer(track_x + track_w * 0.25f, uit_row_y(2), true, true);
    uit_tick(&ui, &s, &in, 0);
    CHECK(SDL_fabsf(s.thrust - 0.25f) < 0.001f && s.slides == 1);
    in = uit_pointer(track_x + track_w * 0.76f, uit_row_y(2), false, true);
    uit_tick(&ui, &s, &in, 0);
    CHECK(SDL_fabsf(s.thrust - 0.75f) < 0.001f);                    /* 0.76 snapped to the step of 0.05 */
    in = uit_pointer(track_x + track_w * 2.0f, 20.0f, false, true);  /* still held, far outside: the end of the track */
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.thrust == 1.0f && ui_wants_pointer(&ui));               /* off the panel, but a piece is held */
    in = uit_pointer(track_x, 20.0f, false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.thrust == 1.0f && ui.active == 0);
    /* A press on its label does not move it; the wheel over it does. */
    in = uit_pointer(UIT_X + st.padding + 20.0f, uit_row_y(2), true, true);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.thrust == 1.0f);
    in = uit_pointer(UIT_X + st.padding + 20.0f, uit_row_y(2), false, false);
    in.wheel = -2.0f;
    uit_tick(&ui, &s, &in, 0);
    CHECK(SDL_fabsf(s.thrust - 0.9f) < 0.001f);

    /* The stepper's arrows: squares at the row's 55% and at its right end. */
    const float row_h = st.text_body * 2.0f;
    const float less_x = UIT_X + st.padding + inner * 0.55f + row_h * 0.5f, more_x = UIT_X + st.padding + inner - row_h * 0.5f;
    in = uit_pointer(more_x, uit_row_y(3), true, true);
    uit_tick(&ui, &s, &in, 0);
    in = uit_pointer(more_x, uit_row_y(3), false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.crew == 4);
    for (int i = 0; i < 2; i++) {
        in = uit_pointer(less_x, uit_row_y(3), true, true);
        uit_tick(&ui, &s, &in, 0);
        in = uit_pointer(less_x, uit_row_y(3), false, false);
        uit_tick(&ui, &s, &in, 0);
    }
    CHECK(s.crew == 2);

    /* The list: a click on its third row. */
    in = uit_pointer(mid, uit_row_y(6), true, true);
    uit_tick(&ui, &s, &in, 0);
    in = uit_pointer(mid, uit_row_y(6), false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.view == 2 && s.picks == 1);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.picks == 1);
}

/* ---- The keys ----------------------------------------------------------------- */

/* One push of a direction or confirm: a tick with it, then a tick with nothing. */
static void uit_push(Ui *ui, UitState *s, int nav_x, int nav_y, bool confirm)
{
    UiInput in = uit_keys(nav_x, nav_y, confirm);
    uit_tick(ui, s, &in, 0);
    in = uit_keys(0, 0, false);
    uit_tick(ui, s, &in, 0);
}

static void test_keys(void)
{
    Ui ui;
    UitState s = { .crew = 3, .thrust = 0.5f };
    uit_init(&ui);
    CHECK(ui.focus == 0);
    uit_push(&ui, &s, 0, 1, false);                     /* down with no focus: the first piece */
    CHECK(ui.focus == ui_id(&ui, "GO") && s.clicks == 0);
    uit_push(&ui, &s, 0, 0, true);
    CHECK(s.clicks == 1);
    uit_push(&ui, &s, 0, 1, false);
    CHECK(ui.focus == ui_id(&ui, "ASSIST"));
    uit_push(&ui, &s, 0, 0, true);
    CHECK(s.assist && s.toggles == 1 && s.clicks == 1);
    uit_push(&ui, &s, -1, 0, false);                    /* left: off */
    CHECK(!s.assist && s.toggles == 2);
    uit_push(&ui, &s, 0, 1, false);
    CHECK(ui.focus == ui_id(&ui, "THRUST"));
    uit_push(&ui, &s, 1, 0, false);
    CHECK(SDL_fabsf(s.thrust - 0.55f) < 0.001f);

    /* Held: one step at once, none until the delay, then one an interval. */
    UiInput in = uit_keys(1, 0, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(SDL_fabsf(s.thrust - 0.6f) < 0.001f);
    for (int t = 0; t < 18; t++) uit_tick(&ui, &s, &in, 0);   /* 0.3 s: under UI_REPEAT_DELAY */
    CHECK(SDL_fabsf(s.thrust - 0.6f) < 0.001f);
    for (int t = 0; t < 18; t++) uit_tick(&ui, &s, &in, 0);   /* to 0.6 s: repeats at 0.35, 0.44, 0.53 */
    CHECK(SDL_fabsf(s.thrust - 0.75f) < 0.001f);
    in = uit_keys(0, 0, false);
    uit_tick(&ui, &s, &in, 0);

    uit_push(&ui, &s, 0, 1, false);
    CHECK(ui.focus == ui_id(&ui, "CREW"));
    uit_push(&ui, &s, 1, 0, false);
    uit_push(&ui, &s, 0, 0, true);                      /* confirm: one more */
    CHECK(s.crew == 5);
    in = uit_keys(0, 0, false);
    in.adjust = -1;                                     /* the adjust keys do what left / right do */
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.crew == 4);
    in = uit_keys(0, 0, false);
    uit_tick(&ui, &s, &in, 0);

    /* Through the list's three rows; confirm chooses; then down wraps to the first piece. */
    uit_push(&ui, &s, 0, 1, false);
    uit_push(&ui, &s, 0, 1, false);
    CHECK(s.view == 0 && s.picks == 0);                 /* walking does not choose */
    uit_push(&ui, &s, 0, 0, true);
    CHECK(s.view == 1 && s.picks == 1);
    uit_push(&ui, &s, 0, 1, false);
    const Uint32 last = ui.focus;
    uit_push(&ui, &s, 0, 1, false);
    CHECK(ui.focus == ui_id(&ui, "GO") && last != ui.focus && s.clicks == 1);
    uit_push(&ui, &s, 0, -1, false);                    /* up from the first: the last */
    CHECK(ui.focus == last);
    uit_push(&ui, &s, 0, -1, false);
    uit_push(&ui, &s, 0, -1, false);
    uit_push(&ui, &s, 0, -1, false);
    CHECK(ui.focus == ui_id(&ui, "CREW"));

    /* A direction and confirm on one tick: the piece that takes the focus is not also pressed. */
    in = uit_keys(0, -1, true);
    uit_tick(&ui, &s, &in, 0);
    CHECK(ui.focus == ui_id(&ui, "THRUST") && s.crew == 4);

    /* Ids: a salt tells two pieces with one label apart, and 0 is never an id. */
    const Uint32 plain = ui_id(&ui, "GO");
    ui_set_salt(&ui, 7);
    CHECK(ui_id(&ui, "GO") != plain && ui_id(&ui, "GO") != 0 && ui_id(&ui, "") != 0 && ui_id(&ui, NULL) != 0);
    ui_set_salt(&ui, 0);
    CHECK(ui_id(&ui, "GO") == plain);
    ui_set_focus(&ui, "ASSIST");
    CHECK(ui.focus == ui_id(&ui, "ASSIST"));
}

/* ---- The parked pointer ------------------------------------------------------- */

static void test_parked(void)
{
    Ui ui;
    UitState s = { .crew = 3 };
    uit_init(&ui);
    const float mid = UIT_X + UIT_W * 0.5f;

    /* The pointer lies on the toggle as the interface opens: it takes nothing. */
    UiInput in = uit_pointer(mid, uit_row_y(1), false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(ui.focus == 0 && ui.hot == 0 && ui.parked);
    CHECK(ui_wants_pointer(&ui));                       /* but it IS over the panel */

    /* A key gives the focus to the first piece; a nudge of the pointer does not take it. */
    in.nav_y = 1;
    uit_tick(&ui, &s, &in, 0);
    in.nav_y = 0;
    CHECK(ui.focus == ui_id(&ui, "GO"));
    in.pointer_x += 10.0f;
    uit_tick(&ui, &s, &in, 0);
    in.pointer_x += 10.0f;                              /* 20 in all: under UI_POINTER_WAKE */
    uit_tick(&ui, &s, &in, 0);
    CHECK(ui.focus == ui_id(&ui, "GO") && ui.hot == 0 && ui.parked);

    /* Moved well away: it points again, and the piece under it takes the focus. */
    in.pointer_x += 10.0f;
    uit_tick(&ui, &s, &in, 0);
    CHECK(!ui.parked && ui.focus == ui_id(&ui, "ASSIST") && ui.hot == ui.focus);

    /* A pointer left LYING on a piece does not fight the keys. */
    in.nav_y = 1;
    uit_tick(&ui, &s, &in, 0);
    in.nav_y = 0;
    uit_tick(&ui, &s, &in, 0);
    uit_tick(&ui, &s, &in, 0);
    CHECK(ui.focus == ui_id(&ui, "THRUST") && ui.parked);

    /* A click always counts, parked or not. */
    in = uit_pointer(mid, uit_row_y(0), true, true);
    uit_tick(&ui, &s, &in, 0);
    in = uit_pointer(mid, uit_row_y(0), false, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(s.clicks == 1 && !ui.parked && ui.focus == ui_id(&ui, "GO"));

    /* No pointer at all: nothing hot, nothing wanted. */
    in = uit_keys(0, 0, false);
    uit_tick(&ui, &s, &in, 0);
    CHECK(ui.hot == 0 && !ui_wants_pointer(&ui));
}

/* ---- The tick and the frame --------------------------------------------------- */

/* Ten clicks and ten confirms, with 'frames' frames drawn after every tick:
 * how many the button counted. */
static int uit_clicks_with_frames(int frames)
{
    Ui ui;
    UitState s = { .crew = 3 };
    uit_init(&ui);
    const float mid = UIT_X + UIT_W * 0.5f;
    for (int i = 0; i < 10; i++) {
        /* A quick tap as a host reports it: down and held for one tick, then up. */
        UiInput in = uit_pointer(mid, uit_row_y(0), true, true);
        uit_tick(&ui, &s, &in, frames);
        in = uit_pointer(mid, uit_row_y(0), false, false);
        uit_tick(&ui, &s, &in, frames);
        in = uit_keys(0, 0, true);                      /* the click left the focus on the button */
        uit_tick(&ui, &s, &in, frames);
        in = uit_keys(0, 0, false);
        uit_tick(&ui, &s, &in, frames);
    }
    return s.clicks;
}

static void test_tick_and_frame(void)
{
    CHECK(uit_clicks_with_frames(0) == 20);   /* no frame drawn at all (a hidden window): none lost */
    CHECK(uit_clicks_with_frames(1) == 20);
    CHECK(uit_clicks_with_frames(4) == 20);   /* 240 frames a second over 60 ticks: none counted twice */

    /* A frame's pass acts on nothing and leaves what a tick goes by alone,
     * even drawn in the middle of a click. */
    Ui ui;
    UitState s = { .crew = 3, .thrust = 0.5f };
    uit_init(&ui);
    UiInput in = uit_pointer(UIT_X + UIT_W * 0.5f, uit_row_y(0), true, true);
    uit_tick(&ui, &s, &in, 0);
    const Ui before = ui;
    const UitState state = s;
    for (int f = 0; f < 3; f++) {
        renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uit_r, NULL, 0.0f);
        uit_hud(&ui, &s);
        CHECK(!ui_button(&ui, "GO"));   /* (no panel is open here: and a frame's pass never says true) */
        ui_end(&ui);
        CHECK(uit_count() > 0);
    }
    CHECK(same_bytes(&state, &s, sizeof s));
    CHECK(ui.hot == before.hot && ui.active == before.active && ui.focus == before.focus && ui.time == before.time);
    CHECK(ui.parked == before.parked && ui.was_held == before.was_held && ui.held_dir == before.held_dir);
    CHECK(ui.wants_pointer == before.wants_pointer && ui.r == NULL);
    CHECK(ui.acting_pieces == 7);       /* button, toggle, slider, stepper, three list rows */

    /* Acting and drawing in ONE pass (a tool that draws once a tick). */
    in = uit_pointer(UIT_X + UIT_W * 0.5f, uit_row_y(0), false, false);
    renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uit_r, &in, 1.0f / 60.0f);
    uit_hud(&ui, &s);
    ui_end(&ui);
    CHECK(s.clicks == 1 && uit_count() > 0);

    /* Two runs of the same input leave the same bytes (a Ui inside a world
     * that is compared byte for byte: the labs' test does). A third run
     * with frames drawn between the ticks differs only in what belongs to
     * one pass: everything that lasts (the fields before 'in') is the same. */
    static Ui a, b, c;
    UitState sa = { .crew = 3 }, sb = { .crew = 3 }, sc = { .crew = 3 };
    const UiStyle clean = ui_style_clean();
    ui_init(&a, &clean);
    ui_init(&b, &clean);
    ui_init(&c, &clean);
    for (int t = 0; t < 120; t++) {
        UiInput step = uit_pointer(UIT_X + 200.0f + (float)t * 2.0f, UIT_Y + (float)(t * 3), t % 9 == 0, t % 9 < 2);
        step.nav_y = (t / 20) % 2;
        step.confirm = t % 17 == 0;
        uit_tick(&a, &sa, &step, 0);
        uit_tick(&b, &sb, &step, 0);
        uit_tick(&c, &sc, &step, t % 3);
    }
    CHECK(same_bytes(&a, &b, sizeof a) && same_bytes(&sa, &sb, sizeof sa));
    CHECK(same_bytes(&a, &c, offsetof(Ui, in)) && same_bytes(&sa, &sc, sizeof sa));
    CHECK(sa.clicks + sa.toggles + sa.slides + sa.picks > 0);   /* and the run did things */
}

/* ---- The adapters ------------------------------------------------------------- */

static void uit_key(HostInput *in, SDL_Scancode key, bool down)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = key;
    host_input_event(in, &e);
}

static void test_from_host(void)
{
    static HostInput in;
    UiInput ui;
    SDL_zero(in);
    uit_key(&in, SDL_SCANCODE_DOWN, true);
    uit_key(&in, SDL_SCANCODE_RETURN, true);
    uit_key(&in, SDL_SCANCODE_W, true);
    SDL_Event click;
    SDL_zero(click);
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_LEFT;
    host_input_event(&in, &click);
    host_input_tick(&in);
    in.mouse_x = 400.0f;   /* host_run puts the pointer in logical units */
    in.mouse_y = 300.0f;
    in.wheel = 1.0f;
    ui_input_from_host(&ui, &in, false);
    CHECK(ui.nav_y == 1 && ui.nav_x == 0 && ui.confirm && !ui.back && ui.adjust == 0);   /* W is not a direction here */
    CHECK(ui.pointer_valid && ui.pointer_x == 400.0f && ui.pointer_y == 300.0f && ui.pressed && ui.held && ui.wheel == 1.0f);
    ui_input_from_host(&ui, &in, true);
    CHECK(ui.nav_y == 0);   /* W (up) and the down arrow together: neither */

    uit_key(&in, SDL_SCANCODE_DOWN, false);
    uit_key(&in, SDL_SCANCODE_W, false);
    uit_key(&in, SDL_SCANCODE_RETURN, false);
    uit_key(&in, SDL_SCANCODE_A, true);
    uit_key(&in, SDL_SCANCODE_ESCAPE, true);
    uit_key(&in, SDL_SCANCODE_EQUALS, true);
    click.type = SDL_EVENT_MOUSE_BUTTON_UP;
    host_input_event(&in, &click);
    host_input_tick(&in);
    in.mouse_x = -5.0f;    /* over the black bar beside the picture */
    ui_input_from_host(&ui, &in, true);
    CHECK(ui.nav_x == -1 && ui.nav_y == 0 && !ui.confirm && ui.back && ui.adjust == 1);
    CHECK(!ui.pointer_valid && !ui.pressed && !ui.held);
    ui_input_from_host(&ui, &in, false);
    CHECK(ui.nav_x == 0);
}

static void test_from_actions(void)
{
    static Input in;   /* static: zeroed, and an Input is not small */
    UiInput ui;
    ui_input_from_actions(&ui, &in);
    CHECK(!ui.pointer_valid && !ui.pressed && !ui.confirm && !ui.back && ui.nav_x == 0 && ui.nav_y == 0);

    in.menu_y = 1.0f;
    in.menu_x = -1.0f;
    in.pressed[ACTION_CONFIRM] = true;
    in.pressed[ACTION_BACK] = true;
    in.mouse_seen = true;
    in.mouse_x = 640.0f;
    in.mouse_y = 360.0f;
    in.mouse_down[INPUT_MOUSE_LEFT] = true;   /* as a bot sets it: no 'pressed' edge given */
    in.wheel = -1.0f;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.nav_y == 1 && ui.nav_x == -1 && ui.confirm && ui.back && ui.adjust == 0);
    CHECK(ui.pointer_valid && ui.pointer_x == 640.0f && ui.pointer_y == 360.0f && ui.pressed && ui.held && !ui.released);
    CHECK(ui.wheel == -1.0f);

    SDL_zero(in);
    in.mouse_seen = true;
    in.mouse_was_down[INPUT_MOUSE_LEFT] = true;
    in.menu_y = 0.2f;                          /* a stick barely pushed: under the threshold */
    ui_input_from_actions(&ui, &in);
    CHECK(ui.released && !ui.held && !ui.pressed && ui.nav_y == 0);
}

/* ---- The vertex budget -------------------------------------------------------- */

/* A typical HUD over a world: a readout of six values and a bar, a keys
 * panel of eight prompts, a line of free text. */
static void uit_typical(Ui *ui)
{
    ui_panel_begin(ui, HUD_TOP_LEFT, 30.0f, 30.0f, 440.0f, "STATION KEEPING");
    ui_value(ui, "ALTITUDE", "412.6 KM");
    ui_value(ui, "SPEED", "7.66 KM/S");
    ui_value(ui, "PERIOD", "92 MIN 41 S");
    ui_value(ui, "APOAPSIS", "418.2 KM");
    ui_value(ui, "PERIAPSIS", "407.9 KM");
    ui_value(ui, "INCLINATION", "51.6 DEG");
    ui_bar(ui, "FUEL", 0.62f, 0.2f);
    ui_panel_end(ui);
    ui_panel_begin(ui, HUD_BOTTOM_CENTRE, 0.0f, 24.0f, 1200.0f, NULL);
    static const char *const KEYS[8][2] = {
        { "W S", "THRUST" }, { "A D", "YAW" }, { "Q E", "ROLL" }, { "SPACE", "BRAKE" },
        { "TAB", "NEXT VIEW" }, { "M", "MAP" }, { "F", "FULL SCREEN" }, { "ESC", "PAUSE" },
    };
    for (int i = 0; i < 8; i++) {
        if (i % 4 == 0) ui_row(ui, 4);
        ui_prompt(ui, KEYS[i][0], KEYS[i][1]);
    }
    ui_panel_end(ui);
    ui_text_at(ui, HUD_TOP_RIGHT, 30.0f, 30.0f, "FRAME 16.6 MS", UI_ROLE_TEXT);
}

/* THE BOUND: a typical HUD in the vector faces is under 7000 vertices,
 * about a tenth of the batch (RENDERER_MAX_VERTICES, 65536). Measured
 * 2026-12-02: 4494 in the neon style (the display face) and 5748 in the
 * clean style, which is drawn in the vector reading face until the real
 * font is joined (a glyph is then one quad, 6 vertices, and this bound
 * comes down with it). Nearly all of it is words: every stroke of a vector
 * glyph is 6 vertices; the panels, bars and key boxes are a few hundred. */
enum { UIT_TYPICAL_MAX = 7000 };

static void test_vertex_bound(void)
{
    const UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    for (int k = 0; k < 2; k++) {
        Ui ui;
        ui_init(&ui, &styles[k]);
        renderer_begin_collect(&g_uit_r, g_uit_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uit_r, NULL, 0.0f);
        uit_typical(&ui);
        ui_end(&ui);
        const RendererStats stats = renderer_stats(&g_uit_r);
        CHECK(stats.vertices > 0 && stats.vertices <= UIT_TYPICAL_MAX && stats.dropped == 0);
        /* The vector words share the flat shapes' texture: one draw call.
         * The real font's words are runs of their own between the boxes. */
        if (styles[k].face == UI_FACE_VECTOR_DISPLAY) CHECK(stats.runs == 1);
        else CHECK(stats.runs <= 64);
        if (SDL_getenv("UIT_PRINT") != NULL) printf("typical HUD, style %d: %u runs\n", k, (unsigned)stats.runs);
        if (stats.vertices > UIT_TYPICAL_MAX) fprintf(stderr, "  style %d: %u vertices\n", k, (unsigned)stats.vertices);
        if (SDL_getenv("UIT_PRINT") != NULL) printf("typical HUD, style %d: %u vertices\n", k, (unsigned)stats.vertices);

        /* A full batch drops shapes and nothing worse: a panel whose
         * placeholders did not fit is simply not patched. */
        ui_init(&ui, &styles[k]);
        renderer_begin_collect(&g_uit_r, g_uit_batch, 20);
        ui_begin(&ui, &g_uit_r, NULL, 0.0f);
        uit_typical(&ui);
        ui_end(&ui);
        CHECK(renderer_stats(&g_uit_r).vertices <= 20 && renderer_stats(&g_uit_r).dropped > 0);
    }
}

int main(void)
{
    test_patch();
    test_layout();
    test_layout_more();
    test_pointer();
    test_keys();
    test_parked();
    test_tick_and_frame();
    test_from_host();
    test_from_actions();
    test_vertex_bound();
    return test_finish();
}
