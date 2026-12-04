/* =============================================================================
 * tests/test_input.c: the input with no window: the trackpad's readings, the
 * pointer as a joystick (input/pointer_stick.h) and the choice between a
 * captured and a free pointer (core/app.h, app_mouse_look_wanted)
 *
 * input/input.h turns SDL's events into the Input a game reads. The trackpad
 * tests make SDL events by hand (an SDL_Event is a plain union: zero it, fill
 * the fields, hand it over) and feed them to input_handle_event, then let
 * input_update move the pending totals into the tick's values, as the App
 * does once a tick. No SDL_Init is needed: no window, no device. The pointer
 * stick tests are pure maths and pure decisions: no SDL events; the
 * pointer's place is given in the 1920 x 1080 screen's units, as
 * Input.mouse_x / mouse_y hold it.
 *
 * What is checked:
 *   the wheel SIDEWAYS: fractions add up in wheel_x, "natural" scrolling is
 *     undone, and the tick takes them (wheel_x, then back to 0);
 *   a two-finger swipe presses only the way it went furthest;
 *   the PINCH: SDL's scale changes add up as a log (pinch), spread is
 *     positive, and a tick's pinches compose exactly;
 *   the trackpad bindings (WHEEL LEFT / RIGHT, PINCH OPEN / CLOSE): bound,
 *     named, pressed for one tick, never held, heard by the controls screen
 *     and saved and read back like the mouse buttons;
 *   the pointer stick: the dead zone, the response, past the reach, the
 *     curve, and its Input form;
 *   the pointer is captured only in play, for a player, when the game wants;
 *   a mouse CLICK, through the real event path (a button-down event, then
 *     the tick): the action bound to the button is marked from_mouse on the
 *     press's own tick, so a menu does not take it for its confirm key; a
 *     click shorter than a tick is still seen, by the menus too;
 *   an axis whose action a mouse button holds reads -1 / +1 while it is held;
 *   each gamepad remembers its own triggers.
 * The wheel's up and down are in test_systems.c (test_mouse_wheel).
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* NAN */
#include <SDL3/SDL.h>
#include "core/app.h"             /* app_mouse_look_wanted */
#include "core/config.h"
#include "core/math.h"
#include "input/input.h"
#include "input/pointer_stick.h"
#include "systems/save.h"

/* The first action the game lets a player rebind, or ACTION_COUNT if none
 * (a game may have nothing to bind: then the binding tests are skipped). */
static Action first_rebindable(void)
{
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        if (input_action_rebindable((Action)a)) return (Action)a;
    }
    return ACTION_COUNT;
}

/* A wheel event as SDL sends it: 'x' right, 'y' up, flipped or not. */
static SDL_Event wheel_event(float x, float y, bool flipped)
{
    SDL_Event ev;
    SDL_zero(ev);   /* every field 0: the union's unused bytes too */
    ev.type = SDL_EVENT_MOUSE_WHEEL;
    ev.wheel.x = x;
    ev.wheel.y = y;
    ev.wheel.direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
    return ev;   /* returned by value: the caller gets its own copy */
}

/* The wheel sideways: fractions pass through, both ways at once. */
static void test_wheel_x(void)
{
    Input in;
    input_init(&in);
    SDL_Event ev = wheel_event(0.25f, 0.5f, false);   /* a trackpad swipe: up and a little right */
    input_handle_event(&in, &ev);
    input_handle_event(&in, &ev);
    CHECK(in.wheel_x_pending == 0.5f && in.wheel_pending == 1.0f);
    CHECK(in.wheel_x == 0.0f && in.wheel == 0.0f);    /* not yet: the tick takes them */
    ev = wheel_event(-0.75f, 0.0f, true);             /* "natural": left on the fingers is right */
    input_handle_event(&in, &ev);
    CHECK(in.wheel_x_pending == 1.25f);
    input_update(&in);
    CHECK(in.wheel_x == 1.25f && in.wheel == 1.0f);
    CHECK(in.wheel_x_pending == 0.0f && in.wheel_pending == 0.0f);
    input_update(&in);                                 /* a tick with no scroll */
    CHECK(in.wheel_x == 0.0f && in.wheel == 0.0f);
    input_shutdown(&in);
}

