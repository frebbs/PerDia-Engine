/* =============================================================================
 * input/input.c: keyboard, gamepad and mouse sampling, mapped to actions
 * and axes (what they are: input/actions.c, from the game's list)
 * ============================================================================= */

#include "input/input.h"

#include <string.h>   /* memset */
#include "core/math.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */

enum { BINDINGS_PER_ACTION = INPUT_KEYS_PER_ACTION };

/* The default bindings, words and flags of every action are in
 * input/actions.c (the game's list and the engine's own). */

void input_init(Input *input)
{
    memset(input, 0, sizeof *input);
    input_reset_keys(input);
    input_reset_buttons(input);
    input->last_button = INPUT_PAD_NONE;
    input->last_mouse = INPUT_MOUSE_NONE;
    /* We don't need to open gamepads here. SDL sends an
     * SDL_EVENT_GAMEPAD_ADDED event for every pad that's already plugged
     * in at start-up, and input_handle_event opens them. */
}

static void update_mouse_axes(Input *input);   /* below, with the axes */

void input_set_mouse(Input *input, float x, float y, bool left, bool right, bool middle)
{
    const bool now[INPUT_MOUSE_BUTTONS] = { [INPUT_MOUSE_LEFT] = left, [INPUT_MOUSE_RIGHT] = right, [INPUT_MOUSE_MIDDLE] = middle };
    /* The very first call only notes where the mouse is: it has not "moved". */
    input->mouse_moved = input->mouse_seen && (x != input->mouse_x || y != input->mouse_y);
    const bool clicked = input->mouse_latched[INPUT_MOUSE_LEFT] || input->mouse_latched[INPUT_MOUSE_RIGHT] || input->mouse_latched[INPUT_MOUSE_MIDDLE];
    if (input->mouse_moved || left || right || middle || clicked) input->mouse_seen = true;   /* (a click too short to be held now counts too) */
    if (!input->mouse_seen && (input->mouse_x != 0.0f || input->mouse_y != 0.0f) && (x != input->mouse_x || y != input->mouse_y)) input->mouse_seen = input->mouse_moved = true;
    input->mouse_x = x;
    input->mouse_y = y;
    /* A button counts as down this tick if it is held now OR a button-down
     * event came since the last tick (mouse_latched): a click that went down
     * and up between two ticks is then down, and pressed, for this one tick.
     * A latched press also counts as NEW when the button was held last tick
     * (let go and pressed again between two ticks). */
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) {
        input->mouse_was_down[b] = input->mouse_down[b];
        input->mouse_down[b]     = now[b] || input->mouse_latched[b];
        input->mouse_pressed[b]  = input->mouse_latched[b] || (now[b] && !input->mouse_was_down[b]);
        input->mouse_latched[b]  = false;
    }
    /* The actions bound to a mouse button: down while it is held. Their
     * keys and pad buttons were read by input_update, just before, and it
     * knows nothing of the mouse's buttons: so an action that is not down
     * yet is down ONLY thanks to the mouse, from its very first tick, and is
     * marked for the menus (input_confirm_pressed). */
    bool any = false;
    for (int a = 0; a < ACTION_COUNT; a++) {
        const int b = input_mouse_binding(input, (Action)a);
        if (b == INPUT_MOUSE_NONE || b >= INPUT_MOUSE_BUTTONS || !input->mouse_down[b] || input->down[a]) continue;   /* (a wheel notch is never held) */
        input->down[a] = true;
        input->amount[a] = 1.0f;
        input->from_mouse[a] = true;
        if (!input->was_down[a] || input->mouse_pressed[b]) input->pressed[a] = true;
        any = true;
    }
    if (any) update_mouse_axes(input);
}

void input_shutdown(Input *input)
{
    for (int i = 0; i < INPUT_MAX_GAMEPADS; i++) {
        if (input->gamepads[i] != NULL) {
            SDL_CloseGamepad(input->gamepads[i]);
            input->gamepads[i] = NULL;
            input->pad_ids[i] = 0;
        }
    }
}

