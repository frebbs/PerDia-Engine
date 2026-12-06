/* =============================================================================
 * game/lab_ui_teach.c: the UI TEACH lab: pieces that teach (ui/ui_teach.h)
 *
 * What it shows: a small "experiment" (a block swinging on a spring) with
 * the panels a newcomer would meet, and a GUIDED TOUR over them:
 *   - every piece has a TIP: rest the pointer on it (or reach it with the
 *     keys) and a card says what it is;
 *   - THE MATHS is a SECTION behind a "more" row: shut until asked for;
 *   - the right panel's entries are CARD BUTTONS: a title, a line under it,
 *     a badge;
 *   - the COACH CARD walks through four steps; each LIGHTS UP the piece it
 *     talks about, and two of them wait for the person to do something
 *     (drag STRENGTH past 0.7, open THE MATHS): the mark ticks and NEXT is
 *     lit. END TOUR closes it; START THE TOUR in the right panel opens it.
 *
 * How it keeps its state: what the acting pieces may change is LabTeachSet
 * (handed as a copy to each pass, as lab_ui.c does). The tour's step is in
 * it, so a click on NEXT is applied by the update alone. The boxes of two
 * pieces are noted in the tick's pass for the bot, which points at them.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_teach.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"

enum { LAB_TEACH_STEPS = 4 };

/* What the acting pieces may change, and two boxes noted for the bot. */
typedef struct LabTeachSet {
    float  strength;   /* the spring's stiffness, 0..1 */
    bool   glow;       /* the block drawn bright */
    bool   touring;    /* the coach card is up */
    bool   spare[2];
    int    step;       /* the tour's step, 1..LAB_TEACH_STEPS */
    int    picked;     /* the card button chosen */
    UiRect slider;     /* STRENGTH's box (the tick's pass) */
    UiRect more;       /* THE MATHS's row */
} LabTeachSet;

typedef struct LabTeach {
    Ui          ui;
    LabTeachSet set;
    double      x, v;          /* the block: its place and speed */
    int         tips_shown;    /* ticks a tip had waited long enough to show */
    int         lit_found;     /* ticks the lit-up piece was found */
    int         best_step;     /* the furthest step reached */
    bool        maths_opened;  /* THE MATHS was opened at some point */
} LabTeach;

static void lab_ui_teach_start(LabTeach *s, Uint64 seed);
static void lab_ui_teach_update(LabTeach *s, const LabTick *t);
static void lab_ui_teach_draw(const LabTeach *s, Renderer *r, float alpha, float time);
static void lab_ui_teach_bot(const LabTeach *s, Input *in, Uint64 tick);

static const float MARGIN = 110.0f;
static const float WIDTH = 440.0f;
static const char *const MATHS = "THE MATHS";

/* The tour: a step's words, its task (NULL: none) and the piece it lights. */
typedef struct LabTeachStep {
    const char *title, *text, *task, *lit;
} LabTeachStep;

static const LabTeachStep STEPS[LAB_TEACH_STEPS] = {
    { "These are the controls", "Everything you can change is in this panel. Rest the pointer on anything to learn "
      "what it is.", NULL, "CONTROLS" },
    { "Make it swing faster", "A stiffer spring pulls harder, so the block swings faster.", "drag STRENGTH past 0.7.",
      "STRENGTH" },
    { "Where the maths hides", "The maths is kept out of the way until you ask for it.", "open THE MATHS.", "THE MATHS" },
    { "Read the numbers", "SWING is how far the block is from the middle, right now.", NULL, "SWING" },
};

static void lab_ui_teach_start(LabTeach *s, Uint64 seed)
{
    (void)seed;
    UiStyle style = ui_style_clean();
    style.panel_radius = 12.0f;
    ui_init(&s->ui, &style);
    s->set.strength = 0.3f;
    s->set.touring = true;
    s->set.step = 1;
    s->x = 1.0;
}

/* Whether this step's task is done. */
static bool step_done(const LabTeach *s, const Ui *ui, int step)
{
    if (step == 2) return s->set.strength > 0.7f;
    if (step == 3) return ui_more_is_open(ui, MATHS);
    return true;
}

static void lab_ui_teach_panels(Ui *ui, const LabTeach *s, LabTeachSet *set)
{
    char text[64];
    if (set->touring) ui_spotlight(ui, STEPS[set->step - 1].lit);
    ui_panel_begin(ui, HUD_TOP_LEFT, MARGIN, MARGIN, WIDTH, "CONTROLS");
    (void)ui_slider(ui, "STRENGTH", &set->strength, 0.0f, 1.0f, 0.05f);
    set->slider = ui_last_box(ui);
    ui_tip(ui, "How stiff the spring is. A stiffer spring pulls harder, so the block swings faster.");
    (void)ui_toggle(ui, "GLOW", &set->glow);
    ui_tip(ui, "Draws the block brighter. Nothing in the physics changes.");
    const bool open = ui_more(ui, MATHS);
    set->more = ui_last_box(ui);
    ui_tip(ui, "Opens the equation behind what you see.");
    if (open) ui_paragraph(ui, "Hooke's law: F = -k x. The block's period is T = 2 pi sqrt(m / k).");
    ui_panel_end(ui);
    ui_panel_begin(ui, HUD_BOTTOM_LEFT, MARGIN, MARGIN, WIDTH, "READOUT");
    snprintf(text, sizeof text, "%+.2f", s->x);
    ui_value(ui, "SWING", text);
    ui_tip(ui, "How far the block is from the middle, in metres.");
    ui_panel_end(ui);
    ui_panel_begin(ui, HUD_TOP_RIGHT, MARGIN, MARGIN, WIDTH, "MORE TO TRY");
    static const char *const TITLES[3] = { "A soft spring", "A stiff spring", "Start the tour" };
    static const char *const SUBS[3] = { "Slow, wide swings.", "Fast, short swings: the block hums.",
                                         "Four steps through the panels." };
    for (int i = 0; i < 3; i++) {
        if (ui_card_button(ui, TITLES[i], SUBS[i], i == 2 ? "NEW" : NULL, set->picked == i)) {
            set->picked = i;
            if (i == 0) set->strength = 0.1f;
            if (i == 1) set->strength = 0.9f;
            if (i == 2) {
                set->touring = true;
                set->step = 1;
            }
        }
    }
    ui_panel_end(ui);
}

