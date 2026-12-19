/* =============================================================================
 * tests/test_players.c: the agent interface, tapes and the replay harness
 * (input/agent.h, core/players.h), no window
 *
 * What must hold for a run to repeat whoever plays it:
 *   - an Input's tick goes into an InputTick and back with every tick field
 *     the same and nothing else of the devices' (latches, pending motion,
 *     gamepads), the bindings kept;
 *   - an agent is shown only what it declared (devices, observation);
 *   - a tape keeps two players' inputs apart, and each tape agent plays
 *     its own player's column;
 *   - the game's World, played by its bot or by a scripted "person" and
 *     recorded, then played again from the tape, gives the same fingerprint
 *     (players_print: the inputs and the events, tick by tick), and a tape
 *     changed in one tick does not.
 * Built for each game (PERDIA_ENGINE_TESTS_PER_GAME): the harness runs the
 * game's own World and bot, whatever the game is.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "input/agent.h"
#include "core/players.h"

enum { TICKS = GAME_TICK_RATE * 8 };   /* eight seconds of play */

/* ---- An Input's tick ---------------------------------------------------------- */

/* Every tick field of 'in' set to something no zeroed Input holds. */
static void fill_tick_fields(Input *in)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->down[a] = (a % 2) == 0;
        in->was_down[a] = (a % 3) == 0;
        in->pressed[a] = (a % 5) == 0;
        in->from_mouse[a] = (a % 7) == 0;
        in->amount[a] = 0.25f + 0.01f * (float)a;
    }
    for (int k = 0; k <= AXIS_COUNT; k++) in->axis[k] = -0.5f + 0.1f * (float)k;
    in->mouse_x = 123.0f;
    in->mouse_y = 456.0f;
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) in->mouse_down[b] = in->mouse_was_down[b] = in->mouse_pressed[b] = true;
    in->mouse_moved = in->mouse_seen = true;
    in->mouse_dx = 3.5f;
    in->mouse_dy = -2.25f;
    in->wheel = 1.0f;
    in->wheel_x = -1.0f;
    in->pinch = 0.125f;
    in->look_x = 0.75f;
    in->look_y = -0.75f;
    in->move_x = 0.5f;
    in->move_y = -1.0f;
    in->menu_x = 1.0f;
    in->menu_y = -1.0f;
    for (int i = 0; i < INPUT_TYPED_MAX; i++) in->typed[i] = (Uint16)(SDL_SCANCODE_A + i);
    in->typed_count = 3;
    in->shift = in->ctrl = true;
}

/* A tick taken and given back is the same tick; the device fields are
 * gone, the bindings stay; two equal ticks are equal bytes. */
static void test_tick_round_trip(void)
{
    static Input from, to;
    input_init(&from);
    fill_tick_fields(&from);
    /* Device fields a World never reads: none of these may cross. */
    from.latched[0] = true;
    from.mouse_latched[0] = true;
    from.mouse_dx_pending = 9.0f;
    from.wheel_pending = 2.0f;
    from.typed_pending_count = 2;
    from.last_key = SDL_SCANCODE_Q;
    from.gamepads[0] = (SDL_Gamepad *)&from;   /* a pointer that must not be copied (never used as a pad) */
    from.pad_ids[0] = 7;
    InputTick a, b;
    input_tick_take(&a, &from);
    input_tick_take(&b, &from);
    CHECK(same_bytes(&a, &b, sizeof a));

    input_init(&to);
    CHECK(input_bind_key(&to, ACTION_MENU, 0, SDL_SCANCODE_P));   /* bindings of its own, kept */
    to.latched[1] = true;
    to.mouse_dx_pending = 4.0f;
    input_tick_give(&to, &a);
    InputTick back;
    input_tick_take(&back, &to);
    CHECK(same_bytes(&back, &a, sizeof a));
    CHECK(to.move_y == -1.0f && to.mouse_dx == 3.5f && to.typed_count == 3 && to.down[0] && to.shift);
    CHECK(!to.latched[0] && !to.latched[1] && !to.mouse_latched[0] && to.mouse_dx_pending == 0.0f && to.wheel_pending == 0.0f);
    CHECK(to.typed_pending_count == 0 && to.last_key == SDL_SCANCODE_UNKNOWN && to.gamepads[0] == NULL && to.pad_ids[0] == 0);
    CHECK(to.keys[ACTION_MENU][0] == SDL_SCANCODE_P);
}

/* ---- An agent sees only what it declared ------------------------------------------- */

typedef struct Spy {
    bool saw_devices, saw_observation;
    Uint64 tick;
    int player;
} Spy;

/* Notes what it was shown, and leaves device fields set, which agent_act must clear. */
static void spy_act(void *self, const AgentView *view, Input *out)
{
    Spy *spy = self;
    spy->saw_devices = view->devices != NULL;
    spy->saw_observation = view->observation != NULL;
    spy->tick = view->tick;
    spy->player = view->player;
    out->down[0] = true;
    out->latched[0] = true;
    out->mouse_dx_pending = 5.0f;
}

