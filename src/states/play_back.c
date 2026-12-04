/* =============================================================================
 * states/play_back.c: who gets "back" during play (see play_back.h)
 *
 * One pure function: no App, no Input, only three plain values in and a
 * bool out, so the tests try every case without a window.
 * ============================================================================= */

#include "states/play_back.h"

bool play_takes_back(GameBack wants, bool menu_pressed, bool back_pressed)
{
    switch (wants) {
    case GAME_BACK_TO_WORLD:          return menu_pressed;   /* Esc / Start still pause; BACK alone goes on to the World */
    case GAME_BACK_AND_MENU_TO_WORLD: return false;          /* the World has both */
    case GAME_BACK_PAUSES:
    default:                          return menu_pressed || back_pressed;
    }
}
