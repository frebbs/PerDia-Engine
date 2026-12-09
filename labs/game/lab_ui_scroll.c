/* =============================================================================
 * game/lab_ui_scroll.c: the UI SCROLL lab: panels whose rows are taller
 * than their room, and scroll (ui/ui_scroll.h)
 *
 * What it shows, three panels each given less room than its rows need
 * (ui_panel_max_height):
 *   - LEFT, THE LONG READ: a paragraph of some sixty lines (far past the 24
 *     a paragraph once stopped at). The wheel or a touchpad over it scrolls
 *     it, eased; its edges fade where there is more beyond; the slim bar at
 *     its right can be dragged, or pressed to jump;
 *   - MIDDLE, A LONG LIST: forty rows to choose from, walked with the keys
 *     or a pad (the focus scrolls them into view), with a FOOT that never
 *     scrolls: TO THE END scrolls the last row into view (ui_scroll_to_last);
 *   - RIGHT, MATHS IN A SCROLL VIEW: words and typeset formulas; a light
 *     steps through the named parts of the last formula, far down, and the
 *     panel scrolls to each part as it lights up, once.
 * The bot turns the wheel over the long read, presses TO THE END, turns it
 * back up over the list, and walks the keys.
 *
 * How it keeps its state: the pieces change a small struct (LabScrollSet),
 * handed to each pass as a copy, as lab_ui.c does; what the tick's pass
 * finds (each panel's UiScrollView, the boxes the check looks at) is kept
 * by the update. The draw is handed the state as const and writes nothing.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_formula.h"
#include "ui/ui_scroll.h"
#include "ui/ui_teach.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/layer.h"   /* renderer_run_clip, for the check */

enum { LAB_SCROLL_ITEMS = 40, LAB_SCROLL_PARTS = 3, LAB_SCROLL_PANELS = 3 };

/* What the acting pieces may change. */
typedef struct LabScrollSet {
    int  chosen;   /* the list's chosen row */
    bool jump;     /* TO THE END was pressed: the last row is scrolled to on the next tick */
    bool spare[3];
} LabScrollSet;

/* What one pass found. */
typedef struct LabScrollSeen {
    UiScrollView view[LAB_SCROLL_PANELS];   /* the long read, the list, the maths */
    UiRect last_row;                         /* the list's last row */
    UiRect lit;                              /* the lit part of the formula */
    UiRect foot;                             /* TO THE END */
} LabScrollSeen;

typedef struct LabScroll {
    Ui            ui;
    LabScrollSet  set;
    LabScrollSeen seen;          /* the last tick's pass */
    int           lit;           /* which named part is lit (it steps every LIT_TIME) */
    int           lit_ticks;     /* ticks it has been lit */
    int           lit_shown;     /* parts that were in view a second after they lit (the check reads it) */
    float         read_most;     /* the furthest the long read was scrolled */
    bool          jumped;        /* TO THE END was pressed */
    bool          end_shown;     /* ...and the last row came into view */
    bool          spare[2];
} LabScroll;

