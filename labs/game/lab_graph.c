/* =============================================================================
 * game/lab_graph.c: the GRAPH lab: numbers over time in the interface (ui/ui_graph.h)
 *
 * What it shows: a damped spring (a weight on a spring, slowed by friction)
 * simulated a tick at a time, and one panel of the interface reading it:
 *   - a GRAPH of its position and its velocity against time (ui_graph):
 *     two waves a quarter of a swing apart, shrinking as the friction
 *     takes the energy away; the grid's numbers follow the range;
 *   - its PHASE PORTRAIT (ui_plot_xy): the position across, the velocity
 *     up. With no friction the point would go round one closed loop for
 *     ever; with friction it spirals inwards to the middle, faster the
 *     more friction there is;
 *   - a SLIDER for the damping (ui_slider, the interface's acting piece):
 *     at 0 the swing never dies, near 2 it creeps back with hardly a swing.
 * FIRE kicks the weight; when the swing has died away the lab starts it
 * again by itself, so there is always something to read.
 *
 * How the samples are kept: two UiSeries in the lab's state (ring buffers
 * of the last UI_SERIES_MAX samples, plain values: the state still holds
 * no pointer), one sample of each pushed by the update every tick. The
 * pieces are one function called by the update (the tick's pass: the
 * slider acts) and by the draw (the frame's pass: everything draws), as
 * lab_ui.c shows; the draw, handed the state as 'const', runs the pass on
 * a copy of the Ui and of the one number the slider may change.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_graph.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"

typedef struct LabGraph {
    Ui       ui;          /* the interface's own state: the focus, the pointer, the style */
    float    damping;     /* what the slider changes: the friction per unit of velocity, 1/s */
    float    x, v;        /* the weight's position (units) and velocity (units a second) */
    UiSeries position;    /* the last UI_SERIES_MAX positions, one a tick */
    UiSeries velocity;    /* ...and velocities */
    int      kicks;       /* how many times the weight was kicked, by FIRE or by the lab (the tests read it) */
    int      changes;     /* how many ticks the slider changed the damping */
} LabGraph;

/* Starts the lab: the weight pulled out to 1, a little damping. */
static void lab_graph_start(LabGraph *s, Uint64 seed);

/* One tick: the slider acts, FIRE kicks, the spring moves one step, and
 * the newest position and velocity are pushed into their series. */
static void lab_graph_update(LabGraph *s, const LabTick *t);

/* The panel: the graph, the phase portrait, the slider, a line of help. */
static void lab_graph_draw(const LabGraph *s, Renderer *r, float alpha, float time);

/* Walks the focus to the slider, moves it up and down with the keys, and
 * kicks the weight now and then. */
static void lab_graph_bot(const LabGraph *s, Input *in, Uint64 tick);

/* The lab's numbers: the spring (its stiffness, so one swing takes about
 * two seconds), the damping's start and range, a kick, when a swing counts
 * as dead; the panel's place and the plots' heights, screen units. */
static const float STIFFNESS     = 9.8696f;   /* (2 pi / 2 s)^2: the square of the swing's angular speed */
static const float DAMPING_START = 0.3f;
static const float DAMPING_MAX   = 2.0f;
static const float DAMPING_STEP  = 0.05f;
static const float KICK_SPEED    = 2.5f;
static const float DEAD_ENERGY   = 0.002f;    /* below this (x^2 + v^2 / stiffness) the lab pulls the weight out again */
static const float PANEL_WIDTH   = 900.0f;
static const float PANEL_TOP     = 110.0f;    /* below the labs' header strip */
static const float GRAPH_HEIGHT  = 220.0f;
static const float PHASE_HEIGHT  = 330.0f;
static const Color POSITION_COLOR = { 1.0f, 0.72f, 0.30f, 1.0f };   /* amber */
static const Color VELOCITY_COLOR = { 0.35f, 0.85f, 1.0f, 1.0f };   /* cyan */
static const Color PHASE_COLOR    = { 0.80f, 0.62f, 1.0f, 1.0f };   /* violet */

static void lab_graph_start(LabGraph *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);   /* the engine's default look, in the interface's layer: crisp lines */
    s->damping = DAMPING_START;
    s->x = 1.0f;
    ui_series_clear(&s->position);   /* already zero; said for the reader */
    ui_series_clear(&s->velocity);
}

/* The interface, whole. 's' is only read; the slider changes '*damping',
 * the caller's copy. True when it did (only ever in a tick's pass). */
