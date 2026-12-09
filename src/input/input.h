/* =============================================================================
 * input/input.h: turns keys, gamepad buttons and mouse buttons into ACTIONS
 *
 * Game code never asks "is the space bar down?". It asks "is FIRE down?".
 *
 * THE GAME DECIDES ITS ACTIONS (engine 0.10). Its list, game/actions.def,
 * names each action, the words the controls screen shows for it, its default
 * keys, pad buttons and mouse button, and a few flags; and its AXES, each
 * made of two actions and a stick. A game that lists nothing gets the
 * engine's default list (src/defaults/game/actions.def: move four ways,
 * FIRE, JUMP, DASH, USE). The engine keeps only its OWN actions: pause, the
 * fixed menu keys and the developer keys. So the engine supports every
 * device and the rebinding, and the game says what there is to do.
 *
 * A game action line:
 *     GAME_ACTION(ID, "save_name", "WORDS", flags, key1, key2, pad1, pad2, mouse)
 *   ID           the enum value ACTION_ID
 *   save_name    its name in the save file (key_<save_name>_1 = ...): keep it
 *                once players have saves, or their bindings for it reset
 *   WORDS        the controls screen's words (the vector font's characters)
 *   flags        INPUT_ACTION_MOVES: may share keys with the fixed menu
 *                  directions (arrows, W, S, the d-pad);
 *                INPUT_ACTION_CONFIRMS: also confirms in menus (as Space and
 *                  Ctrl did); INPUT_ACTION_HIDDEN: not on the controls
 *                  screen (still saved); INPUT_ACTION_FIXED: hidden and not
 *                  rebindable at all; 0: none
 *   key1, key2   SDL_SCANCODE_... (SDL_SCANCODE_UNKNOWN: none)
 *   pad1, pad2   SDL_GAMEPAD_BUTTON_..., INPUT_PAD_LT / INPUT_PAD_RT (the
 *                triggers) or INPUT_PAD_NONE
 *   mouse        INPUT_MOUSE_LEFT / _RIGHT / _MIDDLE, INPUT_MOUSE_WHEEL_UP / _DOWN
 *                (0.14), INPUT_MOUSE_WHEEL_LEFT / _RIGHT, INPUT_MOUSE_PINCH_OPEN /
 *                _CLOSE (the trackpad) or INPUT_MOUSE_NONE
 * An axis line (Input.axis[AXIS_ID], -1..1):
 *     GAME_AXIS(ID, NEGATIVE_ACTION_ID, POSITIVE_ACTION_ID, stick)
 *   stick        INPUT_STICK_LEFT_X / _LEFT_Y / _RIGHT_X / _RIGHT_Y or
 *                INPUT_STICK_NONE; the keys give -1 / 0 / +1, the stick
 *                anything between, and whichever is pushed further counts.
 * The version of the list (engine 0.28, optional): a game that changes its
 * default bindings after players have saves adds, once, in its list
 *     #define GAME_CONTROLS_VERSION 2
 * and raises it at each such change; a save made under a smaller number
 * gets every action's new defaults (systems/save.h, save_controls_upgrade).
 * Without the line the version is 0 and saved bindings are always kept.
 *
 * Who owns what: the App embeds ONE Input (app->input) for the whole run,
 * a plain struct with fixed arrays (no heap). It calls input_init once,
 * input_handle_event for every SDL event, input_update and then
 * input_set_mouse once per gameplay tick, and input_shutdown at the end.
 * The game's World is handed a pointer to it each tick and mostly only
 * READS it ('const Input *'); a test or a bot fills an Input by hand
 * instead (down[], axis[], move_x...). The gamepad pointers inside are
 * SDL's objects, opened and closed here. Every game on the engine (sample,
 * arena, rooms, orbit, halls) reads its controls this way.
 *
 * Example (from halls/game/world.c):
 *     b->yaw = angle_delta(0.0f, b->yaw + in->mouse_dx * tune.mouse_turn
 *                                + in->axis[AXIS_LOOK_X] * tune.turn_rate * dt);
 *     const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x,
 *                            .jump = input_down(in, ACTION_JUMP),
 *                            .crouch = input_down(in, ACTION_CROUCH) };
 *     if (w->phase_time >= tune.game_over_input_delay && input_pressed(in, ACTION_FIRE)) {
 *         GameSetup again = w->setup;   // a new game, the same setup
 *     }
 *
 * Example (as the removed TRACKPAD lab did it): a map panned by two fingers on
 * a trackpad (wheel and wheel_x) and zoomed by a pinch (pinch: a log, so
 * the zoom is multiplied by its exp) or by ALT and the wheel:
 *     const bool alt = input_down(in, ACTION_ALT);
 *     s->cam_x += (in->wheel_x * PAN_PER_NOTCH + in->move_x * KEY_PAN * t->dt) / s->zoom;
 *     const float zoom_log = in->pinch + (alt ? in->wheel * WHEEL_ZOOM : 0.0f) - in->axis[AXIS_LOOK_Y] * KEY_ZOOM * t->dt;
 *     s->zoom = clampf(s->zoom * SDL_expf(zoom_log), ZOOM_MIN, ZOOM_MAX);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "game/game_info.h"   /* the default list asks GAME_NO_JUMP */

