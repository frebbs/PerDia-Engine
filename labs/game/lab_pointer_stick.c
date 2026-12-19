/* =============================================================================
 * game/lab_pointer_stick.c: the POINTER STICK lab (input/pointer_stick.h,
 * and switching mouse-look on and off while running: GAME_MOUSE_LOOK_ON)
 *
 * What it shows: steering by the pointer's PLACE, as a joystick's tilt. A
 * star field scrolls as a craft at the screen's middle turns; the pointer
 * is a reticle, and how far it sits from the middle sets how fast the
 * field turns. Two rings round the middle mark the dead zone (no turn
 * inside) and the reach (a full turn from there out); a line joins the
 * middle to the reticle. The two outputs (-1..1) are printed, and a graph
 * in the corner draws the response curve with the pointer's place on it.
 *   - moving the pointer (a trackpad: the finger rests to hold a turn)
 *     steers; MOVE (WASD) adds to it, as keys add to a game's stick;
 *   - FIRE steps the curve (1, 1.5, 2, 3: straight to gentle near the middle);
 *   - ALT switches to MOUSE-LOOK and back, live: the pointer is captured
 *     and its MOTION turns instead (a swipe turns once), the way a
 *     mouse-look game reads it.
 * The bot moves the pointer in a figure eight, steps the curve now and
 * then, and spends part of each round in mouse-look.
 *
 * State rules (game/lab_hello.c): fixed size, no owned pointer; the stars
 * are made once from the seed in start.
 *
 * The rules read the pointer two ways, as a game would:
 *   pointer stick: pointer_stick_from_input (input/pointer_stick.h): the
 *     pointer's place about the screen's middle, through the dead zone, the
 *     reach and the curve, to -1..1 on each axis;
 *   mouse-look: Input.mouse_dx / mouse_dy, the motion since the last tick,
 *     scaled and clamped to the same -1..1.
 * Which one is the lab's choice (ALT), and the engine follows it: the lab
 * writes it through LabTick.mouse_look, game/world.c answers the engine's
 * GAME_MOUSE_LOOK_ON hook with it, and the App captures or frees the
 * pointer on the next tick.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "core/math.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/rng.h"
#include "input/pointer_stick.h"
#include "render/font.h"
#include "render/neon.h"

enum { LAB_POINTER_STICK_STARS = 120 };

typedef struct LabPointerStick {
    float star_x[LAB_POINTER_STICK_STARS];     /* each star's place on a 1920 x 1080 sheet that wraps */
    float star_y[LAB_POINTER_STICK_STARS];
    float star_depth[LAB_POINTER_STICK_STARS]; /* 0.25..1: near stars move faster and shine brighter */
    float scroll_x, scroll_y;                  /* how far the view has turned, screen units (wrapped) */
    float prev_scroll_x, prev_scroll_y;        /* last tick's, for smooth drawing */
    Vec2  steer;                               /* this tick's output, -1..1 each */
    Vec2  stick;                               /* the pointer stick's part of it (before MOVE) */
    Vec2  pointer;                             /* the pointer's place this tick, screen units */
    float bank, prev_bank;                     /* the craft's lean, following steer.x */
    int   curve;                               /* which of the lab's curves (FIRE steps it) */
    bool  mouse_look;                          /* true: the pointer is captured, its motion turns */
    bool  seen;                                /* the pointer has moved since the lab opened */
    int   switches;                            /* how many times ALT switched the mode (the tests read it) */
} LabPointerStick;

/* Makes the stars from 'seed'; the pointer stick, the first curve. */
static void lab_pointer_stick_start(LabPointerStick *s, Uint64 seed);

/* One tick: ALT switches the mode, FIRE the curve; the steer from the
 * pointer's place (or its motion), plus MOVE; the view turns by it. */
static void lab_pointer_stick_update(LabPointerStick *s, const LabTick *t);

/* The stars, the rings, the reticle and its line, the craft, the outputs
 * and the response graph. */
static void lab_pointer_stick_draw(const LabPointerStick *s, Renderer *r, float alpha, float time);

/* Moves the pointer in a figure eight (in mouse-look: the same path's
 * motion), taps FIRE now and then and spends a part of each round in
 * mouse-look. */
