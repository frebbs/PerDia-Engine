/* =============================================================================
 * tests/test_ui_number.c: a number SCRUBBED, TYPED and HELD (ui/ui_number.h)
 *
 * Two halves, as the header has them:
 *   - THE PURE PARTS against answers worked out by hand: the scrub's
 *     mapping (pointer units to value, the speed's gain, Shift and Ctrl),
 *     a value fitted to its range and step, a text read as a number, a
 *     held key's multiplier and its hop to a round multiple, the keys
 *     typed turned into text;
 *   - THE PIECES (ui_slider, ui_stepper) driven by UiInput values made by
 *     hand, one a tick, with no window and no GPU: a scrub with its carry,
 *     its ends and its release; a click that stays a click; a double click
 *     and Enter opening the field; typing, Enter, Esc, Backspace, a bad
 *     text, a press elsewhere, a field whose piece goes; arrows and keys
 *     held, accelerating; the wheel's parts; the adapters' new fields.
 *
 * The names start with uin_ (UIN_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/host.h"
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_number.h"

static Renderer g_uin_r;
static Vertex   g_uin_batch[RENDERER_MAX_VERTICES];

static const float UIN_X = 100.0f, UIN_Y = 100.0f, UIN_W = 500.0f;
static const float UIN_DT = 1.0f / 60.0f;

static bool near(double a, double b)
{
    return SDL_fabs(a - b) < 1e-6;
}

/* ---- The pure parts -------------------------------------------------------------- */

static void test_scrub_delta(void)
{
    /* Slowly (2 units a tick at 60 ticks a second: 120 units a second, under
     * UI_SCRUB_SLOW): the range over 400 units, a quarter of 100 a unit. */
    CHECK(near(ui_scrub_delta(2.0f, UIN_DT, 100.0, false, false), 0.5));
    CHECK(near(ui_scrub_delta(-2.0f, UIN_DT, 100.0, false, false), -0.5));
    double sum = 0.0;
    for (int i = 0; i < 200; i++) sum += ui_scrub_delta(2.0f, UIN_DT, 100.0, false, false);
    CHECK(near(sum, 100.0));   /* 400 units slowly: the whole range */
    /* Fast (30 a tick: 1800 a second, past UI_SCRUB_FAST): four times. */
    CHECK(near(ui_scrub_delta(30.0f, UIN_DT, 100.0, false, false), 30.0));
    /* Half way between slow and fast (900 a second): 1 + 3 x 0.5 = 2.5 times. */
    CHECK(near(ui_scrub_delta(15.0f, UIN_DT, 100.0, false, false), 15.0 * 0.25 * 2.5));
    /* Shift: a tenth, never accelerated; Ctrl: ten times; both: Shift. */
    CHECK(near(ui_scrub_delta(2.0f, UIN_DT, 100.0, true, false), 0.05));
    CHECK(near(ui_scrub_delta(30.0f, UIN_DT, 100.0, true, false), 0.75));
    CHECK(near(ui_scrub_delta(2.0f, UIN_DT, 100.0, false, true), 5.0));
    CHECK(near(ui_scrub_delta(2.0f, UIN_DT, 100.0, true, true), 0.05));
    /* No time given: no speed, no gain. Nothing to move, or no range: 0. */
    CHECK(near(ui_scrub_delta(30.0f, 0.0f, 100.0, false, false), 7.5));
    CHECK(ui_scrub_delta(0.0f, UIN_DT, 100.0, false, false) == 0.0);
    CHECK(ui_scrub_delta(5.0f, UIN_DT, 0.0, false, false) == 0.0);
    CHECK(ui_scrub_delta(5.0f, UIN_DT, -3.0, false, false) == 0.0);
    CHECK(ui_scrub_delta(5.0f, UIN_DT, SDL_strtod("inf", NULL), false, false) == 0.0);
}