/* The pinch: SDL's change of scale per update, kept as its log. */
static void test_pinch(void)
{
#if INPUT_HAS_PINCH
    Input in;
    input_init(&in);
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_PINCH_BEGIN;   /* carries no amount */
    input_handle_event(&in, &ev);
    CHECK(in.pinch_pending == 0.0f);
    ev.type = SDL_EVENT_PINCH_UPDATE;
    ev.pinch.scale = 1.25f;            /* spread a quarter */
    input_handle_event(&in, &ev);
    ev.pinch.scale = 1.2f;             /* and a fifth more */
    input_handle_event(&in, &ev);
    input_update(&in);
    /* 1.25 x 1.2 = 1.5: the two updates compose into one zoom. */
    CHECK(SDL_fabsf(SDL_expf(in.pinch) - 1.5f) < 1e-5f && in.pinch_pending == 0.0f);
    ev.pinch.scale = 0.5f;             /* closing: below 0 */
    input_handle_event(&in, &ev);
    ev.pinch.scale = 0.0f;             /* nonsense: ignored */
    input_handle_event(&in, &ev);
    ev.pinch.scale = NAN;              /* (math.h: "not a number") */
    input_handle_event(&in, &ev);
    input_update(&in);
    CHECK(SDL_fabsf(in.pinch - SDL_logf(0.5f)) < 1e-6f);
    input_update(&in);
    CHECK(in.pinch == 0.0f);
    input_shutdown(&in);
#else
    printf("  (this SDL is older than 3.4: no pinch events; INPUT_HAS_PINCH is 0)\n");
#endif
}

/* The new bindings: named, bound, pressed one tick, never held. */
static void test_trackpad_bindings(void)
{
    CHECK(SDL_strcmp(input_mouse_name(INPUT_MOUSE_WHEEL_LEFT), "WHEEL LEFT") == 0);
    CHECK(SDL_strcmp(input_mouse_name(INPUT_MOUSE_WHEEL_RIGHT), "WHEEL RIGHT") == 0);
    CHECK(SDL_strcmp(input_mouse_name(INPUT_MOUSE_PINCH_OPEN), "PINCH OPEN") == 0);
    CHECK(SDL_strcmp(input_mouse_name(INPUT_MOUSE_PINCH_CLOSE), "PINCH CLOSE") == 0);
    /* The wheel's first numbers kept their place (players' saves hold them). */
    CHECK((int)INPUT_MOUSE_WHEEL_UP == (int)INPUT_MOUSE_BUTTONS && (int)INPUT_MOUSE_WHEEL_DOWN == (int)INPUT_MOUSE_BUTTONS + 1);
    const Action first = first_rebindable();
    if (first == ACTION_COUNT) return;

    Input in;
    input_init(&in);
    CHECK(input_bind_mouse(&in, first, INPUT_MOUSE_WHEEL_RIGHT) && input_mouse_binding(&in, first) == INPUT_MOUSE_WHEEL_RIGHT);
    /* A swipe mostly up and a little right: WHEEL UP only. */
    SDL_Event ev = wheel_event(0.1f, 0.4f, false);
    input_handle_event(&in, &ev);
    CHECK(!in.latched[first] && input_take_mouse(&in) == INPUT_MOUSE_WHEEL_UP);
    /* Mostly right: WHEEL RIGHT, pressed for this one tick. */
    ev = wheel_event(0.4f, 0.1f, false);
    input_handle_event(&in, &ev);
    CHECK(in.latched[first] && input_take_mouse(&in) == INPUT_MOUSE_WHEEL_RIGHT);
    input_update(&in);
    input_set_mouse(&in, 10.0f, 10.0f, false, false, false);
    CHECK(input_pressed(&in, first) && input_down(&in, first));
    input_update(&in);                                 /* the next tick, no scroll: let go */
    input_set_mouse(&in, 10.0f, 10.0f, false, false, false);
    CHECK(!input_down(&in, first));
    /* Flipped, the same swipe is WHEEL LEFT. */
    ev = wheel_event(0.4f, 0.1f, true);
    input_handle_event(&in, &ev);
    CHECK(!in.latched[first] && input_take_mouse(&in) == INPUT_MOUSE_WHEEL_LEFT);
#if INPUT_HAS_PINCH
    CHECK(input_bind_mouse(&in, first, INPUT_MOUSE_PINCH_CLOSE));
    SDL_zero(ev);
    ev.type = SDL_EVENT_PINCH_UPDATE;
    ev.pinch.scale = 1.1f;                             /* spreading: not CLOSE */
    input_handle_event(&in, &ev);
    CHECK(!in.latched[first] && input_take_mouse(&in) == INPUT_MOUSE_PINCH_OPEN);
    ev.pinch.scale = 0.9f;
    input_handle_event(&in, &ev);
    CHECK(in.latched[first] && input_take_mouse(&in) == INPUT_MOUSE_PINCH_CLOSE);
#endif
    CHECK(!input_bind_mouse(&in, first, INPUT_MOUSE_BINDINGS));   /* past the last: refused */
    input_shutdown(&in);

    /* Saved and read back, like a button. */
    SaveData a, b;
    save_defaults(&a);
    a.settings.mice[first] = INPUT_MOUSE_PINCH_OPEN;
    static char text[SAVE_TEXT_MAX];   /* static: too big for the stack comfortably */
    CHECK(save_format(&a, text, sizeof text) > 0);
    save_defaults(&b);
    save_parse(&b, text);
    CHECK(b.settings.mice[first] == INPUT_MOUSE_PINCH_OPEN);
}


