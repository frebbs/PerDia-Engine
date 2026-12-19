/* =============================================================================
 * game/lab_agents.c: the AGENTS lab: who plays, through one interface
 * (input/agent.h, core/players.h)
 *
 * What it shows: a small world of two players, two runners in a box after
 * a gem, updated by ONE function that is handed both players' inputs at
 * once (an array: in[0], in[1]), as a game's world_update is. Who gives
 * each input is an AGENT, and the world cannot tell which:
 *   player 1 is played by the PERSON (the devices: here the lab's own
 *     input, MOVE to steer, FIRE to dash), or by a SCRIPT that reads the
 *     small world (its observation) and chases the gem;
 *   player 2 is always a script of its own (slower, it never dashes);
 *   either way every tick's two inputs are recorded on a TAPE (a "take").
 * ALT then REPLAYS the take: the small world starts again from the same
 * seed and two tape agents give back each player's column of the tape.
 * When the replay reaches the take's last tick, the two worlds' prints
 * (a hash of every field, tick after tick) are compared: SAME WORLD. ALT
 * again plays live with the other of person and script, and so on:
 * PERSON, REPLAY, SCRIPT, REPLAY, PERSON...
 *
 * The lab's state holds no pointer (the tests copy and compare it byte for
 * byte): the tape's buffer is an array inside it, and the InputTape and
 * TapeAgents that point into it are made on the stack for each tick.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "core/rng.h"
#include "input/agent.h"
#include "render/font.h"
#include "render/neon.h"

enum {
    AGENTS_PLAYERS = 2,                    /* the small world's players */
    TAKE_TICKS     = GAME_TICK_RATE * 4,   /* a take: four seconds (the tape's room) */
};

/* Who plays player 1 live. */
typedef enum AgentsWho { WHO_PERSON, WHO_SCRIPT } AgentsWho;

/* One runner: where it is (and was, for drawing), how fast it goes. */
typedef struct AgentsRunner {
    float x, y, prev_x, prev_y;   /* screen units, inside the box */
    float vx, vy;                 /* units a second */
    float dash;                   /* 1 just after a dash, fading */
    int   gems;
} AgentsRunner;

/* The small world: everything its update reads and writes. */
typedef struct AgentsWorld {
    AgentsRunner runner[AGENTS_PLAYERS];
    float gem_x, gem_y;
    Rng   rng;      /* where the gems come: seeded from the lab's seed at every start */
    int   ticks;
} AgentsWorld;

typedef struct LabAgents {
    Uint64      seed;                     /* every take and replay starts the small world from it */
    AgentsWorld world;
    Input       in[AGENTS_PLAYERS];       /* each player's input, kept from tick to tick (the agents' memory) */
    AgentsWho   live;                     /* who plays player 1 when not replaying */
    bool        replaying;
    InputTick   tape[TAKE_TICKS * AGENTS_PLAYERS];   /* the take: tick k's input of player p is tape[k * 2 + p] */
    int         taken;                    /* ticks on the tape */
    Uint64      take_print;               /* the take's world print after its last tick on the tape */
    Uint64      print;                    /* the world's print so far, live or replayed */
    int         verdict;                  /* the last replay's: 0 none yet, 1 the same world, -1 another */
    int         same, different;          /* replays that ended the same, and not (the check reads them) */
} LabAgents;

/* The lab's numbers: screen units and seconds. */
static const float BOX_X = 260.0f, BOX_Y = 200.0f, BOX_W = 860.0f, BOX_H = 640.0f;   /* the box's top-left and size */
static const float ACCEL = 2400.0f, DRAG = 3.0f, DASH_SPEED = 900.0f, DASH_FADE = 2.5f;
static const float RUNNER_R = 22.0f, GEM_R = 18.0f;
static const float SCRIPT_SLOW = 0.6f;   /* player 2's script pushes this hard */
static const float TEXT_X = 1170.0f, TEXT_Y = 230.0f, TEXT_STEP = 38.0f, TEXT_SIZE = 20.0f;
static const Color RUNNER_COLOURS[AGENTS_PLAYERS] = { { 0.3f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.55f, 0.25f, 1.0f } };
static const Color GEM = { 0.5f, 1.0f, 0.5f, 1.0f };
static const Color BOX = { 0.35f, 0.45f, 0.7f, 1.0f };
static const Color TEXT = { 0.6f, 0.75f, 0.9f, 1.0f };
static const Color GOOD = { 0.45f, 1.0f, 0.45f, 1.0f };
static const Color BAD = { 1.0f, 0.35f, 0.3f, 1.0f };

