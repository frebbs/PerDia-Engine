/* =============================================================================
 * tests/test_ui_live.c: the interface's pieces, second part (ui/ui.h,
 * ui/ui_keys.h), with no window and no GPU
 *
 * tests/test_ui.c checks the pieces as they were first made; this file
 * checks what a game's HUD asked of them next. Drawing is read back from
 * the renderer's COLLECTING mode; input is UiInput values made by hand.
 *   - SHOWN BUT NOT LIVE (ui_set_enabled): nothing acts, nothing is hot or
 *     marked, the focus comes back, the rows keep their places;
 *   - ui_choice from the keys and the pointer, and a long list fitted;
 *   - a FRAME'S PASS never writes through a piece's pointer, and a tick's
 *     only when the person changed the value;
 *   - a panel's height is kept by its ID: a panel that comes and goes does
 *     not move a later panel's boxes;
 *   - colours by ROLE (ui_note, ui_text_at); the round vector face;
 *   - an action's keys by NAME from the bindings (input_action_keys,
 *     UiKeyNames, ui_prompt_action);
 *   - pins that crowd: labels moved clear of earlier ones and of panels.
 *
 * The names start with uil_ (UIL_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render/uiview.h"
#include "ui/ui.h"
#include "ui/ui_keys.h"

/* Big things are static: a Renderer and a vertex array do not belong on the stack. */
static Renderer g_uil_r;
static Vertex   g_uil_batch[RENDERER_MAX_VERTICES];

static const float UIL_X = 100.0f, UIL_Y = 100.0f, UIL_W = 500.0f;
static const float UIL_DT = 1.0f / 60.0f;
static const char *const UIL_VIEWS[3] = { "ORBIT", "MAP", "FIRST PERSON" };

/* Colours no style has, so a vertex of one can be told from every other. */
static const Color UIL_FOCUS = { 0.125f, 0.5f, 0.75f, 1.0f };
static const Color UIL_BACK  = { 0.0625f, 0.25f, 0.375f, 1.0f };

/* What the test panel's pieces show and change. */
typedef struct UilState {
    bool  assist;
    float thrust;
    int   crew;
    int   view;
    int   clicks, changes;
} UilState;

/* A panel with one of each acting piece that keeps its row when not live. */
static void uil_hud(Ui *ui, UilState *s)
{
    ui_panel_begin_at(ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
    if (ui_button(ui, "GO")) s->clicks++;
    if (ui_toggle(ui, "ASSIST", &s->assist)) s->changes++;
    if (ui_slider(ui, "THRUST", &s->thrust, 0.0f, 1.0f, 0.05f)) s->changes++;
    if (ui_stepper(ui, "CREW", &s->crew, 1, 9)) s->changes++;
    if (ui_choice(ui, "VIEW", UIL_VIEWS, 3, &s->view)) s->changes++;
    ui_panel_end(ui);
}

/* Where row 'row' of that panel is, down its middle (the neon style's numbers). */
static float uil_row_y(const UiStyle *st, int row)
{
    const float act = st->text_body * 2.0f;
    return UIL_Y + st->padding + (float)row * (act + st->row_gap) + act * 0.5f;
}

static UiInput uil_pointer(float x, float y, bool pressed, bool held)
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

static UiInput uil_keys(int nav_x, int nav_y, bool confirm)
{
    UiInput in;
    SDL_zero(in);
    in.nav_x = nav_x;
    in.nav_y = nav_y;
    in.confirm = confirm;
    return in;
}

/* A tick's pass of the test panel. */
static void uil_tick(Ui *ui, UilState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, UIL_DT);
    uil_hud(ui, s);
    ui_end(ui);
}

/* A whole click at (x, y): down in one tick, up in the next. */
static void uil_click(Ui *ui, UilState *s, float x, float y)
{
    UiInput in = uil_pointer(x, y, true, true);
    uil_tick(ui, s, &in);
    in = uil_pointer(x, y, false, false);
    uil_tick(ui, s, &in);
}

/* Starts a collected frame whose focus mark holds still (so its colour is the style's own). */
static void uil_frame_begin(Ui *ui)
{
    renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
    g_uil_r.style.reduce_flashing = true;
    ui_begin(ui, &g_uil_r, NULL, 0.0f);
}

/* How many collected vertices have exactly this colour's red, green and blue. */
static int uil_colored(Color c)
{
    Uint32 count = 0;
    const Vertex *v = renderer_collected(&g_uil_r, &count);
    int n = 0;
    for (Uint32 i = 0; v != NULL && i < count; i++) {
        if (v[i].r == c.r && v[i].g == c.g && v[i].b == c.b) n++;
    }
    return n;
}