static void test_fit(void)
{
    CHECK(near(ui_number_fit(7.26, 0.0, 10.0, 0.25), 7.25));
    CHECK(near(ui_number_fit(7.38, 0.0, 10.0, 0.25), 7.5));
    CHECK(near(ui_number_fit(0.2, -5.0, 5.0, 2.0), 1.0));    /* multiples of 2 from -5: -5 -3 -1 1 3 5 */
    CHECK(ui_number_fit(12.0, 0.0, 10.0, 0.25) == 10.0);
    CHECK(ui_number_fit(-3.0, 0.0, 10.0, 0.25) == 0.0);
    CHECK(near(ui_number_fit(1.0, 0.0, 1.0, 0.3), 0.9));     /* a max off the step: the last multiple below it */
    CHECK(near(ui_number_fit(3.14159, 0.0, 10.0, 0.0), 3.14159));   /* no step: anywhere in range */
    CHECK(ui_number_fit(SDL_strtod("nan", NULL), 2.0, 10.0, 1.0) == 2.0);
    /* A float step: 0.05f is 0.0500000007, yet 1.0 stays reachable. */
    CHECK(near(ui_number_fit(1.0, 0.0, 1.0, (double)0.05f), 1.0));
    CHECK(near(ui_number_fit(0.333, 0.0, 1.0, (double)0.05f), 0.35));
}

static void test_parse(void)
{
    static const struct { const char *text; double value; } good[] = {
        { "12", 12.0 }, { "-0.5", -0.5 }, { ".5", 0.5 }, { "5.", 5.0 }, { "2.5e3", 2500.0 },
        { "-2.5e2", -250.0 }, { "1E-3", 0.001 }, { "+7", 7.0 }, { "007", 7.0 },
    };
    for (size_t i = 0; i < SDL_arraysize(good); i++) {
        double v = -99.0;
        CHECK(ui_number_parse(good[i].text, &v) && near(v, good[i].value));
    }
    static const char *const bad[] = { "", "-", ".", "e5", "1e", "1.2.3", "--1", "0x10", "inf", "nan", " 1", "1 ",
                                       "1,5", "1e999", "12a" };
    for (size_t i = 0; i < SDL_arraysize(bad); i++) {
        double v = -99.0;
        CHECK(!ui_number_parse(bad[i], &v) && v == -99.0);   /* refused, and '*out' left alone */
    }
    CHECK(!ui_number_parse(NULL, NULL));
}

static void test_hold(void)
{
    CHECK(ui_hold_multiplier(0.5f, 1000.0, 1.0) == 1.0);
    CHECK(ui_hold_multiplier(UI_HOLD_TENS, 1000.0, 1.0) == 10.0);
    CHECK(ui_hold_multiplier(UI_HOLD_HUNDREDS, 1000.0, 1.0) == 100.0);
    CHECK(ui_hold_multiplier(9.0f, 200.0, 1.0) == 10.0);    /* 100 steps would be half the range */
    CHECK(ui_hold_multiplier(9.0f, 8.0, 1.0) == 1.0);       /* a stepper of 1 .. 9 never hurries */
    CHECK(ui_hold_multiplier(9.0f, 1.0, 0.0) == 1.0);       /* no step: a twentieth of the range already */
    CHECK(ui_hold_multiplier(9.0f, 1.0, 0.001) == 100.0);
    CHECK(ui_number_hop(5.0, 1, 10.0, 0.0) == 10.0);
    CHECK(ui_number_hop(5.0, -1, 10.0, 0.0) == 0.0);
    CHECK(ui_number_hop(10.0, 1, 10.0, 0.0) == 20.0);
    CHECK(ui_number_hop(10.0, -1, 10.0, 0.0) == 0.0);
    CHECK(ui_number_hop(-3.0, 1, 1.0, 0.0) == -2.0);
    CHECK(ui_number_hop(7.0, 1, 10.0, 2.0) == 12.0);       /* multiples counted from the origin */
    CHECK(near(ui_number_hop((double)0.55f, 1, (double)0.05f, 0.0), 0.6));   /* a float a hair off its multiple */
    CHECK(near(ui_number_hop((double)0.6f, -1, (double)0.05f, 0.0), 0.55));
    CHECK(ui_number_hop(3.0, 0, 1.0, 0.0) == 3.0 && ui_number_hop(3.0, 1, 0.0, 0.0) == 3.0);
}

