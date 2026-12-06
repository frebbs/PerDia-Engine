/* =============================================================================
 * tests/test_ui_panel.c: the interface's size and the panels a person arranges
 *
 * ui_set_scale and ui_panel_begin_movable (ui/ui.h), with no window and no
 * GPU: interaction from UiInput values made by hand, one a tick, as
 * tests/test_ui.c does. What is checked:
 *   - SCALE: a new Ui has 1; the value is kept within 0.5 .. 2; a panel at
 *     half size covers half the width (the pointer's boxes follow it);
 *   - MOVE: pressed on its title and dragged, the panel follows the pointer
 *     on the very tick, keeps the point it was taken by, and is kept inside
 *     the picture however far it is dragged; let go, it stays;
 *   - FOLD: a click on the mark folds the panel to its title (the caller's
 *     rows are left out) and a second opens it; confirm with the focus on
 *     the mark does the same;
 *   - a frame's pass never writes the place, and a panel with no title is
 *     placed by it but cannot be moved or folded.
 *
 * The names start with uip_ (UIP_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/renderer.h"
#include "ui/ui.h"

/* Big things are static: a Renderer and a vertex array do not belong on the stack. */
static Renderer g_uip_r;
static Vertex   g_uip_batch[RENDERER_MAX_VERTICES];

/* The test's panel: hung from the top left, its corner at (100, 100). */
static const float UIP_MARGIN = 100.0f, UIP_W = 500.0f;
static const char *const UIP_TITLE = "PANEL";

typedef struct UipState {
    UiPanelPlace place;
    int clicks;        /* how many ticks the button in the panel returned true */
    bool shown;        /* the rows were shown in the last pass */
} UipState;

/* The interface under test: one movable panel with a button and two rows. */
static void uip_hud(Ui *ui, UipState *s, UiPanelPlace *place)
{
    s->shown = ui_panel_begin_movable(ui, place, HUD_TOP_LEFT, UIP_MARGIN, UIP_MARGIN, UIP_W, UIP_TITLE);
    if (s->shown) {
        if (ui_button(ui, "GO")) s->clicks++;
        ui_label(ui, "A ROW");
        ui_label(ui, "ANOTHER ROW");
    }
    ui_panel_end(ui);
}

/* One tick's pass with 'in', then a frame's pass on a copy of the place,
 * which must come back unchanged. */
static void uip_tick(Ui *ui, UipState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, 1.0f / 60.0f);
    uip_hud(ui, s, &s->place);
    ui_end(ui);
    UiPanelPlace copy = s->place;
    renderer_begin_collect(&g_uip_r, g_uip_batch, RENDERER_MAX_VERTICES);
    ui_begin(ui, &g_uip_r, NULL, 0.0f);
    UipState drawn = *s;
    uip_hud(ui, &drawn, &copy);
    ui_end(ui);
    CHECK(SDL_memcmp(&copy, &s->place, sizeof copy) == 0);   /* the frame's pass wrote nothing */
}

static UiInput uip_pointer(float x, float y, bool held)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    in.held = held;   /* the Ui works out 'pressed' and 'released' from the change */
    return in;
}

/* The place is (dx, dy), to a hundredth (the drag subtracts two places of the pointer: float rounding). */
static bool uip_at(const UiPanelPlace *p, float dx, float dy)
{
    return SDL_fabsf(p->dx - dx) < 0.01f && SDL_fabsf(p->dy - dy) < 0.01f;
}

/* The middle of the title row's fold mark, and a point on the title's words,
 * for the default style at size 1 and a panel moved by (dx, dy). */
static Vec2 uip_mark(float dx, float dy)
{
    const UiStyle st = ui_style_holo();
    const float side = st.text_heading * 1.6f;
    return vec2(UIP_MARGIN + dx + UIP_W - st.padding - side * 0.5f, UIP_MARGIN + dy + st.padding + side * 0.5f);
}

static Vec2 uip_title(float dx, float dy)
{
    const UiStyle st = ui_style_holo();
    return vec2(UIP_MARGIN + dx + st.padding + 40.0f, UIP_MARGIN + dy + st.padding + st.text_heading * 0.8f);
}

static void test_scale(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    CHECK(ui_scale(&ui) == 1.0f);
    ui_set_scale(&ui, 0.1f);
    CHECK(ui_scale(&ui) == 0.5f);
    ui_set_scale(&ui, 9.0f);
    CHECK(ui_scale(&ui) == 2.0f);

    /* A panel 500 wide at x 100: at size 1 the pointer at x 450 is over
     * it; at size 0.5 (250 wide) it is not, and at x 300 it is. */
    UipState s;
    SDL_zero(s);
    ui_set_scale(&ui, 1.0f);
    UiInput in = uip_pointer(450.0f, 130.0f, false);
    uip_tick(&ui, &s, &in);
    uip_tick(&ui, &s, &in);
    CHECK(ui_wants_pointer(&ui));
    ui_set_scale(&ui, 0.5f);
    uip_tick(&ui, &s, &in);
    CHECK(!ui_wants_pointer(&ui));
    in = uip_pointer(300.0f, 110.0f, false);
    uip_tick(&ui, &s, &in);
    CHECK(ui_wants_pointer(&ui));
}

