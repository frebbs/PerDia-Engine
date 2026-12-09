/* =============================================================================
 * game/lab_formula.c: the FORMULA lab: typeset maths in the interface
 * (render/formula.h, ui/ui_formula.h)
 *
 * What it shows:
 *   - LEFT and RIGHT: a page of equations of physics written in the
 *     markup and drawn as a textbook prints them: fractions, powers and
 *     indices, roots, brackets that grow, Greek, dots and arrows over
 *     letters, sums with their limits, the signs. The long ones are made
 *     smaller or broken to fit their panel. The last row is MALFORMED on
 *     purpose: it is shown as it was typed;
 *   - MIDDLE, the big one: Kepler's third law with NAMED PARTS. A light
 *     steps through them, as a narrator's would ("the period", "the period,
 *     squared" ...), and the line under it says what is lit;
 *   - MIDDLE, under it: a sum of energies too wide for its panel, BROKEN
 *     at its plus signs, the later lines indented;
 *   - MIDDLE, the lowest panel: Newton's law of gravity. Point at a
 *     symbol: it lights up, the readout names it, and after a moment a tip
 *     says what it measures.
 *
 * How it keeps its state: what a tick's pass finds (the part under the
 * pointer, the box the bot aims at) is LabFormulaSet, handed as a copy to
 * each pass, as lab_ui.c does: the draw is given the state as const and
 * writes nothing.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_formula.h"
#include "ui/ui_teach.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"

/* What a tick's pass finds and the next passes read. */
typedef struct LabFormulaSet {
    char   hover[FORMULA_NAME_BYTES];   /* the part of the gravity formula under the pointer ("": none) */
    UiRect target;                      /* the box of its "distance" part: where the bot points */
    int    shown, refused;              /* this pass: formulas laid out well, and refused as malformed */
} LabFormulaSet;

typedef struct LabFormula {
    Ui            ui;
    LabFormulaSet set;
    float         clock;         /* seconds since the lab started: steps the light */
    int           lit_seen;      /* a bit for each step of the light that was reached */
    int           hover_ticks;   /* ticks the pointer was on a named part */
    int           tip_ticks;     /* ticks a part's tip had waited long enough to show */
    int           shown, refused;   /* the last tick's counts */
} LabFormula;

static void lab_formula_start(LabFormula *s, Uint64 seed);
static void lab_formula_update(LabFormula *s, const LabTick *t);
static void lab_formula_draw(const LabFormula *s, Renderer *r, float alpha, float time);
static void lab_formula_bot(const LabFormula *s, Input *in, Uint64 tick);

static const float MARGIN_X = 36.0f;       /* the side panels' distance from the picture's edges */
static const float MARGIN_Y = 110.0f;      /* ...and from its top, under the labs' header */
static const float PAGE_WIDTH = 590.0f;    /* a side panel */
static const float BIG_Y = 190.0f;         /* the big formula's top */
static const float BIG_SIZE = 64.0f;       /* its capitals' height */
static const float BIG_WIDTH = 560.0f;     /* the room it has */
static const float SAY_Y = 470.0f;         /* the top of the line under it */
static const float WIDE_Y = 568.0f;        /* the top of the panel with the formula too wide for it */
static const float POINT_WIDTH = 560.0f;   /* the middle panels */
static const float STEP_TIME = 1.4f;       /* seconds the light stays on one part */

/* One row of a page: what it is, and its markup. */
typedef struct LabFormulaRow {
    const char *what, *markup;
} LabFormulaRow;

/* Equations as an experiment bench shows them, six a side. */
static const LabFormulaRow PAGE[] = {
    { "A planet's year and its distance", "\\frac{P^2}{a^3} = 1" },
    { "Gravity between many bodies", "\\vec{a}_i = \\sum_{j \\ne i} \\frac{G m_j (\\vec{x}_j - \\vec{x}_i)}{r_{ij}^3}" },
    { "A double pendulum", "\\ddot{\\theta}_1 = f(\\theta_1, \\theta_2, \\omega_1, \\omega_2)" },
    { "The speed of sound in a star's wind", "c_s = \\sqrt{\\frac{k T}{\\mu m_p}}, \\quad r_c = \\frac{G M}{2 c_s^2}" },
    { "The light of a hot body", "B = \\frac{2 h c^2}{\\lambda^5} \\cdot \\frac{1}{\\exp(\\frac{h c}{\\lambda k T}) - 1}" },
    { "Two chemicals that make spots", "\\frac{\\partial u}{\\partial t} = D_u \\nabla^2 u - u v^2 + F (1 - u)" },
    { "A particle shut in a box",
      "i \\hbar \\frac{\\partial \\Psi}{\\partial t} = -\\frac{\\hbar^2}{2M} (\\frac{\\partial^2}{\\partial x^2} + "
      "\\frac{\\partial^2}{\\partial y^2}) \\Psi" },
    { "A charge in electric and magnetic fields", "\\bold{F} = q (\\bold{E} + \\bold{v} \\times \\bold{B})" },
    { "Waves along a row of beads", "\\omega(k) = 2 \\sqrt{\\frac{K}{m}} |\\sin \\frac{k a}{2}|" },
    { "A grain jostled by molecules", "\\langle x^2 \\rangle = 2 D t, \\quad D = \\frac{k T}{6 \\pi \\eta a}" },
    { "Two atoms: push and pull", "V(r) = 4 \\epsilon [(\\frac{\\sigma}{r})^{12} - (\\frac{\\sigma}{r})^6]" },
    { "A magnet of little arrows", "E = -J \\sum s_i s_j - h \\sum s_i, \\quad s = \\pm 1, \\quad P \\propto e^{-E/T}" },
};
enum { PAGE_ROWS = (int)(sizeof(PAGE) / sizeof(PAGE[0])), PAGE_SIDE = PAGE_ROWS / 2 };