/* Marks every action bound to this key (or button) as latched. */
static void latch_pad(Input *input, int button);   /* below */
static void latch_key(Input *input, SDL_Scancode key)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            if (input->keys[a][b] == key && key != SDL_SCANCODE_UNKNOWN) {
                input->latched[a] = true;
            }
        }
    }
}

static void latch_pad(Input *input, int button)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            if (input->pads[a][b] == button && button != INPUT_PAD_NONE) {
                input->latched[a] = true;
            }
        }
    }
    input->last_button = button;   /* for the controls screen */
}

/* How far a trigger must be pulled to count as pressed (of 32767), and how
 * far before its pull counts at all (input_amount): a resting trigger may
 * read a little above 0. */
#define TRIGGER_PRESS 16000
#define TRIGGER_REST  1600

/* A wheel notch (any way) or a pinch "pressed": every action bound to it
 * is latched for the next tick, and the controls screen hears of it. */
static void latch_mouse(Input *input, int binding)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        if (input_mouse_binding(input, (Action)a) == binding) input->latched[a] = true;
    }
    input->last_mouse = binding;
}

/* The wheel: notches collected both ways until the next tick, and the
 * actions bound to a notch pressed (for one tick, like a click). One event
 * presses only the way it turned furthest: a trackpad's swipe up always
 * drifts a little sideways, and that drift must not press WHEEL LEFT. */
static void turn_wheel(Input *input, const SDL_MouseWheelEvent *wheel)
{
    const float flip = wheel->direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
    const float x = wheel->x * flip, y = wheel->y * flip;
    input->wheel_pending += y;
    input->wheel_x_pending += x;
    if (x == 0.0f && y == 0.0f) return;
    if (SDL_fabsf(y) >= SDL_fabsf(x)) latch_mouse(input, y > 0.0f ? INPUT_MOUSE_WHEEL_UP : INPUT_MOUSE_WHEEL_DOWN);
    else                              latch_mouse(input, x > 0.0f ? INPUT_MOUSE_WHEEL_RIGHT : INPUT_MOUSE_WHEEL_LEFT);
}

#if INPUT_HAS_PINCH
/* A pinch update: SDL gives the change of scale since the last one (above
 * 1: the fingers spread). Kept as its log, so the updates of a tick add up
 * (log(a * b) = log a + log b). A scale of 0 or less means nothing. */
static void pinch_by(Input *input, float scale)
{
    if (!(scale > 0.0f) || scale == 1.0f) return;   /* (the '!' form is also false for NaN) */
    const float step = SDL_logf(scale);
    input->pinch_pending += step;
    latch_mouse(input, step > 0.0f ? INPUT_MOUSE_PINCH_OPEN : INPUT_MOUSE_PINCH_CLOSE);
}
#endif

/* A trigger moved on one pad. Each pad slot remembers its OWN two triggers
 * (trigger_down[slot]): with one memory for all pads, a second pad's resting
 * trigger would clear the first pad's held one, and its next reading would
 * count as a fresh press. The slot is the one whose id (pad_ids) the event
 * carries; an event from a pad this Input did not open (every slot was in
 * use) is ignored, as input_update never reads that pad either. (SDL's ids
 * start at 1. A test's hand-made event carries id 0, and so does every
 * slot of an Input with no pads: such an event lands in slot 0.) */
static void pull_trigger(Input *input, const SDL_GamepadAxisEvent *gaxis)
{
    int slot = -1;
    for (int i = 0; i < INPUT_MAX_GAMEPADS && slot < 0; i++) {
        if (input->pad_ids[i] == gaxis->which) slot = i;
    }
    if (slot < 0) return;
    const int  t    = (gaxis->axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) ? 1 : 0;
    const bool down = gaxis->value > TRIGGER_PRESS;
    if (down && !input->trigger_down[slot][t]) {
        latch_pad(input, t == 0 ? INPUT_PAD_LT : INPUT_PAD_RT);
    }
    input->trigger_down[slot][t] = down;
}