/* The bounds of everything collected. */
static bool uil_bounds(Vec2 *lo, Vec2 *hi)
{
    Uint32 count = 0;
    (void)renderer_collected(&g_uil_r, &count);
    return count > 0 && renderer_vertex_bounds(&g_uil_r, 0, count, lo, hi);
}

static bool uil_same(const void *a, const void *b, size_t size)
{
    return SDL_memcmp(a, b, size) == 0;
}

/* The clean style with a focus and a background colour of the test's own. */
static UiStyle uil_style(void)
{
    UiStyle st = ui_style_clean();
    st.focus = UIL_FOCUS;
    st.bar_back = UIL_BACK;
    st.shadow = 0.0f;   /* the soft shadow reaches past the panel on purpose */
    return st;
}

/* ---- Shown but not live -------------------------------------------------------- */

static void test_not_live(void)
{
    const UiStyle st = uil_style();
    Ui ui;
    ui_init(&ui, &st);
    UilState s = { .thrust = 0.5f, .crew = 3 };
    CHECK(ui_enabled(&ui));
    /* Live: down puts the focus on the first piece, down again on the switch; confirm flips it. */
    UiInput in = uil_keys(0, 1, false);
    uil_tick(&ui, &s, &in);
    in = uil_keys(0, 0, false);
    uil_tick(&ui, &s, &in);
    in = uil_keys(0, 1, false);
    uil_tick(&ui, &s, &in);
    const Uint32 focus = ui.focus;
    CHECK(focus == ui_id(&ui, "ASSIST"));
    in = uil_keys(0, 0, true);
    uil_tick(&ui, &s, &in);
    CHECK(s.assist && s.changes == 1);
    uil_frame_begin(&ui);
    uil_hud(&ui, &s);
    ui_end(&ui);
    CHECK(uil_colored(UIL_FOCUS) > 0 && uil_colored(UIL_BACK) > 0);   /* a focus frame, and the rows' backgrounds */
    Vec2 lo = { 0 }, hi = { 0 }, lo_off = { 0 }, hi_off = { 0 };   /* zeroed: a failed check above leaves them unwritten */
    CHECK(uil_bounds(&lo, &hi));

    /* A readout: every kind of input, and nothing happens. */
    ui_set_enabled(&ui, false);
    CHECK(!ui_enabled(&ui));
    const UilState before = s;
    in = uil_keys(0, 0, true);                                   /* confirm on the piece that had the focus */
    uil_tick(&ui, &s, &in);
    in = uil_keys(-1, 0, false);                                 /* left: would switch it off */
    uil_tick(&ui, &s, &in);
    in = uil_keys(0, 1, false);                                  /* down: would move the focus */
    uil_tick(&ui, &s, &in);
    uil_click(&ui, &s, UIL_X + UIL_W * 0.5f, uil_row_y(&st, 0));   /* the button */
    uil_click(&ui, &s, UIL_X + UIL_W - 30.0f, uil_row_y(&st, 4));  /* the choice's last segment */
    in = uil_pointer(UIL_X + UIL_W * 0.6f, uil_row_y(&st, 2), true, true);   /* a drag on the slider's track */
    uil_tick(&ui, &s, &in);
    in.pointer_x += 60.0f;
    in.pressed = false;
    in.wheel = 2.0f;
    uil_tick(&ui, &s, &in);
    CHECK(uil_same(&s, &before, sizeof s));
    CHECK(ui.hot == 0u && ui.active == 0u && ui.focus == focus);   /* the focus is kept, unseen */
    CHECK(!ui_wants_pointer(&ui) && !ui_wants_keys(&ui));        /* the pointer is over the panel all the same */
    in = uil_pointer(UIL_X + UIL_W * 0.6f, uil_row_y(&st, 2), false, false);
    uil_tick(&ui, &s, &in);

    /* Drawn as a readout: no focus mark, no button-like background, the same rows. */
    uil_frame_begin(&ui);
    uil_hud(&ui, &s);
    ui_end(&ui);
    CHECK(uil_colored(UIL_FOCUS) == 0 && uil_colored(UIL_BACK) == 0);
    CHECK(uil_bounds(&lo_off, &hi_off) && lo_off.y == lo.y && hi_off.y == hi.y && lo_off.x == lo.x && hi_off.x == hi.x);
    CHECK(uil_same(&s, &before, sizeof s));

    /* Live again: the focus is where it was, and a pointer that lies on
     * another piece without moving does not take it. */
    ui_set_enabled(&ui, true);
    in = uil_pointer(UIL_X + UIL_W * 0.6f, uil_row_y(&st, 2), false, false);
    uil_tick(&ui, &s, &in);
    uil_tick(&ui, &s, &in);
    CHECK(ui.focus == focus && uil_same(&s, &before, sizeof s));
    in.confirm = true;
    uil_tick(&ui, &s, &in);
    CHECK(!s.assist && s.changes == before.changes + 1);
    uil_frame_begin(&ui);
    uil_hud(&ui, &s);
    ui_end(&ui);
    CHECK(uil_colored(UIL_FOCUS) > 0);

    /* A list that is not live shows its chosen row alone; a pin button cannot be chosen. */
    Ui lists;
    ui_init(&lists, &st);
    int row = 1;
    ui_set_enabled(&lists, false);
    for (int pass = 0; pass < 2; pass++) {
        in = uil_pointer(UIL_X + 60.0f, UIL_Y + st.padding + 10.0f, pass == 0, pass == 0);
        ui_begin(&lists, NULL, &in, UIL_DT);
        ui_panel_begin_at(&lists, vec2(UIL_X, UIL_Y), UIL_W, NULL);
        CHECK(!ui_list(&lists, UIL_VIEWS, 3, &row));
        ui_panel_end(&lists);
        CHECK(lists.pieces == 1 && lists.acting_pieces == 0);
        ui_end(&lists);
    }
    CHECK(row == 1);
}