/* ---- The small world ---------------------------------------------------------- */

static void gem_anywhere(AgentsWorld *w)
{
    w->gem_x = rng_float_range(&w->rng, BOX_X + GEM_R, BOX_X + BOX_W - GEM_R);
    w->gem_y = rng_float_range(&w->rng, BOX_Y + GEM_R, BOX_Y + BOX_H - GEM_R);
}

/* The world from 'seed': the runners in the left and right thirds, a gem. */
static void world_begin(AgentsWorld *w, Uint64 seed)
{
    SDL_zerop(w);
    rng_seed(&w->rng, seed, 3u);
    for (int p = 0; p < AGENTS_PLAYERS; p++) {
        AgentsRunner *r = &w->runner[p];
        r->x = r->prev_x = BOX_X + BOX_W * (p == 0 ? 0.33f : 0.67f);
        r->y = r->prev_y = BOX_Y + BOX_H * 0.5f;
    }
    gem_anywhere(w);
}

/* One runner's tick from its player's input: MOVE pushes, FIRE dashes. */
static void runner_tick(AgentsWorld *w, AgentsRunner *r, const Input *in, float dt)
{
    r->prev_x = r->x;
    r->prev_y = r->y;
    r->vx += in->move_x * ACCEL * dt;
    r->vy += in->move_y * ACCEL * dt;
    const float keep = 1.0f / (1.0f + DRAG * dt);   /* drag that never turns the runner round */
    r->vx *= keep;
    r->vy *= keep;
    if (input_pressed(in, ACTION_FIRE) && (in->move_x != 0.0f || in->move_y != 0.0f)) {
        const float len = SDL_sqrtf(in->move_x * in->move_x + in->move_y * in->move_y);
        r->vx += in->move_x / len * DASH_SPEED;
        r->vy += in->move_y / len * DASH_SPEED;
        r->dash = 1.0f;
    }
    r->dash = SDL_max(0.0f, r->dash - DASH_FADE * dt);
    r->x = clampf(r->x + r->vx * dt, BOX_X + RUNNER_R, BOX_X + BOX_W - RUNNER_R);
    r->y = clampf(r->y + r->vy * dt, BOX_Y + RUNNER_R, BOX_Y + BOX_H - RUNNER_R);
    const float dx = r->x - w->gem_x, dy = r->y - w->gem_y;
    if (dx * dx + dy * dy < (RUNNER_R + GEM_R) * (RUNNER_R + GEM_R)) {
        r->gems++;
        gem_anywhere(w);
    }
}

/* The world's update: 'in' points at 'players' inputs, one a player (as a
 * game's world_update is handed them). Players in order, so who reaches a
 * gem first in a tick is always the same one. */
static void world_tick(AgentsWorld *w, const Input *in, int players, float dt)
{
    for (int p = 0; p < players && p < AGENTS_PLAYERS; p++) runner_tick(w, &w->runner[p], &in[p], dt);
    w->ticks++;
}

