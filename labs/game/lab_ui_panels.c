/* =============================================================================
 * game/lab_ui_panels.c: the UI PANELS lab: the interface's size, and panels
 * a person moves and folds (ui/ui.h: ui_set_scale, ui_panel_begin_movable)
 *
 * What it shows: three panels over a plain field, as a tool's HUD would
 * hang them (top left, top right, bottom left). Each one's TITLE is a
 * handle: press on it and drag, and the panel follows the pointer, kept
 * inside the picture. The mark at the title's right end (a minus) FOLDS
 * the panel to its title alone; a plus opens it again. The arrows reach
 * the marks too, and Enter or FIRE folds. The SIZE slider sets the whole
 * interface's size (0.5 .. 1.5): smaller panels, more of the world in
 * sight. RESET puts every panel back where it hangs, open.
 *
 * How it keeps its places: each panel's UiPanelPlace is part of the small
 * struct the acting pieces may change (LabPanelsSet), handed to the
 * pieces as a copy in each pass, as lab_ui.c does: the update keeps its
 * copy, the draw throws its away (ui/ui.h, "STATE THE DRAW MUST NOT WRITE").
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns
 * (the Ui keeps none between passes), zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"

enum { LAB_PANELS = 3 };   /* the three panels, in the order they are called */

/* What the acting pieces may change: the panels' places, the size, a switch. */
typedef struct LabPanelsSet {
    UiPanelPlace place[LAB_PANELS];
    float        size;      /* the interface's size (ui_set_scale) */
    bool         grid;      /* the switch: the field's grid shown */
} LabPanelsSet;

typedef struct LabPanels {
    Ui           ui;
    LabPanelsSet set;
    int          moves;     /* ticks on which a panel's place changed (the check reads them) */
    int          folds;     /* times a panel was folded */
} LabPanels;

/* Starts the lab: every panel where it hangs, open, at size 1. */
static void lab_ui_panels_start(LabPanels *s, Uint64 seed);

/* One tick: the pieces act on the tick's input; the size goes into force. */
static void lab_ui_panels_update(LabPanels *s, const LabTick *t);

/* The field and the three panels. */
static void lab_ui_panels_draw(const LabPanels *s, Renderer *r, float alpha, float time);

/* Drags the first panel by its title and back, folds and opens the second,
 * and moves the size slider with the keys now and then. */