/* ---- One of a few on one row --------------------------------------------------- */

/* One tick of a panel holding only a choice; true if it said it changed. */
static bool uil_choice_tick(Ui *ui, const UiInput *in, const char *const *items, int count, int *selected)
{
    ui_begin(ui, NULL, in, UIL_DT);
    ui_panel_begin_at(ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
    const bool changed = ui_choice(ui, "VIEW", items, count, selected);
    ui_panel_end(ui);
    ui_end(ui);
    return changed;
}

/* A direction or confirm for one tick, then a tick with nothing held. */
static bool uil_choice_key(Ui *ui, int nav_x, bool confirm, int *selected)
{
    UiInput in = uil_keys(nav_x, 0, confirm);
    const bool changed = uil_choice_tick(ui, &in, UIL_VIEWS, 3, selected);
    in = uil_keys(0, 0, false);
    (void)uil_choice_tick(ui, &in, UIL_VIEWS, 3, selected);
    return changed;
}

static void test_choice(void)
{
    static const char *const LONG[12] = {
        "FIRST PERSON", "THIRD PERSON", "ORBIT", "TOP DOWN", "FREE CAMERA", "COCKPIT", "CHASE", "SIDE ON", "FLY BY",
        "TARGET LOCK", "PLANET FRAME", "STATION FRAME",
    };
    UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    styles[1].shadow = 0.0f;   /* the soft shadow reaches past the panel on purpose: this is about the row */
    for (int k = 0; k < 2; k++) {
        const UiStyle *st = &styles[k];
        const float y = uil_row_y(st, 0);
        Ui ui;
        ui_init(&ui, st);
        int view = 0;
        /* The keys: down takes the focus; right moves on and stops at the end; left back; confirm round again. */
        UiInput in = uil_keys(0, 1, false);
        CHECK(!uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view) && ui.focus == ui_id(&ui, "VIEW"));
        in = uil_keys(0, 0, false);
        (void)uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view);
        CHECK(uil_choice_key(&ui, 1, false, &view) && view == 1);
        CHECK(uil_choice_key(&ui, 1, false, &view) && view == 2);
        CHECK(!uil_choice_key(&ui, 1, false, &view) && view == 2);
        CHECK(uil_choice_key(&ui, -1, false, &view) && view == 1);
        CHECK(uil_choice_key(&ui, 0, true, &view) && view == 2);
        CHECK(uil_choice_key(&ui, 0, true, &view) && view == 0);
        in = uil_keys(0, 0, false);
        in.adjust = 1;   /* a host's own keys for "change it" */
        CHECK(uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view) && view == 1);

        /* The pointer: clicks from left to right across the row choose each
         * segment in turn, never an earlier one after a later; on the label, none. */
        view = 0;
        int seen = 0, last = 0;
        bool in_order = true;
        const float x0 = UIL_X + st->padding + 4.0f, x_end = UIL_X + UIL_W - st->padding;
        for (int step = 0; x0 + 8.0f * (float)step < x_end; step++) {   /* every 8 units along the row */
            const float x = x0 + 8.0f * (float)step;
            in = uil_pointer(x, y, true, true);
            (void)uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view);
            in = uil_pointer(x, y, false, false);
            (void)uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view);
            if (view < last) in_order = false;
            if (view != last) seen++;
            last = view;
        }
        CHECK(in_order && seen == 2 && view == 2);
        view = 2;   /* a click on the label leaves the choice alone */
        in = uil_pointer(UIL_X + st->padding + 6.0f, y, true, true);
        (void)uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view);
        in = uil_pointer(UIL_X + st->padding + 6.0f, y, false, false);
        CHECK(!uil_choice_tick(&ui, &in, UIL_VIEWS, 3, &view) && view == 2);

        /* Twelve long items in the same row: all of it inside the panel,
         * and the last segment still under a click at the row's right end. */
        int pick = 0;
        renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uil_r, NULL, 0.0f);
        ui_panel_begin_at(&ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
        CHECK(!ui_choice(&ui, "VIEW", LONG, 12, &pick));
        ui_panel_end(&ui);
        ui_end(&ui);
        Vec2 lo, hi;
        CHECK(uil_bounds(&lo, &hi) && lo.x >= UIL_X - 0.5f && hi.x <= UIL_X + UIL_W + 0.5f);
        const float last_x = UIL_X + UIL_W - st->padding - 3.0f;
        in = uil_pointer(last_x, y, true, true);
        (void)uil_choice_tick(&ui, &in, LONG, 12, &pick);
        in = uil_pointer(last_x, y, false, false);
        CHECK(uil_choice_tick(&ui, &in, LONG, 12, &pick) && pick == 11);
    }
}

