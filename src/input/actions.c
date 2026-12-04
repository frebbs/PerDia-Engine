/* =============================================================================
 * input/actions.c: what every action is: the game's list and the engine's own
 *
 * The GAME's actions come from its list, game/actions.def (or the engine's
 * default list when it has none): this file turns the list into a table of
 * save names, words, flags and default bindings, with an "X-macro" (the
 * list is #included with GAME_ACTION defined to make one table row per line).
 * The ENGINE's own actions (pause, the fixed menu keys, the developer keys)
 * have their defaults below.
 *
 * Scancodes are PHYSICAL key positions, so WASD stays in the same place on
 * AZERTY or Dvorak keyboards.
 * ============================================================================= */

#include "input/input.h"
#include "core/words.h"    /* the word of the engine's own row on the controls screen (GAME_WORD_CONTROLS_PAUSE) */

/* One game action, as its list line describes it. */
typedef struct GameActionDef {
    const char  *save;          /* its name in the save file */
    const char  *label;         /* the controls screen's words */
    int          flags;         /* INPUT_ACTION_* */
    SDL_Scancode keys[INPUT_KEYS_PER_ACTION];
    int          pads[INPUT_KEYS_PER_ACTION];
    int          mouse;
} GameActionDef;

/* The game's list as a table, indexed by Action. (+1: a game may list no
 * action at all, and C allows no array of size 0.) */
static const GameActionDef GAME_ACTIONS[ACTION_GAME_COUNT + 1] = {
#define GAME_ACTION(id, save, label, flags, k1, k2, p1, p2, mouse) \
    [ACTION_##id] = { save, label, flags, { k1, k2 }, { p1, p2 }, mouse },
#define GAME_AXIS(...)
#include "game/actions.def"
#undef GAME_ACTION
#undef GAME_AXIS
    { NULL, "", INPUT_ACTION_FIXED, { SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN }, { INPUT_PAD_NONE, INPUT_PAD_NONE }, INPUT_MOUSE_NONE },   /* the spare last row */
};

/* One game axis: its two actions and its stick. */
typedef struct GameAxisDef {
    Action     negative, positive;
    InputStick stick;
} GameAxisDef;

static const GameAxisDef GAME_AXES[AXIS_COUNT + 1] = {
#define GAME_ACTION(...)
#define GAME_AXIS(id, neg, pos, stick) [AXIS_##id] = { ACTION_##neg, ACTION_##pos, stick },
#include "game/actions.def"
#undef GAME_ACTION
#undef GAME_AXIS
    { ACTION_MENU, ACTION_MENU, INPUT_STICK_NONE },   /* the spare last row (never read) */
};

/* The engine's own actions, indexed from ACTION_GAME_COUNT: E(a) is the row
 * of action 'a'. Every row is written out: a missing pad entry would be 0,
 * and 0 is SDL_GAMEPAD_BUTTON_SOUTH (the A button). */
#define E(a) ((a) - ACTION_GAME_COUNT)
enum { ENGINE_ACTIONS = ACTION_COUNT - ACTION_GAME_COUNT };

static const SDL_Scancode ENGINE_KEYS[ENGINE_ACTIONS][INPUT_KEYS_PER_ACTION] = {
    [E(ACTION_MENU)]       = { SDL_SCANCODE_ESCAPE, SDL_SCANCODE_UNKNOWN },
    [E(ACTION_UP)]         = { SDL_SCANCODE_UP,     SDL_SCANCODE_W },
    [E(ACTION_DOWN)]       = { SDL_SCANCODE_DOWN,   SDL_SCANCODE_S },
    [E(ACTION_CONFIRM)]    = { SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER },
    [E(ACTION_BACK)]       = { SDL_SCANCODE_ESCAPE, SDL_SCANCODE_BACKSPACE },
    [E(ACTION_MENU_LEFT)]  = { SDL_SCANCODE_LEFT,   SDL_SCANCODE_UNKNOWN },
    [E(ACTION_MENU_RIGHT)] = { SDL_SCANCODE_RIGHT,  SDL_SCANCODE_UNKNOWN },
    [E(ACTION_MENU_PAGE_PREV)] = { SDL_SCANCODE_PAGEUP,   SDL_SCANCODE_UNKNOWN },
    [E(ACTION_MENU_PAGE_NEXT)] = { SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_UNKNOWN },
#ifdef PERDIA_DEV_CHEATS
    /* Only in Debug builds: the preprocessor removes these lines from
     * Release builds before the compiler even sees them. */
    [E(ACTION_DEV_IMMORTAL)] = { SDL_SCANCODE_F9,   SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_SKIP)]   = { SDL_SCANCODE_F10,    SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_CLEAR)]  = { SDL_SCANCODE_F6,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_SPEED)]  = { SDL_SCANCODE_F4,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_HELP)]   = { SDL_SCANCODE_F1,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_UNLOCK)] = { SDL_SCANCODE_F8,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_TUNING)] = { SDL_SCANCODE_F7,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_GAME_1)] = { SDL_SCANCODE_F2,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_GAME_2)] = { SDL_SCANCODE_F3,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_GAME_3)] = { SDL_SCANCODE_F5,     SDL_SCANCODE_UNKNOWN },
    [E(ACTION_DEV_GAME_4)] = { SDL_SCANCODE_F11,    SDL_SCANCODE_UNKNOWN },