/* The flags of a game action (combine with |). */
enum {
    INPUT_ACTION_MOVES    = 1,   /* may share keys with the fixed menu directions */
    INPUT_ACTION_CONFIRMS = 2,   /* also confirms in menus */
    INPUT_ACTION_FIXED    = 4,   /* not rebindable, not on the controls screen */
    INPUT_ACTION_HIDDEN   = 8,   /* not on the controls screen, but rebindable and saved */
};

/* The sticks an axis can read. */
typedef enum InputStick {
    INPUT_STICK_NONE = -1,
    INPUT_STICK_LEFT_X, INPUT_STICK_LEFT_Y, INPUT_STICK_RIGHT_X, INPUT_STICK_RIGHT_Y,
} InputStick;

/* The mouse's buttons, as indices into Input.mouse_down and friends;
 * INPUT_MOUSE_NONE in a binding means "no mouse button". */
enum { INPUT_MOUSE_NONE = -1, INPUT_MOUSE_LEFT, INPUT_MOUSE_RIGHT, INPUT_MOUSE_MIDDLE, INPUT_MOUSE_BUTTONS };

/* The mouse WHEEL as more bindings (engine 0.14): a notch up or down
 * presses the action bound to it for one tick, as a click would (it is
 * never "held"). Bound, saved and shown like the buttons.
 * THE TRACKPAD: a sideways scroll (a tilting wheel, two fingers
 * swiped left or right) is WHEEL LEFT / RIGHT, and a pinch is PINCH OPEN
 * (the fingers spread: zoom in) or PINCH CLOSE (they close: zoom out); each
 * presses its action on every tick it moves. One scroll event presses only
 * the way it went furthest, so a two-finger swipe up that drifts a little
 * sideways is WHEEL UP alone. New values go at the end, so the numbers
 * already in players' save files keep their meaning. */
enum {
    INPUT_MOUSE_WHEEL_UP = INPUT_MOUSE_BUTTONS, INPUT_MOUSE_WHEEL_DOWN,
    INPUT_MOUSE_WHEEL_LEFT, INPUT_MOUSE_WHEEL_RIGHT,
    INPUT_MOUSE_PINCH_OPEN, INPUT_MOUSE_PINCH_CLOSE,
    INPUT_MOUSE_BINDINGS
};

/* Whether this build reads pinches at all: SDL's pinch events came
 * with SDL 3.4. Built against an older SDL, Input.pinch stays 0 and the
 * PINCH bindings never press; everything else works the same. 1 or 0, so a
 * game (or a lab) can say so on screen with '#if INPUT_HAS_PINCH'. */
#if SDL_VERSION_ATLEAST(3, 4, 0)
#define INPUT_HAS_PINCH 1
#else
#define INPUT_HAS_PINCH 0
#endif

/* Every action: the GAME's first (from its list), then the engine's own.
 * ACTION_COUNT isn't an action: because enum values count up from 0, the
 * last entry equals the number of entries before it, which is perfect for
 * sizing arrays. */
