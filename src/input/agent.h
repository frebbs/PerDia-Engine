/* =============================================================================
 * input/agent.h: who plays: one interface for a person, a replay, a script
 *
 * Every tick, each player of a game is handed ONE Input (input/input.h), and
 * the World's rules read nothing else that a player does. Where that Input
 * comes from is an AGENT: something that, asked once a fixed tick, fills a
 * player's Input from what it is allowed to see. The engine has three:
 *
 *   the DEVICES    a person at the keyboard, mouse and gamepads: it copies
 *                  the tick of the App's device Input (agent_devices);
 *   a TAPE         a recorded run played back: it gives the tick the tape
 *                  holds for its player (agent_tape);
 *   a SCRIPT       code that reads the game's OBSERVATION (what the game
 *                  lets an agent see: the App hands its World) and decides,
 *                  as the attract mode's bot does (core/players.h's bot).
 * A network peer, a learning opponent or a playtester with goals is one more
 * Agent of the same shape: the World cannot tell them apart, which is what
 * makes a run repeat. The same inputs from any of them give the same World.
 *
 * WHAT AN AGENT SEES. An agent DECLARES what it reads ('sees': devices,
 * observation, both or nothing) and agent_act hands it only that: the rest
 * of its AgentView is NULL. A tape sees nothing (its run is in the tape it
 * was given), a script sees the observation and no device, so a gamepad on
 * the desk cannot steer a replay or a bot. Every agent is told the tick
 * number (the run's clock, 1 on its first tick) and its player's number.
 *
 * ONE KIND OF VALUE. What an agent leaves in the Input is cut down to the
 * fields of an InputTick (below) by agent_act: whatever the agent did with
 * the rest (a latch, a pending motion, a gamepad pointer) is cleared, the
 * bindings (the names of the keys, for the HUD's prompts) are kept. So the
 * Input a World is handed holds the same kind of thing whoever played, and
 * an InputTick is all a tape needs to record for the run to repeat.
 *
 * Ownership: an Agent is a small value (copy it freely) holding a BORROWED
 * pointer to its own state ('self'), which the code that made it owns and
 * keeps alive while the agent plays (a TapeAgent the tape's player, a
 * script's state its game). An InputTape borrows its buffer of InputTicks
 * from its owner (a static array, a lab's state, a test's): no heap here.
 *
 * Example (from labs/game/lab_agents.c):
 *     TapeAgent replay = { .tape = &tape, .player = 0 };
 *     const Agent who = agent_tape(&replay);
 *     const AgentView offered = { .tick = s->ticks + 1, .devices = t->in, .observation = &s->world };
 *     agent_act(&who, &offered, &s->in);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"

/* ---- One player's controls for one tick ------------------------------------ */

/* The fields of an Input (input/input.h) that change from tick to tick and
 * that a World may read: what is held and pressed, the axes, the pointer,
 * the wheel, the typed keys. Not the bindings (they name keys; they are kept
 * apart and change only when a player rebinds) and not the devices' own
 * working fields (latches, motion pending between two ticks, gamepads).
 * Plain data, no pointer: it may be copied, compared byte for byte, kept in
 * a tape or sent over a wire. A field added to Input that a World reads
 * comes here too, in input_tick_take and input_tick_give (input/agent.c),
 * or a replay would not give it back. */
typedef struct InputTick {
    bool   down[ACTION_COUNT];
    bool   was_down[ACTION_COUNT];
    bool   pressed[ACTION_COUNT];
    bool   from_mouse[ACTION_COUNT];
    float  amount[ACTION_COUNT];
    float  axis[AXIS_COUNT + 1];
    float  mouse_x, mouse_y;
    bool   mouse_down[INPUT_MOUSE_BUTTONS];
    bool   mouse_was_down[INPUT_MOUSE_BUTTONS];
    bool   mouse_pressed[INPUT_MOUSE_BUTTONS];
    bool   mouse_moved, mouse_seen;
    float  mouse_dx, mouse_dy;
    float  wheel, wheel_x, pinch;
    float  look_x, look_y;
    float  move_x, move_y, menu_y, menu_x;
    Uint16 typed[INPUT_TYPED_MAX];
    int    typed_count;
    bool   shift, ctrl;
} InputTick;

/* Copies the tick's fields of 'in' into '*out' (every byte of '*out'
 * written: it is zeroed first, so two equal ticks are equal byte for byte,
 * padding and all). 'in' is only read. */
void input_tick_take(InputTick *out, const Input *in);

/* Makes '*in' hold tick 't' and nothing else that changes: its tick fields
 * are set from 't', its device fields are cleared (latches, pending motion,
 * wheel and typed keys, the last key, button and mouse press, and the
 * gamepads: their POINTERS are dropped, never closed, so never give into
 * the App's own device Input, which owns its pads). Its bindings stay. */