static void test_agent_sees_what_it_declared(void)
{
    static Input devices, out;
    input_init(&devices);
    const int observation = 42;   /* any object: the agent only checks it is there */
    const AgentView offered = { .tick = 7, .player = 1, .devices = &devices, .observation = &observation };
    const unsigned kinds[] = { AGENT_SEES_NOTHING, AGENT_SEES_DEVICES, AGENT_SEES_OBSERVATION, AGENT_SEES_DEVICES | AGENT_SEES_OBSERVATION };
    for (int k = 0; k < 4; k++) {
        Spy spy = { 0 };
        const Agent agent = { .name = "spy", .sees = kinds[k], .act = spy_act, .self = &spy };
        SDL_zero(out);
        agent_act(&agent, &offered, &out);
        CHECK(spy.saw_devices == ((kinds[k] & AGENT_SEES_DEVICES) != 0));
        CHECK(spy.saw_observation == ((kinds[k] & AGENT_SEES_OBSERVATION) != 0));
        CHECK(spy.tick == 7 && spy.player == 1);
        CHECK(out.down[0] && !out.latched[0] && out.mouse_dx_pending == 0.0f);   /* the tick kept, the device fields not */
    }
    /* Nobody playing: an empty tick. */
    const Agent nobody = { 0 };
    out.down[1] = true;
    agent_act(&nobody, &offered, &out);
    CHECK(!out.down[0] && !out.down[1]);
    /* The person: the devices' tick, and no device pointer comes with it. */
    fill_tick_fields(&devices);
    devices.gamepads[1] = (SDL_Gamepad *)&devices;
    const Agent person = agent_devices();
    agent_act(&person, &offered, &out);
    InputTick want, got;
    input_tick_take(&want, &devices);
    input_tick_take(&got, &out);
    CHECK(same_bytes(&want, &got, sizeof want) && out.gamepads[1] == NULL);
    devices.gamepads[1] = NULL;
}

/* ---- Two players on one tape ---------------------------------------------------------- */

static void test_two_players_kept_apart(void)
{
    enum { PLAYERS = 2, RUN = 30 };
    static InputTick buffer[PLAYERS * RUN];
    static Input inputs[PLAYERS], replayed[PLAYERS];
    InputTape tape;
    input_tape_init(&tape, buffer, PLAYERS * RUN, PLAYERS);
    for (int t = 0; t < RUN; t++) {
        SDL_zero(inputs);
        inputs[0].move_x = (float)t;            /* player 0 counts up */
        inputs[1].move_x = -(float)t - 100.0f;  /* player 1 counts down from -100 */
        inputs[1].down[0] = (t % 2) == 0;
        CHECK(input_tape_add(&tape, inputs));
    }
    CHECK(tape.count == RUN && !input_tape_add(&tape, inputs));   /* full: refused, nothing added */
    CHECK(tape.count == RUN && input_tape_at(&tape, RUN, 0) == NULL && input_tape_at(&tape, 0, PLAYERS) == NULL);
    TapeAgent column[PLAYERS] = { { &tape, 0 }, { &tape, 1 } };
    for (Uint64 tick = 1; tick <= RUN + 1; tick++) {
        for (int p = 0; p < PLAYERS; p++) {
            const Agent replay = agent_tape(&column[p]);
            const AgentView view = { .tick = tick, .player = p };
            agent_act(&replay, &view, &replayed[p]);
        }
        const float t = (float)(tick - 1);
        if (tick <= RUN) {
            CHECK(replayed[0].move_x == t && !replayed[0].down[0]);
            CHECK(replayed[1].move_x == -t - 100.0f && replayed[1].down[0] == (((tick - 1) % 2) == 0));
            CHECK(!agent_tape_done(&column[0], tick));
        } else {
            CHECK(replayed[0].move_x == 0.0f && replayed[1].move_x == 0.0f && !replayed[1].down[0]);   /* run out: nothing held */
            CHECK(agent_tape_done(&column[1], tick));
        }
    }
}

/* ---- The replay harness on the game's own World --------------------------------------------- */

/* A scripted "person": presses and moves in a pattern of its own, reading
 * nothing (as a person's hands would give a replay nothing to go on). */
static void hands_act(void *self, const AgentView *view, Input *out)
{
    (void)self;
    const Uint64 t = view->tick;
    for (int a = 0; a < ACTION_COUNT; a++) out->was_down[a] = out->down[a];
    for (int a = 0; a < ACTION_GAME_COUNT; a++) out->down[a] = ((t / 7 + (Uint64)a) % 9) == 0;
    for (int k = 0; k < AXIS_COUNT; k++) out->axis[k] = (float)((t / 20 + (Uint64)k) % 3) - 1.0f;
    out->move_x = AXIS_COUNT > 0 ? out->axis[0] : 0.0f;
    out->move_y = AXIS_COUNT > 1 ? out->axis[1] : 0.0f;
    out->mouse_dx = (float)(t % 11) - 5.0f;
    for (int a = 0; a < ACTION_COUNT; a++) out->pressed[a] = out->down[a] && !out->was_down[a];
}