typedef enum Action {
#define GAME_ACTION(id, ...) ACTION_##id,
#define GAME_AXIS(...)
#include "game/actions.def"
#undef GAME_ACTION
#undef GAME_AXIS
    ACTION_GAME_COUNT,                    /* how many the game listed */
    /* The engine's own. */
    ACTION_MENU = ACTION_GAME_COUNT,      /* Esc / Start: pause in game, back in menus (rebindable: PAUSE) */
    /* Menu navigation (FIXED). FIRE also confirms in menus, so Space works there too. */
    ACTION_UP,
    ACTION_DOWN,
    ACTION_CONFIRM,     /* Enter / Space / Z, pad A (south) */
    ACTION_BACK,        /* Esc / Backspace, pad B (east) */
    /* Menu left / right (M10): FIXED (arrows, pad d-pad), so rebinding the
     * gameplay MOVE keys can never break menu navigation. */
    ACTION_MENU_LEFT,
    ACTION_MENU_RIGHT,
    /* Menu pages: FIXED (Page Up / Page Down, a pad's shoulders LB / RB):
     * the page before / after of a screen with tabs (ui/ui_screen.h, through
     * ui_input_from_actions). Actions like the directions above, so they are
     * part of the Input a bot, a test or a replay fills. A game may bind the
     * same keys and buttons to actions of its own: both are then pressed. */
    ACTION_MENU_PAGE_PREV,
    ACTION_MENU_PAGE_NEXT,
    /* Developer cheats (F1, F4, F6 to F10). They only have keys in Debug builds with
     * PERDIA_DEV_CHEATS defined (see CMakeLists.txt); otherwise nothing is bound
     * to them, so they can never be pressed. */
    ACTION_DEV_IMMORTAL, /* F9: toggle immortal (nothing can destroy the player) */
    ACTION_DEV_SKIP,    /* F10: jump to the next wave */
    ACTION_DEV_CLEAR,   /* F6: every enemy gone: the wave ends */
    ACTION_DEV_SPEED,   /* F4: game speed 1x -> 2x -> 4x -> 1/2x */
    ACTION_DEV_HELP,    /* F1: show / hide the cheat list */
    ACTION_DEV_UNLOCK,  /* F8, on the launch screen: every craft unlocked for this session */
    ACTION_DEV_TUNING,  /* F7, in a game: re-read the tuning file (try a number before rebuilding) */
    /* Four keys for a game's OWN cheats (F2, F3, F5, F11): what they do is
     * up to the game's GAME_DEV_KEYS hook (game/game_info.h). */
    ACTION_DEV_GAME_1, ACTION_DEV_GAME_2, ACTION_DEV_GAME_3, ACTION_DEV_GAME_4,
    ACTION_COUNT
} Action;

/* The game's axes (Input.axis). */
typedef enum Axis {
#define GAME_ACTION(...)
#define GAME_AXIS(id, ...) AXIS_##id,
#include "game/actions.def"
#undef GAME_ACTION
#undef GAME_AXIS
    AXIS_COUNT
} Axis;

/* Fixed sizes: how many pads may be open at once (more are ignored), and
 * how many keys (and pad buttons) each action may be bound to. */
enum { INPUT_MAX_GAMEPADS = 4, INPUT_KEYS_PER_ACTION = 2, INPUT_TYPED_MAX = 16 };

/* In Input.typed: the bit that marks a key's auto-repeat (the same as
 * ui/ui_number.h's UI_TYPED_REPEAT, which reads the list). */
#define INPUT_TYPED_REPEAT 0x8000u

/* Gamepad "buttons" for the bindings: SDL's buttons (0 .. SDL_GAMEPAD_BUTTON_COUNT-1)
 * plus the two triggers as virtual buttons (pressed past half way). */
enum {
    INPUT_PAD_NONE = -1,
    INPUT_PAD_LT   = SDL_GAMEPAD_BUTTON_COUNT,
    INPUT_PAD_RT,
    INPUT_PAD_COUNT
};

/* The state of every control this tick, and the bindings in use. Arrays
 * indexed by Action (or Axis) have ACTION_COUNT (AXIS_COUNT) entries, so
 * sizeof down == ACTION_COUNT * sizeof(bool): the whole struct is one fixed
 * block, safe to copy (the World's autofire copy) or to zero (a test). */