static void test_typed(void)
{
    UiInput in;
    SDL_zero(in);
    const Uint16 keys[] = { SDL_SCANCODE_1, SDL_SCANCODE_KP_5, SDL_SCANCODE_PERIOD, SDL_SCANCODE_E, SDL_SCANCODE_MINUS,
                            SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_A, SDL_SCANCODE_0 | UI_TYPED_REPEAT, SDL_SCANCODE_RETURN };
    ui_input_type(&in, keys, (int)SDL_arraysize(keys));
    CHECK(SDL_strcmp(in.text, "15.e-\b0") == 0 && in.edit);   /* 'A' left out; a repeat types */
    const Uint16 held_enter[] = { SDL_SCANCODE_KP_ENTER | UI_TYPED_REPEAT };
    ui_input_type(&in, held_enter, 1);
    CHECK(in.text[0] == '\0' && !in.edit);                    /* Enter held: not a new Enter */
    Uint16 many[40];
    for (int i = 0; i < 40; i++) many[i] = SDL_SCANCODE_7;
    ui_input_type(&in, many, 40);
    CHECK(SDL_strlen(in.text) == UI_TYPED_CHARS - 1);          /* cut to the room, and ended */
    ui_input_type(&in, NULL, 3);
    CHECK(in.text[0] == '\0');
}

/* ---- The pieces ------------------------------------------------------------------ */

typedef struct UinState {
    float thrust;   /* a slider 0 .. 1, step 0.05 */
    int   count;    /* a stepper 0 .. 1000 */
    int   crew;     /* a stepper 1 .. 9 */
    int   changes;
    bool  hidden;   /* the panel is not called (its piece goes) */
} UinState;

static void uin_hud(Ui *ui, UinState *s)
{
    if (s->hidden) return;
    ui_panel_begin_at(ui, vec2(UIN_X, UIN_Y), UIN_W, NULL);
    if (ui_slider(ui, "THRUST", &s->thrust, 0.0f, 1.0f, 0.05f)) s->changes++;
    if (ui_stepper(ui, "COUNT", &s->count, 0, 1000)) s->changes++;
    if (ui_stepper(ui, "CREW", &s->crew, 1, 9)) s->changes++;
    ui_panel_end(ui);
}

static void uin_tick(Ui *ui, UinState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, UIN_DT);
    uin_hud(ui, s);
    ui_end(ui);
}

/* Where things are, from the neon style's numbers (ui_act.c's shares). */
static float uin_row_y(int row)
{
    const UiStyle st = ui_style_neon();
    const float act = st.text_body * 2.0f;
    return UIN_Y + st.padding + (float)row * (act + st.row_gap) + act * 0.5f;
}

static float uin_inner(void)
{
    const UiStyle st = ui_style_neon();
    return UIN_W - 2.0f * st.padding;
}

static float uin_left(void)
{
    return UIN_X + ui_style_neon().padding;
}

/* A stepper's number (between its arrows), and its arrows' middles. */
static float uin_step_number_x(void)
{
    const float act = ui_style_neon().text_body * 2.0f;
    const float less_end = uin_left() + uin_inner() * 0.55f + act, more = uin_left() + uin_inner() - act;
    return (less_end + more) * 0.5f;
}

static float uin_step_more_x(void)
{
    return uin_left() + uin_inner() - ui_style_neon().text_body;
}

/* The slider's number (right of its track). */
static float uin_slide_number_x(void)
{
    const float size = ui_style_neon().text_body;
    const float number = uin_left() + uin_inner() * 0.8f + size;
    return (number + uin_left() + uin_inner()) * 0.5f;
}

static UiInput uin_at(float x, float y, bool pressed, bool held)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = x;
    in.pointer_y = y;
    in.pressed = pressed;
    in.held = held;
    return in;
}

/* A click (down, then up) at (x, y): two ticks. */
static void uin_click(Ui *ui, UinState *s, float x, float y)
{
    UiInput in = uin_at(x, y, true, true);
    uin_tick(ui, s, &in);
    in = uin_at(x, y, false, false);
    uin_tick(ui, s, &in);
}

