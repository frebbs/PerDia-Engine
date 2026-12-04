/* =============================================================================
 * game/lab_ui.c: the UI lab: the interface's pieces (ui/ui.h), every one
 *
 * What it shows: two panels made of the engine's interface pieces. On the
 * left the READING pieces (a heading, words, a note, values, a bar, key
 * prompts); on the right the ACTING ones (a button, a switch, a slider, a
 * stepper, a choice of a few on one row, a list), which change this lab's
 * numbers: the readout on the left follows. Use the pointer (move, click,
 * drag the slider, the wheel over it) or the keys (the arrows walk the
 * focus down and up and change the piece in focus; Enter or FIRE
 * confirms). ALT swaps the two styles the engine carries: the neon one and
 * the clean one. MOVE LEFT makes the interface a READOUT and live again
 * (ui_set_enabled): shown, with nothing to press. The prompts name the
 * keys those actions are bound to NOW (ui/ui_keys.h): rebind one in the
 * settings and the prompt follows.
 *
 * How it uses the two passes (ui/ui.h, "THE TICK AND THE FRAME"): the
 * pieces are one function, called from the update with the tick's input
 * (they act: nothing is drawn) and from the draw with the renderer (they
 * draw: nothing is acted on). That function only READS the lab's state:
 * what the acting pieces may change is one small struct (LabUiSet), and
 * each pass hands them a copy of it on the stack. The update keeps its
 * copy; the draw, which is handed the state as 'const', throws its away
 * (ui/ui.h, "STATE THE DRAW MUST NOT WRITE").
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns
 * (the Ui's renderer pointer is NULL between passes), zeroed before start.
 *
 * Three parts, as every lab has: start / update (the rules: here, the
 * interface's pieces acting on the tick's input), draw (the same pieces
 * drawing) and the bot. The pieces are ONE function, lab_ui_pieces, called
 * by both: that is how an interface is written on ui/ui.h. It reads the
 * lab's state as 'const' and changes only the small struct it is handed,
 * so the draw, whose state is const, calls it as freely as the update.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_keys.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/renderer_patch.h"   /* renderer_mark: counting the interface's vertices */

/* The views of the lab's choice, in the order of its segments. An enum, to
 * show how a piece that takes an 'int *' chooses one (lab_ui.c). */
typedef enum LabUiView {
    LAB_UI_VIEW_ORBIT,
    LAB_UI_VIEW_MAP,
    LAB_UI_VIEW_FIRST,
    LAB_UI_VIEWS,   /* how many there are */
} LabUiView;

/* What the acting pieces may change: all of it, in one plain struct, so a
 * pass can be handed a copy. */
typedef struct LabUiSet {
    int       pings;    /* how many times the button was pressed (the tests read it) */
    bool      assist;   /* the switch */
    float     thrust;   /* the slider, 0..1 */
    int       crew;     /* the stepper, 1..9 */
    LabUiView view;     /* the choice */
    int       target;   /* the list's chosen row */
} LabUiSet;

typedef struct LabUi {
    Ui         ui;       /* the interface's own state: the focus, the pointer, the style in use, live or not */
    UiKeyNames keys;     /* the names of the keys the actions are bound to, read every tick (ui/ui_keys.h) */
    LabUiSet   set;      /* what the acting pieces show and change */
    bool       clean;    /* the clean style is in use (false: the neon one) */
    float      fuel;     /* the bar: drains with the thrust, fills again when empty */
    int        changes;  /* how many ticks any acting piece returned true */
} LabUi;

/* Starts the lab: the neon style, half thrust, a crew of three, full fuel. */
static void lab_ui_start(LabUi *s, Uint64 seed);

/* One tick: the pieces act on the tick's input; ALT swaps the style, MOVE
 * LEFT makes the interface a readout or live again; the fuel drains. */
static void lab_ui_update(LabUi *s, const LabTick *t);

/* The two panels, and under them how many vertices they took. */
static void lab_ui_draw(const LabUi *s, Renderer *r, float alpha, float time);

/* Walks the focus with the keys, confirms, moves the pointer over the
 * acting panel and clicks, drags the slider, swaps the style now and then,
 * and twice in a lap makes the interface a readout for a second or two. */