#endif
};

static const SDL_GamepadButton ENGINE_PADS[ENGINE_ACTIONS][INPUT_KEYS_PER_ACTION] = {
    [E(ACTION_MENU)]       = { SDL_GAMEPAD_BUTTON_START,      SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_UP)]         = { SDL_GAMEPAD_BUTTON_DPAD_UP,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DOWN)]       = { SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_CONFIRM)]    = { SDL_GAMEPAD_BUTTON_SOUTH,      SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_BACK)]       = { SDL_GAMEPAD_BUTTON_EAST,       SDL_GAMEPAD_BUTTON_INVALID },
    /* Not B (east): B is BACK, which pauses the game. */
    [E(ACTION_MENU_LEFT)]  = { SDL_GAMEPAD_BUTTON_DPAD_LEFT,  SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_MENU_RIGHT)] = { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_INVALID },
    /* The shoulders turn a screen's pages. */
    [E(ACTION_MENU_PAGE_PREV)] = { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,  SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_MENU_PAGE_NEXT)] = { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_INVALID },
    /* No pad buttons for the dev cheats. These MUST be listed: a missing entry
     * would be zero, and zero is SDL_GAMEPAD_BUTTON_SOUTH (the A button). */
    [E(ACTION_DEV_IMMORTAL)] = { SDL_GAMEPAD_BUTTON_INVALID,  SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_SKIP)]   = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_CLEAR)]  = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_SPEED)]  = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_HELP)]   = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_UNLOCK)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_TUNING)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_GAME_1)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_GAME_2)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_GAME_3)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
    [E(ACTION_DEV_GAME_4)] = { SDL_GAMEPAD_BUTTON_INVALID,    SDL_GAMEPAD_BUTTON_INVALID },
};

static bool is_game_action(Action a)
{
    return a >= 0 && a < ACTION_GAME_COUNT;
}

static bool valid_slot(Action a, int slot)
{
    return a >= 0 && a < ACTION_COUNT && slot >= 0 && slot < INPUT_KEYS_PER_ACTION;
}

int input_action_flags(Action action)
{
    return is_game_action(action) ? GAME_ACTIONS[action].flags : 0;
}

const char *input_action_label(Action action)
{
    if (is_game_action(action)) return GAME_ACTIONS[action].label;
    return action == ACTION_MENU ? GAME_WORD_CONTROLS_PAUSE : "";
}