typedef struct Input {
    bool  down[ACTION_COUNT];      /* held this tick                         */
    bool  was_down[ACTION_COUNT];  /* held last tick (to detect new presses) */
    bool  pressed[ACTION_COUNT];   /* newly pressed this tick                */

    /* Presses seen in SDL events since the last tick. A very quick tap can go
     * down AND up between two ticks; polling the key state alone would miss
     * it, so the event handler "latches" it here until the next tick uses it.
     * (Keys, pad buttons, triggers, wheel notches and pinches. A mouse
     * BUTTON is latched as the button: 'mouse_latched' below.) */
    bool  latched[ACTION_COUNT];
    /* Down this tick ONLY because of a mouse button bound to it (so menus,
     * which handle clicks themselves, don't count it as a key press). Set
     * by input_set_mouse, from the tick the button goes down; cleared by
     * input_update. */
    bool  from_mouse[ACTION_COUNT];
    /* How far each action is pulled, 0..1 (engine 0.11): an action bound to a
     * trigger (INPUT_PAD_LT / _RT) gives the trigger's pull, even below the
     * half way that makes it "down"; a key, button or mouse button gives 1.
     * Read it with input_amount (which also gives 1 for an action a bot or a
     * test set down by hand). */
    float amount[ACTION_COUNT];
    /* The game's AXES this tick (-1..1), from their two actions and their
     * stick. (+1: a game may list none.) */
    float axis[AXIS_COUNT + 1];
    /* The MOUSE, as of this tick (input_set_mouse). Its place is in GAME
     * units, like everything drawn: (0, 0) is the top-left of the 1920 x 1080
     * picture, whatever the window's size; over the black bars round the
     * picture it is outside that range. A game with a camera turns it into
     * a place in its world with camera_to_world (render/camera.h). */
    float mouse_x, mouse_y;
    bool  mouse_down[INPUT_MOUSE_BUTTONS];      /* held this tick */
    bool  mouse_was_down[INPUT_MOUSE_BUTTONS];  /* held last tick */
    bool  mouse_pressed[INPUT_MOUSE_BUTTONS];   /* newly pressed this tick */
    /* Button-down events since the last tick (input_handle_event), used and
     * cleared by input_set_mouse: a click that went down AND up between two
     * ticks is still down and pressed for one tick, for the menus and for
     * the actions bound to the button. */
    bool  mouse_latched[INPUT_MOUSE_BUTTONS];
    bool  mouse_moved;                          /* it moved since last tick */
    bool  mouse_seen;                           /* it has moved at least once: before that its place means nothing */
    /* MOUSE-LOOK: how far the mouse moved since the last tick, in the
     * window's pixels (right and down are positive), from SDL's motion
     * events. It keeps counting when the pointer is captured (a game with
     * GAME_MOUSE_LOOK, or whose GAME_MOUSE_LOOK_ON says so, while it is
     * played), where the pointer's place no longer means anything (a game
     * steering by the place: input/pointer_stick.h). 'mouse_dx_pending' collects the motion between
     * two ticks; input_update moves it into mouse_dx / mouse_dy. */
    float mouse_dx, mouse_dy;
    float mouse_dx_pending, mouse_dy_pending;
    /* The WHEEL (engine 0.14): notches turned since the last tick, up
     * positive ("natural" scrolling undone), whole or in parts for a
     * smooth wheel. 'wheel_pending' collects them between two ticks. */
    float wheel;
    float wheel_pending;
    /* The wheel SIDEWAYS: right positive, as 'wheel' ("natural"
     * scrolling undone the same way). A two-finger swipe on a trackpad
     * gives both at once, in small fractions; a tilting wheel gives notches. */
    float wheel_x;
    float wheel_x_pending;
    /* The PINCH: how far two fingers spread on a trackpad since the
     * last tick, as the natural log of the zoom they ask for: 0 for none,
     * above 0 spreading (zoom in), below 0 closing. A log, so a tick's
     * pinches add up, and 'zoom *= expf(in->pinch)' follows the fingers
     * exactly (0.1 is about 10% bigger). Needs SDL 3.4 (INPUT_HAS_PINCH). */
    float pinch;
    float pinch_pending;
    /* The RIGHT STICK, -1..1 each way (right and down are positive), past the
     * dead zone: for looking round and aiming with a gamepad. */
    float look_x, look_y;

    float move_x;                  /* the game's FIRST axis, axis[0] (in the default list: MOVE LEFT / RIGHT) */
    float move_y;                  /* its SECOND axis, axis[1] (in the default list: MOVE UP / DOWN) */
    float menu_y;                  /* -1 / +1: menu up / down (fixed keys, d-pad, stick) */
    float menu_x;                  /* -1 / +1: menu left / right (fixed keys, d-pad, stick) */

    /* The KEYBOARD bindings in use (M10 key rebinding): keys[action][slot],
     * SDL_SCANCODE_UNKNOWN (0) = empty slot. Starts as the defaults; the App
     * copies the player's saved bindings in. (Pad buttons: 'pads' below.) */
    SDL_Scancode keys[ACTION_COUNT][INPUT_KEYS_PER_ACTION];
    /* The last key pressed (a fresh press, not auto-repeat), for the controls
     * screen's "press a key" (cleared with input_take_key). */
    SDL_Scancode last_key;
    /* The keys that went down this tick IN ORDER, auto-repeats too (marked
     * with INPUT_TYPED_REPEAT): what a number's text field types
     * (ui_input_from_actions; ui/ui_number.h). 'typed_pending' collects them
     * between two ticks (past INPUT_TYPED_MAX a tick dropped); input_update
     * moves them here. A bot types by filling 'typed' by hand. */
    Uint16       typed[INPUT_TYPED_MAX];
    int          typed_count;
    Uint16       typed_pending[INPUT_TYPED_MAX];
    int          typed_pending_count;
    bool         shift, ctrl;          /* a Shift / a Ctrl key held this tick (input_update; a bot sets them) */

    /* GAMEPAD bindings in use (M10): pads[action][slot] is an SDL gamepad
     * button, or INPUT_PAD_LT / INPUT_PAD_RT for the triggers (which SDL
     * reports as axes, not buttons), or INPUT_PAD_NONE. */
    int          pads[ACTION_COUNT][INPUT_KEYS_PER_ACTION];
    int          last_button;          /* last fresh pad press (INPUT_PAD_NONE if none) */
    /* MOUSE bindings in use, one button per action, kept as the button
     * PLUS ONE so that 0 (a zeroed Input, as tests and bots make) means
     * "none". Read them with input_mouse_binding, set them with
     * input_bind_mouse. */
    int          mice[ACTION_COUNT];
    int          last_mouse;           /* last fresh mouse button press (INPUT_MOUSE_NONE if none), for the controls screen */

    /* Open gamepads. An empty slot is NULL. SDL owns the gamepad objects; we
     * hold pointers to them and must close each one we opened. */
    SDL_Gamepad *gamepads[INPUT_MAX_GAMEPADS];
    /* For each slot: SDL's id of the pad in it, which that pad's events
     * carry (0: an empty slot; SDL's own ids start at 1), and whether its LT
     * and RT were pulled past half way at its last trigger event (for fresh
     * presses). Per pad: one pad's resting trigger must not undo another's
     * held one. */
    SDL_JoystickID pad_ids[INPUT_MAX_GAMEPADS];
    bool           trigger_down[INPUT_MAX_GAMEPADS][2];
} Input;