static void lab_ui_bot(const LabUi *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float MARGIN      = 120.0f;   /* the panels' distance from the side edges */
static const float READ_WIDTH  = 620.0f;
static const float ACT_WIDTH   = 620.0f;
static const float FUEL_RATE   = 0.12f;    /* the tank's share burnt a second at full thrust */
static const float FUEL_LOW    = 0.25f;    /* below this the bar is in the warning colour */
static const float COUNT_Y     = 150.0f;   /* the vertex count's distance from the bottom edge */

/* The choice's segments, in LabUiView's order, and the list's rows.
 * 'static const char *const': tables of pointers to texts, neither ever changed. */
static const char *const VIEWS[LAB_UI_VIEWS] = { "ORBIT", "MAP", "FIRST PERSON" };
static const char *const TARGETS[] = { "STATION K-9", "THE MOON", "A BEACON" };
enum { TARGET_COUNT = sizeof TARGETS / sizeof TARGETS[0] };   /* bytes of the table / bytes of one pointer */

static void lab_ui_start(LabUi *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    const UiStyle neon = ui_style_neon();
    ui_init(&s->ui, &neon);
    s->set.thrust = 0.5f;
    s->set.crew = 3;
    s->fuel = 1.0f;
}

/* The panel of pieces that only read: the state is 'const' here. */
static void read_panel(Ui *ui, const LabUi *s)
{
    char text[48];   /* snprintf never writes past 'sizeof text' bytes */
    ui_panel_begin(ui, HUD_MIDDLE_LEFT, MARGIN, 0.0f, READ_WIDTH, "PIECES TO READ");
    ui_label(ui, "A ROW OF WORDS, FITTED TO ITS PANEL");
    ui_note(ui, ui_enabled(ui) ? "LIVE: THE PIECES ON THE RIGHT CAN BE USED" : "A READOUT: NOTHING ON THE RIGHT CAN BE PRESSED",
            ui_enabled(ui) ? UI_ROLE_DIM : UI_ROLE_ACCENT);
    snprintf(text, sizeof text, "%d", s->set.pings);
    ui_value(ui, "PINGS", text);
    snprintf(text, sizeof text, "%d ABOARD", s->set.crew);
    ui_value(ui, "CREW", text);
    ui_value(ui, "VIEW", VIEWS[SDL_clamp((int)s->set.view, 0, LAB_UI_VIEWS - 1)]);
    ui_value(ui, "TARGET", TARGETS[SDL_clamp(s->set.target, 0, TARGET_COUNT - 1)]);
    ui_bar(ui, "FUEL", s->fuel, FUEL_LOW);
    if (s->fuel < FUEL_LOW) ui_note(ui, "FUEL LOW", UI_ROLE_WARN);
    ui_gap(ui, 10.0f);
    ui_row(ui, 2);
    ui_prompt(ui, "UP DOWN", "FOCUS");   /* fixed keys: their names are typed */
    ui_prompt(ui, "LEFT RIGHT", "CHANGE");
    ui_row(ui, 2);
    ui_prompt_action(ui, &s->keys, ACTION_FIRE, "CONFIRM");   /* a player's own keys: named from the bindings */
    ui_prompt_action(ui, &s->keys, ACTION_ALT, "STYLE");
    ui_prompt_action(ui, &s->keys, ACTION_MOVE_LEFT, "LIVE OR A READOUT");
    ui_panel_end(ui);
}

/* The interface, whole. 's' is only read; what the acting pieces change is
 * '*set', the caller's copy of s->set. In a tick's pass they change it and
 * true is returned if any did; in a frame's pass they only draw. */
static bool lab_ui_pieces(Ui *ui, const LabUi *s, LabUiSet *set)
{
    read_panel(ui, s);

    bool changed = false;
    ui_panel_begin(ui, HUD_MIDDLE_RIGHT, MARGIN, 0.0f, ACT_WIDTH, "PIECES TO ACT ON");
    if (ui_button(ui, "PING")) {
        set->pings++;
        changed = true;
    }
    changed |= ui_toggle(ui, "ASSIST", &set->assist);
    changed |= ui_slider(ui, "THRUST", &set->thrust, 0.0f, 1.0f, 0.05f);
    changed |= ui_stepper(ui, "CREW", &set->crew, 1, 9);
    int view = (int)set->view;   /* an enum's value in an int the piece can point at */
    if (ui_choice(ui, "VIEW", VIEWS, LAB_UI_VIEWS, &view)) {
        set->view = (LabUiView)view;
        changed = true;
    }
    ui_heading(ui, "TARGET");
    changed |= ui_list(ui, TARGETS, TARGET_COUNT, &set->target);
    ui_panel_end(ui);
    return changed;
}

static void lab_ui_update(LabUi *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_ALT)) {
        s->clean = !s->clean;
        const UiStyle style = s->clean ? ui_style_clean() : ui_style_neon();
        ui_set_style(&s->ui, &style);
    }
    /* Live, or a readout: shown, with nothing hot, in focus or to press. */
    if (input_pressed(t->in, ACTION_MOVE_LEFT)) ui_set_enabled(&s->ui, !ui_enabled(&s->ui));
    ui_key_names_read(&s->keys, t->in);   /* the update: the keys as they are bound now */

    /* The tick's pass: no renderer, this tick's input. Every result is
     * applied here, in the update, so the lab replays the same. */
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabUiSet set = s->set;   /* the tick's pass: the pieces change a copy, the update keeps it */
    ui_begin(&s->ui, NULL, &in, t->dt);
    const bool changed = lab_ui_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    if (set.pings != s->set.pings) lab_emit(t, EVT_LAB_PING, set.pings, (float)GAME_WIDTH - MARGIN - ACT_WIDTH * 0.5f);
    s->set = set;
    if (changed) s->changes++;

    s->fuel -= s->set.thrust * FUEL_RATE * t->dt;
    if (s->fuel <= 0.0f) s->fuel = 1.0f;
}