static const GameSetup SETUP = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 4242 };

/* Plays 'who' for TICKS ticks recording, then the tape: the same fingerprint. */
static void check_replay(Agent who, const char *what)
{
    static World w;
    static Players p;
    static InputTick buffer[TICKS];
    InputTape tape;
    input_tape_init(&tape, buffer, TICKS, 1);
    players_start(&p, 1);
    players_seat(&p, 0, who);
    p.record = &tape;
    const Uint64 played = players_play(&p, &w, &SETUP, TICKS);
    CHECK(tape.count == TICKS);
    players_start(&p, 1);
    players_seat(&p, 0, players_tape(&p, 0, &tape));
    const Uint64 replayed = players_play(&p, &w, &SETUP, TICKS);
    CHECK(played == replayed);
    if (played != replayed) fprintf(stderr, "  the replay of the %s's run ended in another World\n", what);
    /* Played again live, the same (the agent is pure). */
    players_start(&p, 1);
    players_seat(&p, 0, who);
    CHECK(players_play(&p, &w, &SETUP, TICKS) == played);
}

static void test_replays_repeat(void)
{
    check_replay(players_bot(), "bot");
    const Agent hands = { .name = "hands", .sees = AGENT_SEES_NOTHING, .act = hands_act, .self = NULL };
    check_replay(hands, "scripted person");
}

/* A tape changed in ONE tick plays another run, and the fingerprint says so;
 * a run of no ticks is the started World's print. */
static void test_fingerprint_sees_a_change(void)
{
    static World w;
    static Players p;
    static InputTick buffer[TICKS];
    InputTape tape;
    input_tape_init(&tape, buffer, TICKS, 1);
    const Agent hands = { .name = "hands", .sees = AGENT_SEES_NOTHING, .act = hands_act, .self = NULL };
    players_start(&p, 1);
    players_seat(&p, 0, hands);
    p.record = &tape;
    const Uint64 played = players_play(&p, &w, &SETUP, TICKS);
    /* Half way, the move turned the other way and the mouse moved further. */
    InputTick *t = &buffer[TICKS / 2];
    for (int k = 0; k < AXIS_COUNT; k++) t->axis[k] = -t->axis[k] + 0.5f;
    t->move_x = AXIS_COUNT > 0 ? t->axis[0] : 0.0f;
    t->move_y = AXIS_COUNT > 1 ? t->axis[1] : 0.0f;
    t->mouse_dx += 40.0f;
    t->mouse_x += 40.0f;
    players_start(&p, 1);
    players_seat(&p, 0, players_tape(&p, 0, &tape));
    CHECK(players_play(&p, &w, &SETUP, TICKS) != played);
    players_start(&p, 1);
    const Uint64 none = players_play(&p, &w, &SETUP, 0);
    world_start(&w, &SETUP);
    CHECK(none == players_print(PLAYERS_PRINT_START, NULL, &w));
    /* The print reads the World's events field by field: one event's value changed, another print. */
    if (w.events.count > 0) {
        w.events.items[0].value++;
        CHECK(players_print(PLAYERS_PRINT_START, NULL, &w) != none);
    }
}

/* players_tick: the clock, the count, the devices' bindings handed to every
 * seat, and the inputs recorded as the World was handed them. */
static void test_players_tick(void)
{
    static Players p;
    static Input devices;
    static World w;
    static InputTick buffer[4];
    input_init(&devices);
    CHECK(input_bind_key(&devices, ACTION_MENU, 0, SDL_SCANCODE_P));
    world_start(&w, &SETUP);
    players_start(&p, 99);   /* clamped */
    CHECK(p.count == GAME_PLAYERS && p.tick == 0 && p.record == NULL);
    players_start(&p, 1);
    players_seat(&p, 0, players_person(&p));
    players_seat(&p, -1, players_bot());           /* out of range: nothing */
    players_seat(&p, GAME_PLAYERS, players_bot());
    InputTape tape;
    input_tape_init(&tape, buffer, 4, 1);
    p.record = &tape;
    devices.down[0] = devices.pressed[0] = true;
    devices.move_x = 0.5f;
    const Input *in = players_tick(&p, &devices, &w);
    CHECK(p.tick == 1 && in == p.input && in[0].down[0] && in[0].move_x == 0.5f);
    CHECK(in[0].keys[ACTION_MENU][0] == SDL_SCANCODE_P);   /* the player's own keys, for the HUD */
    CHECK(tape.count == 1 && input_tape_at(&tape, 0, 0)->move_x == 0.5f);
    for (int t = 0; t < 5; t++) (void)players_tick(&p, &devices, &w);
    CHECK(p.tick == 6 && tape.count == 4);   /* the tape full: it stopped, the run went on */
}

int main(void)
{
    printf("test_players\n");
    test_tick_round_trip();
    test_agent_sees_what_it_declared();
    test_two_players_kept_apart();
    test_players_tick();
    test_replays_repeat();
    test_fingerprint_sees_a_change();
    return test_finish();
}
