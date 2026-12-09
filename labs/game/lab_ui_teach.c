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
 *   - the COACH CARD walks through six steps; most LIGHT UP the piece they
 *     talk about, and two of them wait for the person to do something
 *     (drag STRENGTH past 0.7, open THE MATHS): the mark ticks and NEXT is
 *     lit. END TOUR closes it; START THE TOUR in the right panel opens it;
 *   - an ARROW goes from the card to what is lit: to a slider (step 2), to
 *     a row and a readout (3 and 4), and to the BLOCK itself, a point of
 *     the lab's world that swings (step 5, ui_point_at: the rings and the
 *     arrow's tip go with the block, the card stands still). Step 1 lights
 *     a whole panel with the arrow turned off (UiCoach.no_arrow), and step
 *     6 lights nothing: no arrow, the card at the bottom.
 *
 * How it keeps its state: what the acting pieces may change is LabTeachSet
 * (handed as a copy to each pass, as lab_ui.c does). The tour's step is in
 * it, so a click on NEXT is applied by the update alone. The boxes of four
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

enum { LAB_TEACH_STEPS = 6 };

/* What the acting pieces may change, and four boxes noted for the bot. */
typedef struct LabTeachSet {
    float  strength;   /* the spring's stiffness, 0..1 */
    bool   glow;       /* the block drawn bright */
    bool   touring;    /* the coach card is up */
    bool   spare[2];
    int    step;       /* the tour's step, 1..LAB_TEACH_STEPS */
    int    picked;     /* the card button chosen */
    UiRect slider;     /* STRENGTH's box (the tick's pass) */
    UiRect more;       /* THE MATHS's row */
    UiRect start;      /* the card button that starts the tour */
    UiRect close;      /* the coach card's last button, END TOUR: NEXT is in the row above it */
} LabTeachSet;

typedef struct LabTeach {
    Ui          ui;
    LabTeachSet set;
    double      x, v;          /* the block: its place and speed */
    int         tips_shown;    /* ticks a tip had waited long enough to show */
    int         lit_found;     /* ticks the lit-up piece was found */
    int         best_step;     /* the furthest step reached */
    int         step_ticks;    /* ticks since the step (or the tour's being up) last changed: the bot's clock */
    int         arrow_piece;   /* ticks an arrow pointed at the slider (step 2) */
    int         arrow_point;   /* ticks one pointed at the block, its tip on the block's ring (step 5) */
    int         point_late;    /* ticks the block's light was NOT where the block is: must stay 0 */
    int         arrow_off;     /* ticks a piece was lit with the arrow turned off (step 1) */
    int         arrow_none;    /* ticks nothing was lit and there was no arrow (step 6) */
    int         tours;         /* tours walked to FINISH */
    bool        maths_opened;  /* THE MATHS was opened at some point */
    bool        spare[3];      /* always false */
} LabTeach;

static void lab_ui_teach_start(LabTeach *s, Uint64 seed);
static void lab_ui_teach_update(LabTeach *s, const LabTick *t);
static void lab_ui_teach_draw(const LabTeach *s, Renderer *r, float alpha, float time);
static void lab_ui_teach_bot(const LabTeach *s, Input *in, Uint64 tick);

static const float MARGIN = 110.0f;
static const float WIDTH = 440.0f;
static const char *const MATHS = "THE MATHS";
static const float BLOCK_RING = 62.0f;   /* the ring round the block when it is pointed at: just clear of its corners */

/* The tour: a step's words, its task (NULL: none), the piece it lights
 * (NULL: none), whether it points at the block instead, and whether its
 * arrow is turned off. */
typedef struct LabTeachStep {
    const char *title, *text, *task, *lit;
    bool        block, no_arrow;
} LabTeachStep;

static const LabTeachStep STEPS[LAB_TEACH_STEPS] = {
    { "These are the controls", "Everything you can change is in this panel. Rest the pointer on anything to learn "
      "what it is.", NULL, "CONTROLS", false, true },
    { "Make it swing faster", "A stiffer spring pulls harder, so the block swings faster.", "drag STRENGTH past 0.7.",
      "STRENGTH", false, false },
    { "Where the maths hides", "The maths is kept out of the way until you ask for it.", "open THE MATHS.", "THE MATHS",
      false, false },
    { "Read the numbers", "SWING is how far the block is from the middle, right now.", NULL, "SWING",
      false, false },
    { "This is the block", "The spring pulls it back to the middle line, and it overshoots. The arrow goes with it.",
      NULL, NULL, true, false },
    { "That is the tour", "Nothing is pointed at now. Start the tour again from MORE TO TRY whenever you like.", NULL,
      NULL, false, false },
};

