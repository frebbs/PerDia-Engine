/* =============================================================================
 * core/players.h: the players of a run: who plays each one, and their
 * inputs handed to the World every tick
 *
 * A game's update is handed the inputs of ALL its players at once:
 *
 *     void world_update(World *w, const Input *in, int players, float dt);
 *
 * 'in' points at the first of 'players' Inputs (in[0] is player 0's), one
 * plain value a player, the same kind of value whoever gave it. Who gives
 * it is each player's AGENT (input/agent.h): the person at the devices, a
 * tape played back, the game's bot, later a network peer. A Players holds
 * the agents, asks each one once a fixed tick (players_tick) and keeps the
 * Inputs the World is handed, so the play screen, the attract mode, a
 * replay and a test all run the World through the same few lines.
 *
 * HOW MANY: the game says how many players it has, at compile time, with
 * GAME_PLAYERS in its game/game_info.h (1 when it says nothing: every
 * program in the engine's folder today). players_start fixes the count for
 * a run (1 .. GAME_PLAYERS); every seat has an agent of its own.
 *
 * THE AGENTS THE APP USES (each made here or in input/agent.h):
 *   players_person  the person at the devices (play), with the game's
 *                   autofire applied when the setting is on;
 *   players_bot     the game's scripted player, game/demo_bot.h's
 *                   demo_bot_input (the attract mode, PERDIA_SCENE=bot);
 *   agent_tape      a recorded run played back (input/agent.h).
 * A test or a tool seats any Agent it likes, its own too.
 *
 * RECORDING: give 'record' a tape (input/agent.h, InputTape) and every
 * tick's inputs are added to it after the agents have acted: exactly what
 * the World was handed. Seat a tape agent on that tape, start the World
 * from the same GameSetup, and the run repeats (players_play and
 * players_print are the harness that checks it, for any game).
 *
 * THE FINGERPRINT of a run is made FIELD BY FIELD from what the engine
 * knows of every game, tick after tick: the inputs each player was handed
 * and what the World did with them (its events, every field of each, and
 * its phase and the time in it). On purpose not from the World's raw bytes:
 * a struct copied from a temporary may carry PADDING (the unused bytes the
 * compiler puts between fields for alignment) left over from whatever was
 * on the stack, so two equal Worlds reached by different calls can differ
 * there. A game's own state is checked through what it emits, and, when
 * the game DESCRIBES its World (GAME_WORLD_DESC in game/game_info.h:
 * core/describe.h), through every field of it too (core/dump.h, dump_hash:
 * field by field, so padding never counts here either).
 *
 * THE CLOCK of the decisions' notes (core/why.h, why_clock) is set here,
 * to the run's tick, before every world_update: a note says which tick
 * decided, in the App, the demo and a headless run alike.
 *
 * Determinism: nothing here reads a clock, the frame rate or a device. The
 * agents' clock is 'tick', the run's own count. The device Input comes in
 * from the App (an argument), and only an agent that declared it sees it.
 *
 * Ownership: a Players is plain data the App embeds (App.players) or a
 * caller keeps (a 'static' in a test: it holds a whole Input a player). Its
 * agents' state is BORROWED (an Agent's 'self'), except the person's and
 * the tape agents', which live inside it (person, tapes). 'record' is
 * borrowed. Nothing to free.
 *
 * Example (from tests/test_players.c: a run recorded, then played again):
 *     players_start(&p, 1);
 *     players_seat(&p, 0, who);
 *     p.record = &tape;
 *     const Uint64 played = players_play(&p, &w, &SETUP, TICKS);
 *     players_start(&p, 1);
 *     players_seat(&p, 0, players_tape(&p, 0, &tape));
 *     const Uint64 replayed = players_play(&p, &w, &SETUP, TICKS);
 *     CHECK(played == replayed);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/agent.h"
#include "game/game_info.h"   /* GAME_PLAYERS, if the game says */
#include "game/world.h"       /* World, GameSetup: the game's */