static void lab_ui_draw(const LabUi *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between two ticks */
    (void)time;
    /* The frame's pass: the same pieces, drawing. 's' is const (a draw only
     * reads): the pass runs on a copy of the Ui, a plain value, and the
     * pieces point at a copy of the values, which they never write here. */
    Ui ui = s->ui;           /* the frame's pass ('s' is const): both copies are thrown away */
    LabUiSet set = s->set;
    const Uint32 before = renderer_mark(r);
    ui_begin(&ui, r, NULL, 0.0f);
    (void)lab_ui_pieces(&ui, s, &set);
    const int pieces = ui.pieces, acting = ui.acting_pieces;
    char text[96];
    snprintf(text, sizeof text, "%d PIECES (%d TO ACT ON) IN %u VERTICES", pieces, acting, (unsigned)(renderer_mark(r) - before));
    ui_text_at(&ui, HUD_BOTTOM_CENTRE, 0.0f, COUNT_Y, text, UI_ROLE_DIM);
    ui_end(&ui);
}

static void lab_ui_bot(const LabUi *s, Input *in, Uint64 tick)
{
    (void)s;   /* a pattern in time: the pieces under it do the rest */
    const Uint64 phase = (tick / 150) % 4;   /* 2.5 seconds each: keys, pointer, a drag, keys again */
    const Uint64 at = tick % 150;
    if (phase == 0 || phase == 3) {
        /* The keys: down every half second, confirm between, right held a while. */
        in->menu_y = (at % 30) < 3 ? 1.0f : 0.0f;
        in->down[ACTION_FIRE] = (at % 30) == 15;
        in->menu_x = (phase == 3 && at % 30 >= 20) ? 1.0f : 0.0f;
    } else {
        /* The pointer: down the acting panel's rows and back, clicking; in
         * the third phase held down while it sweeps across (the slider's track). */
        const float sweep = (float)at / 150.0f;
        in->mouse_seen = true;
        in->mouse_moved = true;
        in->mouse_x = (float)GAME_WIDTH - MARGIN - ACT_WIDTH * (phase == 2 ? 0.9f - 0.8f * sweep : 0.5f);
        in->mouse_y = (float)GAME_HEIGHT * 0.5f + (phase == 2 ? -10.0f : -200.0f + 400.0f * sweep);
        in->mouse_down[INPUT_MOUSE_LEFT] = phase == 2 ? (at > 10 && at < 140) : (at % 25) < 3;
    }
    in->down[ACTION_ALT] = (tick % 400) >= 200 && (tick % 400) < 202;   /* the other style every few seconds */
    /* A readout for a second in each style, then live again: four taps a lap of 800 ticks. */
    const Uint64 lap = tick % 800;
    in->down[ACTION_MOVE_LEFT] = (lap >= 120 && lap < 122) || (lap >= 180 && lap < 182) || (lap >= 470 && lap < 472) || (lap >= 530 && lap < 532);
}

/* The UI lab: its bot's keys and pointer reach the acting pieces (the
 * engine's own checks of ui/ui.h are tests/test_ui.c). */
static void lab_ui_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui"), 5, LAB_TEST_TICKS);
    const LabUi *s = LAB_AS(LabUi, &run.state);
    CHECK(s->set.pings > 0 && s->changes > s->set.pings);   /* the button, and other pieces too */
    CHECK(s->set.thrust != 0.5f && s->ui.focus != 0);   /* the slider moved; a piece has the focus */
    CHECK(s->ui.r == NULL && s->ui.acting_pieces == 8); /* no pointer kept between passes; every acting piece called */
    CHECK(ui_enabled(&s->ui) && ui_key_name(&s->keys, ACTION_ALT)[0] != '\0');   /* live again after two readouts; the prompts' keys were read */
    CHECK(run.events_seen >= s->set.pings);               /* each ping is an event (a sound) */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(ui, LabUi, "UI", "THE INTERFACE: PIECES TO READ AND TO ACT ON - POINTER AND KEYS. ALT: STYLE", "ui", lab_ui_check);
