/* =============================================================================
 * ui/item_screen_input.c: a game's Input turned into the item screen's and
 * the hotbar's presses (see item_screen.h and hotbar.h)
 *
 * The one file of the item screen that reads a game's Input (input/input.h
 * is built from the game's list of actions), as ui_input_actions.c is for
 * the interface's pieces. Every field read is one a tape records
 * (input/agent.h, InputTick): the mouse's place and buttons, Shift, the
 * wheel, the menu directions, the actions, the keys typed in order. So a
 * replay presses exactly what the person pressed.
 * ============================================================================= */
#include "ui/hotbar.h"
#include "ui/item_screen.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"   /* tune.menu_stick_threshold */
#include "input/input.h"

/* A game's action, if it names one: pressed this tick. */
static bool action_pressed(const Input *in, int action)
{
    return action >= 0 && action < ACTION_COUNT && input_pressed(in, (Action)action);
}

void item_press_from_input(ItemPress *out, const Input *in, const ItemPressKeys *keys)
{
    SDL_zerop(out);
    out->x = in->mouse_x;
    out->y = in->mouse_y;
    out->pointer = in->mouse_seen;
    out->moved = in->mouse_moved;
    /* The buttons as BUTTONS, their edges worked out here as well, so an
     * Input a bot fills with only mouse_down still clicks. */
    const bool left = in->mouse_down[INPUT_MOUSE_LEFT], left_was = in->mouse_was_down[INPUT_MOUSE_LEFT];
    const bool right = in->mouse_down[INPUT_MOUSE_RIGHT], right_was = in->mouse_was_down[INPUT_MOUSE_RIGHT];
    out->primary_held = left;
    out->primary_pressed = in->mouse_pressed[INPUT_MOUSE_LEFT] || (left && !left_was);
    out->primary_released = left_was && !left;
    out->secondary_held = right;
    out->secondary_pressed = in->mouse_pressed[INPUT_MOUSE_RIGHT] || (right && !right_was);
    out->secondary_released = right_was && !right;
    out->shift = in->shift;
    const float push = tune.menu_stick_threshold;
    out->nav_x = in->menu_x < -push ? -1 : in->menu_x > push ? 1 : 0;
    out->nav_y = in->menu_y < -push ? -1 : in->menu_y > push ? 1 : 0;
    out->confirm = input_confirm_pressed(in);   /* Enter, a pad's A, the game's confirming actions: never the mouse */
    if (keys == NULL) return;
    out->half = action_pressed(in, keys->half);
    out->transfer = action_pressed(in, keys->transfer);
    out->drop = action_pressed(in, keys->drop);
    out->close = action_pressed(in, keys->close);
}

/* The number key typed this tick (1 .. 9, and 0 as 10), or 0: the first
 * that is not a key's own repeat. Read by place (the scancode), so it is
 * the row of numbers on any keyboard layout. */
static int number_typed(const Input *in)
{
    const int n = SDL_clamp(in->typed_count, 0, INPUT_TYPED_MAX);
    for (int i = 0; i < n; i++) {
        if ((in->typed[i] & INPUT_TYPED_REPEAT) != 0) continue;
        const int code = (int)in->typed[i];
        if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return code - SDL_SCANCODE_1 + 1;
        if (code == SDL_SCANCODE_0) return 10;
    }
    return 0;
}

void hotbar_press_from_input(HotbarPress *out, const Input *in, int prev_action, int next_action)
{
    SDL_zerop(out);
    out->number = number_typed(in);
    out->wheel = in->wheel;
    out->step = (action_pressed(in, next_action) ? 1 : 0) - (action_pressed(in, prev_action) ? 1 : 0);
}