/* FNV-1a over a few bytes: the print's step. */
static Uint64 fold(Uint64 h, const void *data, size_t size)
{
    const unsigned char *b = data;
    for (size_t i = 0; i < size; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

/* The world's print after a tick: every field, by its bits (no padding). */
static Uint64 world_print(Uint64 h, const AgentsWorld *w)
{
    for (int p = 0; p < AGENTS_PLAYERS; p++) {
        const AgentsRunner *r = &w->runner[p];
        const float f[] = { r->x, r->y, r->vx, r->vy, r->dash };
        h = fold(h, f, sizeof f);   /* an array of floats has no padding */
        h = fold(h, &r->gems, sizeof r->gems);
    }
    const float g[] = { w->gem_x, w->gem_y };
    h = fold(h, g, sizeof g);
    return fold(h, &w->ticks, sizeof w->ticks);
}

/* ---- The agents ------------------------------------------------------------------ */

/* The script: the runner's own way to the gem, read from the observation
 * (the small world); player 2 pushes softer and never dashes. */
static void script_act(void *self, const AgentView *view, Input *out)
{
    (void)self;   /* no state of its own */
    const AgentsWorld *w = view->observation;
    const AgentsRunner *r = &w->runner[view->player];
    for (int a = 0; a < ACTION_COUNT; a++) out->was_down[a] = out->down[a];
    SDL_memset(out->down, 0, sizeof out->down);
    const float dx = w->gem_x - r->x, dy = w->gem_y - r->y, len = SDL_sqrtf(dx * dx + dy * dy);
    const float push = view->player == 0 ? 1.0f : SCRIPT_SLOW;
    out->move_x = len > 1.0f ? dx / len * push : 0.0f;
    out->move_y = len > 1.0f ? dy / len * push : 0.0f;
    out->down[ACTION_FIRE] = view->player == 0 && len > 400.0f && (view->tick % 40) == 0;   /* a dash when far */
    for (int a = 0; a < ACTION_COUNT; a++) out->pressed[a] = out->down[a] && !out->was_down[a];
}

static Agent script_agent(void)
{
    return (Agent){ .name = "script", .sees = AGENT_SEES_OBSERVATION, .act = script_act, .self = NULL };
}

/* Each player's agent asked for tick 'tick' (1 first), the inputs left in
 * s->in. 'devices' is what the person sees: the lab's own input. */
static void ask_agents(LabAgents *s, const Input *devices, Uint64 tick)
{
    InputTape tape;   /* a view of the take in s->tape: made here, so the state keeps no pointer */
    input_tape_init(&tape, s->tape, TAKE_TICKS * AGENTS_PLAYERS, AGENTS_PLAYERS);
    tape.count = s->taken;
    for (int p = 0; p < AGENTS_PLAYERS; p++) {
        TapeAgent replay = { .tape = &tape, .player = p };
        Agent who = script_agent();
        if (s->replaying) who = agent_tape(&replay);
        else if (p == 0 && s->live == WHO_PERSON) who = agent_devices();
        const AgentView offered = { .tick = tick, .player = p, .devices = devices, .observation = &s->world };
        agent_act(&who, &offered, &s->in[p]);
    }
}

/* ---- The lab ------------------------------------------------------------------------ */

/* A new take, or a replay: the world from the seed, the inputs emptied. */
static void begin_run(LabAgents *s, bool replay)
{
    world_begin(&s->world, s->seed);
    SDL_zero(s->in);
    s->replaying = replay;
    s->print = 0xcbf29ce484222325ull;   /* FNV-1a's start */
    if (!replay) s->taken = 0;
}

static void lab_agents_start(LabAgents *s, Uint64 seed)
{
    s->seed = seed;
    s->live = WHO_PERSON;
    begin_run(s, false);
}

/* ALT: from live to the replay of its take; from a replay to live play by
 * the other of person and script, recording a new take. */
static void switch_run(LabAgents *s)
{
    if (s->replaying) {
        s->live = s->live == WHO_PERSON ? WHO_SCRIPT : WHO_PERSON;
        begin_run(s, false);
    } else if (s->taken > 0) {
        begin_run(s, true);
    }
}

static void lab_agents_update(LabAgents *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_ALT)) {
        switch_run(s);
        lab_emit(t, EVT_LAB_PING, s->replaying ? 1 : 0, BOX_X + BOX_W * 0.5f);
    }
    const Uint64 tick = (Uint64)s->world.ticks + 1;
    ask_agents(s, t->in, tick);
    const int gems_before = s->world.runner[0].gems + s->world.runner[1].gems;
    world_tick(&s->world, s->in, AGENTS_PLAYERS, t->dt);
    if (s->world.runner[0].gems + s->world.runner[1].gems != gems_before) lab_emit(t, EVT_LAB_PING, 2, s->world.gem_x);
    s->print = world_print(s->print, &s->world);
    if (!s->replaying && s->taken < TAKE_TICKS) {   /* recording: the inputs the world was just handed */
        for (int p = 0; p < AGENTS_PLAYERS; p++) input_tick_take(&s->tape[s->taken * AGENTS_PLAYERS + p], &s->in[p]);
        s->taken++;
        s->take_print = s->print;
    } else if (s->replaying && s->world.ticks == s->taken) {   /* the replay reached the take's end */
        s->verdict = s->print == s->take_print ? 1 : -1;
        if (s->verdict > 0) s->same++;
        else s->different++;
    }
}