static void lab_ui_scroll_start(LabScroll *s, Uint64 seed);
static void lab_ui_scroll_update(LabScroll *s, const LabTick *t);
static void lab_ui_scroll_draw(const LabScroll *s, Renderer *r, float alpha, float time);
static void lab_ui_scroll_bot(const LabScroll *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float TOP = 110.0f;        /* clear of the labs' own words at the top */
static const float MARGIN = 60.0f;
static const float SIDE_W = 540.0f, LIST_W = 420.0f;
static const float HEIGHT = 560.0f;     /* each panel's room: less than its rows need */
static const float LIT_TIME = 1.5f;     /* seconds each named part stays lit */

static const char *const PARTS[LAB_SCROLL_PARTS] = { "force", "mass", "distance" };

static const char LONG_READ[] =
    "A panel is as tall as what is put in it. When that is taller than the room the picture leaves it, the panel "
    "stays as tall as its room and its rows scroll inside it, cut cleanly at its edges.\n\n"
    "Turn the wheel over this panel, or move two fingers on a touchpad: the words move, easing to where you asked. "
    "Where more words lie beyond an edge, that edge fades softly, so you can tell there is more to read.\n\n"
    "The slim bar at the right shows where you are and how much there is. Drag it, or press on its track to jump "
    "there. It shows only while there is more to see.\n\n"
    "With the keys or a pad, walk the focus to the bar: up and down then scroll the panel, and at either end they "
    "move the focus on, as they do everywhere else.\n\n"
    "Nothing a host draws has to change for this: it puts in every row as before. A panel that fits looks exactly "
    "as it did. One that does not now scrolls instead of running off the picture.\n\n"
    "Long words are broken sensibly when a line cannot hold them: a unit such as kilograms-per-cubic-metre or "
    "kg/m^3/K is broken after its dash or its slash, not in the middle of a letter group.\n\n"
    "This paragraph goes on for a while so that there is something to scroll: the old paragraph stopped at "
    "twenty-four lines and dropped the rest without a word. Every line is shown now, however many there are, and "
    "the lines that are out of sight are not even drawn, so a long text costs no more than the part of it you see.";

/* The list's rows, made once. */
static char g_rows[LAB_SCROLL_ITEMS][24];
static const char *g_row_ptr[LAB_SCROLL_ITEMS];

static void lab_ui_scroll_start(LabScroll *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    for (int i = 0; i < LAB_SCROLL_ITEMS; i++) {
        snprintf(g_rows[i], sizeof g_rows[i], "ROW %02d OF THE LIST", i + 1);
        g_row_ptr[i] = g_rows[i];
    }
}

/* The long read, on the left. */
static void read_panel(Ui *ui, LabScrollSeen *seen)
{
    ui_panel_begin(ui, HUD_TOP_LEFT, MARGIN, TOP, SIDE_W, "THE LONG READ");
    ui_panel_max_height(ui, HEIGHT);
    ui_paragraph(ui, LONG_READ);
    ui_panel_end(ui);
    seen->view[0] = ui_last_panel(ui);
}

/* The long list, in the middle, with its foot. */
static void list_panel(Ui *ui, LabScrollSet *set, LabScrollSeen *seen)
{
    ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, LIST_W, "A LONG LIST");
    ui_panel_max_height(ui, HEIGHT);
    (void)ui_list(ui, g_row_ptr, LAB_SCROLL_ITEMS, &set->chosen);
    seen->last_row = ui_last_box(ui);   /* the list's rows are pieces of their own: the last placed is the last row */
    if (set->jump) ui_scroll_to_last(ui);   /* (a list's rows are known by their number too: not by ui_scroll_to's label) */
    ui_panel_footer(ui);
    set->jump = false;
    if (ui_button(ui, "TO THE END")) set->jump = true;
    seen->foot = ui_last_box(ui);
    ui_tip(ui, "Scrolls the last row into view: ui_scroll_to_last.");
    ui_panel_end(ui);
    seen->view[1] = ui_last_panel(ui);
}

/* The maths, on the right: the lit part's box noted. */
static void maths_panel(Ui *ui, int lit, LabScrollSeen *seen)
{
    ui_panel_begin(ui, HUD_TOP_RIGHT, MARGIN, TOP, SIDE_W, "MATHS IN A SCROLL VIEW");
    ui_panel_max_height(ui, HEIGHT - 80.0f);
    ui_paragraph(ui, "A formula is a row like any other: it scrolls with the words round it.");
    ui_formula(ui, "\\frac{P^2}{a^3} = 1", NULL, NULL);
    ui_paragraph(ui, "A planet's year squared over its distance cubed is the same for every planet of the Sun.");
    ui_formula(ui, "E = \\frac{1}{2}mv^2 + mgh", NULL, NULL);
    ui_paragraph(ui, "The energy of a thrown stone: its motion and its height. The total stays the same as it "
                     "flies, if the air does not slow it.");
    ui_formula(ui, "\\omega = \\sqrt{\\frac{k}{m}}", NULL, NULL);
    ui_paragraph(ui, "A spring's swing: stiffer is faster, heavier is slower. Below, the law of gravity, whose "
                     "parts light up one by one; the panel scrolls to each as it lights.");
    UiFormula found;
    ui_formula(ui, "\\part{force}{F} = G \\frac{\\part{mass}{m_1 m_2}}{\\part{distance}{r}^2}", PARTS[lit], &found);
    (void)ui_formula_part(&found, PARTS[lit], &seen->lit);
    ui_panel_end(ui);
    seen->view[2] = ui_last_panel(ui);
}

static void lab_ui_scroll_pieces(Ui *ui, const LabScroll *s, LabScrollSet *set, LabScrollSeen *seen)
{
    SDL_zerop(seen);
    read_panel(ui, seen);
    list_panel(ui, set, seen);
    maths_panel(ui, s->lit, seen);
}

/* Whether the box 'b' lies within the view of 'v' (a unit of slack). */
static bool in_view(const UiScrollView *v, UiRect b)
{
    return b.h > 0.0f && b.y >= v->view.y - 1.0f && b.y + b.h <= v->view.y + v->view.h + 1.0f;
}