/* ---- A frame's pass never writes ----------------------------------------------- */

/* Every piece with a pointer, handed values OUTSIDE their ranges: a piece
 * that wrote at all (even to mend one) would show. */
typedef struct UilWild {
    bool  on;
    float v;
    int   step, row, pick;
} UilWild;

static void uil_wild_hud(Ui *ui, UilWild *w, int *said)
{
    ui_panel_begin_at(ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
    *said += ui_toggle(ui, "ASSIST", &w->on) ? 1 : 0;
    *said += ui_slider(ui, "THRUST", &w->v, 0.0f, 1.0f, 0.05f) ? 1 : 0;
    *said += ui_stepper(ui, "CREW", &w->step, 1, 9) ? 1 : 0;
    *said += ui_choice(ui, "VIEW", UIL_VIEWS, 3, &w->pick) ? 1 : 0;
    *said += ui_list(ui, UIL_VIEWS, 3, &w->row) ? 1 : 0;
    ui_panel_end(ui);
}

static void test_frame_never_writes(void)
{
    const UiStyle st = ui_style_neon();
    Ui ui;
    ui_init(&ui, &st);
    const UilWild wild = { .on = true, .v = 7.25f, .step = 100, .row = -5, .pick = 99 };
    UilWild w = wild;
    int said = 0;
    /* The button is held down on each row in turn (hot, active, in focus),
     * and frames are drawn meanwhile: nothing is written, nothing is said. */
    for (int row = 0; row < 7; row++) {
        /* Rows 0..3 are acting rows (twice the words' height); 4..6 the list's lines (1.6 times). */
        const float line = st.text_body * 1.6f;
        const float y = row < 4 ? uil_row_y(&st, row)
                                : UIL_Y + st.padding + 4.0f * (st.text_body * 2.0f + st.row_gap) + (float)(row - 4) * (line + st.row_gap) + line * 0.5f;
        const UiInput in = uil_pointer(UIL_X + UIL_W * 0.6f, y, row == 0, true);
        Ui tick = ui;   /* the tick's pass on a copy of the Ui AND of the values: only its focus and hold are kept */
        UilWild scratch = wild;
        int scratch_said = 0;
        ui_begin(&tick, NULL, &in, UIL_DT);
        uil_wild_hud(&tick, &scratch, &scratch_said);
        ui_end(&tick);
        ui = tick;
        for (int frame = 0; frame < 3; frame++) {
            renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
            ui_begin(&ui, &g_uil_r, NULL, 0.0f);
            uil_wild_hud(&ui, &w, &said);
            ui_end(&ui);
            CHECK(uil_same(&w, &wild, sizeof w) && said == 0);
        }
    }
    CHECK(ui.active != 0u);   /* the frames were drawn with a piece held */

    /* A tick's pass in which the person does nothing writes nothing either:
     * a value out of range is the caller's to mend. */
    Ui idle;
    ui_init(&idle, &st);
    for (int i = 0; i < 3; i++) {
        UiInput in;
        SDL_zero(in);
        ui_begin(&idle, NULL, &in, UIL_DT);
        uil_wild_hud(&idle, &w, &said);
        ui_end(&idle);
    }
    CHECK(uil_same(&w, &wild, sizeof w) && said == 0);
}

/* ---- A panel's height by its id ------------------------------------------------- */

static const float UIL_MARGIN = 30.0f, UIL_KEYS_W = 400.0f;

/* A panel that is only sometimes there, then one hanging from the bottom
 * edge with a button: its place depends on its remembered height. */
static bool uil_two_panels(Ui *ui, bool first)
{
    if (first) {
        ui_panel_begin(ui, HUD_TOP_LEFT, UIL_MARGIN, UIL_MARGIN, UIL_KEYS_W, "PLANET");
        for (int i = 0; i < 6; i++) ui_value(ui, "PATCHES", "128");
        ui_panel_end(ui);
    }
    ui_panel_begin(ui, HUD_BOTTOM_LEFT, UIL_MARGIN, UIL_MARGIN, UIL_KEYS_W, "KEYS");
    const bool clicked = ui_button(ui, "GO");
    ui_panel_end(ui);
    return clicked;
}

static void test_panel_ids(void)
{
    const UiStyle st = ui_style_neon();
    Ui ui;
    ui_init(&ui, &st);
    /* The button is the bottom panel's last row. */
    const float x = UIL_MARGIN + UIL_KEYS_W * 0.5f;
    const float y = 1080.0f - UIL_MARGIN - st.padding - st.text_body;
    UiInput idle;
    SDL_zero(idle);
    for (int i = 0; i < 2; i++) {   /* the first pass learns the height; the second is laid out with it */
        ui_begin(&ui, NULL, &idle, UIL_DT);
        (void)uil_two_panels(&ui, false);
        ui_end(&ui);
    }
    /* A quick tap (down and up within the tick) on the button, on the very
     * ticks the first panel appears and goes: the button is where it was. */
    UiInput tap = uil_pointer(x, y, true, false);
    tap.released = true;
    static const bool SHOWN[6] = { false, true, true, false, true, false };
    for (int i = 0; i < 6; i++) {
        ui_begin(&ui, NULL, &tap, UIL_DT);
        CHECK(uil_two_panels(&ui, SHOWN[i]));
        ui_end(&ui);
    }
    /* The picture agrees: the bottom panel's box is the same with the other there or not. */
    Vec2 lo[2], hi[2];
    for (int i = 0; i < 2; i++) {
        renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uil_r, NULL, 0.0f);
        (void)uil_two_panels(&ui, i == 1);
        ui_end(&ui);
        CHECK(uil_bounds(&lo[i], &hi[i]));
    }
    CHECK(hi[0].y == hi[1].y && hi[0].y <= 1080.0f - UIL_MARGIN + 0.5f && lo[1].y < lo[0].y);

    /* Panels with no title are told apart by where they hang; a salt tells two with one title apart. */
    Ui many;
    ui_init(&many, &st);
    ui_begin(&many, NULL, &idle, UIL_DT);
    ui_panel_begin(&many, HUD_TOP_LEFT, 10.0f, 10.0f, 300.0f, NULL);
    ui_panel_end(&many);
    ui_panel_begin(&many, HUD_TOP_RIGHT, 10.0f, 10.0f, 300.0f, NULL);
    ui_label(&many, "ONE ROW");
    ui_panel_end(&many);
    ui_panel_begin_at(&many, vec2(700.0f, 300.0f), 300.0f, NULL);
    ui_panel_end(&many);
    ui_panel_begin(&many, HUD_BOTTOM_RIGHT, 10.0f, 10.0f, 300.0f, "SAME");
    ui_panel_end(&many);
    ui_set_salt(&many, 7u);
    ui_panel_begin(&many, HUD_BOTTOM_LEFT, 10.0f, 10.0f, 300.0f, "SAME");
    ui_panel_end(&many);
    ui_end(&many);
    int used = 0;
    for (int i = 0; i < UI_MAX_PANELS; i++) {
        if (many.panel_slot[i].id == 0u) continue;
        used++;
        for (int j = 0; j < i; j++) CHECK(many.panel_slot[j].id != many.panel_slot[i].id);
    }
    CHECK(used == 5 && many.panel_slot[1].height > many.panel_slot[0].height);
    /* More panels than slots: the ones used longest ago give way, the newest are kept. */
    char title[8];
    for (int i = 0; i < UI_MAX_PANELS * 3; i++) {
        snprintf(title, sizeof title, "P%d", i);
        ui_begin(&many, NULL, &idle, UIL_DT);
        ui_panel_begin(&many, HUD_TOP_LEFT, 10.0f, 10.0f, 300.0f, title);
        ui_panel_end(&many);
        ui_end(&many);
    }
    bool newest = false;
    for (int i = 0; i < UI_MAX_PANELS; i++) newest = newest || many.panel_slot[i].id == ui_id(&many, title);
    CHECK(newest);
}