/* How many players the game has: its GAME_PLAYERS (game/game_info.h), or 1. */
#ifndef GAME_PLAYERS
#define GAME_PLAYERS 1
#endif
_Static_assert(GAME_PLAYERS >= 1, "GAME_PLAYERS (game/game_info.h) is at least 1");

/* The person's own state: what the settings ask of a person's input. */
typedef struct PersonAgent {
    bool autofire;   /* Settings > Accessibility: the game's world_apply_autofire on every tick */
} PersonAgent;

/* The players of a run. */
typedef struct Players {
    int        count;                   /* players in this run: 1 .. GAME_PLAYERS, fixed by players_start */
    Uint64     tick;                    /* ticks asked for so far: the agents' clock (the next is tick + 1) */
    Agent      agent[GAME_PLAYERS];     /* who plays each player (all zero: nobody, nothing held) */
    Input      input[GAME_PLAYERS];     /* each player's input this tick: what world_update is handed */
    InputTape *record;                  /* BORROWED: every tick's inputs are added to it; NULL: none */
    PersonAgent person;                 /* the state of players_person's agents */
    TapeAgent  tapes[GAME_PLAYERS];     /* the state of players_tape's agents, one a player */
} Players;

/* A new run of 'count' players (clamped to 1 .. GAME_PLAYERS): every field
 * zeroed (no agent, nothing held, no record, the clock at 0). */
void players_start(Players *p, int count);

/* Seats 'agent' as player 'player' (nothing for a player out of range). */
void players_seat(Players *p, int player, Agent agent);

/* The person at the devices, with autofire as p->person.autofire says
 * (the play screen sets it from the settings each tick). Its state is
 * p->person: the agent is good while 'p' is. It sees the devices, and the
 * observation (the World) for the game's autofire alone. */
Agent players_person(Players *p);

/* The game's scripted player, demo_bot_input (game/demo_bot.h), handed
 * the observation as the World. On purpose, at game over it presses no
 * game action: a run it plays ends with its game (the attract mode's rule).
 * It has no state of its own (the game's bot keeps none). */
Agent players_bot(void);

/* A replay of player 'player's column of 'tape' (BORROWED: it must outlive
 * the run), played as player 'player'; its state is p->tapes[player]. */
Agent players_tape(Players *p, int player, const InputTape *tape);

/* One fixed tick: the clock moves on, each seat's Input is given the
 * devices' bindings (when there are devices: the HUD names the player's own
 * keys whoever plays), each agent acts (input/agent.h, agent_act) with what
 * it declared of 'devices' (the App's, or NULL) and 'observation' (the
 * World, only read), and the inputs are added to 'record', if any. Returns
 * p->input: 'p->count' Inputs, for world_update; BORROWED from 'p'. */
const Input *players_tick(Players *p, const Input *devices, const World *observation);

/* ---- The replay harness ------------------------------------------------------- */

/* Folds one tick into the fingerprint 'print' and returns the new one
 * (64-bit FNV-1a: start from PLAYERS_PRINT_START): the tick fields of the
 * p->count Inputs in p->input (none when 'p' is NULL: the World's start),
 * then the World's phase, the time in it and its events of the tick, each
 * field of each, and, when the game describes its World (GAME_WORLD_DESC),
 * the World itself (dump_hash: every live field). Equal runs give equal prints on every machine of a build;
 * a different input or event in any tick gives another (as a hash: almost
 * surely). Only reads. */
#define PLAYERS_PRINT_START 0xcbf29ce484222325ull   /* FNV-1a's offset basis (a macro: an enum cannot hold 64 bits) */
Uint64 players_print(Uint64 print, const Players *p, const World *w);

/* Plays a run headless: starts 'w' from 'setup', then 'ticks' fixed ticks,
 * each asking p's agents (players_tick, no devices) and handing their
 * inputs to world_update. 'p' is used as the caller seated it (call
 * players_start and players_seat first; set p->record to record the run).
 * Returns the run's fingerprint: the start and every tick folded in with
 * players_print. No App: no events are dispatched, no sound, nothing drawn. */
Uint64 players_play(Players *p, World *w, const GameSetup *setup, int ticks);