/* Markup with a brace left open: shown as typed (render/formula.h, MALFORMED). */
static const char *const BROKEN = "\\frac{a}{b + c";

/* The big formula, and the steps of its light: a part's name and what a
 * narrator would say while it is lit. */
static const char *const KEPLER =
    "\\frac{\\part{period squared}{\\part{period}{P}^2}}{\\part{distance cubed}{\\part{distance}{a}^3}} = \\part{one}{1}";
typedef struct LabFormulaStep {
    const char *part, *say;
} LabFormulaStep;
static const LabFormulaStep STEPS[] = {
    { "period", "P is the period: how long one trip round the Sun takes, in years." },
    { "period squared", "The period, squared: multiplied by itself." },
    { "distance", "a is the distance from the Sun, in Earth's distances." },
    { "distance cubed", "The distance, cubed: multiplied by itself, twice." },
    { "one", "Divide one by the other and every planet gives the same number: one." },
    { NULL, "Kepler's third law: far planets have long years." },
};
enum { STEP_COUNT = (int)(sizeof(STEPS) / sizeof(STEPS[0])) };

/* Wider than a middle panel by far: it is broken into lines. */
static const char *const ENERGY =
    "E = \\frac{1}{2} m v^2 + \\frac{1}{2} k x^2 + m g h + \\frac{1}{2} I \\omega^2 + \\frac{L^2}{2 I} + q V + \\frac{q^2}{2 C} + \\frac{p^2}{2 m}";

/* The formula to point at, and each part's tip. */
static const char *const GRAVITY =
    "\\part{force}{F} = \\part{constant}{G} \\frac{\\part{masses}{m_1 m_2}}{\\part{distance}{r}^2}";
static const LabFormulaStep TIPS[] = {
    { "force", "The pull between the two bodies, in newtons." },
    { "constant", "The constant of gravity: how strong gravity is, the same everywhere." },
    { "masses", "The two masses multiplied: heavier bodies pull harder." },
    { "distance", "How far apart their middles are. Twice as far: a quarter of the pull." },
};
enum { TIP_COUNT = (int)(sizeof(TIPS) / sizeof(TIPS[0])) };

static void lab_formula_start(LabFormula *s, Uint64 seed)
{
    (void)seed;
    UiStyle style = ui_style_clean();
    ui_init(&s->ui, &style);
}

/* Which step of the light the clock is on. */
static int lit_step(const LabFormula *s)
{
    return (int)(s->clock / STEP_TIME) % STEP_COUNT;
}

/* One formula of a page, counted as shown or refused. */
static void page_formula(Ui *ui, const char *markup, LabFormulaSet *set)
{
    UiFormula found;
    ui_formula(ui, markup, NULL, &found);
    if (found.ok) set->shown++;
    else set->refused++;
}

/* A side panel: PAGE_SIDE rows from 'first', each a caption and a formula. */
static void page_panel(Ui *ui, HudAnchor anchor, const char *title, int first, bool with_broken, LabFormulaSet *set)
{
    ui_panel_begin(ui, anchor, MARGIN_X, MARGIN_Y, PAGE_WIDTH, title);
    for (int i = first; i < first + PAGE_SIDE; i++) {
        ui_note(ui, PAGE[i].what, UI_ROLE_DIM);
        page_formula(ui, PAGE[i].markup, set);
    }
    if (with_broken) {
        ui_note(ui, "Malformed markup is shown as it was typed", UI_ROLE_WARN);
        page_formula(ui, BROKEN, set);
    }
    ui_panel_end(ui);
}