/* A gamepad was plugged in or pulled out: open it into the first free slot,
 * or close it and empty its slot (its id and its triggers' memory too).
 *
 * 'event' is a pointer, so we reach its fields with '->'. 'event->type' is
 * shorthand for '(*event).type': follow the pointer, then take the field. */
static void plug_gamepad(Input *input, const SDL_Event *event)
{
    if (event->type == SDL_EVENT_GAMEPAD_ADDED) {
        for (int i = 0; i < INPUT_MAX_GAMEPADS; i++) {
            if (input->gamepads[i] != NULL) continue;   /* in use: we want the first free slot */
            input->gamepads[i] = SDL_OpenGamepad(event->gdevice.which);
            if (input->gamepads[i] != NULL) {
                input->pad_ids[i] = event->gdevice.which;
                input->trigger_down[i][0] = input->trigger_down[i][1] = false;
                SDL_Log("Gamepad connected: %s", SDL_GetGamepadName(input->gamepads[i]));
            }
            return;
        }
        SDL_Log("Gamepad ignored: all %d slots in use", INPUT_MAX_GAMEPADS);
    } else if (event->type == SDL_EVENT_GAMEPAD_REMOVED) {
        for (int i = 0; i < INPUT_MAX_GAMEPADS; i++) {
            SDL_Gamepad *pad = input->gamepads[i];
            if (pad != NULL && input->pad_ids[i] == event->gdevice.which) {
                SDL_Log("Gamepad disconnected: %s", SDL_GetGamepadName(pad));
                SDL_CloseGamepad(pad);
                input->gamepads[i] = NULL;   /* the pointer is now invalid, so forget it */
                input->pad_ids[i] = 0;
                input->trigger_down[i][0] = input->trigger_down[i][1] = false;
                return;
            }
        }
    }
}

void input_handle_event(Input *input, const SDL_Event *event)
{
    /* A mouse button: latch the BUTTON (a quick click between two ticks still
     * counts, for the menus and for the actions bound to it: input_set_mouse
     * uses the latch), and note it for the controls screen. The actions are
     * not latched here: input_update would then count the click as a key. */
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        const int b = event->button.button == SDL_BUTTON_LEFT ? INPUT_MOUSE_LEFT
                    : event->button.button == SDL_BUTTON_RIGHT ? INPUT_MOUSE_RIGHT
                    : event->button.button == SDL_BUTTON_MIDDLE ? INPUT_MOUSE_MIDDLE : INPUT_MOUSE_NONE;
        if (b != INPUT_MOUSE_NONE) {
            input->mouse_latched[b] = true;
            input->last_mouse = b;
        }
        return;
    }
    if (event->type == SDL_EVENT_MOUSE_WHEEL) {
        turn_wheel(input, &event->wheel);
        return;
    }
#if INPUT_HAS_PINCH
    /* A trackpad's pinch (SDL 3.4): BEGIN and END carry no amount. */
    if (event->type == SDL_EVENT_PINCH_UPDATE) {
        pinch_by(input, event->pinch.scale);
        return;
    }
#endif
    /* Mouse motion: collected until the next tick (mouse-look). */
    if (event->type == SDL_EVENT_MOUSE_MOTION) {
        input->mouse_dx_pending += event->motion.xrel;
        input->mouse_dy_pending += event->motion.yrel;
        return;
    }
    /* Every key down, auto-repeats too, in order: what a text field types. */
    if (event->type == SDL_EVENT_KEY_DOWN && input->typed_pending_count < INPUT_TYPED_MAX &&
        event->key.scancode > SDL_SCANCODE_UNKNOWN && event->key.scancode < SDL_SCANCODE_COUNT) {
        input->typed_pending[input->typed_pending_count++] =
            (Uint16)((unsigned)event->key.scancode | (event->key.repeat ? INPUT_TYPED_REPEAT : 0u));
    }
    /* Key auto-repeat sends extra KEY_DOWN events while a key is held; we
     * ignore those (event->key.repeat), so holding a key isn't a stream of presses. */
    if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) {
        latch_key(input, event->key.scancode);
        input->last_key = event->key.scancode;   /* for the controls screen */
        return;
    }
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        latch_pad(input, (int)event->gbutton.button);
        return;
    }
    /* The triggers are axes: a pull past half way is a fresh "press". */
    if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
        (event->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || event->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
        pull_trigger(input, &event->gaxis);
        return;
    }
    plug_gamepad(input, event);
}

