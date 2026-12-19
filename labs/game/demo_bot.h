/* =============================================================================
 * game/demo_bot.h: the labs played by code
 *
 * The open lab's own bot (lab_bot, game/lab.h) plays it; in the demo (the
 * title's attract mode; Debug: PERDIA_SCENE=bot) the bot also moves on to the
 * next lab every tune.demo_lab_seconds, unless PERDIA_LAB pinned one
 * (game/dev.c), so a snapshot run shows several labs. It reads only the
 * World and has no randomness of its own: the same World always gets the
 * same input.
 * ============================================================================= */
#pragma once

#include "game/world.h"

/* Fills 'in' with this tick's input of 'player' for World 'w'. 'in' must
 * be the same struct every tick (it remembers what was held, to tell new
 * presses). The engine's bot agent (players_bot, core/players.h) calls it;
 * the labs have one player, so 'player' is 0. */
void demo_bot_input(const World *w, int player, Input *in, Uint64 tick);