/* ---- Colours by role, and the round face ---------------------------------------- */

static void test_roles(void)
{
    /* Every role a colour of its own. */
    UiStyle st = ui_style_clean();
    st.text    = (Color){ 0.5f, 0.0625f, 0.0f, 1.0f };
    st.dim     = (Color){ 0.5f, 0.125f, 0.0f, 1.0f };
    st.heading = (Color){ 0.5f, 0.1875f, 0.0f, 1.0f };
    st.value   = (Color){ 0.5f, 0.25f, 0.0f, 1.0f };
    st.accent  = (Color){ 0.5f, 0.3125f, 0.0f, 1.0f };
    st.warn    = (Color){ 0.5f, 0.375f, 0.0f, 1.0f };
    const Color want[6] = { st.text, st.dim, st.heading, st.value, st.accent, st.warn };
    const UiRole roles[6] = { UI_ROLE_TEXT, UI_ROLE_DIM, UI_ROLE_HEADING, UI_ROLE_VALUE, UI_ROLE_ACCENT, UI_ROLE_WARN };
    Ui ui;
    ui_init(&ui, &st);
    for (int i = 0; i < 6; i++) {
        /* Free text: every vertex is the role's colour. */
        renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uil_r, NULL, 0.0f);
        ui_text_at(&ui, HUD_TOP_RIGHT, 30.0f, 30.0f, "DEV", roles[i]);
        ui_end(&ui);
        Uint32 count = 0;
        (void)renderer_collected(&g_uil_r, &count);
        CHECK(count > 0 && uil_colored(want[i]) == (int)count);
        /* A note in a panel: its words are the role's colour, and no other role's. */
        renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uil_r, NULL, 0.0f);
        ui_panel_begin_at(&ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
        ui_note(&ui, "ASSIST IS OFF", roles[i]);
        ui_panel_end(&ui);
        ui_end(&ui);
        for (int other = 0; other < 6; other++) CHECK((uil_colored(want[other]) > 0) == (other == i));
    }
}