/* The panels, then the coach card for the step (after them: it stands beside the lit-up piece). */
static void lab_ui_teach_pieces(Ui *ui, const LabTeach *s, LabTeachSet *set)
{
    lab_ui_teach_panels(ui, s, set);
    if (!set->touring) return;
    const LabTeachStep *st = &STEPS[set->step - 1];
    const UiCoach card = { .title = st->title, .text = st->text, .task = st->task, .step = set->step,
                           .steps = LAB_TEACH_STEPS, .done = step_done(s, ui, set->step) };
    switch (ui_coach(ui, &card)) {
    case UI_COACH_NEXT:
        if (set->step < LAB_TEACH_STEPS) set->step++;
        else set->touring = false;
        break;
    case UI_COACH_BACK:  set->step = SDL_max(1, set->step - 1); break;
    case UI_COACH_CLOSE: set->touring = false; break;
    default: break;
    }
}

static void lab_ui_teach_update(LabTeach *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabTeachSet set = s->set;
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_ui_teach_pieces(&s->ui, s, &set);
    if (ui_spotlight_box(&s->ui, NULL)) s->lit_found++;
    ui_end(&s->ui);
    s->set = set;
    if (s->ui.tip_id != 0u && s->ui.tip_time >= UI_TIP_DELAY) s->tips_shown++;
    if (ui_more_is_open(&s->ui, MATHS)) s->maths_opened = true;
    if (s->set.touring && s->set.step > s->best_step) s->best_step = s->set.step;
    /* The block: a spring, stepped with semi-implicit Euler. */
    const double k = 2.0 + 30.0 * (double)s->set.strength;
    s->v -= k * s->x * (double)t->dt;
    s->x += s->v * (double)t->dt;
}

static void lab_ui_teach_draw(const LabTeach *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    const float cx = (float)GAME_WIDTH * 0.5f + (float)s->x * 200.0f, cy = (float)GAME_HEIGHT * 0.55f;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, cy), 2.0f, 200.0f, (Color){ 0.3f, 0.4f, 0.5f, 1.0f });
    const Color block = s->set.glow ? (Color){ 1.0f, 0.85f, 0.4f, 1.0f } : (Color){ 0.5f, 0.6f, 0.7f, 1.0f };
    renderer_rect(r, vec2(cx, cy), 80.0f, 80.0f, block);
    Ui ui = s->ui;
    LabTeachSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_ui_teach_pieces(&ui, s, &set);
    ui_end(&ui);
}

/* Rests on STRENGTH (its tip), drags it to the right (step 2's task), then
 * clicks THE MATHS open (step 3's) and shut again, on a loop. */
static void lab_ui_teach_bot(const LabTeach *s, Input *in, Uint64 tick)
{
    const Uint64 at = tick % 480;
    const UiRect slider = s->set.slider, more = s->set.more;
    in->mouse_seen = true;
    in->mouse_moved = true;
    if (slider.w <= 0.0f) return;
    if (at < 200) {
        /* Coming in from the left (a pointer must move to wake: ui.h), resting
         * long enough for the tip, then pressing on the track and sweeping. */
        const float come = SDL_clamp((float)at / 30.0f, 0.0f, 1.0f);
        const float sweep = SDL_clamp(((float)at - 100.0f) / 70.0f, 0.0f, 1.0f);
        in->mouse_x = slider.x + slider.w * (0.45f + 0.35f * (0.4f + 0.6f * sweep)) - 120.0f * (1.0f - come);
        in->mouse_y = slider.y + slider.h * 0.5f;
        in->mouse_down[INPUT_MOUSE_LEFT] = at > 100 && at < 180;
    } else if (more.w > 0.0f) {
        in->mouse_x = more.x + 40.0f;
        in->mouse_y = more.y + more.h * 0.5f;
        in->mouse_down[INPUT_MOUSE_LEFT] = (at > 230 && at < 234) || (at > 400 && at < 404);
    }
}

/* A tip waited long enough to show, the lit-up piece was found, the tour
 * reached step 2, THE MATHS was opened by a click. The pieces' own tests are
 * tests/test_ui_teach.c. */
static void lab_ui_teach_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_teach"), 5, LAB_TEST_TICKS);
    const LabTeach *s = LAB_AS(LabTeach, &run.state);
    CHECK(s->tips_shown > 0);
    CHECK(s->lit_found > 0);
    CHECK(s->best_step >= 1);
    CHECK(s->maths_opened);
    CHECK(s->ui.r == NULL);
}

LAB_DEFINE(ui_teach, LabTeach, "UI TEACH", "TIPS, SECTIONS, A SPOTLIGHT AND A GUIDED TOUR", "ui", lab_ui_teach_check);