/* Reads a stick axis as -1..+1, with the deadzone removed and the remaining
 * range stretched back to 0..1, so movement still starts smoothly at the
 * edge of the deadzone. */
static float read_stick(SDL_Gamepad *pad, SDL_GamepadAxis axis)
{
    /* Axes are 16-bit signed integers: -32768..32767. The (float) cast
     * converts before dividing, giving a fractional result. */
    float v = (float)SDL_GetGamepadAxis(pad, axis) / 32767.0f;
    float magnitude = v < 0.0f ? -v : v;
    if (magnitude < tune.input_stick_deadzone) {
        return 0.0f;
    }
    float sign = v < 0.0f ? -1.0f : 1.0f;
    return sign * clampf((magnitude - tune.input_stick_deadzone) / (1.0f - tune.input_stick_deadzone), 0.0f, 1.0f);
}

/* One axis from two digital actions (-1, 0 or +1) and the stick: whichever
 * is pushed further wins. */
static float axis_with_stick(bool negative, bool positive, float stick)
{
    float digital = (positive ? 1.0f : 0.0f) - (negative ? 1.0f : 0.0f);
    return SDL_fabsf(stick) > SDL_fabsf(digital) ? stick : digital;
}

/* A stick axis of whichever pad pushes it furthest (0 with no pad). */
static float pad_stick(const Input *input, SDL_GamepadAxis axis)
{
    float v = 0.0f;
    for (int p = 0; p < INPUT_MAX_GAMEPADS; p++) {
        if (input->gamepads[p] == NULL) continue;
        const float s = read_stick(input->gamepads[p], axis);
        if (SDL_fabsf(s) > SDL_fabsf(v)) v = s;
    }
    return v;
}

/* The game's axes: each from its two actions (-1, 0 or +1) and its stick
 * (anything between), whichever is pushed further. The first two are also
 * move_x and move_y, as every game had before it could list its own.
 * 'only_mouse': just the axes with an action a mouse button holds
 * (update_mouse_axes, below). */
static void update_axes(Input *input, bool only_mouse)
{
    static const SDL_GamepadAxis STICKS[] = { SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY };
    for (int x = 0; x < AXIS_COUNT; x++) {
        Action neg, pos;
        InputStick stick;
        if (!input_axis_parts((Axis)x, &neg, &pos, &stick)) {
            if (!only_mouse) input->axis[x] = 0.0f;
            continue;
        }
        if (only_mouse && !input->from_mouse[neg] && !input->from_mouse[pos]) continue;
        const float s = (stick >= 0 && stick <= INPUT_STICK_RIGHT_Y) ? pad_stick(input, STICKS[stick]) : 0.0f;
        input->axis[x] = clampf(axis_with_stick(input->down[neg], input->down[pos], s), -1.0f, 1.0f);
    }
    input->move_x = AXIS_COUNT > 0 ? input->axis[0] : 0.0f;
    input->move_y = AXIS_COUNT > 1 ? input->axis[1] : 0.0f;
}

/* input_update worked the axes out before the mouse's buttons were known
 * (input_set_mouse comes after it): an axis with an action that a mouse
 * button holds is worked out again, so it reads -1 or +1 for as long as the
 * button is held. Only those: the other axes are left as they are (a bot or
 * a test may have set them by hand). */