/* ---- Drawing ----------------------------------------------------------------------------- */

static void draw_world(const LabAgents *s, Renderer *r, float alpha)
{
    const AgentsWorld *w = &s->world;
    neon_panel(r, vec2(BOX_X + BOX_W * 0.5f, BOX_Y + BOX_H * 0.5f), vec2(BOX_W, BOX_H), BOX, 0.15f);
    neon_ngon(r, vec2(w->gem_x, w->gem_y), GEM_R, 4, 0.0f, 3.0f, GEM);
    for (int p = 0; p < AGENTS_PLAYERS; p++) {
        const AgentsRunner *u = &w->runner[p];
        const Vec2 at = vec2(u->prev_x + (u->x - u->prev_x) * alpha, u->prev_y + (u->y - u->prev_y) * alpha);
        neon_ring(r, at, RUNNER_R, 24, 3.0f, color_scale(RUNNER_COLOURS[p], 1.0f + u->dash));
        char n[8];
        snprintf(n, sizeof n, "%d", p + 1);
        font_draw_text(r, n, vec2(at.x, at.y - TEXT_SIZE * 0.4f), TEXT_SIZE * 0.8f, FONT_ALIGN_CENTER, RUNNER_COLOURS[p]);
    }
}

/* One line of the readout, 'row' lines down. */
static void line(Renderer *r, int row, const char *text, Color c)
{
    font_draw_text(r, text, vec2(TEXT_X, TEXT_Y + TEXT_STEP * (float)row), TEXT_SIZE, FONT_ALIGN_LEFT, c);
}

static void draw_readout(const LabAgents *s, Renderer *r)
{
    char text[96];
    const char *who = s->replaying ? "TAPE" : s->live == WHO_PERSON ? "PERSON (DEVICES)" : "SCRIPT (SEES THE WORLD)";
    snprintf(text, sizeof text, "PLAYER 1: %s", who);
    line(r, 0, text, RUNNER_COLOURS[0]);
    snprintf(text, sizeof text, "PLAYER 2: %s", s->replaying ? "TAPE" : "SCRIPT (SEES THE WORLD)");
    line(r, 1, text, RUNNER_COLOURS[1]);
    snprintf(text, sizeof text, "GEMS  %d : %d", s->world.runner[0].gems, s->world.runner[1].gems);
    line(r, 2, text, TEXT);
    snprintf(text, sizeof text, "TAKE  %d OF %d TICKS%s", s->taken, TAKE_TICKS, s->replaying ? "" : "  (RECORDING)");
    line(r, 4, text, TEXT);
    snprintf(text, sizeof text, "TAKE PRINT  %016llX", (unsigned long long)s->take_print);
    line(r, 5, text, TEXT);
    if (s->replaying) {
        snprintf(text, sizeof text, "REPLAY  TICK %d", s->world.ticks);
        line(r, 6, text, TEXT);
    }
    if (s->verdict != 0) {
        snprintf(text, sizeof text, "REPLAY: %s (%d SAME, %d NOT)", s->verdict > 0 ? "SAME WORLD" : "ANOTHER WORLD", s->same, s->different);
        line(r, 7, text, s->verdict > 0 ? GOOD : BAD);
    }
    line(r, 9, s->replaying ? "ALT: LIVE AGAIN, THE OTHER AGENT" : "ALT: REPLAY THE TAKE", TEXT);
    line(r, 10, "MOVE, FIRE: PLAYER 1 AS THE PERSON", TEXT);
}