/* Zeroes '*input' and fills in the default key, pad and mouse bindings.
 * Opens no gamepads: SDL sends SDL_EVENT_GAMEPAD_ADDED for each pad already
 * plugged in, and input_handle_event opens it then. */
void input_init(Input *input);

/* Closes every gamepad 'input' opened (the pointers become NULL, the
 * slots' ids 0). */
void input_shutdown(Input *input);

/* Call for every SDL event ('event' is only read, not kept): opens and
 * closes gamepads as they connect and disconnect; latches key, pad, trigger,
 * wheel and pinch presses (as their actions) and mouse-button presses (as
 * the button, for input_set_mouse) so short taps are never lost; adds
 * mouse motion, wheel notches (both ways) and pinches to the pending totals; notes the last fresh key,
 * button and mouse press for the controls screen. Key auto-repeat is ignored. */
void input_handle_event(Input *input, const SDL_Event *event);

/* Call once per GAMEPLAY TICK (not per rendered frame): samples the keyboard
 * and gamepads and works out down / was_down / pressed / amount for every
 * action (using and clearing the latches), the axes and move_x / move_y,
 * menu_x / menu_y, look_x / look_y, and moves the pending mouse motion,
 * wheel and pinch into mouse_dx / mouse_dy / wheel / wheel_x / pinch. Call input_set_mouse after it. */