/* A tick with only typing (and Enter / Esc as confirm / back). */
static void uin_type(Ui *ui, UinState *s, const char *text, bool enter, bool esc)
{
    UiInput in = uin_at(400.0f, 900.0f, false, false);   /* the pointer resting off the panel */
    SDL_strlcpy(in.text, text, sizeof in.text);
    in.confirm = enter;
    in.back = esc;
    uin_tick(ui, s, &in);
}

static void uin_start(Ui *ui, UinState *s)
{
    const UiStyle neon = ui_style_neon();
    ui_init(ui, &neon);
    SDL_zerop(s);
    s->thrust = 0.5f;
    s->count = 100;
    s->crew = 3;
}

static void test_scrub(void)
{
    Ui ui;
    UinState s;
    uin_start(&ui, &s);
    const float x = uin_step_number_x(), y = uin_row_y(1);
    /* Down on the number, then 2 units a tick to the right. The first 4
     * units are the slop (nothing moves); then each 2 units are 5 counts
     * (1000 over 400 units). */
    UiInput in = uin_at(x, y, true, true);
    uin_tick(&ui, &s, &in);
    CHECK(s.count == 100 && ui_cursor(&ui) == UI_CURSOR_SCRUB);   /* over the number: the left-right arrow */
    for (int k = 1; k <= 42; k++) {
        in = uin_at(x + 2.0f * (float)k, y, false, true);
        uin_tick(&ui, &s, &in);
        if (k == 2) CHECK(s.count == 100);                        /* still the slop */
    }
    CHECK(s.count == 300 && ui_cursor(&ui) == UI_CURSOR_SCRUB && ui_wants_pointer(&ui));
    /* Shift: a tenth (half a count a tick), carried until it makes counts. */
    for (int k = 0; k < 10; k++) {
        in = uin_at(x + 84.0f + 2.0f * (float)(k + 1), y, false, true);
        in.fine = true;
        uin_tick(&ui, &s, &in);
    }
    CHECK(s.count == 305);
    /* Let go over the right arrow: the scrub ends, and it is not a click on the arrow. */
    in = uin_at(uin_step_more_x(), y, false, false);
    uin_tick(&ui, &s, &in);
    CHECK(s.count == 305 && ui.number.mode == UI_NUMBER_IDLE);
    in = uin_at(400.0f, 900.0f, false, false);
    uin_tick(&ui, &s, &in);
    CHECK(ui_cursor(&ui) == UI_CURSOR_ARROW && !ui_wants_pointer(&ui));

    /* Ctrl, far to the right: the end of the range; one tick back moves at once. */
    in = uin_at(x, y, true, true);
    uin_tick(&ui, &s, &in);
    for (int k = 1; k <= 20; k++) {
        in = uin_at(x + 4.0f * (float)k, y, false, true);
        in.coarse = true;
        uin_tick(&ui, &s, &in);
    }
    CHECK(s.count == 1000);
    in = uin_at(x + 78.0f, y, false, true);
    uin_tick(&ui, &s, &in);
    CHECK(s.count == 995);
    in = uin_at(x + 78.0f, y, false, false);
    uin_tick(&ui, &s, &in);

    /* The slider's number: a range of 1 over 400 units; 40 units slowly is
     * 0.1, two steps of 0.05 (each tick's 0.005 carried). */
    const float sx = uin_slide_number_x(), sy = uin_row_y(0);
    in = uin_at(sx, sy, true, true);
    uin_tick(&ui, &s, &in);
    for (int k = 1; k <= 22; k++) {
        in = uin_at(sx + 4.0f + 2.0f * (float)k, sy, false, true);
        uin_tick(&ui, &s, &in);
    }
    CHECK(SDL_fabsf(s.thrust - 0.6f) < 1e-4f);
    in = uin_at(sx + 48.0f, sy, false, false);
    uin_tick(&ui, &s, &in);
    /* Its track still drags as it did. */
    const float track_x = uin_left() + uin_inner() * 0.45f, track_w = uin_inner() * 0.35f;
    in = uin_at(track_x + track_w * 0.25f, sy, true, true);
    uin_tick(&ui, &s, &in);
    CHECK(SDL_fabsf(s.thrust - 0.25f) < 1e-4f);
    in = uin_at(track_x + track_w * 0.25f, sy, false, false);
    uin_tick(&ui, &s, &in);
}

