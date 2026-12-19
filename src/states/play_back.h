/* =============================================================================
 * states/play_back.h: who gets "back" during play, the play screen or the World
 *
 * In play, Esc / Start (ACTION_MENU) and Backspace / pad B (ACTION_BACK)
 * belong to the play screen: they pause the game (and on the game-over
 * screen they go back to the title), and the World never sees them. A game
 * that draws a screen of its own INSIDE play (a journal, a map, an
 * inventory) wants "back" to close that screen instead. It says so with the
 * optional hook GAME_WANTS_BACK(world) in game/game_info.h: a function of
 * its own that answers a GameBack. While the answer is not
 * GAME_BACK_PAUSES, the play screen hands the presses it gives up to the
 * World, which finds them pressed in its Input as usual.
 *
 * The decision (play_takes_back) is a pure function of the answer and the
 * two presses, so it is tested headless; states/play.c asks the hook through
 * app_wants_back (core/app.h), which answers GAME_BACK_PAUSES for a game
 * that names no hook: such a game behaves exactly as before.
 *
 * Decided 2026-12-01: by default only BACK goes to the World, and Esc / Start
 * still pause, so a player can always reach the pause menu with the key
 * every game uses for it. (Esc is bound to both MENU and BACK: a press of
 * Esc pauses, a press of Backspace or pad B goes to the World.) A game whose
 * in-world screen must also take Esc answers GAME_BACK_AND_MENU_TO_WORLD,
 * and then gives its own way out of that screen with Esc.
 *
 * The hook is asked once a tick, BEFORE world_update, about the World as
 * the last tick left it: a World that opens its screen on tick N gets the
 * BACK presses from tick N+1, and one press closing it is used once (the
 * next press pauses again).
 *
 * Example (from labs/game/world.c):
 *     GameBack world_wants_back(const World *w)
 *     {
 *         if (w->list_open) return GAME_BACK_TO_WORLD;   // BACK shuts the list
 *         if (w->lab == LAB_WANTS_BACK) return lab_wants_back_answer(&w->lab_state.wants_back);
 *         return GAME_BACK_PAUSES;
 *     }
 * and in game/game_info.h:
 *     #include "states/play_back.h"
 *     struct World;
 *     GameBack world_wants_back(const struct World *w);
 *     #define GAME_WANTS_BACK world_wants_back
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The game's answer to "who gets back now?" (GAME_WANTS_BACK). */
typedef enum GameBack {
    GAME_BACK_PAUSES,             /* the engine's default: MENU and BACK pause (the title at game over) */
    GAME_BACK_TO_WORLD,           /* BACK goes to the World; MENU (Esc, Start) still pauses */
    GAME_BACK_AND_MENU_TO_WORLD,  /* both go to the World: the game gives its own way out */
} GameBack;

/* Why play was left, handed to the game's GAME_PLAY_LEFT hook (app_play_left,
 * core/app.h): the hook is called once per play, when play ends. */
typedef enum GamePlayLeft {
    GAME_PLAY_LEFT_TITLE,   /* the player went back to the title: the pause menu's QUIT TO TITLE, or the game-over screen's way out */
    GAME_PLAY_LEFT_QUIT,    /* the program is closing with play (or its pause menu) on screen: the window was closed, a signal came, or the game called app_quit */
} GamePlayLeft;

/* Whether the play screen takes this tick's presses for itself (pauses, or
 * at game over goes back to the title) rather than letting the World tick
 * with them: 'wants' is the game's answer, 'menu_pressed' and
 * 'back_pressed' whether ACTION_MENU and ACTION_BACK were newly pressed. An
 * answer out of the enum's range counts as GAME_BACK_PAUSES. */
bool play_takes_back(GameBack wants, bool menu_pressed, bool back_pressed);