static void update_mouse_axes(Input *input)
{
    update_axes(input, true);
}

/* Looking round: the mouse's motion since the last tick (mouse-look), and
 * the right stick of whichever pad pushes it furthest on each axis. */
static void update_look(Input *input)
{
    input->mouse_dx = input->mouse_dx_pending;
    input->mouse_dy = input->mouse_dy_pending;
    input->mouse_dx_pending = input->mouse_dy_pending = 0.0f;
    input->wheel = input->wheel_pending;
    input->wheel_x = input->wheel_x_pending;
    input->pinch = input->pinch_pending;
    input->wheel_pending = input->wheel_x_pending = input->pinch_pending = 0.0f;
    input->look_x = input->look_y = 0.0f;
    for (int p = 0; p < INPUT_MAX_GAMEPADS; p++) {
        if (input->gamepads[p] == NULL) continue;
        const float lx = read_stick(input->gamepads[p], SDL_GAMEPAD_AXIS_RIGHTX);
        const float ly = read_stick(input->gamepads[p], SDL_GAMEPAD_AXIS_RIGHTY);
        if (SDL_fabsf(lx) > SDL_fabsf(input->look_x)) input->look_x = lx;
        if (SDL_fabsf(ly) > SDL_fabsf(input->look_y)) input->look_y = ly;
    }
}

void input_update(Input *input)
{
    /* SDL_GetKeyboardState returns a POINTER to SDL's own array of key
     * states, one bool per scancode. We don't own that memory: we only read
     * it, and we must not free it. 'const bool *' means we can't write to it. */
    const bool *keys = SDL_GetKeyboardState(NULL);

    for (int a = 0; a < ACTION_COUNT; a++) {
        input->was_down[a] = input->down[a];   /* remember last tick */
        input->from_mouse[a] = false;          /* (input_set_mouse marks it again) */

        bool  down = false;
        float pull = 0.0f;   /* the strongest trigger bound to it, 0..1 */
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            SDL_Scancode key = input->keys[a][b];   /* the player's binding (M10) */
            if (key != SDL_SCANCODE_UNKNOWN && keys[key]) {   /* keys[key]: index the array */
                down = true;
            }
            int button = input->pads[a][b];   /* the player's binding (M10) */
            if (button == INPUT_PAD_NONE) {
                continue;
            }
            for (int p = 0; p < INPUT_MAX_GAMEPADS; p++) {
                SDL_Gamepad *pad = input->gamepads[p];
                if (pad == NULL) continue;
                if (button == INPUT_PAD_LT || button == INPUT_PAD_RT) {
                    SDL_GamepadAxis axis = (button == INPUT_PAD_LT) ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                    const Sint16 value = SDL_GetGamepadAxis(pad, axis);
                    if (value > TRIGGER_PRESS) down = true;
                    if (value > TRIGGER_REST) pull = SDL_max(pull, (float)(value - TRIGGER_REST) / (float)(SDL_JOYSTICK_AXIS_MAX - TRIGGER_REST));
                } else if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)button)) {
                    down = true;
                }
            }
        }
        /* A latched tap counts as both "down" and "pressed" for this one tick,
         * even if the key has already been released. Then the latch is cleared. */
        /* Only a trigger gives part of a pull; anything else held gives all of it. */
        const bool digital = (down && pull <= 0.0f) || input->latched[a];
        input->amount[a]  = digital ? 1.0f : SDL_min(pull, 1.0f);
        input->down[a]    = down || input->latched[a];
        input->pressed[a] = input->latched[a] || (input->down[a] && !input->was_down[a]);
        input->latched[a] = false;
    }

    /* The keys typed since the last tick, in order, and the two modifiers
     * that make a scrubbed number finer or coarser (ui/ui_number.h). */
    SDL_memcpy(input->typed, input->typed_pending, sizeof input->typed);
    input->typed_count = input->typed_pending_count;
    input->typed_pending_count = 0;
    input->shift = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    input->ctrl = keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL];

    update_axes(input, false);
    /* Menu up/down: the FIXED menu keys, or the left stick. */
    input->menu_y = clampf(axis_with_stick(input->down[ACTION_UP], input->down[ACTION_DOWN], pad_stick(input, SDL_GAMEPAD_AXIS_LEFTY)), -1.0f, 1.0f);

    /* Menu left/right: the FIXED menu keys (arrows, d-pad), or the stick. */
    float menu = 0.0f;
    if (input->down[ACTION_MENU_LEFT])  menu -= 1.0f;
    if (input->down[ACTION_MENU_RIGHT]) menu += 1.0f;
    for (int p = 0; p < INPUT_MAX_GAMEPADS; p++) {
        if (input->gamepads[p] == NULL) continue;
        float stick = read_stick(input->gamepads[p], SDL_GAMEPAD_AXIS_LEFTX);
        if (SDL_fabsf(stick) > SDL_fabsf(menu)) {
            menu = stick;
        }
    }
    input->menu_x = clampf(menu, -1.0f, 1.0f);
    update_look(input);
}

