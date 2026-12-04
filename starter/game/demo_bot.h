/* =============================================================================
 * game/demo_bot.h: a player made of code
 *
 * Walks round the room as a player would, through the same Input: it turns
 * as a mouse would, walks forward and jumps now and then. It reads only the
 * World and keeps no state, so the same World always gets the same inputs.
 * It plays the title's attract mode (Debug: PERDIA_SCENE=bot) and gives the
 * tests a player.
 * ============================================================================= */
#pragma once

#include "game/world.h"

/* Fills 'in' with this tick's controls for World 'w' ('in' must be the same struct every tick). */
void demo_bot_input(const World *w, Input *in, Uint64 tick);