void input_tick_give(Input *in, const InputTick *t);

/* ---- The agent interface ---------------------------------------------------- */

/* What an agent may read, as flags combined with '|'. */
typedef enum AgentSees {
    AGENT_SEES_NOTHING     = 0,        /* the tick number and its player only: a tape, a network peer */
    AGENT_SEES_DEVICES     = 1 << 0,   /* the App's device Input: a person */
    AGENT_SEES_OBSERVATION = 1 << 1,   /* the game's observation: a script, a bot */
} AgentSees;

/* What an agent is handed when it is asked. Pointers are BORROWED for the
 * one call; a field the agent did not declare is NULL. */
typedef struct AgentView {
    Uint64       tick;          /* the run's tick being decided: 1 on its first */
    int          player;        /* the player this agent plays: 0 .. players - 1 */
    const Input *devices;       /* AGENT_SEES_DEVICES: the App's devices this tick (may still be NULL: a run with none) */
    const void  *observation;   /* AGENT_SEES_OBSERVATION: what the game lets an agent see (the App's: its World, const) */
} AgentView;

/* An agent's one function: fill 'out' with its player's controls for this
 * tick. 'out' holds what this agent gave last tick (its tick fields and the
 * bindings), so an agent may read it as its own memory (was_down from its
 * last down). 'self' is the agent's own state, 'view' what it may see. */
typedef void (*AgentActFn)(void *self, const AgentView *view, Input *out);

/* An agent: a name for a readout or a log ("devices", "tape", "bot"), what
 * it reads, its function and its state. A value: copying it copies the
 * pointer 'self', not the state behind it. An Agent of all zeroes is a
 * player nobody plays: nothing held, every tick. */
typedef struct Agent {
    const char *name;    /* a string literal: never freed */
    unsigned    sees;    /* AgentSees flags */
    AgentActFn  act;     /* NULL: nothing held */
    void       *self;    /* BORROWED: the agent's own state, or NULL */
} Agent;

/* Asks 'agent' for its player's tick: hands it a copy of 'offered' with
 * every field it did not declare set to NULL, then cuts 'out' down to an
 * InputTick and the bindings (input_tick_give). 'out' is the player's own
 * Input, kept from tick to tick; 'offered' is only read. An agent with no
 * function leaves its player an empty tick (nothing held). */
void agent_act(const Agent *agent, const AgentView *offered, Input *out);

/* ---- A tape: the recorded ticks of a run ------------------------------------ */

/* The ticks of a run, 'players' InputTicks to a tick, in a buffer the
 * owner lends: tick k's input of player p is ticks[k * players + p]. Once
 * the buffer is full, adding more is refused (the tape ends there). */
typedef struct InputTape {
    InputTick *ticks;      /* BORROWED: room for 'capacity' InputTicks */
    int        capacity;   /* in InputTicks, not ticks of the run */
    int        players;    /* InputTicks to a tick, at least 1 */
    int        count;      /* ticks of the run recorded */
} InputTape;

/* An empty tape on 'buffer' (room for 'capacity' InputTicks, borrowed) for
 * a run of 'players' players (clamped to at least 1). */
void input_tape_init(InputTape *tape, InputTick *buffer, int capacity, int players);

/* Records one tick: the tick fields of 'inputs[0 .. players - 1]' (an array
 * of tape->players Inputs, only read). False, and nothing recorded, when the
 * tape is full. */
bool input_tape_add(InputTape *tape, const Input *inputs);

/* Player 'player's input of tick 'index' (0: the first recorded), or NULL
 * past the end or out of range. BORROWED from the tape's buffer. */
const InputTick *input_tape_at(const InputTape *tape, int index, int player);

/* ---- The engine's general agents ---------------------------------------------- */

/* The person at the devices: each tick the tick of the device Input it is
 * shown (an empty tick when there is none). It has no state. */
Agent agent_devices(void);

/* A replay: the state of a tape agent, kept by whoever plays it. */
typedef struct TapeAgent {
    const InputTape *tape;   /* BORROWED: the run played back */
    int              player; /* whose column of the tape it plays */
} TapeAgent;

/* An agent that plays 'state's player's column of its tape: on tick k (1
 * first) the tape's tick k - 1, and an empty tick once the tape has run out.
 * It sees nothing else. 'state' is BORROWED and must outlive the agent's
 * use. */
Agent agent_tape(TapeAgent *state);

/* Whether a tape agent's tape has run out by tick 'tick' (1 first): true
 * when the tape holds fewer than 'tick' ticks. */
bool agent_tape_done(const TapeAgent *state, Uint64 tick);
