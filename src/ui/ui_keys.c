/* =============================================================================
 * ui/ui_keys.c: key prompts that follow the bindings (see ui_keys.h)
 *
 * Nothing here knows how a key is named: input_action_keys (input/input.h)
 * does, from the bindings alone. This file only carries the names from the
 * update, which has the Input, to the pieces, which have not.
 * ============================================================================= */

#include "ui/ui_keys.h"

#include <SDL3/SDL.h>

void ui_key_names_read(UiKeyNames *names, const Input *in)
{
    /* Every byte first: what is left after a short name is then '\0', so
     * two structs read from the same bindings are equal byte for byte. */
    SDL_memset(names, 0, sizeof *names);
    for (int a = 0; a < ACTION_COUNT; a++) {
        /* 'sizeof names->name[a]' is one row of the table: UI_KEY_NAME_SIZE bytes. */
        input_action_keys(in, (Action)a, 1, NULL, names->name[a], sizeof names->name[a]);
    }
}

const char *ui_key_name(const UiKeyNames *names, Action action)
{
    if ((int)action < 0 || action >= ACTION_COUNT) return "-";
    return names->name[action];
}

void ui_prompt_action(Ui *ui, const UiKeyNames *names, Action action, const char *what)
{
    ui_prompt(ui, ui_key_name(names, action), what);
}
