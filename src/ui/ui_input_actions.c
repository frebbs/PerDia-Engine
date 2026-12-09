/* =============================================================================
 * ui/ui_input_actions.c: the interface's input from a game's actions (see ui.h)
 *
 * A game reads its controls as ACTIONS (input/input.h), which a player may
 * rebind. The interface takes the same ones the engine's menus take
 * (ui/menu.c), so a panel over a game answers to the keys, the pad and the
 * mouse a menu does: the FIXED menu directions and pages (never rebound),
 * confirm, BACK or MENU, the pointer and its left button, the wheel.
 *
 * The one file of the interface that is compiled for each game: the list
 * of actions is the game's (game/actions.def), and the stick's threshold
 * its tuning's. Everything else in ui/ui.h depends on no game.
 * ============================================================================= */

#include "ui/ui.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"   /* tune.menu_stick_threshold */
#include "input/input.h"

_Static_assert(INPUT_TYPED_REPEAT == UI_TYPED_REPEAT, "a game's typed keys are read by ui_input_type");

void ui_input_from_actions(UiInput *out, const struct Input *in)
{
    SDL_zerop(out);
    out->pointer_x = in->mouse_x;
    out->pointer_y = in->mouse_y;
    out->pointer_valid = in->mouse_seen;
    /* The left button, read as the BUTTON (not as the action it may be
     * bound to). Its edges are worked out here too, so an Input filled by
     * hand (a bot, a test) that only sets mouse_down still clicks. */
    const bool down = in->mouse_down[INPUT_MOUSE_LEFT], was = in->mouse_was_down[INPUT_MOUSE_LEFT];
    out->held = down;
    out->pressed = in->mouse_pressed[INPUT_MOUSE_LEFT] || (down && !was);
    out->released = was && !down;
    out->wheel = in->wheel;
    out->confirm = input_confirm_pressed(in);   /* Enter, pad A, the game's confirming actions: never the mouse */
    out->back = input_pressed(in, ACTION_BACK) || input_pressed(in, ACTION_MENU);
    const float push = tune.menu_stick_threshold;
    out->nav_x = in->menu_x < -push ? -1 : in->menu_x > push ? 1 : 0;
    out->nav_y = in->menu_y < -push ? -1 : in->menu_y > push ? 1 : 0;
    /* The pages: the engine's two fixed page actions (Page Up / Page Down,
     * a pad's shoulders), HELD, as the directions are: the Ui turns one page
     * a press. Read from the Input, so a bot's or a replay's Input turns a
     * page exactly as a player's does. */
    out->tab = (in->down[ACTION_MENU_PAGE_NEXT] ? 1 : 0) - (in->down[ACTION_MENU_PAGE_PREV] ? 1 : 0);
    /* A number scrubbed finer or coarser, and typed into (ui/ui_number.h):
     * the keyboard's own keys, read by place; a pad has none. */
    out->fine = in->shift;
    out->coarse = in->ctrl;
    ui_input_type(out, in->typed, SDL_clamp(in->typed_count, 0, INPUT_TYPED_MAX));
}