static bool near_f(float a, float b)
{
    return SDL_fabsf(a - b) < 0.001f;
}

/* The dead zone, the straight response, past the reach, the curve. */
static void test_stick_axes(void)
{
    const PointerStickStyle s = { 40.0f, 440.0f, 1.0f };
    const Vec2 mid = vec2(960.0f, 540.0f);
    Vec2 a = pointer_stick_axes(vec2(980.0f, 540.0f), mid, &s);
    CHECK(a.x == 0.0f && a.y == 0.0f);                      /* inside the dead zone */
    a = pointer_stick_axes(mid, mid, &s);
    CHECK(a.x == 0.0f && a.y == 0.0f);                      /* dead centre: no direction, no NaN */
    a = pointer_stick_axes(vec2(960.0f + 240.0f, 540.0f), mid, &s);
    CHECK(near_f(a.x, 0.5f) && a.y == 0.0f);                /* half way out */
    a = pointer_stick_axes(vec2(960.0f - 240.0f, 540.0f), mid, &s);
    CHECK(near_f(a.x, -0.5f));                              /* the other way: negative */
    a = pointer_stick_axes(vec2(960.0f, 540.0f + 2000.0f), mid, &s);
    CHECK(a.x == 0.0f && near_f(a.y, 1.0f));                /* past reach: full, downwards */
    const PointerStickStyle soft = { 40.0f, 440.0f, 2.0f };
    a = pointer_stick_axes(vec2(960.0f + 240.0f, 540.0f), mid, &soft);
    CHECK(near_f(a.x, 0.25f));                              /* the curve softens the middle */
    /* Round, not square: a far diagonal is length 1, not 1 on each axis. */
    a = pointer_stick_axes(vec2(960.0f + 1000.0f, 540.0f + 1000.0f), mid, &s);
    CHECK(near_f(vec2_length(a), 1.0f) && near_f(a.x, a.y));
    /* A centre of the game's own (a reticle off the middle). */
    a = pointer_stick_axes(vec2(100.0f + 240.0f, 100.0f), vec2(100.0f, 100.0f), &s);
    CHECK(near_f(a.x, 0.5f));
}

