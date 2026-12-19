/* =============================================================================
 * game/level_text.h: the halls' living parts, from their level text
 *
 * data/halls.level (baked into the program) holds the lights, the switch,
 * the lift, the areas and the links; level_text_load empties the World's
 * lamps, switches, lifts, areas and links and fills them from it. Called
 * when the halls start, after game/level.c built the rooms and doors.
 * Ownership: the World's pools only; nothing is allocated or kept.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "game/world.h"
#include "systems/level3d_text.h"

/* Fills the World's living parts from data/halls.level. False: the text
 * has a mistake, written to 'error' ('size' bytes, the caller's; may be
 * NULL), and the pools are left empty or part filled (the tests read it). */
bool level_text_load(World *w, char *error, size_t size);

/* The level text as the last level_text_load read it (its lights' names and
 * groups: game/probes.c groups the lamps' bounced light by them). BORROWED:
 * this file's static arrays, valid until the next load. */
const Level3 *level_text_level(void);
