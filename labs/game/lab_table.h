/* =============================================================================
 * game/lab_table.h: what the table written by CMake holds
 *
 * game.cmake finds every game/lab_*.c, and writes <build>/labs/generated/lab_table.c:
 * the groups' names (PERDIA_LAB_GROUPS) and one pointer to each lab's LabDef
 * (the 'lab_def_<name>' that its LAB_DEFINE makes), HELLO first and then in
 * alphabetical order. game/lab.c reads them through these declarations. A
 * file lab_<name>.c whose LAB_DEFINE names another lab fails to link, naming the
 * missing lab_def_<name>.
 * ============================================================================= */
#pragma once

#include "game/lab.h"

/* The labs, in the table's order (LabId is an index into it), and how many. */
extern const LabDef *const LAB_TABLE[];
extern const int LAB_TABLE_COUNT;

/* The groups' names, in order, and how many. */
extern const char *const LAB_GROUP_NAMES[];
extern const int LAB_GROUP_COUNT;