/* A row of words drawn in 'face': how many vertices, and how wide. */
static Uint32 uil_face_row(UiFace face, float *width)
{
    UiStyle st = ui_style_clean();
    st.face = face;
    Ui ui;
    ui_init(&ui, &st);
    renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uil_r, NULL, 0.0f);
    ui_text_at(&ui, HUD_TOP_LEFT, 30.0f, 30.0f, "Roads and a bay, 42 km", UI_ROLE_TEXT);
    ui_end(&ui);
    Vec2 lo = { 0.0f, 0.0f }, hi = { 0.0f, 0.0f };
    Uint32 count = 0;
    (void)renderer_collected(&g_uil_r, &count);
    if (count > 0) (void)renderer_vertex_bounds(&g_uil_r, 0, count, &lo, &hi);
    *width = hi.x - lo.x;
    return count;
}

static void test_round_face(void)
{
    /* The style's text names it, and writes it back. */
    UiStyle st = ui_style_neon();
    char error[120];
    CHECK(ui_style_parse(&st, "face = vector_round\n", error, sizeof error) && st.face == UI_FACE_VECTOR_ROUND);
    char text[2048];
    const size_t length = ui_style_write(&st, text, sizeof text);
    CHECK(length < sizeof text && SDL_strstr(text, "face = vector_round\n") != NULL);
    UiStyle back = ui_style_clean();
    CHECK(ui_style_parse(&back, text, error, sizeof error) && uil_same(&back, &st, sizeof st));
    CHECK(!ui_style_parse(&back, "face = vector_square\n", error, sizeof error) && uil_same(&back, &st, sizeof st));
    /* It is drawn in its own glyphs: not the reading face's, not the display's. */
    float round_w = 0.0f, reading_w = 0.0f, display_w = 0.0f;
    const Uint32 round = uil_face_row(UI_FACE_VECTOR_ROUND, &round_w);
    const Uint32 reading = uil_face_row(UI_FACE_VECTOR_READING, &reading_w);
    const Uint32 display = uil_face_row(UI_FACE_VECTOR_DISPLAY, &display_w);
    CHECK(round > 0 && round != reading && round != display && round_w > 100.0f && round_w != reading_w);
    /* A paragraph wraps in it, inside its panel. */
    Ui ui;
    ui_init(&ui, &st);
    renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_uil_r, NULL, 0.0f);
    ui_panel_begin_at(&ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
    ui_paragraph(&ui, "Every label on a body is a pin: it follows its point of the world through the camera, and turns into an arrow.");
    ui_panel_end(&ui);
    ui_end(&ui);
    Vec2 lo, hi;
    CHECK(uil_bounds(&lo, &hi) && hi.x <= UIL_X + UIL_W + 0.5f && hi.y - lo.y > st.text_body * 4.0f);
}

/* ---- Keys by their names --------------------------------------------------------- */