void input_update(Input *input);

/* Call once per gameplay tick, after input_update, with where the mouse is
 * (game units) and which buttons are held: works out what moved and what
 * was newly pressed (a button-down event since the last tick counts, even
 * if the button is up again), holds down the actions bound to a held
 * button, marks those only the mouse holds (from_mouse, from the press's
 * own tick) and works out again the axes such an action belongs to.
 * The App does it (it knows the window's size); a test or a bot calls it to
 * play the mouse's part. */
void input_set_mouse(Input *input, float x, float y, bool left, bool right, bool middle);

/* Whether 'action' is held this tick. 'const Input *' promises these
 * functions only READ the Input. The compiler enforces it, and readers can
 * see it from the signature alone. False for an 'action' out of range
 * (below 0 or at least ACTION_COUNT), like its neighbours. */
bool input_down(const Input *input, Action action);

/* How far 'action' is pulled this tick, 0..1: a trigger's pull for an
 * analog control (thrust, a brake), 1 for anything else held (or set down
 * by hand by a bot or a test), 0 when not held or out of range. (engine 0.11) */
float input_amount(const Input *input, Action action);     /* held right now      */

/* Whether 'action' went down this tick (or was tapped since the last one).
 * False for an 'action' out of range, like input_down. */
bool input_pressed(const Input *input, Action action);  /* went down this tick */

/* Autofire (Settings > Accessibility): holds 'action' down in this tick's
 * input, a copy the game is handed. It counts as pressed on the tick it
 * goes down (!was_down), or on EVERY tick with 'press_every_tick', for a
 * gun that fires once per press. (No 'const': it writes to the Input.)
 * Nothing for an 'action' out of range. */
void input_autofire(Input *input, Action action, bool press_every_tick);

/* Whether the player is doing ANYTHING this tick: any action held, or a
 * stick pushed. Used to tell an idle title screen (start the demo) from
 * one someone is using. */
bool input_any_activity(const Input *input);

/* "Confirm" in a menu this tick: CONFIRM (Enter, pad A), or an action the
 * game flags INPUT_ACTION_CONFIRMS, pressed by a key or a pad button (not
 * by the mouse: menus take their clicks themselves). */
bool input_confirm_pressed(const Input *input);

/* The flags of an action (INPUT_ACTION_*; 0 for the engine's own). */
int input_action_flags(Action action);

/* An action's name in the save file ("fire"; "pause" for ACTION_MENU), or
 * NULL if it is never saved (not rebindable). The string is static: never
 * free it. */
const char *input_action_save_name(Action action);

/* What axis 'axis' is made of (from the game's list): writes its two
 * actions and its stick to the three out-pointers and returns true; false
 * (nothing written) if there is no such axis. */
bool input_axis_parts(Axis axis, Action *negative, Action *positive, InputStick *stick);

/* ---- Key rebinding (M10) ---------------------------------------------- */

/* The default key for 'action' in 'slot' (0 = SDL_SCANCODE_UNKNOWN if none,
 * or if the action or slot is out of range). */
SDL_Scancode input_default_key(Action action, int slot);

/* Copies the BINDINGS (keys, mouse buttons, pad buttons) of 'from' into
 * 'to' and nothing else: what is held or pressed in 'to' stays as it is.
 * For an Input nobody plays with, a demo bot's, that must still be able to
 * say which keys the player's actions are on (ui/ui_keys.h's prompts). */
void input_copy_bindings(Input *to, const Input *from);

/* Puts every key AND every mouse-button binding back to its default (the
 * keyboard-and-mouse page of the controls screen). Pad buttons: see
 * input_reset_buttons. */
void input_reset_keys(Input *input);

/* Whether the player may rebind 'action': the game's actions (unless it
 * flags one INPUT_ACTION_FIXED) and PAUSE. The menu keys (arrows up/down,
 * Enter, Esc, Backspace) are fixed, so a player can never lock themselves
 * out of the menus. */
bool input_action_rebindable(Action action);

/* Whether 'key' may be bound at all: not SDL_SCANCODE_UNKNOWN, Esc, Enter,
 * keypad Enter, Backspace or the developer keys F1 to F11. */
bool input_key_bindable(SDL_Scancode key);