const char *input_action_save_name(Action action)
{
    if (!input_action_rebindable(action)) return NULL;
    return is_game_action(action) ? GAME_ACTIONS[action].save : "pause";
}

bool input_action_rebindable(Action action)
{
    if (is_game_action(action)) return (GAME_ACTIONS[action].flags & INPUT_ACTION_FIXED) == 0;
    return action == ACTION_MENU;
}

SDL_Scancode input_default_key(Action action, int slot)
{
    if (!valid_slot(action, slot)) return SDL_SCANCODE_UNKNOWN;
    return is_game_action(action) ? GAME_ACTIONS[action].keys[slot] : ENGINE_KEYS[E(action)][slot];
}

int input_default_button(Action action, int slot)
{
    if (!valid_slot(action, slot)) return INPUT_PAD_NONE;
    /* SDL_GAMEPAD_BUTTON_INVALID is -1 = INPUT_PAD_NONE. */
    return is_game_action(action) ? GAME_ACTIONS[action].pads[slot] : (int)ENGINE_PADS[E(action)][slot];
}

int input_default_mouse(Action action)
{
    return is_game_action(action) ? GAME_ACTIONS[action].mouse : INPUT_MOUSE_NONE;
}

bool input_axis_parts(Axis axis, Action *negative, Action *positive, InputStick *stick)
{
    if (axis < 0 || axis >= AXIS_COUNT) return false;
    *negative = GAME_AXES[axis].negative;
    *positive = GAME_AXES[axis].positive;
    *stick = GAME_AXES[axis].stick;
    return true;
}

/* ---- The names of an action's bindings ---------------------------------- */

/* Adds 'word' to the list in 'out' (of 'size' bytes), in capitals, with
 * 'joiner' before it unless it is the first. SDL_strlcat never writes past
 * 'size' bytes and always ends the string, so a long list is cut short,
 * never overflows. */
static void add_name(char *out, size_t size, const char *word, const char *joiner)
{
    if (out[0] != '\0') SDL_strlcat(out, joiner != NULL ? joiner : " ", size);
    const size_t start = SDL_strlen(out);
    SDL_strlcat(out, word, size);
    for (char *p = out + start; *p != '\0'; p++) *p = (char)SDL_toupper((unsigned char)*p);
}

const char *input_action_keys(const Input *in, Action action, int most, const char *joiner, char *out, size_t size)
{
    if (size == 0) return out;
    out[0] = '\0';
    int count = 0;
    if (action >= 0 && action < ACTION_COUNT) {
        for (int slot = 0; slot < INPUT_KEYS_PER_ACTION && count < most; slot++) {
            const SDL_Scancode key = in->keys[action][slot];
            /* SDL's own static string ("Left Shift"), or "" for a key with no name: never freed. */
            const char *name = key != SDL_SCANCODE_UNKNOWN ? SDL_GetScancodeName(key) : NULL;
            if (name == NULL || name[0] == '\0') continue;
            add_name(out, size, name, joiner);
            count++;
        }
        const int mouse = input_mouse_binding(in, action);
        if (mouse != INPUT_MOUSE_NONE && count < most) {
            add_name(out, size, input_mouse_name(mouse), joiner);
            count++;
        }
    }
    if (count == 0) SDL_strlcpy(out, "-", size);
    return out;
}

const char *input_action_buttons(const Input *in, Action action, int most, const char *joiner, char *out, size_t size)
{
    if (size == 0) return out;
    out[0] = '\0';
    int count = 0;
    if (action >= 0 && action < ACTION_COUNT) {
        for (int slot = 0; slot < INPUT_KEYS_PER_ACTION && count < most; slot++) {
            const int button = in->pads[action][slot];
            if (button == INPUT_PAD_NONE) continue;
            add_name(out, size, input_button_name(button), joiner);
            count++;
        }
    }
    if (count == 0) SDL_strlcpy(out, "-", size);
    return out;
}
