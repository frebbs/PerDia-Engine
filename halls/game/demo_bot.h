/* =============================================================================
 * game/demo_bot.h: a player made of code
 *
 * Walks the halls as a player would, through the same Input: turns with the
 * LOOK axes, walks forward, fires at what it can see, takes the key and goes
 * through the red door to the exit. It reads only the World and keeps no
 * state, so the same World always gets the same inputs. It plays the
 * title's attract mode (Debug: PERDIA_SCENE=bot) and gives the tests a player.
 * ============================================================================= */
#pragma once

#include "game/world.h"

/* Fills 'in' with this tick's controls for World 'w' ('in' must be the same struct every tick). */
void demo_bot_input(const World *w, Input *in, Uint64 tick);