/* The response alone, and styles that would divide by 0 or stay flat. */
static void test_stick_amount(void)
{
    const PointerStickStyle s = { 40.0f, 440.0f, 1.0f };
    CHECK(pointer_stick_amount(0.0f, &s) == 0.0f);
    CHECK(pointer_stick_amount(40.0f, &s) == 0.0f);          /* the zone's edge still does nothing */
    CHECK(near_f(pointer_stick_amount(440.0f, &s), 1.0f));
    CHECK(near_f(pointer_stick_amount(5000.0f, &s), 1.0f));
    /* Rising all the way out: never a step back. */
    float last = 0.0f;
    for (int i = 0; i <= 60; i++) {
        const float d = (float)i * 10.0f;
        const float v = pointer_stick_amount(d, &s);
        CHECK(v >= last && v <= 1.0f);
        last = v;
    }
    const PointerStickStyle odd = { 100.0f, 100.0f, 0.0f };   /* reach on the zone's edge, no curve */
    const float v = pointer_stick_amount(150.0f, &odd);
    CHECK(v > 0.99f && v <= 1.0f);                           /* full just past it; no NaN, no infinity */
    const PointerStickStyle d = pointer_stick_style_default();
    CHECK(d.dead > 0.0f && d.reach > d.dead && d.curve >= 1.0f);
}

/* The Input form: nothing until the pointer has moved, then about the
 * screen's middle. */
static void test_stick_input(void)
{
    static Input in;   /* static: zeroed, and kept off the stack */
    const PointerStickStyle s = { 40.0f, 440.0f, 1.0f };
    in.mouse_x = 0.0f;
    in.mouse_y = 0.0f;
    Vec2 a = pointer_stick_from_input(&in, &s);
    CHECK(a.x == 0.0f && a.y == 0.0f);                       /* never moved: its place means nothing */
    in.mouse_seen = true;
    in.mouse_x = (float)GAME_WIDTH * 0.5f;
    in.mouse_y = (float)GAME_HEIGHT * 0.5f - 240.0f;
    a = pointer_stick_from_input(&in, &s);
    CHECK(a.x == 0.0f && near_f(a.y, -0.5f));                /* above the middle: y negative */
}

/* A mouse-button event as SDL sends it ('button': SDL_BUTTON_LEFT ...). */
static SDL_Event click_event(Uint8 button)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    ev.button.button = button;
    ev.button.down = true;
    return ev;
}

/* One tick as the App runs it: input_update, then input_set_mouse with the
 * buttons held at that moment. */
static void tick(Input *in, bool left, bool right)
{
    input_update(in);
    input_set_mouse(in, 100.0f, 100.0f, left, right, false);
}

/* A click on a button bound to a CONFIRMING action, as it really arrives:
 * the button-down event first, the tick after it. The action is pressed,
 * and marked as the mouse's on that very tick, so input_confirm_pressed
 * (the menus' "Enter") does not fire: a menu takes the click itself, by
 * where the pointer is. */
