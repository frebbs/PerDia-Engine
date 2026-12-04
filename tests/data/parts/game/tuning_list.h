/* =============================================================================
 * tests/data/parts/game/tuning_list.h: a tuning list split into parts (test data)
 *
 * Not a game's list: the smallest list that includes a part, for the
 * engine.tuning_parts tests (CMakeLists.txt), which check that the tuning bake
 * (tools/bake_tuning.py) reads the part too. Never compiled.
 * ============================================================================= */
TF(first_number, 0.0f, 10.0f,
   "a number in the list itself")
#include "game/tuning_list_more.h"   /* the part: the bake reads it in place */