/* Binds 'key' to 'action' in 'slot'. A key can only do one thing: if
 * another rebindable action had it, it's taken from there. key 0 clears
 * the slot. Returns false (nothing changed) if the action, slot or key
 * can't be bound, or if the key is a menu direction's (arrows, W, S) and
 * the action is not flagged INPUT_ACTION_MOVES. */
bool input_bind_key(Input *input, Action action, int slot, SDL_Scancode key);

/* The player's name for an action ("FIRE"), for the controls screen:
 * "PAUSE" for ACTION_MENU, "" for the engine's other actions. Static
 * string: never free it. */
const char *input_action_label(Action action);

/* Returns the last fresh key press and forgets it (0 if none since the
 * last call). */
SDL_Scancode input_take_key(Input *input);

/* THE NAMES OF WHAT AN ACTION IS BOUND TO NOW, for a prompt on the screen
 * ("LEFT SHIFT", "E / C", "MOUSE LEFT"): its keys, then its mouse button,
 * at most 'most' of them, with 'joiner' between two (" / "; NULL: a
 * space), in capitals as the controls screen shows them. "-" when nothing
 * is bound or 'action' is out of range. Written into the caller's buffer
 * 'out' of 'size' bytes (cut short to fit, always ended with '\0');
 * returns 'out'. Pure: it reads the bindings in 'in' (Input.keys, .mice)
 * and nothing else, so the same bindings always give the same words, and a
 * rebinding shows the next time it is called. A HUD drawn where there is
 * no Input keeps the words from its update: ui/ui_keys.h. */
const char *input_action_keys(const Input *in, Action action, int most, const char *joiner, char *out, size_t size);

/* The same for a gamepad: the names of the action's pad buttons ("RB",
 * "A / LT"), as input_button_name gives them. */
const char *input_action_buttons(const Input *in, Action action, int most, const char *joiner, char *out, size_t size);

/* ---- Gamepad rebinding (M10) -------------------------------------------
 * The same rules as the keys: only the rebindable actions, two slots each,
 * a button does one thing. B (back), Start (pause) and Guide can't be
 * bound, so the menus always work with a pad too.
 *   input_default_button  the default for 'action' in 'slot' (INPUT_PAD_NONE if none)
 *   input_reset_buttons   every pad binding back to its default
 *   input_button_bindable whether 'button' may be bound at all
 *   input_bind_button     as input_bind_key; INPUT_PAD_NONE clears the slot
 *   input_button_name     a static string, never freed ("PAD" for paddles and others)
 *   input_take_button     the last fresh pad press (INPUT_PAD_NONE if none), then forgets it */
int         input_default_button(Action action, int slot);
void        input_reset_buttons(Input *input);
bool        input_button_bindable(int button);
bool        input_bind_button(Input *input, Action action, int slot, int button);
const char *input_button_name(int button);   /* Xbox-style: "A", "RB", "LT", "D-PAD UP"; "-" for none */
int         input_take_button(Input *input); /* the last fresh pad press, then forgets it */

/* ---- Mouse button bindings (engine 0.10) ---------------------------------
 * One mouse button per action at most; a button does one thing. Pause and
 * the engine's menu keys take no mouse button (menus use the mouse their
 * own way: a click picks a row, the right button goes back). Reset with
 * input_reset_keys (the keyboard-and-mouse page).
 *   input_default_mouse  the game list's button for 'action' (INPUT_MOUSE_NONE if none)
 *   input_mouse_binding  the button in use, read from Input.mice (stored + 1)
 *   input_bind_mouse     game actions only (false otherwise); a wheel notch (any of
 *                        four ways) or a pinch may be bound
 *   input_mouse_name     a static string, never freed
 *   input_take_mouse     the last fresh press, button or wheel (INPUT_MOUSE_NONE if none) */
int         input_default_mouse(Action action);
int         input_mouse_binding(const Input *input, Action action);   /* INPUT_MOUSE_LEFT.. or INPUT_MOUSE_NONE */
bool        input_bind_mouse(Input *input, Action action, int button);   /* INPUT_MOUSE_NONE clears */
const char *input_mouse_name(int button);    /* "MOUSE LEFT", "WHEEL RIGHT", "PINCH OPEN"; "-" for none */
int         input_take_mouse(Input *input);  /* the last fresh mouse button press, then forgets it */