static void lab_pointer_stick_bot(const LabPointerStick *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, seconds and radians. */
static const float DEAD        = 60.0f;    /* the dead zone's radius round the middle */
static const float REACH       = 420.0f;   /* from the middle to a full turn */
static const float CURVES[]    = { 1.0f, 1.5f, 2.0f, 3.0f };   /* FIRE steps through these */
enum { CURVE_COUNT = sizeof CURVES / sizeof CURVES[0] };          /* bytes of the table / bytes of one */
static const float TURN_SPEED  = 900.0f;   /* the star field's scroll at a full turn, units a second */
static const float LOOK_GAIN   = 0.08f;    /* mouse-look: a full turn for 12.5 pixels of motion in a tick */
static const float BANK_RATE   = 6.0f;     /* how fast the craft's lean follows the steer, per second */
static const float BANK_MAX    = 0.6f;     /* its lean at a full turn, radians */
static const float FIELD_TOP   = 100.0f;   /* the stars stay under the header strip */
static const float LINE_WIDTH  = 2.5f;
static const float TEXT_SIZE   = 26.0f;
static const float HELP_SIZE   = 22.0f;
static const float HELP_Y      = 290.0f;   /* the help line, under the outputs (the demo's strip is at the bottom) */
static const float GRAPH_X     = 1440.0f;  /* the response graph's bottom-left corner */
static const float GRAPH_Y     = 960.0f;
static const float GRAPH_W     = 400.0f;
static const float GRAPH_H     = 200.0f;
static const int   GRAPH_STEPS = 40;
/* The bot's figure eight: across and down, about the middle. */
static const float EIGHT_W     = 560.0f;
static const float EIGHT_H     = 300.0f;
static const float EIGHT_TICKS = 360.0f;   /* ticks for one round of the eight */

/* Colours: art direction, so they stay in code. */
static const Color STAR    = { 0.75f, 0.85f, 1.0f, 1.0f };
static const Color DEAD_C  = { 1.0f, 0.35f, 0.55f, 0.8f };
static const Color REACH_C = { 0.3f, 0.9f, 1.0f, 0.8f };
static const Color AIM     = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color CRAFT   = { 0.45f, 1.0f, 0.55f, 1.0f };
static const Color TEXT    = { 0.8f, 0.9f, 1.0f, 1.0f };
static const Color HELP    = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color LOOK_C  = { 1.0f, 0.45f, 0.3f, 1.0f };

/* The screen's middle: the stick's centre and the craft's place. */
static Vec2 middle(void)
{
    return vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
}

/* 'v' brought into 0..span (fmod keeps the sign of 'v': add span once). */
static float wrap(float v, float span)
{
    const float m = SDL_fmodf(v, span);
    return m < 0.0f ? m + span : m;
}

static void lab_pointer_stick_start(LabPointerStick *s, Uint64 seed)
{
    /* A generator of its own for the stars, so they are made once here
     * from the seed (the tick's generator is only handed to update). */
    Rng rng;
    rng_seed(&rng, seed, 11u);
    for (int i = 0; i < LAB_POINTER_STICK_STARS; i++) {
        s->star_x[i] = rng_float_range(&rng, 0.0f, (float)GAME_WIDTH);
        s->star_y[i] = rng_float_range(&rng, 0.0f, (float)GAME_HEIGHT - FIELD_TOP);
        s->star_depth[i] = rng_float_range(&rng, 0.25f, 1.0f);
    }
    s->pointer = middle();
    s->curve = 1;   /* 1.5: the engine's default */
}

/* This tick's steer from the pointer: its place, or in mouse-look its motion. */
static Vec2 read_pointer(LabPointerStick *s, const Input *in)
{
    if (s->mouse_look) {
        return vec2(clampf(in->mouse_dx * LOOK_GAIN, -1.0f, 1.0f), clampf(in->mouse_dy * LOOK_GAIN, -1.0f, 1.0f));
    }
    if (in->mouse_moved) s->seen = true;
    if (!s->seen) return vec2(0.0f, 0.0f);   /* not moved since the lab opened (or since mouse-look) */
    s->pointer = vec2(in->mouse_x, in->mouse_y);
    const PointerStickStyle style = { .dead = DEAD, .reach = REACH, .curve = CURVES[s->curve] };
    return pointer_stick_from_input(in, &style);
}

static void lab_pointer_stick_update(LabPointerStick *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_scroll_x = s->scroll_x;
    s->prev_scroll_y = s->scroll_y;
    s->prev_bank = s->bank;

    if (input_pressed(in, ACTION_ALT)) {
        s->mouse_look = !s->mouse_look;
        s->seen = false;   /* back to the stick: wait for the pointer to move, wherever it reappears */
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->mouse_look ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (t->mouse_look != NULL) *t->mouse_look = s->mouse_look;   /* the engine captures the pointer on the next tick */
    if (input_pressed(in, ACTION_FIRE)) {
        s->curve = (s->curve + 1) % CURVE_COUNT;
        lab_emit(t, EVT_LAB_PING, s->curve + 2, (float)GAME_WIDTH * 0.5f);
    }

    s->stick = read_pointer(s, in);
    /* MOVE adds to the pointer's ask, as a game's keys add to its stick. */
    s->steer.x = clampf(s->stick.x + in->move_x, -1.0f, 1.0f);
    s->steer.y = clampf(s->stick.y + in->move_y, -1.0f, 1.0f);

    /* Turning right moves the stars left: the view turns, the field slides. */
    s->scroll_x = wrap(s->scroll_x + s->steer.x * TURN_SPEED * t->dt, (float)GAME_WIDTH);
    s->scroll_y = wrap(s->scroll_y + s->steer.y * TURN_SPEED * t->dt, (float)GAME_HEIGHT - FIELD_TOP);
    if (SDL_fabsf(s->scroll_x - s->prev_scroll_x) > (float)GAME_WIDTH * 0.5f) s->prev_scroll_x = s->scroll_x;   /* wrapped: no smear back */
    if (SDL_fabsf(s->scroll_y - s->prev_scroll_y) > ((float)GAME_HEIGHT - FIELD_TOP) * 0.5f) s->prev_scroll_y = s->scroll_y;
    s->bank += (s->steer.x * BANK_MAX - s->bank) * SDL_min(1.0f, BANK_RATE * t->dt);
}

/* The stars: each slides by the scroll times its depth (near ones faster),
 * wrapping round the sheet, as a short streak along the motion. */
static void draw_stars(const LabPointerStick *s, Renderer *r, float alpha)
{
    const float sx = s->prev_scroll_x + (s->scroll_x - s->prev_scroll_x) * alpha;
    const float sy = s->prev_scroll_y + (s->scroll_y - s->prev_scroll_y) * alpha;
    const float h = (float)GAME_HEIGHT - FIELD_TOP;
    for (int i = 0; i < LAB_POINTER_STICK_STARS; i++) {
        const float d = s->star_depth[i];
        const Vec2 p = vec2(wrap(s->star_x[i] - sx * d, (float)GAME_WIDTH), FIELD_TOP + wrap(s->star_y[i] - sy * d, h));
        const Vec2 tail = vec2(p.x + s->steer.x * 30.0f * d, p.y + s->steer.y * 30.0f * d);
        neon_line(r, p, tail, 1.0f + 2.0f * d, color_scale(STAR, 0.3f + 0.7f * d));
    }
}

/* The dead zone and the reach as rings, the line from the middle to the
 * reticle, the reticle, and the craft leaning into the turn. */
static void draw_stick(const LabPointerStick *s, Renderer *r, float alpha, float time)
{
    const Vec2 mid = middle();
    const float dim = s->mouse_look ? 0.25f : 1.0f;   /* mouse-look: the place means nothing */
    neon_ring(r, mid, DEAD, 40, LINE_WIDTH, color_scale(DEAD_C, dim));
    neon_ring(r, mid, REACH, 96, LINE_WIDTH, color_scale(REACH_C, dim));
    if (!s->mouse_look) {
        const float on = vec2_length(s->stick);
        neon_line(r, mid, s->pointer, LINE_WIDTH, color_scale(AIM, 0.35f + 0.65f * on));
        neon_ngon(r, s->pointer, 18.0f, 4, SDL_PI_F * 0.25f, LINE_WIDTH, AIM);
        neon_line(r, vec2(s->pointer.x - 30.0f, s->pointer.y), vec2(s->pointer.x - 12.0f, s->pointer.y), LINE_WIDTH, AIM);
        neon_line(r, vec2(s->pointer.x + 12.0f, s->pointer.y), vec2(s->pointer.x + 30.0f, s->pointer.y), LINE_WIDTH, AIM);
    } else {
        neon_ring(r, mid, 120.0f + 10.0f * SDL_sinf(time * 4.0f), 48, LINE_WIDTH, color_scale(LOOK_C, 0.7f));
    }
    /* The craft: an arrowhead nudged towards the turn and leaning into it. */
    const float bank = s->prev_bank + (s->bank - s->prev_bank) * alpha;
    const Vec2 at = vec2(mid.x + s->steer.x * 40.0f, mid.y + s->steer.y * 40.0f);
    const float c = SDL_cosf(bank), sn = SDL_sinf(bank);
    const Vec2 shape[4] = { { 0.0f, -46.0f }, { 34.0f, 30.0f }, { 0.0f, 14.0f }, { -34.0f, 30.0f } };
    Vec2 pts[4];   /* the shape turned by the lean: a local array, read during neon_poly only */
    for (int i = 0; i < 4; i++) {
        pts[i] = vec2(shape[i].x * c - shape[i].y * sn, shape[i].x * sn + shape[i].y * c);
    }
    neon_poly(r, pts, 4, at, LINE_WIDTH * 1.2f, CRAFT);
}

/* The response curve: the share of a full turn (up) by the distance from
 * the middle (across, to 1.25 x the reach), the dead zone and reach marked,
 * and a dot at the pointer's distance. */
static void draw_graph(const LabPointerStick *s, Renderer *r)
{
    const PointerStickStyle style = { .dead = DEAD, .reach = REACH, .curve = CURVES[s->curve] };
    const float far = REACH * 1.25f;
    neon_line(r, vec2(GRAPH_X, GRAPH_Y), vec2(GRAPH_X + GRAPH_W, GRAPH_Y), 1.5f, HELP);
    neon_line(r, vec2(GRAPH_X, GRAPH_Y), vec2(GRAPH_X, GRAPH_Y - GRAPH_H), 1.5f, HELP);
    neon_line(r, vec2(GRAPH_X + GRAPH_W * DEAD / far, GRAPH_Y), vec2(GRAPH_X + GRAPH_W * DEAD / far, GRAPH_Y - GRAPH_H), 1.0f, color_scale(DEAD_C, 0.6f));
    neon_line(r, vec2(GRAPH_X + GRAPH_W * REACH / far, GRAPH_Y), vec2(GRAPH_X + GRAPH_W * REACH / far, GRAPH_Y - GRAPH_H), 1.0f, color_scale(REACH_C, 0.6f));
    Vec2 last = vec2(GRAPH_X, GRAPH_Y);
    for (int i = 1; i <= GRAPH_STEPS; i++) {
        const float d = far * (float)i / (float)GRAPH_STEPS;
        const Vec2 p = vec2(GRAPH_X + GRAPH_W * d / far, GRAPH_Y - GRAPH_H * pointer_stick_amount(d, &style));
        neon_line(r, last, p, LINE_WIDTH, REACH_C);
        last = p;
    }
    if (!s->mouse_look) {
        const float d = SDL_min(vec2_length(vec2_sub(s->pointer, middle())), far);
        neon_ring(r, vec2(GRAPH_X + GRAPH_W * d / far, GRAPH_Y - GRAPH_H * pointer_stick_amount(d, &style)), 8.0f, 16, LINE_WIDTH, AIM);
    }
    char text[48];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "CURVE %.1f", (double)CURVES[s->curve]);
    font_draw_text(r, text, vec2(GRAPH_X, GRAPH_Y - GRAPH_H - 40.0f), HELP_SIZE, FONT_ALIGN_LEFT, TEXT);
}

static void lab_pointer_stick_draw(const LabPointerStick *s, Renderer *r, float alpha, float time)
{
    draw_stars(s, r, alpha);
    draw_stick(s, r, alpha, time);
    draw_graph(s, r);
    char text[64];
    font_draw_text(r, s->mouse_look ? "MOUSE-LOOK: THE MOTION TURNS" : "POINTER STICK: THE PLACE TURNS",
                   vec2(80.0f, 140.0f), TEXT_SIZE, FONT_ALIGN_LEFT, s->mouse_look ? LOOK_C : AIM);
    snprintf(text, sizeof text, "X %+.2f   Y %+.2f", (double)s->steer.x, (double)s->steer.y);
    font_draw_text(r, text, vec2(80.0f, 190.0f), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT);
    snprintf(text, sizeof text, "DEAD %.0f   REACH %.0f", (double)DEAD, (double)REACH);
    font_draw_text(r, text, vec2(80.0f, 236.0f), HELP_SIZE, FONT_ALIGN_LEFT, HELP);
    font_draw_text(r, "POINTER: STEER   MOVE: ADD", vec2(80.0f, HELP_Y), HELP_SIZE, FONT_ALIGN_LEFT, HELP);
    font_draw_text(r, "FIRE: CURVE   ALT: MOUSE-LOOK ON / OFF", vec2(80.0f, HELP_Y + 36.0f), HELP_SIZE, FONT_ALIGN_LEFT, HELP);
}

static void lab_pointer_stick_bot(const LabPointerStick *s, Input *in, Uint64 tick)
{
    /* A figure eight (a Lissajous curve: across once, down twice a round),
     * as a place, or as the motion along it when the pointer is captured. */
    const float a = 2.0f * SDL_PI_F * (float)tick / EIGHT_TICKS;
    const float da = 2.0f * SDL_PI_F / EIGHT_TICKS;
    const Vec2 mid = middle();
    const float x = mid.x + EIGHT_W * SDL_sinf(a), y = mid.y + EIGHT_H * SDL_sinf(2.0f * a);
    in->mouse_moved = true;   /* the eight never rests (lab_input_begin cleared last tick's place) */
    in->mouse_seen = true;
    in->mouse_x = x;
    in->mouse_y = y;
    if (s->mouse_look) {   /* the path's motion this tick, times 1.5: the slope of sin is cos */
        in->mouse_dx = EIGHT_W * SDL_cosf(a) * da * 1.5f;
        in->mouse_dy = 2.0f * EIGHT_H * SDL_cosf(2.0f * a) * da * 1.5f;
    }
    /* ALT at tick 240 of each 480: mouse-look for the second half of the round. */
    const Uint64 round = tick % 480;
    in->down[ACTION_ALT] = round == 240 || round == 0;
    if (tick == 0) in->down[ACTION_ALT] = false;
    in->down[ACTION_FIRE] = tick % 200 == 100;
}

/* The POINTER STICK lab through the World: the pointer's place steers, ALT
 * asks the engine for mouse-look (GAME_MOUSE_LOOK_ON: labs_mouse_look),
 * the list and a lab opened afresh give the pointer back. */
static void lab_pointer_stick_check(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    lab_world_start(&w, 9);
    world_open_lab(&w, lab_find("pointer_stick"));
    CHECK(!labs_mouse_look(&w));
    lab_input_begin(&in);
    lab_input_end(&in);
    in.mouse_seen = in.mouse_moved = true;
    in.mouse_x = (float)GAME_WIDTH * 0.5f + 1000.0f;   /* far right of the middle: a full right turn */
    in.mouse_y = (float)GAME_HEIGHT * 0.5f;
    world_update(&w, &in, 1, GAME_TICK_DT);
    const LabPointerStick *s = LAB_AS(LabPointerStick, &w.lab_state);
    CHECK(SDL_fabsf(s->steer.x - 1.0f) < 0.001f && s->steer.y == 0.0f);
    lab_world_press(&w, &in, ACTION_ALT);
    CHECK(s->mouse_look && labs_mouse_look(&w) && s->switches == 1);
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    CHECK(w.list_open && !labs_mouse_look(&w));   /* the list wants a free pointer */
    lab_world_idle(&w, &in, 0.0f);                           /* let go, so the next press is a new one */
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    CHECK(!w.list_open && labs_mouse_look(&w));
    world_open_lab(&w, lab_find("pointer_stick"));
    CHECK(!labs_mouse_look(&w));   /* a lab opens with the pointer free */
    /* The bot's ten seconds pass through both modes. */
    static LabRun run;
    run_lab(&run, lab_find("pointer_stick"), 1, LAB_TEST_TICKS);
    CHECK(LAB_AS(LabPointerStick, &run.state)->switches >= 2 && LAB_AS(LabPointerStick, &run.state)->curve != 1);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(pointer_stick, LabPointerStick, "POINTER STICK", "STEER BY WHERE THE POINTER IS: DEAD ZONE + REACH + CURVE. ALT: MOUSE-LOOK LIVE", "controls", lab_pointer_stick_check);
