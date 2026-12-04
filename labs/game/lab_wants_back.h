/* =============================================================================
 * game/lab_wants_back.h: the WANTS BACK lab: "back" closes a screen the
 * World draws inside play (states/play_back.h, the GAME_WANTS_BACK hook)
 *
 * What it shows: FIRE opens a panel drawn by the World itself (as a game's
 * journal, map or inventory would be). While it is open the labs' World
 * answers the engine's GAME_WANTS_BACK question (game/world.c,
 * world_wants_back) with this lab's answer, so Backspace or pad B reach the
 * lab and shut the panel instead of pausing. ALT switches whether Esc and
 * Start go to the lab too (GAME_BACK_AND_MENU_TO_WORLD) or still pause
 * (GAME_BACK_TO_WORLD, the usual choice). The lab counts the BACK and MENU
 * presses it received, and shows for each key what the play screen does
 * with it now (play_takes_back). With the panel shut the answer is
 * GAME_BACK_PAUSES: every one of those keys pauses, and the lab never sees
 * them.
 *
 * The state's rules: fixed size, no pointer, zeroed before start
 * (game/lab.c).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "states/play_back.h"
#include "game/lab.h"
#include "game/lab_tick.h"

typedef struct LabWantsBack {
    bool  panel_open;   /* the World's own panel is shown */
    bool  menu_too;     /* ALT: Esc / Start go to the lab too while the panel is open */
    int   opens;        /* times FIRE opened the panel */
    int   backs;        /* BACK presses the lab received (each shuts the panel) */
    int   menus;        /* MENU presses the lab received (only with 'menu_too') */
    float flash;        /* 1 just after a press arrived, fading to 0 */
} LabWantsBack;

/* The lab's answer to GAME_WANTS_BACK, through the labs' World: what the
 * play screen does with BACK and MENU now. Only reads '*s'. */
GameBack lab_wants_back_answer(const LabWantsBack *s);

/* This lab's entry in the table (made by its LAB_DEFINE, game/lab.h): the World compares with it to know the lab is open. */
extern const LabDef lab_def_wants_back;