static void test_click_and_type(void)
{
    Ui ui;
    UinState s;
    uin_start(&ui, &s);
    const float x = uin_step_number_x(), y = uin_row_y(1);
    /* A click on the number, a hand's jitter under the slop: nothing changes (as before). */
    UiInput jitter = uin_at(x, y, true, true);
    uin_tick(&ui, &s, &jitter);
    jitter = uin_at(x + 3.0f, y, false, true);
    uin_tick(&ui, &s, &jitter);
    jitter = uin_at(x + 3.0f, y, false, false);
    uin_tick(&ui, &s, &jitter);
    CHECK(s.count == 100 && s.changes == 0 && ui.number.mode == UI_NUMBER_IDLE);
    /* ...a second one at once: a double click opens the field, the keys its own. */
    uin_click(&ui, &s, x + 1.0f, y);
    CHECK(ui.number.mode == UI_NUMBER_EDIT && ui_wants_keys(&ui) && SDL_strcmp(ui.number.edit, "100") == 0);
    uin_type(&ui, &s, "25", false, false);   /* the first key replaces the old value */
    uin_type(&ui, &s, "0", false, false);
    CHECK(SDL_strcmp(ui.number.edit, "250") == 0 && s.count == 100);
    uin_type(&ui, &s, "", true, false);
    CHECK(s.count == 250 && s.changes == 1 && ui.number.mode == UI_NUMBER_IDLE);
    uin_type(&ui, &s, "", false, false);
    CHECK(!ui_wants_keys(&ui));

    /* Enter (the keyboard's) with the focus on it opens it too; out of range is clamped. */
    UiInput in = uin_at(400.0f, 900.0f, false, false);
    in.confirm = in.edit = true;
    uin_tick(&ui, &s, &in);
    CHECK(ui.number.mode == UI_NUMBER_EDIT && s.count == 250);   /* not the stepper's "confirm: one more" */
    uin_type(&ui, &s, "-5", true, false);
    CHECK(s.count == 0);
    /* Esc: the value as it was. */
    in.confirm = false;
    uin_tick(&ui, &s, &in);
    uin_type(&ui, &s, "7", false, false);
    uin_type(&ui, &s, "", false, true);
    CHECK(s.count == 0 && ui.number.mode == UI_NUMBER_IDLE);
    /* Not a number: Enter keeps the field open, marked; Backspace (which a
     * host also sends as BACK) mends it, not cancels it. */
    uin_tick(&ui, &s, &in);
    uin_type(&ui, &s, "12e", true, false);
    CHECK(ui.number.mode == UI_NUMBER_EDIT && ui.number.edit_bad && s.count == 0);
    uin_type(&ui, &s, "\b", false, true);
    CHECK(ui.number.mode == UI_NUMBER_EDIT && SDL_strcmp(ui.number.edit, "12") == 0);
    uin_type(&ui, &s, "", true, false);
    CHECK(s.count == 12);
    /* Enter on the text as it opened: the value stays as it is. */
    uin_tick(&ui, &s, &in);
    uin_type(&ui, &s, "", true, false);
    CHECK(s.count == 12 && ui.number.mode == UI_NUMBER_IDLE);
    /* A press elsewhere keeps what was typed. While open, the directions
     * and BACK reach nothing else. */
    uin_tick(&ui, &s, &in);
    uin_type(&ui, &s, "42", false, false);
    UiInput down = uin_at(400.0f, 900.0f, false, false);
    down.nav_y = 1;
    const Uint32 focus = ui.focus;
    uin_tick(&ui, &s, &down);
    CHECK(ui.focus == focus);
    UiInput away = uin_at(400.0f, 900.0f, true, true);
    uin_tick(&ui, &s, &away);
    CHECK(s.count == 42 && ui.number.mode == UI_NUMBER_IDLE);
    away.pressed = away.held = false;
    uin_tick(&ui, &s, &away);
    /* A field whose piece goes away closes, and the value stays. */
    uin_tick(&ui, &s, &in);
    uin_type(&ui, &s, "9", false, false);
    s.hidden = true;
    uin_type(&ui, &s, "", false, false);
    CHECK(ui.number.mode == UI_NUMBER_IDLE);      /* (the keys were still the field's on the tick it closed) */
    s.hidden = false;
    uin_type(&ui, &s, "", true, false);
    CHECK(s.count == 42 && !ui_wants_keys(&ui));

    /* A pad's confirm (no 'edit'): still one more, as before. */
    ui_set_focus(&ui, "COUNT");   /* (the focus went with the piece that was not called) */
    in.edit = false;
    in.confirm = true;
    uin_tick(&ui, &s, &in);
    CHECK(s.count == 43 && ui.number.mode == UI_NUMBER_IDLE);

    /* The slider typed: put on its step and in its range. */
    const float sx = uin_slide_number_x(), sy = uin_row_y(0);
    uin_click(&ui, &s, sx, sy);
    uin_click(&ui, &s, sx, sy);
    CHECK(ui.number.mode == UI_NUMBER_EDIT && SDL_strcmp(ui.number.edit, "0.50") == 0);
    uin_type(&ui, &s, ".333", true, false);
    CHECK(SDL_fabsf(s.thrust - 0.35f) < 1e-4f);
    uin_click(&ui, &s, sx, sy);
    uin_click(&ui, &s, sx, sy);
    uin_type(&ui, &s, "5", true, false);
    CHECK(s.thrust == 1.0f);
    /* Enter on the field as it opened changes nothing, even a value off the
     * step whose printed form ("0.12") would read back as another. */
    s.thrust = 0.123f;
    uin_click(&ui, &s, sx, sy);
    uin_click(&ui, &s, sx, sy);
    uin_type(&ui, &s, "", true, false);
    CHECK(s.thrust == 0.123f && ui.number.mode == UI_NUMBER_IDLE);
    /* A double click too slow is two clicks. */
    uin_click(&ui, &s, sx, sy);
    for (int t = 0; t < 30; t++) uin_type(&ui, &s, "", false, false);
    uin_click(&ui, &s, sx, sy);
    CHECK(ui.number.mode == UI_NUMBER_IDLE);
}