bool input_down(const Input *input, Action action)
{
    if (action < 0 || action >= ACTION_COUNT) return false;   /* outside the arrays: never read there */
    return input->down[action];
}

float input_amount(const Input *input, Action action)
{
    if (action < 0 || action >= ACTION_COUNT) return 0.0f;
    if (input->amount[action] > 0.0f) return input->amount[action];
    return input->down[action] ? 1.0f : 0.0f;   /* set down by hand (a bot, a test) */
}

bool input_pressed(const Input *input, Action action)
{
    /* Computed in input_update: newly down this tick, or tapped since the last one. */
    if (action < 0 || action >= ACTION_COUNT) return false;
    return input->pressed[action];
}

void input_autofire(Input *input, Action action, bool press_every_tick)
{
    if (action < 0 || action >= ACTION_COUNT) return;   /* nothing to hold */
    input->down[action]    = true;
    input->pressed[action] = press_every_tick || !input->was_down[action];
}

bool input_any_activity(const Input *input)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        if (input->down[a] || input->pressed[a]) return true;
    }
    for (int x = 0; x < AXIS_COUNT; x++) {
        if (input->axis[x] != 0.0f) return true;
    }
    return input->menu_x != 0.0f || input->menu_y != 0.0f;
}

bool input_confirm_pressed(const Input *input)
{
    if (input->pressed[ACTION_CONFIRM]) return true;
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        if (input->pressed[a] && !input->from_mouse[a] && (input_action_flags((Action)a) & INPUT_ACTION_CONFIRMS)) return true;
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * Key rebinding (M10)
 * --------------------------------------------------------------------------- */


void input_reset_keys(Input *input)
{
    /* The keyboard-and-mouse page's defaults: keys and mouse buttons. */
    for (int a = 0; a < ACTION_COUNT; a++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) input->keys[a][b] = input_default_key((Action)a, b);
        input->mice[a] = input_default_mouse((Action)a) + 1;   /* (kept as button + 1: 0 = none) */
    }
}


bool input_key_bindable(SDL_Scancode key)
{
    switch (key) {
    case SDL_SCANCODE_UNKNOWN:
    case SDL_SCANCODE_ESCAPE:      /* always "back" / pause */
    case SDL_SCANCODE_RETURN:      /* always "confirm" */
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_BACKSPACE:   /* clears a binding on the controls screen */
    case SDL_SCANCODE_F7:          /* dev: reload tuning (M15) */
    case SDL_SCANCODE_F1:          /* dev cheats (Debug builds) */
    case SDL_SCANCODE_F2:
    case SDL_SCANCODE_F3:
    case SDL_SCANCODE_F4:
    case SDL_SCANCODE_F5:
    case SDL_SCANCODE_F6:
    case SDL_SCANCODE_F8:
    case SDL_SCANCODE_F9:
    case SDL_SCANCODE_F10:
    case SDL_SCANCODE_F11:
    case SDL_SCANCODE_F12:         /* the performance overlay (every build: ui/perf_overlay.h) */
        return false;
    default:
        return key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT;
    }
}