/* Where the block's middle is in the picture. */
static Vec2 block_at(const LabTeach *s)
{
    return vec2((float)GAME_WIDTH * 0.5f + (float)s->x * 200.0f, (float)GAME_HEIGHT * 0.55f);
}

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
                                         "Six steps through the panels." };
    for (int i = 0; i < 3; i++) {
        const bool clicked = ui_card_button(ui, TITLES[i], SUBS[i], i == 2 ? "NEW" : NULL, set->picked == i);
        if (i == 2) set->start = ui_last_box(ui);
        if (clicked) {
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
    /* A point of the lab's world, given anew in each pass: where the block is NOW. */
    if (st->block) ui_point_at(ui, block_at(s).x, block_at(s).y, BLOCK_RING);
    const UiCoach card = { .title = st->title, .text = st->text, .task = st->task, .step = set->step,
                           .steps = LAB_TEACH_STEPS, .done = step_done(s, ui, set->step), .no_arrow = st->no_arrow };
    const UiCoachAct act = ui_coach(ui, &card);
    set->close = ui_last_box(ui);
    switch (act) {
    case UI_COACH_NEXT:
        if (set->step < LAB_TEACH_STEPS) set->step++;
        else set->touring = false;
        break;
    case UI_COACH_BACK:  set->step = SDL_max(1, set->step - 1); break;
    case UI_COACH_CLOSE: set->touring = false; break;
    default: break;
    }
}

/* What the pass just made showed, counted for the self-check: 'step' is the
 * step the card was drawn for (before a click moved the tour on). */
static void lab_ui_teach_note(LabTeach *s, int step)
{
    UiRect lit;
    UiArrow arrow;
    const bool found = ui_spotlight_box(&s->ui, &lit), shown = ui_coach_arrow(&s->ui, &arrow);
    if (found) s->lit_found++;
    if (step == 1 && found && !shown) s->arrow_off++;
    if (step == 2 && shown) s->arrow_piece++;
    if (step == 5) {
        const Vec2 block = block_at(s);
        const float off = vec2_length(vec2_sub(vec2(lit.x + lit.w * 0.5f, lit.y + lit.h * 0.5f), block));
        if (!found || off > 0.01f) s->point_late++;
        /* The tip is on the ring's clearance (12 outside it: ui_teach.c), on whichever side the card is. */
        if (shown && SDL_fabsf(vec2_length(vec2_sub(arrow.head, block)) - (BLOCK_RING + 12.0f)) < 0.05f) s->arrow_point++;
    }
    if (step == LAB_TEACH_STEPS && !found && !shown) s->arrow_none++;
}

static void lab_ui_teach_update(LabTeach *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabTeachSet set = s->set;
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_ui_teach_pieces(&s->ui, s, &set);
    if (s->set.touring) lab_ui_teach_note(s, s->set.step);
    ui_end(&s->ui);
    if (s->set.touring && !set.touring && s->set.step == LAB_TEACH_STEPS && set.step == LAB_TEACH_STEPS) s->tours++;
    s->step_ticks = (set.step != s->set.step || set.touring != s->set.touring) ? 0 : s->step_ticks + 1;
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
    const Vec2 at = block_at(s);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, at.y), 2.0f, 200.0f, (Color){ 0.3f, 0.4f, 0.5f, 1.0f });
    const Color block = s->set.glow ? (Color){ 1.0f, 0.85f, 0.4f, 1.0f } : (Color){ 0.5f, 0.6f, 0.7f, 1.0f };
    renderer_rect(r, at, 80.0f, 80.0f, block);
    Ui ui = s->ui;
    LabTeachSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_ui_teach_pieces(&ui, s, &set);
    ui_end(&ui);
}

/* A click on (x, y) at the step's tick 'at': the pointer comes in from the
 * left over the ticks before (a pointer must move to wake: ui.h) and the
 * button is down for three ticks. True while this click has the pointer. */
