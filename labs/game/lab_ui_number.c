/* =============================================================================
 * game/lab_ui_number.c: the UI NUMBERS lab: numbers scrubbed, typed and held
 *
 * What it shows: the interface's two number pieces (ui_slider and
 * ui_stepper, ui/ui.h) worked the three ways ui/ui_number.h adds, on
 * numbers chosen so each way matters: a SPEED with a fine step (0.01 over
 * 0..10), PARTICLES from 0 to 100000 (a stepper that moved by one alone
 * would need a hundred thousand clicks), a CREW of 1..9 (which never
 * accelerates) and a MASS of whole kilograms.
 *   - SCRUB: press on a number and move left or right. Shift: finer;
 *     Ctrl: coarser. The pointer turns into a left-right arrow over a number.
 *   - TYPE: double-click a number (or Enter with the focus on its row),
 *     type, Enter keeps it, Esc leaves it.
 *   - HOLD: an arrow of a stepper held repeats, ten at a time after a
 *     moment and a hundred after another; the same with the keys.
 * The panel on the left reads the numbers back and says what the pointer
 * looks like and whether the keys belong to an open text field (then a
 * host's own shortcuts wait: ui_wants_keys).
 *
 * The two passes are lab_ui.c's: one function of pieces, called by the
 * update with the tick's input and by the draw with the renderer, each on
 * a copy of the numbers (ui/ui.h, "STATE THE DRAW MUST NOT WRITE").
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_number.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>

/* What the acting pieces change: in one plain struct, so a pass can be
 * handed a copy. */
typedef struct LabNumberSet {
    float speed;       /* a slider 0 .. 10, step 0.01 */
    int   particles;   /* a stepper 0 .. 100000 */
    int   crew;        /* a stepper 1 .. 9 */
    float mass;        /* a slider 0 .. 5000, whole kilograms */
} LabNumberSet;

typedef struct LabUiNumber {
    Ui           ui;
    LabNumberSet set;
    int          changes;   /* ticks on which any number changed (the check reads it) */
    int          typed;     /* ticks on which the keys were an open field's */
} LabUiNumber;

static void lab_ui_number_start(LabUiNumber *s, Uint64 seed);
static void lab_ui_number_update(LabUiNumber *s, const LabTick *t);
static void lab_ui_number_draw(const LabUiNumber *s, Renderer *r, float alpha, float time);
static void lab_ui_number_bot(const LabUiNumber *s, Input *in, Uint64 tick);

/* Where the acting panel stands, and the help panel's width: screen units. */
static const float ACT_X = 1060.0f, ACT_Y = 340.0f, ACT_W = 640.0f;
static const float HELP_MARGIN = 120.0f, HELP_W = 640.0f;

/* The numbers' ranges, shared by the pieces and the check. */
static const int   PARTICLES_MAX = 100000;
static const float SPEED_MAX = 10.0f, MASS_MAX = 5000.0f;

static void lab_ui_number_start(LabUiNumber *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);   /* the engine's default look */
    s->set.speed = 1.0f;
    s->set.particles = 500;
    s->set.crew = 3;
    s->set.mass = 1200.0f;
}

static const char *cursor_words(UiCursor c)
{
    return c == UI_CURSOR_SCRUB ? "A LEFT-RIGHT ARROW: PRESS AND MOVE" : c == UI_CURSOR_TEXT ? "A TEXT BAR: TYPE" : "THE ORDINARY ONE";
}

/* The panel that reads back and explains: the state is only read. */
static void help_panel(Ui *ui, const LabUiNumber *s)
{
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    ui_panel_begin(ui, HUD_MIDDLE_LEFT, HELP_MARGIN, 0.0f, HELP_W, "NUMBERS: SCRUB, TYPE, HOLD");
    ui_note(ui, "PRESS ON A NUMBER AND MOVE LEFT OR RIGHT", UI_ROLE_TEXT);
    ui_note(ui, "SHIFT: FINER - CTRL: COARSER", UI_ROLE_DIM);
    ui_note(ui, "DOUBLE-CLICK A NUMBER (OR ENTER) TO TYPE IT", UI_ROLE_TEXT);
    ui_note(ui, "ENTER KEEPS IT, ESC LEAVES IT AS IT WAS", UI_ROLE_DIM);
    ui_note(ui, "HOLD AN ARROW: TENS, THEN HUNDREDS", UI_ROLE_TEXT);
    ui_gap(ui, 8.0f);
    snprintf(text, sizeof text, "%.2f", (double)s->set.speed);
    ui_value(ui, "SPEED", text);
    snprintf(text, sizeof text, "%d", s->set.particles);
    ui_value(ui, "PARTICLES", text);
    snprintf(text, sizeof text, "%d", s->set.crew);
    ui_value(ui, "CREW", text);
    snprintf(text, sizeof text, "%.0f KG", (double)s->set.mass);
    ui_value(ui, "MASS", text);
    ui_gap(ui, 8.0f);
    ui_value(ui, "POINTER", cursor_words(ui_cursor(&s->ui)));
    ui_value(ui, "KEYS", ui_wants_keys(&s->ui) ? "A TEXT FIELD'S" : "THE HOST'S");
    ui_panel_end(ui);
}