/* Actions the game flags INPUT_ACTION_MOVES may share keys and buttons
 * with the fixed menu directions (the arrows move the ship AND the menu
 * cursor), but nothing else may: FIRE on the Up arrow would confirm in every
 * menu instead of moving (M14 review). */
static bool shares_menu_key(Action action)
{
    return (input_action_flags(action) & INPUT_ACTION_MOVES) == 0;
}

/* The menu's direction actions: their keys and buttons must keep moving
 * the cursor. (FIRE sharing CONFIRM's button is fine and on purpose.) */
static const Action MENU_DIRECTIONS[] = { ACTION_UP, ACTION_DOWN, ACTION_MENU_LEFT, ACTION_MENU_RIGHT };
enum { MENU_DIRECTION_COUNT = sizeof MENU_DIRECTIONS / sizeof MENU_DIRECTIONS[0] };

/* True if a menu direction uses this key / pad button. */
static bool fixed_key(const Input *input, SDL_Scancode key)
{
    for (int i = 0; i < MENU_DIRECTION_COUNT; i++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            if (input->keys[MENU_DIRECTIONS[i]][b] == key) return true;
        }
    }
    return false;
}

static bool fixed_button(const Input *input, int button)
{
    for (int i = 0; i < MENU_DIRECTION_COUNT; i++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            if (input->pads[MENU_DIRECTIONS[i]][b] == button) return true;
        }
    }
    return false;
}

bool input_bind_key(Input *input, Action action, int slot, SDL_Scancode key)
{
    if (!input_action_rebindable(action) || slot < 0 || slot >= BINDINGS_PER_ACTION) {
        return false;
    }
    if (key != SDL_SCANCODE_UNKNOWN && (!input_key_bindable(key) || (shares_menu_key(action) && fixed_key(input, key)))) {
        return false;
    }
    /* A key does one thing: take it away from every other rebindable slot. */
    if (key != SDL_SCANCODE_UNKNOWN) {
        for (int a = 0; a < ACTION_COUNT; a++) {
            if (!input_action_rebindable((Action)a)) continue;
            for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
                if (input->keys[a][b] == key) input->keys[a][b] = SDL_SCANCODE_UNKNOWN;
            }
        }
    }
    input->keys[action][slot] = key;
    return true;
}


SDL_Scancode input_take_key(Input *input)
{
    SDL_Scancode key = input->last_key;
    input->last_key = SDL_SCANCODE_UNKNOWN;
    return key;
}

/* ---------------------------------------------------------------------------
 * Gamepad rebinding (M10)
 * --------------------------------------------------------------------------- */


void input_copy_bindings(Input *to, const Input *from)
{
    /* The three binding tables, each a fixed block: sizeof gives its bytes. */
    SDL_memcpy(to->keys, from->keys, sizeof to->keys);
    SDL_memcpy(to->mice, from->mice, sizeof to->mice);
    SDL_memcpy(to->pads, from->pads, sizeof to->pads);
}

void input_reset_buttons(Input *input)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
            input->pads[a][b] = input_default_button((Action)a, b);
        }
    }
}

bool input_button_bindable(int button)
{
    switch (button) {
    case SDL_GAMEPAD_BUTTON_EAST:    /* B: always "back" (and pauses in game) */
    case SDL_GAMEPAD_BUTTON_START:   /* always pause */
    case SDL_GAMEPAD_BUTTON_GUIDE:   /* belongs to the system */
        return false;
    default:
        return button >= 0 && button < INPUT_PAD_COUNT;
    }
}