static void test_held(void)
{
    Ui ui;
    UinState s;
    uin_start(&ui, &s);
    const float more = uin_step_more_x(), y = uin_row_y(1);
    /* Held under the delay and let go: one step, on the release, as a click was. */
    UiInput in = uin_at(more, y, true, true);
    uin_tick(&ui, &s, &in);
    in.pressed = false;
    for (int t = 0; t < 18; t++) uin_tick(&ui, &s, &in);
    CHECK(s.count == 100);
    in.held = false;
    uin_tick(&ui, &s, &in);
    CHECK(s.count == 101);
    /* Held a second: repeats (at 0.35 s, then every 0.09 s), and the release adds none. */
    in = uin_at(more, y, true, true);
    uin_tick(&ui, &s, &in);
    in.pressed = false;
    for (int t = 0; t < 60; t++) uin_tick(&ui, &s, &in);
    const int repeated = s.count;
    CHECK(repeated >= 101 + 7 && repeated <= 101 + 8);
    in.held = false;
    uin_tick(&ui, &s, &in);
    CHECK(s.count == repeated);
    /* Held long: tens, then hundreds, landing on round numbers. */
    in = uin_at(more, y, true, true);
    uin_tick(&ui, &s, &in);
    in.pressed = false;
    for (int t = 0; t < 120; t++) uin_tick(&ui, &s, &in);   /* 2 s: tens by now */
    CHECK(s.count % 10 == 0 && s.count > repeated + 20);
    for (int t = 0; t < 90; t++) uin_tick(&ui, &s, &in);    /* 3.5 s: hundreds */
    CHECK(s.count % 100 == 0 && s.count <= 1000);
    in.held = false;
    uin_tick(&ui, &s, &in);
    /* A small range never hurries: CREW 1 .. 9 held 4 s ends at 9. */
    const float crew_more = uin_step_more_x(), crew_y = uin_row_y(2);
    in = uin_at(crew_more, crew_y, true, true);
    uin_tick(&ui, &s, &in);
    in.pressed = false;
    for (int t = 0; t < 240; t++) uin_tick(&ui, &s, &in);
    CHECK(s.crew == 9);
    in.held = false;
    uin_tick(&ui, &s, &in);

    /* The keys: a direction held on COUNT accelerates the same way. */
    ui_set_focus(&ui, "COUNT");
    s.count = 0;
    UiInput key = uin_at(400.0f, 900.0f, false, false);
    key.nav_x = 1;
    for (int t = 0; t < 210; t++) uin_tick(&ui, &s, &key);   /* 3.5 s */
    CHECK(s.count % 100 == 0 && s.count >= 300 && s.count < 1000);
    key.nav_x = 0;
    uin_tick(&ui, &s, &key);
    /* The wheel: a touchpad's quarter notches add up to one step. */
    const float x = uin_step_number_x();
    const int before = s.count;
    for (int t = 0; t < 4; t++) {
        UiInput w = uin_at(x, y, false, false);
        w.wheel = 0.25f;
        uin_tick(&ui, &s, &w);
    }
    CHECK(s.count == before + 1);
}