static void lab_agents_draw(const LabAgents *s, Renderer *r, float alpha, float time)
{
    (void)time;
    draw_world(s, r, alpha);
    draw_readout(s, r);
}

/* As "the person": steers round in a slow figure, dashing now and then;
 * ALT every 250 ticks (after a full take), so the demo shows a person's
 * take, its replay, a script's take and its replay. */
static void lab_agents_bot(const LabAgents *s, Input *in, Uint64 tick)
{
    (void)s;
    const float a = (float)tick * 0.025f;
    in->axis[AXIS_MOVE_X] = SDL_cosf(a);
    in->axis[AXIS_MOVE_Y] = SDL_sinf(a * 1.3f);
    in->down[ACTION_FIRE] = (tick % 70) < 2;
    in->down[ACTION_ALT] = (tick % 250) == 245;
}

/* ---- The self-check -------------------------------------------------------------------------- */

/* One take from 'seed' with player 1 played by 'first' and player 2 by the
 * script, inputs recorded in 'tape' (room for TAKE_TICKS ticks); its print. */
static Uint64 play_take(Uint64 seed, Agent first, InputTick *tape, const Input *devices, int ticks)
{
    static AgentsWorld w;
    static Input in[AGENTS_PLAYERS];
    world_begin(&w, seed);
    SDL_zero(in);
    Uint64 print = 0xcbf29ce484222325ull;
    for (int t = 0; t < ticks; t++) {
        for (int p = 0; p < AGENTS_PLAYERS; p++) {
            const Agent who = p == 0 ? first : script_agent();
            const AgentView offered = { .tick = (Uint64)t + 1, .player = p, .devices = devices != NULL ? &devices[t] : NULL, .observation = &w };
            agent_act(&who, &offered, &in[p]);
            if (tape != NULL) input_tick_take(&tape[t * AGENTS_PLAYERS + p], &in[p]);
        }
        world_tick(&w, in, AGENTS_PLAYERS, GAME_TICK_DT);
        print = world_print(print, &w);
    }
    return print;
}

/* The lab played by its bot: replays end in the same world, never in
 * another. Then the three agents side by side: a script's take, its
 * replay, and a PERSON whose devices hold the same ticks, one by one: one
 * world. And a tape agent past its end holds nothing. */
static void lab_agents_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("agents"), 5, 990);   /* the bot presses ALT at ticks 245, 495, 745: two takes, two replays (at 990 the second replay is past its end) */
    const LabAgents *s = LAB_AS(LabAgents, &run.state);
    CHECK(s->same >= 2 && s->different == 0);
    CHECK(s->world.runner[0].gems + s->world.runner[1].gems > 0);

    static InputTick taken[TAKE_TICKS * AGENTS_PLAYERS];
    static Input devices[TAKE_TICKS];   /* player 1's recorded ticks, as a device Input each tick */
    const Uint64 scripted = play_take(77, script_agent(), taken, NULL, TAKE_TICKS);
    InputTape tape;
    input_tape_init(&tape, taken, TAKE_TICKS * AGENTS_PLAYERS, AGENTS_PLAYERS);
    tape.count = TAKE_TICKS;
    TapeAgent column = { .tape = &tape, .player = 0 };
    CHECK(play_take(77, agent_tape(&column), NULL, NULL, TAKE_TICKS) == scripted);
    for (int t = 0; t < TAKE_TICKS; t++) input_tick_give(&devices[t], input_tape_at(&tape, t, 0));
    CHECK(play_take(77, agent_devices(), NULL, devices, TAKE_TICKS) == scripted);
    CHECK(play_take(78, script_agent(), NULL, NULL, TAKE_TICKS) != scripted);   /* another seed: another world */
    CHECK(agent_tape_done(&column, TAKE_TICKS + 1) && !agent_tape_done(&column, TAKE_TICKS));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(agents, LabAgents, "AGENTS", "WHO PLAYS: A PERSON, A SCRIPT OR A TAPE, ONE INTERFACE", "controls", lab_agents_check);