/* The interface, whole: 's' only read, '*set' (a copy) changed in a tick's pass. */
static bool lab_ui_number_pieces(Ui *ui, const LabUiNumber *s, LabNumberSet *set)
{
    help_panel(ui, s);
    bool changed = false;
    ui_panel_begin_at(ui, vec2(ACT_X, ACT_Y), ACT_W, NULL);
    changed |= ui_slider(ui, "SPEED", &set->speed, 0.0f, SPEED_MAX, 0.01f);
    changed |= ui_stepper(ui, "PARTICLES", &set->particles, 0, PARTICLES_MAX);
    changed |= ui_stepper(ui, "CREW", &set->crew, 1, 9);
    changed |= ui_slider(ui, "MASS (KG)", &set->mass, 0.0f, MASS_MAX, 1.0f);
    ui_panel_end(ui);
    return changed;
}

static void lab_ui_number_update(LabUiNumber *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabNumberSet set = s->set;
    ui_begin(&s->ui, NULL, &in, t->dt);
    const bool changed = lab_ui_number_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    s->set = set;
    if (changed) s->changes++;
    if (ui_wants_keys(&s->ui)) s->typed++;
}

static void lab_ui_number_draw(const LabUiNumber *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    Ui ui = s->ui;               /* the frame's pass ('s' is const): both copies are thrown away */
    LabNumberSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    (void)lab_ui_number_pieces(&ui, s, &set);
    ui_end(&ui);
}

/* ---- The bot ------------------------------------------------------------------- */

/* Where the bot points: the middle of an acting row, a stepper's number and
 * its right arrow, a slider's number (ui_act.c's shares of the row). */
static float bot_row_y(int row)
{
    const UiStyle st = ui_style_holo();
    const float act = st.text_body * 2.0f;
    return ACT_Y + st.padding + (float)row * (act + st.row_gap) + act * 0.5f;
}

static float bot_inner(void)
{
    return ACT_W - 2.0f * ui_style_holo().padding;
}

static float bot_step_number_x(void)
{
    const float left = ACT_X + ui_style_holo().padding, act = ui_style_holo().text_body * 2.0f;
    return (left + bot_inner() * 0.55f + act + left + bot_inner() - act) * 0.5f;
}

static float bot_step_more_x(void)
{
    return ACT_X + ui_style_holo().padding + bot_inner() - ui_style_holo().text_body;
}

static float bot_slide_number_x(void)
{
    const float left = ACT_X + ui_style_holo().padding;
    return (left + bot_inner() * 0.8f + ui_style_holo().text_body + left + bot_inner()) * 0.5f;
}

static void bot_point(Input *in, float x, float y, bool down)
{
    in->mouse_seen = true;
    in->mouse_moved = true;
    in->mouse_x = x;
    in->mouse_y = y;
    in->mouse_down[INPUT_MOUSE_LEFT] = down;
}

static void bot_type(Input *in, SDL_Scancode key)
{
    in->typed[0] = (Uint16)key;
    in->typed_count = 1;
}

/* A lap of ten seconds: PARTICLES scrubbed; SPEED double-clicked and typed
 * "2.5"; PARTICLES' right arrow held four seconds; CREW typed after Enter. */
static void lab_ui_number_bot(const LabUiNumber *s, Input *in, Uint64 tick)
{
    (void)s;   /* a pattern in time */
    const Uint64 at = tick % 600;
    const float rest_x = ACT_X - 60.0f;
    if (at < 30) {
        bot_point(in, rest_x, bot_row_y(1), false);
    } else if (at < 100) {   /* the scrub: 2 units a tick, slowly */
        bot_point(in, bot_step_number_x() + 2.0f * (float)(at - 30), bot_row_y(1), true);
    } else if (at < 150) {
        bot_point(in, rest_x, bot_row_y(0), false);
    } else if (at < 200) {   /* a double click on SPEED's number, then "2.5" and Enter */
        bot_point(in, bot_slide_number_x(), bot_row_y(0), at == 150 || at == 154);
        static const SDL_Scancode KEYS[] = { SDL_SCANCODE_2, SDL_SCANCODE_PERIOD, SDL_SCANCODE_5, SDL_SCANCODE_RETURN };
        if (at >= 160 && (at - 160) % 2 == 0 && (at - 160) / 2 < 4) bot_type(in, KEYS[(at - 160) / 2]);
    } else if (at < 450) {   /* PARTICLES' right arrow held from 210 to 450: four seconds */
        bot_point(in, bot_step_more_x(), bot_row_y(1), at >= 210);
    } else if (at < 520) {   /* CREW's label clicked (the focus), Enter, "7", Enter */
        bot_point(in, ACT_X + 60.0f, bot_row_y(2), at == 460);
        if (at == 470 || at == 480) bot_type(in, SDL_SCANCODE_RETURN);
        if (at == 475) bot_type(in, SDL_SCANCODE_7);
    } else {
        bot_point(in, rest_x, bot_row_y(3), false);
    }
}

/* The lab's check: the bot's lap reaches each way. */
static void lab_ui_number_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_number"), 5, LAB_TEST_TICKS);
    const LabUiNumber *s = LAB_AS(LabUiNumber, &run.state);
    CHECK(SDL_fabsf(s->set.speed - 2.5f) < 1e-4f);                            /* typed */
    CHECK(s->set.particles % 100 == 0 && s->set.particles > 5000);            /* scrubbed, then held: hundreds */
    CHECK(s->set.particles <= PARTICLES_MAX && s->set.crew == 7);             /* Enter, then typed */
    CHECK(s->typed > 0 && !ui_wants_keys(&s->ui) && s->ui.number.mode == UI_NUMBER_IDLE);   /* fields opened, all closed */
    CHECK(s->changes > 20 && s->ui.r == NULL);
}

LAB_DEFINE(ui_number, LabUiNumber, "UI NUMBERS", "NUMBERS SCRUBBED (PRESS AND MOVE), TYPED (DOUBLE-CLICK) AND HELD", "ui", lab_ui_number_check);