/* A frame's pass with the field open draws it and writes nothing. */
static void test_frame(void)
{
    Ui ui;
    UinState s;
    uin_start(&ui, &s);
    uin_click(&ui, &s, uin_step_number_x(), uin_row_y(1));
    uin_click(&ui, &s, uin_step_number_x(), uin_row_y(1));
    uin_type(&ui, &s, "77", false, false);
    Ui copy = ui;
    UinState drawn = s;
    renderer_begin_collect(&g_uin_r, g_uin_batch, RENDERER_MAX_VERTICES);
    ui_begin(&copy, &g_uin_r, NULL, 0.0f);
    uin_hud(&copy, &drawn);
    ui_end(&copy);
    Uint32 vertices = 0;
    (void)renderer_collected(&g_uin_r, &vertices);
    CHECK(vertices > 0 && drawn.count == s.count && copy.number.mode == UI_NUMBER_EDIT);
}

static void uin_key(HostInput *in, SDL_Scancode key, bool down, bool repeat)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = key;
    e.key.repeat = repeat;
    host_input_event(in, &e);
}

static void test_adapters(void)
{
    static HostInput h;
    UiInput ui;
    SDL_zero(h);
    uin_key(&h, SDL_SCANCODE_LSHIFT, true, false);
    uin_key(&h, SDL_SCANCODE_1, true, false);
    uin_key(&h, SDL_SCANCODE_1, true, true);   /* held: auto-repeat types it again */
    uin_key(&h, SDL_SCANCODE_KP_PERIOD, true, false);
    uin_key(&h, SDL_SCANCODE_RETURN, true, false);
    host_input_tick(&h);
    ui_input_from_host(&ui, &h, false);
    CHECK(SDL_strcmp(ui.text, "11.") == 0 && ui.edit && ui.confirm && ui.fine && !ui.coarse);
    host_input_tick(&h);   /* the next tick: nothing new typed */
    ui_input_from_host(&ui, &h, false);
    CHECK(ui.text[0] == '\0' && !ui.edit && ui.fine);

    static Input g;
    SDL_zero(g);
    g.typed[0] = SDL_SCANCODE_4;
    g.typed[1] = SDL_SCANCODE_BACKSPACE;
    g.typed_count = 2;
    g.ctrl = true;
    ui_input_from_actions(&ui, &g);
    CHECK(SDL_strcmp(ui.text, "4\b") == 0 && !ui.edit && ui.coarse && !ui.fine);
}

int main(void)
{
    test_scrub_delta();
    test_fit();
    test_parse();
    test_hold();
    test_typed();
    test_scrub();
    test_click_and_type();
    test_held();
    test_frame();
    test_adapters();
    return test_finish();
}