static void test_move(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UipState s;
    SDL_zero(s);
    const Vec2 at = uip_title(0.0f, 0.0f);
    UiInput in = uip_pointer(at.x, at.y, false);
    uip_tick(&ui, &s, &in);                       /* the pointer arrives (it starts parked: a press wakes it) */
    in = uip_pointer(at.x, at.y, true);
    uip_tick(&ui, &s, &in);                       /* pressed on the title: taken */
    CHECK(s.place.dx == 0.0f && s.place.dy == 0.0f);
    in = uip_pointer(at.x + 300.0f, at.y + 200.0f, true);
    uip_tick(&ui, &s, &in);                       /* dragged: it follows on this very tick */
    CHECK(uip_at(&s.place, 300.0f, 200.0f));
    CHECK(ui_wants_pointer(&ui));                 /* held: the world does not also take the drag */
    CHECK(s.clicks == 0);
    in = uip_pointer(at.x + 300.0f, at.y + 200.0f, false);
    uip_tick(&ui, &s, &in);                       /* let go: it stays */
    in = uip_pointer(at.x + 500.0f, at.y + 400.0f, false);
    uip_tick(&ui, &s, &in);
    CHECK(uip_at(&s.place, 300.0f, 200.0f));

    /* Dragged far past the picture's corner: kept inside it, and back at once. */
    const Vec2 at2 = uip_title(300.0f, 200.0f);
    in = uip_pointer(at2.x, at2.y, true);
    uip_tick(&ui, &s, &in);
    in = uip_pointer(at2.x + 5000.0f, at2.y + 5000.0f, true);
    uip_tick(&ui, &s, &in);
    CHECK(SDL_fabsf(s.place.dx - ((float)GAME_WIDTH - UIP_W - UIP_MARGIN)) < 0.01f);
    CHECK(s.place.dy > 0.0f && s.place.dy < (float)GAME_HEIGHT - UIP_MARGIN);
    in = uip_pointer(at2.x, at2.y, true);
    uip_tick(&ui, &s, &in);
    CHECK(uip_at(&s.place, 300.0f, 200.0f));
    in = uip_pointer(at2.x, at2.y, false);
    uip_tick(&ui, &s, &in);

    /* A zeroed place puts it back where it hangs. */
    s.place = (UiPanelPlace){ 0 };
    uip_tick(&ui, &s, &in);
    CHECK(s.place.dx == 0.0f && s.place.dy == 0.0f);
}

static void test_fold(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UipState s;
    SDL_zero(s);
    const Vec2 mark = uip_mark(0.0f, 0.0f);
    UiInput in = uip_pointer(mark.x, mark.y, false);
    uip_tick(&ui, &s, &in);
    CHECK(s.shown && !s.place.folded);
    in = uip_pointer(mark.x, mark.y, true);
    uip_tick(&ui, &s, &in);
    in = uip_pointer(mark.x, mark.y, false);
    uip_tick(&ui, &s, &in);                       /* a click on the mark: folded */
    CHECK(s.place.folded && !s.shown);
    CHECK(s.place.dx == 0.0f && s.place.dy == 0.0f);   /* a click is not a move */
    /* Folded, the panel is its title alone: a point well below it is not over it. */
    in = uip_pointer(mark.x, mark.y + 150.0f, false);
    uip_tick(&ui, &s, &in);
    uip_tick(&ui, &s, &in);
    CHECK(!ui_wants_pointer(&ui));
    in = uip_pointer(mark.x, mark.y, true);
    uip_tick(&ui, &s, &in);
    in = uip_pointer(mark.x, mark.y, false);
    uip_tick(&ui, &s, &in);                       /* again: open */
    CHECK(!s.place.folded && s.shown);

    /* The keys, on a new Ui with nothing in focus: down gives the focus to
     * the mark (the panel's first acting piece), confirm folds. */
    ui_init(&ui, NULL);
    SDL_zero(s);
    UiInput keys;
    SDL_zero(keys);
    keys.nav_y = 1;
    uip_tick(&ui, &s, &keys);
    SDL_zero(keys);
    uip_tick(&ui, &s, &keys);
    keys.confirm = true;
    uip_tick(&ui, &s, &keys);
    CHECK(s.place.folded && s.clicks == 0);
}

/* A panel with no title: placed by its place, never moved or folded. */
static void test_untitled(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    UiPanelPlace place = { .dx = 50.0f, .dy = 20.0f, .folded = true };
    UiInput in = uip_pointer(160.0f, 130.0f, true);
    for (int i = 0; i < 3; i++) {
        ui_begin(&ui, NULL, &in, 1.0f / 60.0f);
        const bool shown = ui_panel_begin_movable(&ui, &place, HUD_TOP_LEFT, UIP_MARGIN, UIP_MARGIN, UIP_W, NULL);
        CHECK(shown);
        ui_label(&ui, "ROW");
        ui_panel_end(&ui);
        ui_end(&ui);
        in.pointer_x += 100.0f;
    }
    CHECK(place.dx == 50.0f && place.dy == 20.0f && ui.panel.place == NULL);
}

int main(void)
{
    test_scale();
    test_move();
    test_fold();
    test_untitled();
    return test_finish();
}