static bool bot_click(Input *in, int t, int at, float x, float y)
{
    if (t < at - 14 || t > at + 6) return false;
    const float come = SDL_clamp((float)(t - (at - 14)) / 10.0f, 0.0f, 1.0f);
    in->mouse_x = x - 120.0f * (1.0f - come);
    in->mouse_y = y;
    in->mouse_down[INPUT_MOUSE_LEFT] = t >= at && t < at + 3;
    return true;
}

/* Walks the tour, on a loop, by the clock of the step it is in
 * (step_ticks): clicks NEXT when the step has been shown a while; in step
 * 2 first rests on STRENGTH (its tip) and drags it to the right (the
 * task); in step 3 clicks THE MATHS open (the task) and in step 4 shut
 * again; after FINISH clicks the card button that starts the tour. */
static void lab_ui_teach_bot(const LabTeach *s, Input *in, Uint64 tick)
{
    (void)tick;
    static const int NEXT_AT[LAB_TEACH_STEPS] = { 30, 125, 50, 40, 100, 80 };
    const LabTeachSet *set = &s->set;
    const UiRect slider = set->slider, more = set->more, close = set->close;
    const int t = s->step_ticks;
    in->mouse_seen = true;
    in->mouse_moved = true;
    in->mouse_x = (float)GAME_WIDTH * 0.5f;   /* between clicks: resting where there is no piece */
    in->mouse_y = 40.0f;
    if (slider.w <= 0.0f) return;
    if (!set->touring) {
        (void)bot_click(in, t, 50, set->start.x + set->start.w * 0.5f, set->start.y + set->start.h * 0.5f);
        return;
    }
    /* NEXT: in the row above END TOUR, its right half (the left half is BACK from step 2 on). */
    if (close.w > 0.0f && bot_click(in, t, NEXT_AT[set->step - 1], close.x + close.w * 0.75f, close.y - close.h * 0.6f)) return;
    const bool open = ui_more_is_open(&s->ui, MATHS);
    if (set->step == 2 && t < 110) {
        /* Coming in from the left, resting long enough for the tip, then pressing on the track and sweeping. */
        const float come = SDL_clamp((float)t / 20.0f, 0.0f, 1.0f);
        const float sweep = SDL_clamp(((float)t - 60.0f) / 35.0f, 0.0f, 1.0f);
        in->mouse_x = slider.x + slider.w * (0.45f + 0.35f * (0.4f + 0.6f * sweep)) - 120.0f * (1.0f - come);
        in->mouse_y = slider.y + slider.h * 0.5f;
        in->mouse_down[INPUT_MOUSE_LEFT] = t > 60 && t < 100;
    } else if (more.w > 0.0f && ((set->step == 3 && !open) || (set->step == 4 && open))) {
        (void)bot_click(in, t, set->step == 3 ? 20 : 16, more.x + 40.0f, more.y + more.h * 0.5f);
    }
}

/* A tip waited long enough to show; the lit-up piece was found; the bot
 * walked the whole tour to FINISH, opening THE MATHS by a click on the way;
 * an arrow pointed at the slider, and at the block with its tip on the
 * block's ring, the light never a tick behind the block; step 1 was lit
 * with its arrow off, and step 6 had no light and no arrow. The pieces' own
 * tests are tests/test_ui_teach.c. */
static void lab_ui_teach_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_teach"), 5, LAB_TEST_TICKS);
    const LabTeach *s = LAB_AS(LabTeach, &run.state);
    CHECK(s->tips_shown > 0);
    CHECK(s->lit_found > 0);
    CHECK(s->best_step == LAB_TEACH_STEPS && s->tours >= 1);
    CHECK(s->maths_opened);
    CHECK(s->arrow_piece > 30 && s->arrow_point > 30);
    CHECK(s->point_late == 0);
    CHECK(s->arrow_off > 0 && s->arrow_none > 30);
    CHECK(s->ui.r == NULL);
}

LAB_DEFINE(ui_teach, LabTeach, "UI TEACH", "TIPS, SECTIONS, A SPOTLIGHT, A GUIDED TOUR AND ITS ARROW", "ui", lab_ui_teach_check);
