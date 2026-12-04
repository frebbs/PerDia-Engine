/* =============================================================================
 * ui/ui_keys.h: key prompts that follow the bindings: an action's key by name
 *
 * ui_prompt (ui/ui.h) shows a key's name the caller types, which is right
 * for a key that is fixed (Enter, Esc) and wrong for an action the player
 * may REBIND: the prompt would go on saying "T" after T was given away.
 * The bindings are in the game's Input (input/input.h), which the update
 * is handed every tick and the draw never is. So the names cross from one
 * to the other in a small plain struct:
 *
 *   in the UPDATE   ui_key_names_read(&names, in): the name of each
 *                   action's key as it is bound now, written into
 *                   'names' (a few short compares and copies an action:
 *                   cheap enough for every tick, so a rebinding shows at
 *                   once);
 *   in the PIECES   ui_prompt_action(ui, &names, ACTION_X, "WHAT IT DOES")
 *                   where ui_prompt(ui, "T", ...) stood: called in both
 *                   passes, like every piece. ui_key_name gives the name
 *                   alone, to build a text of several ("W A S D").
 *
 * Pattern: plain data, no state of its own. Per game: the list of actions
 * is the game's, so these two files are compiled for each game, like
 * ui_input_actions.c, and are not in the library a host links (a host has
 * raw keys, whose names it knows).
 *
 * Ownership: a UiKeyNames is the caller's, fixed size, no pointers: the
 * texts are INSIDE it, so it may be copied, kept in a World or be a static.
 * It holds nothing but the words of the bindings it was last read from:
 * the same bindings always give the same bytes. (A World that is compared
 * byte for byte with a replay made under OTHER bindings keeps it beside
 * the World, not in it.)
 *
 * Example (from labs/game/lab_ui.c):
 *     ui_key_names_read(&s->keys, t->in);   // the update: the keys as they are bound now
 *     ...
 *     ui_prompt_action(ui, keys, ACTION_ALT, "STYLE");   // the pieces, in both passes
 * ============================================================================= */
#pragma once

#include "input/input.h"
#include "ui/ui.h"

/* The bytes one action's name may take, the '\0' included: a longer one is
 * cut ("KEYPAD BACKSPACE" is 16 letters). */
enum { UI_KEY_NAME_SIZE = 24 };

/* The name of every action's first binding. 'name[action]' is an array of
 * chars inside the struct, a C string; unused bytes are '\0'. */
typedef struct UiKeyNames {
    char name[ACTION_COUNT][UI_KEY_NAME_SIZE];
} UiKeyNames;

/* Fills '*names' (every byte) from the bindings in 'in': for each action
 * the name of its first key, or of its mouse button when it has no key, in
 * capitals (input_action_keys with 'most' 1); "-" when nothing is bound.
 * Call it in the update. 'in' is only read. */
void ui_key_names_read(UiKeyNames *names, const Input *in);

/* The name read for 'action' ("-" out of range). BORROWED from '*names':
 * good for as long as that struct is, and not changed. */
const char *ui_key_name(const UiKeyNames *names, Action action);

/* ui_prompt with the key box showing the key 'action' is bound to now. */
void ui_prompt_action(Ui *ui, const UiKeyNames *names, Action action, const char *what);
