/* =============================================================================
 * ui/ui_number.h: a number in the interface, SCRUBBED, TYPED and HELD
 *
 * The numbers of ui/ui.h's slider and stepper are worked three more ways
 * than by their track, arrows, keys and wheel:
 *   - SCRUB: press on the NUMBER and move the pointer left or right; the
 *     value follows, a whole range in UI_SCRUB_FULL units (400) at an easy
 *     pace and up to UI_SCRUB_GAIN times faster when the pointer is moved
 *     quickly. Shift held: ten times finer; Ctrl: ten times coarser. It
 *     stays on the piece's step and in its range. A press let go without
 *     moving UI_SCRUB_SLOP units is a click, as before. Over a number the
 *     pointer is a left-right arrow (UI_CURSOR_SCRUB). A touchpad's press
 *     and drag (or tap and drag) scrubs as a mouse does.
 *   - TYPE: a double click on the number, or Enter with the focus on the
 *     piece, opens a small text field on it holding the value, all of it
 *     chosen (the first key typed replaces it). Digits, '.', '-', '+' and
 *     'e' are typed, Backspace takes one back; Enter keeps the value
 *     (clamped to the range, put on the step), Esc leaves it as it was, a
 *     press elsewhere keeps it. A text that is not a number turns the field
 *     the warning colour and Enter does nothing until it is mended. While
 *     the field is open the keys are its own: ui_wants_keys is true, and the
 *     directions, confirm and back reach no other piece.
 *   - HOLD: a stepper's arrow held repeats (after UI_REPEAT_DELAY, every
 *     UI_REPEAT_INTERVAL), and a direction held on a stepper or a slider
 *     repeats as before; either one held long ACCELERATES: after
 *     UI_HOLD_TENS seconds each repeat moves ten steps, after UI_HOLD_HUNDREDS
 *     a hundred, landing on round multiples, while such a big step is at
 *     most a UI_HOLD_ROOM-th of the range (a stepper of 1..9 never
 *     accelerates). A gamepad, which cannot type, reaches far values so.
 *
 * The numbers above are TUNED for the hand (no law behind them): a feel,
 * judged on a mouse and a touchpad at 1920 x 1080.
 *
 * What is PURE here (the tests hold it to known answers, with no Ui): the
 * scrub's mapping of the pointer's motion to a change of value, a value
 * fitted to a range and a step, a typed text read as a number, the held
 * key's multiplier and its hop to the next round multiple, and the keys a
 * host or a game saw this tick turned into typed text.
 *
 * Ownership: UiNumberState is part of the Ui (a plain value, no pointers);
 * every function here is pure but ui_cursor, which reads a Ui.
 *
 * A game or a host calls nothing here to get it: ui_slider and ui_stepper
 * do it all. What it may read is ui_cursor, and ui_wants_keys (ui/ui.h),
 * which is true while a field is open: a host that reads raw keys for its
 * own shortcuts leaves them alone then, so typing "1.5e3" does not also
 * press its '.' and 'E'.
 *
 * Example (from tests/test_ui_number.c), the pure parts:
 *     CHECK(near(ui_scrub_delta(40.0f, 1.0f / 60.0f, 100.0, false, false), 10.0));   // 40 units slowly: a tenth of 100
 *     CHECK(near(ui_number_fit(7.26, 0.0, 10.0, 0.25), 7.25));
 *     double v = 0.0;
 *     CHECK(ui_number_parse("-2.5e2", &v) && v == -250.0);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

struct Ui;
struct UiInput;

/* The scrub (tuned for the hand): a whole range in this many units of the
 * 1920 x 1080 picture, at a pointer slower than UI_SCRUB_SLOW units a
 * second; faster, the rate grows in a straight line to UI_SCRUB_GAIN times
 * at UI_SCRUB_FAST and stays there. A press becomes a scrub once the
 * pointer has moved UI_SCRUB_SLOP units sideways. */
#define UI_SCRUB_FULL  400.0f
#define UI_SCRUB_SLOW  300.0f
#define UI_SCRUB_FAST  1500.0f
#define UI_SCRUB_GAIN  4.0f
#define UI_SCRUB_SLOP  4.0f
/* Shift and Ctrl: the scrub's rate times these (Shift wins when both are
 * held; a fine scrub is never accelerated). */
#define UI_SCRUB_FINE   0.1
#define UI_SCRUB_COARSE 10.0

/* Two presses on one number this close in time (seconds) and place (units)
 * are a double click. */
#define UI_DOUBLE_CLICK_TIME  0.4f
#define UI_DOUBLE_CLICK_REACH 8.0f

/* Held arrows and directions (tuned): ten steps a repeat from this many
 * seconds held, a hundred from the next; a big step at most a
 * UI_HOLD_ROOM-th of the range. */
#define UI_HOLD_TENS     1.5f
#define UI_HOLD_HUNDREDS 3.0f
#define UI_HOLD_ROOM     5.0

/* The longest text a number's field holds, its '\0' included, and the most
 * characters one tick's typing carries (UiInput.text). */
enum { UI_EDIT_CHARS = 24, UI_TYPED_CHARS = 16 };

/* A key in a list of keys typed (HostInput.typed, Input.typed): a scancode,
 * with this bit set when it is an auto-repeat of a held key. */
#define UI_TYPED_REPEAT 0x8000u

/* The pointer's shape the interface asks for. */
typedef enum UiCursor {
    UI_CURSOR_ARROW,   /* the system's own (what a Ui asks for when it wants nothing) */
    UI_CURSOR_SCRUB,   /* a left-right arrow: over a number, or scrubbing one */
    UI_CURSOR_TEXT,    /* the text bar: over a number's open text field */
} UiCursor;

