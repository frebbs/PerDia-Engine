/* =============================================================================
 * core/players.c: the players of a run and the replay harness
 * (see players.h)
 * ============================================================================= */

#include "core/players.h"

#include <SDL3/SDL.h>
#include "core/config.h"     /* GAME_TICK_DT */
#include "core/dump.h"       /* dump_hash: the World field by field, when the game describes it */
#include "core/why.h"        /* why_clock: the decisions' notes are stamped with the run's tick */
#include "game/demo_bot.h"   /* demo_bot_input: the game's scripted player */
#include "game/game_info.h"  /* the game's optional switches: GAME_ACCESS_NO_AUTOFIRE */

void players_start(Players *p, int count)
{
    SDL_zerop(p);   /* 'p' is a pointer: SDL_zerop zeroes what it points at, sizeof *p bytes */
    p->count = SDL_clamp(count, 1, GAME_PLAYERS);
}

void players_seat(Players *p, int player, Agent agent)
{
    if (player < 0 || player >= GAME_PLAYERS) return;
    p->agent[player] = agent;
}

/* The person: the devices' tick, then the game's autofire when it is on. */
static void person_act(void *self, const AgentView *view, Input *out)
{
    const PersonAgent *person = self;
    const Agent devices = agent_devices();
    agent_act(&devices, view, out);
#ifndef GAME_ACCESS_NO_AUTOFIRE
    if (person->autofire && view->observation != NULL) {
        world_apply_autofire((const World *)view->observation, out);   /* (a game without the row has no such function) */
    }
#else
    (void)person;
#endif
}

Agent players_person(Players *p)
{
    return (Agent){ .name = "person", .sees = AGENT_SEES_DEVICES | AGENT_SEES_OBSERVATION, .act = person_act, .self = &p->person };
}

/* The bot: the game's demo_bot_input, with no game action pressed at game over. */
static void bot_act(void *self, const AgentView *view, Input *out)
{
    (void)self;   /* the game's bot keeps no state of its own */
    const World *w = view->observation;
    if (w == NULL) {   /* nothing to see (never in the App): nothing held */
        const InputTick empty = { 0 };
        input_tick_give(out, &empty);
        return;
    }
    demo_bot_input(w, view->player, out, view->tick);
    if (w->phase == PHASE_GAME_OVER) {
        for (int a = 0; a < ACTION_GAME_COUNT; a++) out->pressed[a] = false;
    }
}

Agent players_bot(void)
{
    return (Agent){ .name = "bot", .sees = AGENT_SEES_OBSERVATION, .act = bot_act, .self = NULL };
}

Agent players_tape(Players *p, int player, const InputTape *tape)
{
    const int seat = SDL_clamp(player, 0, GAME_PLAYERS - 1);
    p->tapes[seat] = (TapeAgent){ .tape = tape, .player = player };
    return agent_tape(&p->tapes[seat]);
}

const Input *players_tick(Players *p, const Input *devices, const World *observation)
{
    p->tick++;
    why_clock(p->tick);   /* the notes of this tick's decisions (core/why.h) carry this tick */
    const AgentView offered = { .tick = p->tick, .devices = devices, .observation = observation };
    for (int i = 0; i < p->count; i++) {
        if (devices != NULL) input_copy_bindings(&p->input[i], devices);
        AgentView mine = offered;
        mine.player = i;
        agent_act(&p->agent[i], &mine, &p->input[i]);
    }
    if (p->record != NULL && p->record->players == p->count) (void)input_tape_add(p->record, p->input);   /* a full tape just stops */
    return p->input;
}

/* ---- The replay harness ------------------------------------------------------- */

/* FNV-1a, 64 bits: for each byte, XOR it in, then multiply by the FNV
 * prime. Unsigned arithmetic wraps, as a hash wants. Any object may be read
 * as bytes through an 'unsigned char' pointer: C allows it. */
static Uint64 fold_bytes(Uint64 h, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

/* One whole number, and one float by its exact bits (memcpy: the bits,
 * not the value converted to an integer). */
static Uint64 fold_int(Uint64 h, Sint64 v)
{
    return fold_bytes(h, &v, sizeof v);
}

static Uint64 fold_float(Uint64 h, float f)
{
    Uint32 bits;
    SDL_memcpy(&bits, &f, sizeof bits);
    return fold_int(h, bits);
}

/* One event, field by field: never its padding. */
static Uint64 fold_event(Uint64 h, const GameEvent *e)
{
    h = fold_int(h, e->type);
    h = fold_int(h, e->value);
    h = fold_int(h, e->place);
    h = fold_float(h, e->screen_x);
    h = fold_float(h, e->at.x);
    h = fold_float(h, e->at.y);
    h = fold_float(h, e->at.z);
    h = fold_int(h, e->wave);
    h = fold_int(h, e->lives);
    h = fold_int(h, e->score);
    h = fold_int(h, e->difficulty);
    h = fold_int(h, e->mode);
    return fold_int(h, (e->flawless ? 1 : 0) | (e->perfect ? 2 : 0) | (e->cheated ? 4 : 0));
}

Uint64 players_print(Uint64 print, const Players *p, const World *w)
{
    Uint64 h = print;
    for (int i = 0; p != NULL && i < p->count; i++) {
        InputTick tick;   /* input_tick_take zeroes it first: its padding is 0 */
        input_tick_take(&tick, &p->input[i]);
        h = fold_bytes(h, &tick, sizeof tick);
    }
    h = fold_int(h, w->phase);
    h = fold_float(h, w->phase_time);
    h = fold_int(h, w->events.count);
    h = fold_int(h, w->events.dropped);
    for (int e = 0; e < w->events.count && e < EVENT_QUEUE_MAX; e++) h = fold_event(h, &w->events.items[e]);
#ifdef GAME_WORLD_DESC
    h = dump_hash(h, GAME_WORLD_DESC, w);   /* the whole World, field by field (core/dump.h): the game describes it */
#endif
    return h;
}

Uint64 players_play(Players *p, World *w, const GameSetup *setup, int ticks)
{
    world_start(w, setup);
    Uint64 print = players_print(PLAYERS_PRINT_START, NULL, w);   /* the start: its events (game started...) */
    for (int t = 0; t < ticks; t++) {
        const Input *in = players_tick(p, NULL, w);
        world_update(w, in, p->count, GAME_TICK_DT);
        print = players_print(print, p, w);
    }
    return print;
}