static bool lab_graph_pieces(Ui *ui, const LabGraph *s, float *damping)
{
    const float left = ((float)GAME_WIDTH - PANEL_WIDTH) * 0.5f;
    ui_panel_begin_at(ui, vec2(left, PANEL_TOP), PANEL_WIDTH, "A DAMPED SPRING");
    /* An array of two pointers to series that are only read: 'const
     * UiSeries *const' (neither the series nor the array is changed). */
    const UiSeries *const lines[2] = { &s->position, &s->velocity };
    const Color colors[2] = { POSITION_COLOR, VELOCITY_COLOR };
    ui_graph(ui, "POSITION AND VELOCITY", lines, colors, 2, 0.0f, 0.0f, GRAPH_HEIGHT);
    ui_gap(ui, 6.0f);
    ui_plot_xy(ui, "PHASE PORTRAIT: VELOCITY AGAINST POSITION", &s->position, &s->velocity, PHASE_COLOR,
               0.0f, 0.0f, 0.0f, 0.0f, PHASE_HEIGHT);
    ui_gap(ui, 6.0f);
    const bool changed = ui_slider(ui, "DAMPING", damping, 0.0f, DAMPING_MAX, DAMPING_STEP);
    char text[48];
    snprintf(text, sizeof text, "%d", s->kicks);
    ui_row(ui, 2);
    ui_value(ui, "KICKS", text);
    ui_prompt(ui, "FIRE", "KICK");
    ui_panel_end(ui);
    return changed;
}

/* One step of the spring: the force pulls back towards 0 and the friction
 * against the velocity (the acceleration a = -k x - c v), the velocity
 * first and then the position with the new velocity: "semi-implicit
 * Euler", which keeps an undamped swing from growing. */
static void spring_step(LabGraph *s, float dt)
{
    const float a = -STIFFNESS * s->x - s->damping * s->v;
    s->v += a * dt;
    s->x += s->v * dt;
}

static void lab_graph_update(LabGraph *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    float damping = s->damping;   /* the tick's pass: the slider changes a copy, the update keeps it */
    ui_begin(&s->ui, NULL, &in, t->dt);
    if (lab_graph_pieces(&s->ui, s, &damping)) s->changes++;
    ui_end(&s->ui);
    s->damping = damping;

    const float energy = s->x * s->x + s->v * s->v / STIFFNESS;
    if (input_pressed(t->in, ACTION_FIRE) || energy < DEAD_ENERGY) {
        s->v += KICK_SPEED;
        s->kicks++;
        lab_emit(t, EVT_LAB_PING, s->kicks, (float)GAME_WIDTH * 0.5f);
    }
    spring_step(s, t->dt);
    ui_series_push(&s->position, s->x);
    ui_series_push(&s->velocity, s->v);
}

static void lab_graph_draw(const LabGraph *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* the graphs show ticks' samples: nothing to blend between two */
    (void)time;
    Ui ui = s->ui;                 /* the frame's pass ('s' is const): both copies are thrown away */
    float damping = s->damping;
    ui_begin(&ui, r, NULL, 0.0f);
    (void)lab_graph_pieces(&ui, s, &damping);
    ui_end(&ui);
}

static void lab_graph_bot(const LabGraph *s, Input *in, Uint64 tick)
{
    (void)s;   /* a pattern in time */
    const Uint64 at = tick % 600;   /* ten seconds a lap */
    in->menu_y = at < 3 ? 1.0f : 0.0f;                                   /* down once: the focus to the slider */
    in->menu_x = (at >= 120 && at < 180) ? 1.0f : (at >= 360 && at < 400) ? -1.0f : 0.0f;   /* more damping, then less */
    in->down[ACTION_FIRE] = (tick % 240) == 200;                         /* a kick every four seconds */
}

/* The GRAPH lab: the samples are kept a tick each, the slider is reached
 * by the keys and changes the damping, the swing stays bounded, and a
 * frame draws with no vertex lost (the engine's own checks of the pieces
 * and the arithmetic are tests/test_ui_graph.c). */
static void lab_graph_check(void)
{
    static LabRun run;   /* static: a LabRun holds the whole state arena */
    run_lab(&run, lab_find("graph"), 5, LAB_TEST_TICKS);
    const LabGraph *s = LAB_AS(LabGraph, &run.state);
    CHECK(s->position.count == SDL_min(LAB_TEST_TICKS, UI_SERIES_MAX) && s->velocity.count == s->position.count);
    CHECK(ui_series_latest(&s->position) == s->x && ui_series_latest(&s->velocity) == s->v);
    CHECK(s->changes > 0 && s->damping != DAMPING_START);   /* the bot moved the slider */
    CHECK(s->kicks > 0 && run.events_seen >= s->kicks);      /* each kick is an event (a sound) */
    float lo = 0.0f, hi = 0.0f;
    CHECK(ui_series_range(&s->position, 0, &lo, &hi) && lo < 0.0f && hi > 0.0f && lo > -3.0f && hi < 3.0f);
    CHECK(s->ui.r == NULL && s->ui.acting_pieces == 1);      /* no pointer kept between passes; the slider called */
    const RendererStats st = draw_lab(lab_find("graph"), &run.state);
    CHECK(st.dropped == 0 && st.vertices > 1000);            /* two lines, a trail, grids and words */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(graph, LabGraph, "GRAPH", "GRAPHS IN THE INTERFACE: A DAMPED SPRING OVER TIME AND ITS PHASE PORTRAIT. FIRE: KICK", "ui", lab_graph_check);