static void lab_ui_panels_bot(const LabPanels *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units. */
static const float MARGIN = 110.0f;   /* clear of the labs' own words at the top */
static const float WIDTH  = 460.0f;
static const float GRID   = 120.0f;   /* the field's grid spacing */
static const char *const TITLES[LAB_PANELS] = { "CONTROLS", "WHAT IT SHOWS", "READOUT" };
static const HudAnchor ANCHORS[LAB_PANELS] = { HUD_TOP_LEFT, HUD_TOP_RIGHT, HUD_BOTTOM_LEFT };

static void lab_ui_panels_start(LabPanels *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    s->set.size = 1.0f;
    s->set.grid = true;
}

/* The three panels. 's' is only read; '*set' is the pass's copy. */
static void lab_ui_panels_pieces(Ui *ui, const LabPanels *s, LabPanelsSet *set)
{
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    if (ui_panel_begin_movable(ui, &set->place[0], ANCHORS[0], MARGIN, MARGIN, WIDTH, TITLES[0])) {
        (void)ui_slider(ui, "SIZE", &set->size, 0.5f, 1.5f, 0.05f);
        (void)ui_toggle(ui, "GRID", &set->grid);
        if (ui_button(ui, "RESET")) {
            for (int i = 0; i < LAB_PANELS; i++) set->place[i] = (UiPanelPlace){ 0 };
        }
    }
    ui_panel_end(ui);
    if (ui_panel_begin_movable(ui, &set->place[1], ANCHORS[1], MARGIN, MARGIN, WIDTH, TITLES[1])) {
        ui_paragraph(ui, "Drag a panel by its title to move it. The mark at the right of the title folds it to the "
                         "title alone, and opens it again. SIZE makes the whole interface smaller or bigger.");
    }
    ui_panel_end(ui);
    if (ui_panel_begin_movable(ui, &set->place[2], ANCHORS[2], MARGIN, MARGIN, WIDTH, TITLES[2])) {
        snprintf(text, sizeof text, "%.2f", (double)ui_scale(ui));
        ui_value(ui, "SIZE IN FORCE", text);
        snprintf(text, sizeof text, "%d", s->moves);
        ui_value(ui, "TICKS A PANEL MOVED", text);
        snprintf(text, sizeof text, "%d", s->folds);
        ui_value(ui, "FOLDS", text);
    }
    ui_panel_end(ui);
}

static void lab_ui_panels_update(LabPanels *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabPanelsSet set = s->set;   /* the tick's pass: the pieces change a copy, the update keeps it */
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_ui_panels_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    bool moved = false;
    for (int i = 0; i < LAB_PANELS; i++) {
        moved |= set.place[i].dx != s->set.place[i].dx || set.place[i].dy != s->set.place[i].dy;
        if (set.place[i].folded && !s->set.place[i].folded) s->folds++;
    }
    if (moved) s->moves++;
    s->set = set;
    ui_set_scale(&s->ui, s->set.size);   /* in force from the next pass, both kinds */
}

static void lab_ui_panels_draw(const LabPanels *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    if (s->set.grid) {   /* a field to see past the panels */
        const Color line = { 0.15f, 0.3f, 0.45f, 1.0f };
        for (int i = 1; (float)i * GRID < (float)GAME_WIDTH; i++) {
            renderer_rect(r, vec2((float)i * GRID, (float)GAME_HEIGHT * 0.5f), 2.0f, (float)GAME_HEIGHT, line);
        }
        for (int i = 1; (float)i * GRID < (float)GAME_HEIGHT; i++) {
            renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)i * GRID), (float)GAME_WIDTH, 2.0f, line);
        }
    }
    Ui ui = s->ui;               /* the frame's pass ('s' is const): both copies are thrown away */
    LabPanelsSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_ui_panels_pieces(&ui, s, &set);
    ui_end(&ui);
}

static void lab_ui_panels_bot(const LabPanels *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 lap = tick % 600, at = lap % 150;
    const UiStyle st = ui_style_holo();
    const float title_y = MARGIN + st.padding + st.text_heading * 0.8f;
    in->mouse_seen = true;
    in->mouse_moved = true;
    if (lap < 150) {
        /* The first panel taken by its title, dragged right and down, and let go. */
        const float sweep = SDL_clamp(((float)at - 10.0f) / 100.0f, 0.0f, 1.0f);
        in->mouse_x = MARGIN + 120.0f + 500.0f * sweep;
        in->mouse_y = title_y + 300.0f * sweep;
        in->mouse_down[INPUT_MOUSE_LEFT] = at > 5 && at < 120;
    } else if (lap < 300) {
        /* The second panel's fold mark, clicked twice: folded, then open. */
        const float side = st.text_heading * 1.6f;
        in->mouse_x = (float)GAME_WIDTH - MARGIN - st.padding - side * 0.5f;
        in->mouse_y = MARGIN + st.padding + side * 0.5f;
        in->mouse_down[INPUT_MOUSE_LEFT] = (at > 20 && at < 24) || (at > 90 && at < 94);
    } else {
        /* The keys: the focus walked down to the size slider, then right a while. */
        in->mouse_seen = false;
        in->mouse_moved = false;
        in->menu_y = (lap == 310 || lap == 320) ? 1.0f : 0.0f;
        in->menu_x = (lap > 340 && lap < 380) ? 1.0f : 0.0f;
    }
}

/* The lab: a panel was dragged (and moved on many ticks), one was folded
 * and opened again, the size changed; the tests of ui_panel_begin_movable
 * are tests/test_ui_panel.c. */
static void lab_ui_panels_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_panels"), 3, LAB_TEST_TICKS);
    const LabPanels *s = LAB_AS(LabPanels, &run.state);
    CHECK(s->moves > 10 && s->folds >= 1);
    CHECK(!s->set.place[1].folded);
    CHECK(s->ui.r == NULL && s->ui.panel.place == NULL);   /* no pointer kept between passes */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ui_panels, LabPanels, "UI PANELS", "PANELS A PERSON MOVES AND FOLDS, AND THE INTERFACE'S SIZE", "ui", lab_ui_panels_check);