/* What a number is doing (UiNumberState.mode). */
enum { UI_NUMBER_IDLE, UI_NUMBER_PRESSED, UI_NUMBER_SCRUB, UI_NUMBER_EDIT };

/* The numbers' state, from tick to tick: part of the Ui (Ui.number), a
 * plain value of four-byte fields and a multiple of four bools (no stray
 * bytes). Only one number is pressed, scrubbed or typed into at a time.
 * Written by a tick's pass only; not for a caller to change. */
typedef struct UiNumberState {
    Uint32 id;            /* the number pressed on, scrubbed or typed into (0: none) */
    Uint32 click_id;      /* the number last clicked on its number without a scrub, for a double click (0: none) */
    Uint32 hold_id;       /* the stepper whose arrow is held (0: none) */
    float  click_time;    /* Ui.time at that click */
    float  click_x, click_y;
    float  press_x;       /* where the press on the number went down */
    float  prev_x;        /* where the scrub was last tick */
    float  extra;         /* the scrub's change not yet a whole step (value units) */
    float  hold_time;     /* seconds the arrow has been held */
    float  hold_timer;    /* seconds to its next repeat */
    float  key_time;      /* seconds the direction now held has been held (the keys' acceleration) */
    float  wheel;         /* the wheel's part notches not yet used on a number (a touchpad's) */
    Uint32 wheel_id;      /* ...on which number */
    int    mode;          /* UI_NUMBER_* */
    int    hold_dir;      /* the arrow held: -1 / +1 (0: none) */
    int    repeats;       /* the held arrow's repeats so far */
    int    cursor;        /* the UiCursor asked for in the last tick's pass */
    int    cursor_next;   /* ...and in the pass under way */
    int    cursor_shown;  /* the one this Ui last set (each Ui changes the pointer only when its own wish changes) */
    int    edit_len;      /* the field's text: its length, and the text */
    char   edit[UI_EDIT_CHARS];
    bool   edit_fresh;    /* the text is still the old value, all chosen: the first key replaces it */
    bool   edit_seen;     /* the piece typed into was called in this tick's pass */
    bool   edit_bad;      /* Enter found no number in the text */
    bool   confirm;       /* the field's own Enter and Esc this tick (taken from the input by ui_begin) */
    bool   cancel;
    bool   keys_taken;    /* the field was open in this tick's pass (ui_wants_keys) */
    bool   spare[2];      /* always false */
} UiNumberState;

/* THE SCRUB'S MAPPING: how far the value moves for 'dx' units of the
 * pointer's sideways motion in one tick of 'dt' seconds, on a range
 * 'range' wide (max - min): dx * range / UI_SCRUB_FULL, times the gain of
 * the pointer's speed |dx| / dt (1 below UI_SCRUB_SLOW, UI_SCRUB_GAIN from
 * UI_SCRUB_FAST), times UI_SCRUB_FINE ('fine', with no gain) or
 * UI_SCRUB_COARSE ('coarse'). 0 for no motion or a range that is not
 * above 0. Pure. */
double ui_scrub_delta(float dx, float dt, double range, bool fine, bool coarse);

/* 'v' inside min .. max and on a multiple of 'step' from 'min' (step 0 or
 * less: anywhere in the range): the nearest such multiple, never past
 * 'max' (a max that is not on the step gives the last multiple below it).
 * A value that is not finite gives 'min'. Pure. */
double ui_number_fit(double v, double min, double max, double step);

/* Reads 'text' (BORROWED) as a number: only digits, '.', '-', '+', 'e' or
 * 'E', making one whole decimal number ("12", "-0.5", ".5", "2.5e3"), not
 * too big for a double. True with '*out' set; false (and '*out' left
 * alone) for anything else: "", "-", "1e", "1.2.3", "0x10", "inf". Pure. */
bool ui_number_parse(const char *text, double *out);

/* How many steps a repeat moves after a key or an arrow has been held
 * 'held' seconds, on a range 'range' wide with this 'step' (0 or less: the
 * keys' twentieth of the range): 1, 10 or 100 (UI_HOLD_*), less while that
 * many steps are more than a UI_HOLD_ROOM-th of the range. Pure. */
double ui_hold_multiplier(float held, double range, double step);

/* One HOP of 'unit' in direction 'dir' (-1 / +1) from 'v': the next
 * multiple of 'unit' from 'origin' past 'v' that way (from a value on a
 * multiple, the next one). 'unit' 0 or less, or 'dir' 0: 'v'. Pure. */
double ui_number_hop(double v, int dir, double unit, double origin);

/* Puts the keys typed this tick into '*out' as a number's field reads
 * them: 'keys' (BORROWED, 'count' of them, in order; UI_TYPED_REPEAT marks
 * a repeat) become out->text (the digits of the row and of the keypad, '.'
 * and ',' as '.', '-', '+', 'e', and '\b' for Backspace, at most
 * UI_TYPED_CHARS - 1, ended with '\0'), and out->edit is true when Enter
 * (either one) went down and was not a repeat. Other keys are left out.
 * Pure; only those two fields are written. */
void ui_input_type(struct UiInput *out, const Uint16 *keys, int count);

/* The pointer's shape this Ui asked for in its last tick's pass. A Ui
 * sets the system's pointer itself, at the end of a tick's pass, when this
 * changes (On purpose: so every host and game gets it with no call of its
 * own; only while SDL's video is up, so a test without a window changes
 * nothing). Two Uis do not fight over it: each changes it only when its
 * own wish changes. */
UiCursor ui_cursor(const struct Ui *ui);
