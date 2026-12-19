/* =============================================================================
 * input/agent.c: the agent interface, an Input's tick, and tapes
 * (see agent.h)
 *
 * The two functions that copy a tick in and out of an Input name every
 * field once each way, so a reader can check them against the list in
 * agent.h line by line. The arrays are copied with SDL_memcpy and 'sizeof'
 * of the destination: both sides have the same element type and count
 * (they are sized by the same ACTION_COUNT, AXIS_COUNT and so on), so the
 * byte counts match.
 * ============================================================================= */

#include "input/agent.h"

#include <SDL3/SDL.h>

/* Copies array field 'f' from 'from' to 'to'; both have it with one type and size. */
#define COPY_ARRAY(to, from, f) SDL_memcpy((to)->f, (from)->f, sizeof (to)->f)

void input_tick_take(InputTick *out, const Input *in)
{
    SDL_zerop(out);   /* padding too: equal ticks are equal bytes */
    COPY_ARRAY(out, in, down);
    COPY_ARRAY(out, in, was_down);
    COPY_ARRAY(out, in, pressed);
    COPY_ARRAY(out, in, from_mouse);
    COPY_ARRAY(out, in, amount);
    COPY_ARRAY(out, in, axis);
    out->mouse_x = in->mouse_x;
    out->mouse_y = in->mouse_y;
    COPY_ARRAY(out, in, mouse_down);
    COPY_ARRAY(out, in, mouse_was_down);
    COPY_ARRAY(out, in, mouse_pressed);
    out->mouse_moved = in->mouse_moved;
    out->mouse_seen = in->mouse_seen;
    out->mouse_dx = in->mouse_dx;
    out->mouse_dy = in->mouse_dy;
    out->wheel = in->wheel;
    out->wheel_x = in->wheel_x;
    out->pinch = in->pinch;
    out->look_x = in->look_x;
    out->look_y = in->look_y;
    out->move_x = in->move_x;
    out->move_y = in->move_y;
    out->menu_y = in->menu_y;
    out->menu_x = in->menu_x;
    COPY_ARRAY(out, in, typed);
    out->typed_count = SDL_clamp(in->typed_count, 0, INPUT_TYPED_MAX);
    out->shift = in->shift;
    out->ctrl = in->ctrl;
}

void input_tick_give(Input *in, const InputTick *t)
{
    /* The bindings are kept: copied out, the whole Input zeroed (every
     * device field with it), copied back. A local Input is about two
     * kilobytes: fine on the stack. */
    Input bindings;
    input_copy_bindings(&bindings, in);
    SDL_zerop(in);
    input_copy_bindings(in, &bindings);
    in->last_button = INPUT_PAD_NONE;   /* "no press" for the controls screen's fields, as input_init leaves them */
    in->last_mouse = INPUT_MOUSE_NONE;
    COPY_ARRAY(in, t, down);
    COPY_ARRAY(in, t, was_down);
    COPY_ARRAY(in, t, pressed);
    COPY_ARRAY(in, t, from_mouse);
    COPY_ARRAY(in, t, amount);
    COPY_ARRAY(in, t, axis);
    in->mouse_x = t->mouse_x;
    in->mouse_y = t->mouse_y;
    COPY_ARRAY(in, t, mouse_down);
    COPY_ARRAY(in, t, mouse_was_down);
    COPY_ARRAY(in, t, mouse_pressed);
    in->mouse_moved = t->mouse_moved;
    in->mouse_seen = t->mouse_seen;
    in->mouse_dx = t->mouse_dx;
    in->mouse_dy = t->mouse_dy;
    in->wheel = t->wheel;
    in->wheel_x = t->wheel_x;
    in->pinch = t->pinch;
    in->look_x = t->look_x;
    in->look_y = t->look_y;
    in->move_x = t->move_x;
    in->move_y = t->move_y;
    in->menu_y = t->menu_y;
    in->menu_x = t->menu_x;
    COPY_ARRAY(in, t, typed);
    in->typed_count = SDL_clamp(t->typed_count, 0, INPUT_TYPED_MAX);
    in->shift = t->shift;
    in->ctrl = t->ctrl;
}

void agent_act(const Agent *agent, const AgentView *offered, Input *out)
{
    /* The view the agent gets: a copy, with what it did not declare taken out. */
    AgentView view = *offered;
    if ((agent->sees & AGENT_SEES_DEVICES) == 0) view.devices = NULL;
    if ((agent->sees & AGENT_SEES_OBSERVATION) == 0) view.observation = NULL;
    InputTick tick;
    if (agent->act != NULL) {
        agent->act(agent->self, &view, out);
        input_tick_take(&tick, out);
    } else {
        SDL_zero(tick);   /* nobody plays: nothing held */
    }
    input_tick_give(out, &tick);   /* the tick and the bindings, nothing else */
}

/* ---- Tapes ------------------------------------------------------------------ */

void input_tape_init(InputTape *tape, InputTick *buffer, int capacity, int players)
{
    tape->ticks = buffer;
    tape->capacity = SDL_max(capacity, 0);
    tape->players = SDL_max(players, 1);
    tape->count = 0;
}

bool input_tape_add(InputTape *tape, const Input *inputs)
{
    const int at = tape->count * tape->players;   /* where this tick's first InputTick goes */
    if (tape->ticks == NULL || at + tape->players > tape->capacity) return false;
    for (int p = 0; p < tape->players; p++) input_tick_take(&tape->ticks[at + p], &inputs[p]);
    tape->count++;
    return true;
}

const InputTick *input_tape_at(const InputTape *tape, int index, int player)
{
    if (index < 0 || index >= tape->count || player < 0 || player >= tape->players) return NULL;
    return &tape->ticks[index * tape->players + player];
}

/* ---- The general agents --------------------------------------------------------- */

/* The person: the devices' tick, or an empty one where there are none. */
static void devices_act(void *self, const AgentView *view, Input *out)
{
    (void)self;   /* no state */
    InputTick tick;
    if (view->devices != NULL) input_tick_take(&tick, view->devices);
    else SDL_zero(tick);
    input_tick_give(out, &tick);
}

Agent agent_devices(void)
{
    return (Agent){ .name = "devices", .sees = AGENT_SEES_DEVICES, .act = devices_act, .self = NULL };
}

/* A replay: the tape's tick for this tick number, an empty one past its end. */
static void tape_act(void *self, const AgentView *view, Input *out)
{
    const TapeAgent *state = self;
    const InputTick *recorded = NULL;
    if (state->tape != NULL && view->tick >= 1 && view->tick <= (Uint64)state->tape->count) {
        recorded = input_tape_at(state->tape, (int)(view->tick - 1), state->player);
    }
    InputTick empty;
    SDL_zero(empty);
    input_tick_give(out, recorded != NULL ? recorded : &empty);
}

Agent agent_tape(TapeAgent *state)
{
    return (Agent){ .name = "tape", .sees = AGENT_SEES_NOTHING, .act = tape_act, .self = state };
}

bool agent_tape_done(const TapeAgent *state, Uint64 tick)
{
    return state->tape == NULL || tick > (Uint64)state->tape->count;
}