bool input_bind_button(Input *input, Action action, int slot, int button)
{
    if (!input_action_rebindable(action) || slot < 0 || slot >= BINDINGS_PER_ACTION) {
        return false;
    }
    if (button != INPUT_PAD_NONE && (!input_button_bindable(button) || (shares_menu_key(action) && fixed_button(input, button)))) {
        return false;
    }
    if (button != INPUT_PAD_NONE) {
        for (int a = 0; a < ACTION_COUNT; a++) {
            if (!input_action_rebindable((Action)a)) continue;
            for (int b = 0; b < BINDINGS_PER_ACTION; b++) {
                if (input->pads[a][b] == button) input->pads[a][b] = INPUT_PAD_NONE;
            }
        }
    }
    input->pads[action][slot] = button;
    return true;
}

const char *input_button_name(int button)
{
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:          return "A";
    case SDL_GAMEPAD_BUTTON_EAST:           return "B";
    case SDL_GAMEPAD_BUTTON_WEST:           return "X";
    case SDL_GAMEPAD_BUTTON_NORTH:          return "Y";
    case SDL_GAMEPAD_BUTTON_BACK:           return "BACK";
    case SDL_GAMEPAD_BUTTON_GUIDE:          return "GUIDE";
    case SDL_GAMEPAD_BUTTON_START:          return "START";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:     return "LS";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:    return "RS";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  return "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB";
    case SDL_GAMEPAD_BUTTON_DPAD_UP:        return "D-PAD UP";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      return "D-PAD DOWN";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:      return "D-PAD LEFT";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     return "D-PAD RIGHT";
    case INPUT_PAD_LT:                      return "LT";
    case INPUT_PAD_RT:                      return "RT";
    case INPUT_PAD_NONE:                    return "-";
    default:                                return "PAD";   /* paddles, touchpad, misc */
    }
}

int input_take_button(Input *input)
{
    int b = input->last_button;
    input->last_button = INPUT_PAD_NONE;
    return b;
}

/* ---------------------------------------------------------------------------
 * Mouse button bindings (engine 0.10)
 * --------------------------------------------------------------------------- */

bool input_bind_mouse(Input *input, Action action, int button)
{
    /* Only the game's rebindable actions: pause and the menus use the mouse their own way. */
    if (!input_action_rebindable(action) || action >= ACTION_GAME_COUNT) return false;
    if (button < INPUT_MOUSE_NONE || button >= INPUT_MOUSE_BINDINGS) return false;
    if (button != INPUT_MOUSE_NONE) {
        for (int a = 0; a < ACTION_COUNT; a++) {
            if (input->mice[a] == button + 1) input->mice[a] = 0;   /* a button does one thing */
        }
    }
    input->mice[action] = button + 1;
    return true;
}

int input_mouse_binding(const Input *input, Action action)
{
    if (action < 0 || action >= ACTION_COUNT) return INPUT_MOUSE_NONE;
    const int b = input->mice[action] - 1;
    return (b >= 0 && b < INPUT_MOUSE_BINDINGS) ? b : INPUT_MOUSE_NONE;
}

const char *input_mouse_name(int button)
{
    switch (button) {
    case INPUT_MOUSE_LEFT:   return "MOUSE LEFT";
    case INPUT_MOUSE_RIGHT:  return "MOUSE RIGHT";
    case INPUT_MOUSE_MIDDLE: return "MOUSE MIDDLE";
    case INPUT_MOUSE_WHEEL_UP:   return "WHEEL UP";
    case INPUT_MOUSE_WHEEL_DOWN: return "WHEEL DOWN";
    case INPUT_MOUSE_WHEEL_LEFT:  return "WHEEL LEFT";
    case INPUT_MOUSE_WHEEL_RIGHT: return "WHEEL RIGHT";
    case INPUT_MOUSE_PINCH_OPEN:  return "PINCH OPEN";
    case INPUT_MOUSE_PINCH_CLOSE: return "PINCH CLOSE";
    default:                 return "-";
    }
}

int input_take_mouse(Input *input)
{
    const int b = input->last_mouse;
    input->last_mouse = INPUT_MOUSE_NONE;
    return b;
}
