/* =============================================================================
 * ui/ui_input_host.c: the interface's input from a host's raw keys (see ui.h)
 *
 * A host (core/host.h: a viewer, a tool) has no actions and no bindings,
 * only "is this key down, did it go down this tick". This adapter says
 * which keys mean what to the interface, once, so every host's panels
 * answer to the same keys. It depends on no game: it is in the library
 * perdia with the rest of the interface.
 * ============================================================================= */

#include "ui/ui.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/host.h"

_Static_assert(HOST_TYPED_REPEAT == UI_TYPED_REPEAT, "a host's typed keys are read by ui_input_type");

/* -1, 0 or +1 from two held keys (both or neither: 0). */
static int pair(bool negative, bool positive)
{
    return (positive ? 1 : 0) - (negative ? 1 : 0);
}

void ui_input_from_host(UiInput *out, const struct HostInput *in, bool wasd)
{
    SDL_zerop(out);
    out->pointer_x = in->mouse_x;
    out->pointer_y = in->mouse_y;
    out->pointer_valid = in->mouse_x >= 0.0f && in->mouse_x < (float)GAME_WIDTH
                      && in->mouse_y >= 0.0f && in->mouse_y < (float)GAME_HEIGHT;
    out->pressed = host_button_pressed(in, SDL_BUTTON_LEFT);
    out->held = host_button(in, SDL_BUTTON_LEFT);
    /* 'released' stays false: a HostInput keeps no "last tick", and the Ui
     * sees the button go up by itself. */
    out->wheel = in->wheel;
    out->confirm = host_pressed(in, SDL_SCANCODE_RETURN) || host_pressed(in, SDL_SCANCODE_KP_ENTER);
    out->back = host_pressed(in, SDL_SCANCODE_ESCAPE) || host_pressed(in, SDL_SCANCODE_BACKSPACE);
    out->nav_x = pair(host_key(in, SDL_SCANCODE_LEFT) || (wasd && host_key(in, SDL_SCANCODE_A)),
                      host_key(in, SDL_SCANCODE_RIGHT) || (wasd && host_key(in, SDL_SCANCODE_D)));
    out->nav_y = pair(host_key(in, SDL_SCANCODE_UP) || (wasd && host_key(in, SDL_SCANCODE_W)),
                      host_key(in, SDL_SCANCODE_DOWN) || (wasd && host_key(in, SDL_SCANCODE_S)));
    out->adjust = pair(host_key(in, SDL_SCANCODE_MINUS) || host_key(in, SDL_SCANCODE_KP_MINUS),
                       host_key(in, SDL_SCANCODE_EQUALS) || host_key(in, SDL_SCANCODE_KP_PLUS));
    out->tab = pair(host_key(in, SDL_SCANCODE_PAGEUP), host_key(in, SDL_SCANCODE_PAGEDOWN));
    /* A number scrubbed finer or coarser, and typed into (ui/ui_number.h). */
    out->fine = host_key(in, SDL_SCANCODE_LSHIFT) || host_key(in, SDL_SCANCODE_RSHIFT);
    out->coarse = host_key(in, SDL_SCANCODE_LCTRL) || host_key(in, SDL_SCANCODE_RCTRL);
    ui_input_type(out, in->typed, SDL_min(in->typed_count, HOST_TYPED_MAX));
}