static void test_key_names(void)
{
    static Input in;   /* static: zeroed (nothing bound at all), and an Input is not small */
    const Action a = (Action)0;   /* the first game action, whichever game this is built with */
    char words[64];
    CHECK(SDL_strcmp(input_action_keys(&in, a, 3, " / ", words, sizeof words), "-") == 0);
    in.keys[a][0] = SDL_SCANCODE_T;
    CHECK(SDL_strcmp(input_action_keys(&in, a, 3, " / ", words, sizeof words), "T") == 0);
    in.keys[a][1] = SDL_SCANCODE_LCTRL;
    in.mice[a] = INPUT_MOUSE_LEFT + 1;   /* stored + 1 */
    CHECK(SDL_strcmp(input_action_keys(&in, a, 3, " / ", words, sizeof words), "T / LEFT CTRL / MOUSE LEFT") == 0);
    CHECK(SDL_strcmp(input_action_keys(&in, a, 2, NULL, words, sizeof words), "T LEFT CTRL") == 0);
    CHECK(SDL_strcmp(input_action_keys(&in, a, 1, " / ", words, sizeof words), "T") == 0);
    CHECK(SDL_strcmp(input_action_keys(&in, a, 0, " / ", words, sizeof words), "-") == 0);
    CHECK(SDL_strcmp(input_action_keys(&in, (Action)-1, 3, " / ", words, sizeof words), "-") == 0);
    CHECK(SDL_strcmp(input_action_keys(&in, ACTION_COUNT, 3, " / ", words, sizeof words), "-") == 0);
    char tiny[4];   /* cut short, never past the buffer, always ended */
    CHECK(SDL_strcmp(input_action_keys(&in, a, 3, " / ", tiny, sizeof tiny), "T /") == 0);
    in.keys[a][0] = SDL_SCANCODE_UNKNOWN;   /* the first slot empty: the second key is the first name */
    CHECK(SDL_strcmp(input_action_keys(&in, a, 1, NULL, words, sizeof words), "LEFT CTRL") == 0);
    /* A pad's buttons. */
    in.pads[a][0] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    in.pads[a][1] = INPUT_PAD_LT;
    CHECK(SDL_strcmp(input_action_buttons(&in, a, 2, " / ", words, sizeof words), "RB / LT") == 0);
    in.pads[a][0] = in.pads[a][1] = INPUT_PAD_NONE;
    CHECK(SDL_strcmp(input_action_buttons(&in, a, 2, " / ", words, sizeof words), "-") == 0);

    /* The names carried to the pieces: read in the update, and a rebinding shows at the next read. */
    static UiKeyNames names, again;
    SDL_memset(&names, 0x5a, sizeof names);   /* stray bytes: the read must leave none */
    ui_key_names_read(&names, &in);
    ui_key_names_read(&again, &in);
    CHECK(uil_same(&names, &again, sizeof names));
    CHECK(SDL_strcmp(ui_key_name(&names, a), "LEFT CTRL") == 0 && SDL_strcmp(ui_key_name(&names, ACTION_COUNT), "-") == 0);
    in.keys[a][0] = SDL_SCANCODE_G;
    ui_key_names_read(&names, &in);
    CHECK(SDL_strcmp(ui_key_name(&names, a), "G") == 0 && !uil_same(&names, &again, sizeof names));
    /* The real defaults all have a name that fits. */
    static Input real;
    input_init(&real);
    ui_key_names_read(&names, &real);
    CHECK(SDL_strcmp(ui_key_name(&names, ACTION_MENU_PAGE_NEXT), "PAGEDOWN") == 0 || SDL_strcmp(ui_key_name(&names, ACTION_MENU_PAGE_NEXT), "PAGE DOWN") == 0);
    for (int i = 0; i < ACTION_COUNT; i++) CHECK(names.name[i][0] != '\0' && names.name[i][UI_KEY_NAME_SIZE - 1] == '\0');

    /* ui_prompt_action draws what ui_prompt draws with that name typed in. */
    const UiStyle st = ui_style_neon();
    Ui ui;
    ui_init(&ui, &st);
    Uint32 count[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
        ui_begin(&ui, &g_uil_r, NULL, 0.0f);
        ui_panel_begin_at(&ui, vec2(UIL_X, UIL_Y), UIL_W, NULL);
        if (i == 0) ui_prompt(&ui, ui_key_name(&names, a), "ASSIST");
        else ui_prompt_action(&ui, &names, a, "ASSIST");
        ui_panel_end(&ui);
        ui_end(&ui);
        (void)renderer_collected(&g_uil_r, &count[i]);
    }
    CHECK(count[0] > 0 && count[0] == count[1]);
}

/* ---- Pins that crowd -------------------------------------------------------------- */

static bool uil_overlap(UiRect a, UiRect b)
{
    return a.x < b.x + b.w && a.x + a.w > b.x && a.y < b.y + b.h && a.y + a.h > b.y;
}

static bool uil_in_picture(UiRect a)
{
    return a.x >= 0.0f && a.y >= 0.0f && a.x + a.w <= 1920.0f && a.y + a.h <= 1080.0f;
}

/* The label's box of one pin drawn alone. */
static UiRect uil_pin_alone(const UiStyle *st, const UiView *view, DVec3 point, const char *text)
{
    Ui ui;
    ui_init(&ui, st);
    UiInput idle;
    SDL_zero(idle);
    ui_begin(&ui, NULL, &idle, UIL_DT);
    ui_pin(&ui, view, point, text, "412 KM");
    ui_end(&ui);
    return ui.taken[0];
}