static void test_click_is_not_confirm(void)
{
    /* A confirming action of the game's that can take a mouse button. */
    Action act = ACTION_COUNT;
    for (int a = 0; a < ACTION_GAME_COUNT && act == ACTION_COUNT; a++) {
        if (input_action_rebindable((Action)a) && (input_action_flags((Action)a) & INPUT_ACTION_CONFIRMS)) act = (Action)a;
    }
    const bool confirming = act != ACTION_COUNT;
    if (!confirming) act = first_rebindable();   /* a game with none: the marks are still checked */
    if (act == ACTION_COUNT) return;

    Input in;
    input_init(&in);
    CHECK(input_bind_mouse(&in, act, INPUT_MOUSE_LEFT));
    tick(&in, false, false);
    CHECK(!input_down(&in, act) && !in.mouse_pressed[INPUT_MOUSE_LEFT]);

    /* Pressed and still held when the tick comes. */
    SDL_Event ev = click_event(SDL_BUTTON_LEFT);
    input_handle_event(&in, &ev);
    CHECK(!in.latched[act] && in.mouse_latched[INPUT_MOUSE_LEFT] && input_take_mouse(&in) == INPUT_MOUSE_LEFT);
    tick(&in, true, false);
    CHECK(input_down(&in, act) && input_pressed(&in, act));
    CHECK(in.from_mouse[act]);                       /* on the press's own tick */
    CHECK(!input_confirm_pressed(&in));              /* the menu's row is not confirmed by a click */
    CHECK(in.mouse_pressed[INPUT_MOUSE_LEFT] && in.mouse_down[INPUT_MOUSE_LEFT]);
    CHECK(input_amount(&in, act) == 1.0f);
    tick(&in, true, false);                          /* held: down, no longer a new press */
    CHECK(input_down(&in, act) && !input_pressed(&in, act) && in.from_mouse[act] && !in.mouse_pressed[INPUT_MOUSE_LEFT]);
    CHECK(!input_confirm_pressed(&in));
    tick(&in, false, false);                         /* let go */
    CHECK(!input_down(&in, act) && !in.from_mouse[act] && !in.mouse_down[INPUT_MOUSE_LEFT]);

    /* A click shorter than a tick: down and up again before the tick, so
     * the buttons read "up". It is still one press, for the action and for
     * the menus (mouse_pressed), and still the mouse's. */
    input_handle_event(&in, &ev);
    tick(&in, false, false);
    CHECK(in.mouse_pressed[INPUT_MOUSE_LEFT] && in.mouse_down[INPUT_MOUSE_LEFT]);
    CHECK(input_pressed(&in, act) && input_down(&in, act) && in.from_mouse[act] && !input_confirm_pressed(&in));
    tick(&in, false, false);                         /* and gone the tick after */
    CHECK(!in.mouse_pressed[INPUT_MOUSE_LEFT] && !in.mouse_down[INPUT_MOUSE_LEFT] && !input_down(&in, act) && !input_pressed(&in, act));

    /* Let go and pressed again between two ticks while held: a new press. */
    tick(&in, true, false);
    input_handle_event(&in, &ev);
    tick(&in, true, false);
    CHECK(in.mouse_pressed[INPUT_MOUSE_LEFT] && input_pressed(&in, act) && in.from_mouse[act]);

    /* The same action pressed by its KEY at the same time is a key press:
     * not the mouse's alone, so it confirms. */
    tick(&in, false, false);
    tick(&in, false, false);
    CHECK(input_bind_key(&in, act, 0, SDL_SCANCODE_K));
    SDL_Event key;
    SDL_zero(key);
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.scancode = SDL_SCANCODE_K;
    input_handle_event(&in, &key);
    input_handle_event(&in, &ev);
    tick(&in, true, false);
    CHECK(input_pressed(&in, act) && !in.from_mouse[act]);
    if (confirming) CHECK(input_confirm_pressed(&in));
    input_shutdown(&in);
}

/* An axis one of whose actions a mouse button holds: -1 (or +1) on the
 * press's tick and on every tick after, for as long as it is held. */
static void test_mouse_axis(void)
{
    Action neg = ACTION_COUNT, pos = ACTION_COUNT;
    InputStick stick;
    int axis = -1;
    for (int x = 0; x < AXIS_COUNT && axis < 0; x++) {
        if (input_axis_parts((Axis)x, &neg, &pos, &stick) && input_action_rebindable(neg) && input_action_rebindable(pos)) axis = x;
    }
    if (axis < 0) return;   /* a game with no axis of two bindable actions */

    Input in;
    input_init(&in);
    CHECK(input_bind_mouse(&in, neg, INPUT_MOUSE_RIGHT) && input_bind_mouse(&in, pos, INPUT_MOUSE_LEFT));
    SDL_Event ev = click_event(SDL_BUTTON_RIGHT);
    input_handle_event(&in, &ev);
    for (int t = 0; t < 5; t++) {
        tick(&in, false, true);
        CHECK(in.axis[axis] == -1.0f);
        if (axis == 0) CHECK(in.move_x == -1.0f);
        if (axis == 1) CHECK(in.move_y == -1.0f);
    }
    tick(&in, true, false);    /* the other button: the other way */
    CHECK(in.axis[axis] == 1.0f);
    tick(&in, true, true);     /* both: they cancel */
    CHECK(in.axis[axis] == 0.0f);
    tick(&in, false, false);
    CHECK(in.axis[axis] == 0.0f);

    /* An axis no mouse button holds is left as it was: a bot that sets its
     * axes by hand and plays the mouse's part keeps them. */
    static Input bot;          /* zeroed: binds no mouse button */
    bot.axis[axis] = 0.5f;
    input_set_mouse(&bot, 10.0f, 10.0f, true, true, false);
    CHECK(bot.axis[axis] == 0.5f);
    input_shutdown(&in);
}