static void lab_ui_scroll_update(LabScroll *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabScrollSet set = s->set;
    const bool asked = set.jump;
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_ui_scroll_pieces(&s->ui, s, &set, &s->seen);
    ui_end(&s->ui);
    s->set = set;
    if (set.jump) s->jumped = true;
    if (s->jumped && !asked && in_view(&s->seen.view[1], s->seen.last_row)) s->end_shown = true;
    s->read_most = SDL_max(s->read_most, s->seen.view[0].scroll);
    /* The light steps on; a second after it came, its part should be in view. */
    if (++s->lit_ticks == (int)(LIT_TIME * (float)GAME_TICK_RATE)) {
        s->lit_ticks = 0;
        s->lit = (s->lit + 1) % LAB_SCROLL_PARTS;
    }
    if (s->lit_ticks == GAME_TICK_RATE && in_view(&s->seen.view[2], s->seen.lit)) s->lit_shown++;
}

static void lab_ui_scroll_draw(const LabScroll *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    Ui ui = s->ui;   /* the frame's pass ('s' is const): the copies are thrown away */
    LabScrollSet set = s->set;
    LabScrollSeen seen;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_ui_scroll_pieces(&ui, s, &set, &seen);
    ui_end(&ui);
}

static void lab_ui_scroll_bot(const LabScroll *s, Input *in, Uint64 tick)
{
    const Uint64 lap = tick % 600;
    in->mouse_seen = true;
    in->mouse_moved = true;
    in->wheel = 0.0f;
    in->mouse_down[INPUT_MOUSE_LEFT] = false;
    in->menu_y = 0.0f;
    if (lap < 160) {   /* the wheel over the long read, a notch now and then */
        in->mouse_x = MARGIN + SIDE_W * 0.5f;
        in->mouse_y = TOP + HEIGHT * 0.5f;
        if (lap % 16 == 8) in->wheel = -1.0f;
    } else if (lap < 260) {   /* TO THE END, pressed */
        const UiRect f = s->seen.foot;
        in->mouse_x = f.x + f.w * 0.5f;
        in->mouse_y = f.y + f.h * 0.5f;
        in->mouse_down[INPUT_MOUSE_LEFT] = lap >= 200 && lap < 204;
    } else if (lap < 340) {   /* the wheel back up over the list */
        in->mouse_x = (float)GAME_WIDTH * 0.5f;
        in->mouse_y = TOP + HEIGHT * 0.4f;
        if (lap % 20 == 10) in->wheel = 1.0f;
    } else {   /* the keys: the focus walked down */
        in->mouse_seen = false;
        in->mouse_moved = false;
        in->menu_y = (lap % 24 == 0 && lap < 500) ? 1.0f : 0.0f;
    }
}

/* The lab: the long read scrolled, TO THE END brought the last row into
 * view, the lit parts were scrolled to, and a frame's runs are cut to the
 * panels' views. The tests of the pieces are tests/test_ui_scroll.c. */
static void lab_ui_scroll_check(void)
{
    static LabRun run;
    static Renderer r;
    static Vertex batch[RENDERER_MAX_VERTICES];
    run_lab(&run, lab_find("ui_scroll"), 3, LAB_TEST_TICKS);
    const LabScroll *s = LAB_AS(LabScroll, &run.state);
    for (int i = 0; i < LAB_SCROLL_PANELS; i++) {
        const UiScrollView *v = &s->seen.view[i];
        CHECK(v->range > 0.0f && v->bar != 0u);   /* each panel's rows are taller than its room */
        CHECK(v->view.y >= v->box.y && v->view.y + v->view.h <= v->box.y + v->box.h);
    }
    CHECK(s->read_most > 50.0f);
    CHECK(s->jumped && s->end_shown);
    CHECK(s->lit_shown >= 3);
    /* A frame: every cut run is cut to one of the panels' views. */
    renderer_begin_collect(&r, batch, RENDERER_MAX_VERTICES);
    lab_ui_scroll_draw(s, &r, 1.0f, 0.0f);
    const RendererStats st = renderer_stats(&r);
    int cut = 0;
    for (Uint32 i = 0; i < st.runs; i++) {
        RenderClip c;
        if (!renderer_run_clip(&r, i, &c)) continue;
        cut++;
        bool matches = false;
        for (int k = 0; k < LAB_SCROLL_PANELS; k++) {
            const UiRect v = s->seen.view[k].view;
            matches |= SDL_fabsf(c.y - v.y) < 0.5f && SDL_fabsf(c.h - v.h) < 0.5f;
        }
        CHECK(matches);
    }
    CHECK(cut >= LAB_SCROLL_PANELS && st.dropped == 0);
    CHECK(s->ui.r == NULL);   /* no pointer kept between passes */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ui_scroll, LabScroll, "UI SCROLL", "PANELS TALLER THAN THEIR ROOM SCROLL: WHEEL, BAR, KEYS, A FOOT, A LIGHT", "ui", lab_ui_scroll_check);