static void test_pins_crowd(void)
{
    static const char *const NAMES[5] = { "STATION K-9", "MARS", "PHOBOS", "A BEACON", "DEIMOS" };
    const UiView view = ui_view_perspective(dvec3(0.0, 0.0, 0.0), vec3(1.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f),
                                            ui_view_focal(1.2f, 1920.0f), 0.1f, vec2(960.0f, 540.0f));
    const UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    for (int k = 0; k < 2; k++) {
        /* Three sets of five points that lie nearly the same way: off the
         * right edge, off the top edge, and in the picture's middle. */
        for (int set = 0; set < 3; set++) {
            DVec3 at[5];
            for (int i = 0; i < 5; i++) {
                const double off = (double)i * 0.15;
                at[i] = set == 0 ? dvec3(40.0, off, 10.0) : set == 1 ? dvec3(off, 40.0, 10.0) : dvec3(0.5 + off * 0.2, off * 0.3, 10.0);
            }
            /* Alone, each would lie on its neighbour. */
            const UiRect own = uil_pin_alone(&styles[k], &view, at[0], NAMES[0]);
            CHECK(uil_overlap(own, uil_pin_alone(&styles[k], &view, at[1], NAMES[1])));
            /* Together: the first keeps its place, the rest move clear, all in the picture;
             * a tick's pass and a frame's lay them out the same. */
            Ui ui;
            ui_init(&ui, &styles[k]);
            UiRect ticked[5];
            for (int pass = 0; pass < 2; pass++) {
                UiInput idle;
                SDL_zero(idle);
                if (pass == 1) renderer_begin_collect(&g_uil_r, g_uil_batch, RENDERER_MAX_VERTICES);
                ui_begin(&ui, pass == 1 ? &g_uil_r : NULL, pass == 0 ? &idle : NULL, UIL_DT);
                for (int i = 0; i < 5; i++) {
                    if (i % 2 == 0) ui_pin(&ui, &view, at[i], NAMES[i], "412 KM");
                    else (void)ui_pin_button(&ui, &view, at[i], NAMES[i], "412 KM");
                }
                ui_end(&ui);
                CHECK(ui.taken_count == 5 && uil_same(&ui.taken[0], &own, sizeof own));
                for (int i = 0; i < 5; i++) {
                    CHECK(uil_in_picture(ui.taken[i]));
                    for (int j = 0; j < i; j++) CHECK(!uil_overlap(ui.taken[i], ui.taken[j]));
                    if (pass == 0) ticked[i] = ui.taken[i];
                    else CHECK(uil_same(&ticked[i], &ui.taken[i], sizeof ticked[i]));
                }
            }
        }
        /* A panel closed before a pin: the pin's label keeps off it. */
        Ui ui;
        ui_init(&ui, &styles[k]);
        const DVec3 point = dvec3(1.0, 0.0, 10.0);
        const UiRect alone = uil_pin_alone(&styles[k], &view, point, NAMES[0]);
        UiInput idle;
        SDL_zero(idle);
        ui_begin(&ui, NULL, &idle, UIL_DT);
        ui_panel_begin_at(&ui, vec2(alone.x - 20.0f, alone.y - 30.0f), 300.0f, NULL);
        ui_label(&ui, "A PANEL WHERE THE LABEL WOULD BE");
        ui_panel_end(&ui);
        ui_pin(&ui, &view, point, NAMES[0], "412 KM");
        ui_end(&ui);
        CHECK(ui.taken_count == 2 && uil_overlap(alone, ui.taken[0]) && !uil_overlap(ui.taken[1], ui.taken[0]));
        CHECK(ui.taken[1].x == alone.x && uil_in_picture(ui.taken[1]));   /* it slid up or down, not sideways */
        /* A picture full of pins on one point: none is lost, nothing runs
         * off the picture, and the list of boxes stops at its size. */
        ui_begin(&ui, NULL, &idle, UIL_DT);
        for (int i = 0; i < UI_MAX_TAKEN + 8; i++) ui_pin(&ui, &view, point, NAMES[0], "412 KM");
        CHECK(ui.pieces == UI_MAX_TAKEN + 8);
        ui_end(&ui);
        CHECK(ui.taken_count == UI_MAX_TAKEN);
        for (int i = 0; i < UI_MAX_TAKEN; i++) CHECK(uil_in_picture(ui.taken[i]));
    }
}

int main(void)
{
    printf("test_ui_live\n");
    test_not_live();
    test_choice();
    test_frame_never_writes();
    test_panel_ids();
    test_roles();
    test_round_face();
    test_key_names();
    test_pins_crowd();
    return test_finish();
}