/* A trigger event of pad 'which' at 'value' (0 .. 32767). */
static SDL_Event trigger_event(SDL_JoystickID which, Sint16 value)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    ev.gaxis.which = which;
    ev.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    ev.gaxis.value = value;
    return ev;
}

/* Two gamepads: each slot remembers its own triggers. The second pad's
 * resting trigger does not undo the first pad's held one (which would make
 * its next reading a fresh press, again and again). No real pads: the
 * slots' ids are set by hand, as SDL_EVENT_GAMEPAD_ADDED would set them. */
static void test_triggers_per_pad(void)
{
    const Action act = first_rebindable();
    if (act == ACTION_COUNT) return;
    Input in;
    input_init(&in);
    CHECK(input_bind_button(&in, act, 0, INPUT_PAD_RT));
    in.pad_ids[0] = 7;
    in.pad_ids[1] = 9;
    SDL_Event ev = trigger_event(7, 30000);            /* pad 7 pulls */
    input_handle_event(&in, &ev);
    CHECK(in.latched[act] && in.trigger_down[0][1] && !in.trigger_down[1][1]);
    SDL_zero(in.latched);
    ev = trigger_event(9, 300);                        /* pad 9's trigger rests, and jitters */
    input_handle_event(&in, &ev);
    ev = trigger_event(7, 31000);                      /* pad 7 still held: NOT a new press */
    input_handle_event(&in, &ev);
    CHECK(!in.latched[act] && in.trigger_down[0][1] && !in.trigger_down[1][1]);
    ev = trigger_event(9, 30000);                      /* pad 9 pulls its own: a press */
    input_handle_event(&in, &ev);
    CHECK(in.latched[act] && in.trigger_down[1][1]);
    SDL_zero(in.latched);
    ev = trigger_event(55, 30000);                     /* a pad in no slot: not read, not latched */
    input_handle_event(&in, &ev);
    CHECK(!in.latched[act]);
    in.pad_ids[0] = in.pad_ids[1] = 0;                 /* (no pad was opened: nothing for input_shutdown to close) */
    input_shutdown(&in);
}

/* The pointer is captured only in play, for a player, when the game wants
 * it: switching the game's answer switches it, tick by tick. */
static void test_mouse_look_wanted(void)
{
    CHECK(app_mouse_look_wanted(false, STATE_PLAY, true));
    CHECK(!app_mouse_look_wanted(false, STATE_PLAY, false));   /* a free pointer: a pointer stick */
    CHECK(!app_mouse_look_wanted(true, STATE_PLAY, true));     /* a snapshot run or a benchmark */
    CHECK(!app_mouse_look_wanted(false, STATE_PAUSE, true));
    CHECK(!app_mouse_look_wanted(false, STATE_TITLE, true));
}

/* input_copy_bindings copies the three binding tables and nothing held. */
static void test_copy_bindings(void)
{
    static Input from, to;   /* static: an Input is large */
    SDL_zero(from);
    SDL_zero(to);
    input_reset_keys(&from);
    input_reset_buttons(&from);
    from.down[0] = from.pressed[0] = true;   /* held in the source: must not travel */
    to.down[1] = true;                       /* held in the target: must stay */
    input_copy_bindings(&to, &from);
    CHECK(SDL_memcmp(to.keys, from.keys, sizeof to.keys) == 0);
    CHECK(SDL_memcmp(to.mice, from.mice, sizeof to.mice) == 0);
    CHECK(SDL_memcmp(to.pads, from.pads, sizeof to.pads) == 0);
    CHECK(!to.down[0] && !to.pressed[0] && to.down[1]);
}

int main(void)
{
    test_copy_bindings();
    printf("test_input\n");
    test_wheel_x();
    test_pinch();
    test_trackpad_bindings();
    test_stick_axes();
    test_stick_amount();
    test_stick_input();
    test_mouse_look_wanted();
    test_click_is_not_confirm();
    test_mouse_axis();
    test_triggers_per_pad();
    return test_finish();
}