/* The middle: the big formula with the light stepping, and the panel to point at. */
static void middle(Ui *ui, const LabFormula *s, LabFormulaSet *set)
{
    const LabFormulaStep *step = &STEPS[lit_step(s)];
    const float mid = (float)GAME_WIDTH * 0.5f;
    UiFormula big;
    ui_formula_at(ui, vec2(mid, BIG_Y), FONT_ALIGN_CENTER, BIG_WIDTH, BIG_SIZE, KEPLER, step->part, &big);
    if (big.ok) set->shown++;
    ui_panel_begin_at(ui, vec2(mid - POINT_WIDTH * 0.5f, SAY_Y), POINT_WIDTH, NULL);
    ui_paragraph(ui, step->say);
    ui_panel_end(ui);

    ui_panel_begin_at(ui, vec2(mid - POINT_WIDTH * 0.5f, WIDE_Y), POINT_WIDTH, "TOO WIDE: BROKEN AT ITS SIGNS");
    page_formula(ui, ENERGY, set);
    ui_panel_end(ui);

    ui_panel_begin(ui, HUD_BOTTOM_CENTRE, 0.0f, 70.0f, POINT_WIDTH, "POINT AT A SYMBOL");
    UiFormula found;
    /* Lit: the part the LAST tick found under the pointer (a frame's pass has no pointer of its own). */
    ui_formula(ui, GRAVITY, s->set.hover[0] != '\0' ? s->set.hover : NULL, &found);
    for (int i = 0; i < TIP_COUNT; i++) ui_formula_tip(ui, &found, TIPS[i].part, TIPS[i].say);
    if (found.ok) set->shown++;
    if (ui->acting) {   /* the tick's pass: note what the pointer is on, and where the bot should point */
        const char *hover = ui_formula_hover(&found);
        SDL_strlcpy(set->hover, hover != NULL ? hover : "", sizeof set->hover);
        (void)ui_formula_part(&found, "distance", &set->target);
    }
    ui_value(ui, "UNDER THE POINTER", s->set.hover[0] != '\0' ? s->set.hover : "nothing");
    ui_panel_end(ui);
}

static void lab_formula_pieces(Ui *ui, const LabFormula *s, LabFormulaSet *set)
{
    set->shown = set->refused = 0;
    page_panel(ui, HUD_TOP_LEFT, "EQUATIONS", 0, false, set);
    page_panel(ui, HUD_TOP_RIGHT, "MORE EQUATIONS", PAGE_SIDE, true, set);
    middle(ui, s, set);
}

static void lab_formula_update(LabFormula *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabFormulaSet set = s->set;
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_formula_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    s->set = set;
    s->shown = set.shown;
    s->refused = set.refused;
    s->clock += t->dt;
    s->lit_seen |= 1 << lit_step(s);
    if (s->set.hover[0] != '\0') s->hover_ticks++;
    if (s->ui.tip_id != 0u && s->ui.tip_time >= UI_TIP_DELAY) s->tip_ticks++;
}

static void lab_formula_draw(const LabFormula *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    Ui ui = s->ui;
    LabFormulaSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_formula_pieces(&ui, s, &set);
    ui_end(&ui);
}

/* Comes in from the left to the r of the gravity formula and rests there
 * (its tip shows), then leaves, on a loop. */
static void lab_formula_bot(const LabFormula *s, Input *in, Uint64 tick)
{
    const UiRect target = s->set.target;
    const Uint64 at = tick % 300;
    in->mouse_seen = true;
    in->mouse_moved = true;
    if (target.w <= 0.0f) return;
    /* A pointer must move to wake (ui.h): it slides in over half a second. */
    const float come = at < 200 ? SDL_clamp((float)at / 30.0f, 0.0f, 1.0f) : SDL_clamp(1.0f - (float)(at - 200) / 30.0f, 0.0f, 1.0f);
    in->mouse_x = target.x + target.w * 0.5f - 260.0f * (1.0f - come);
    in->mouse_y = target.y + target.h * 0.5f + 140.0f * (1.0f - come);
}

/* Every equation of the page was laid out well and the malformed row
 * refused; the light reached every step; the bot's pointer was on a named
 * part and its tip waited long enough to show. The pieces' own tests are
 * tests/test_formula.c and tests/test_ui_formula.c. */
static void lab_formula_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("formula"), 5, LAB_TEST_TICKS);
    const LabFormula *s = LAB_AS(LabFormula, &run.state);
    CHECK(s->shown == PAGE_ROWS + 3 && s->refused == 1);
    CHECK(s->lit_seen == (1 << STEP_COUNT) - 1);
    CHECK(s->hover_ticks > 60 && s->tip_ticks > 0);
    CHECK(s->set.target.w > 0.0f && s->ui.r == NULL);
    for (int i = 0; i < PAGE_ROWS; i++) CHECK(formula_check(PAGE[i].markup, NULL, NULL));
    CHECK(formula_check(KEPLER, NULL, NULL) && formula_check(GRAVITY, NULL, NULL) && !formula_check(BROKEN, NULL, NULL));
    /* The wide one is more than one line in a middle panel's width. */
    static Formula wide;
    CHECK(formula_layout(&wide, ENERGY, 21.0f, POINT_WIDTH - 32.0f) && wide.lines >= 2);
}

LAB_DEFINE(formula, LabFormula, "FORMULA", "TYPESET MATHS: A PAGE OF EQUATIONS - NAMED PARTS LIT IN TURN - POINT AT A SYMBOL", "ui",
           lab_formula_check);
