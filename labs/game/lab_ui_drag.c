/* =============================================================================
 * game/lab_ui_drag.c: the UI DRAG lab: answering by dragging (ui/ui_drag.h)
 *
 * What it shows: four small exercises, one at a time, each answered by
 * moving CARDS, never by typing:
 *   GAP      a sum with a hole in it (a slot at a box of the lab's own,
 *            ui_drag_slot_at) and four number cards, one right. A wrong card
 *            SHAKES and goes back. A coach card (ui/ui_teach.h) points its
 *            arrow at the hole: a slot is lit by its name like any piece;
 *   ORDER    four steps to put in order (ui_drag_sort): the row makes room
 *            as a card is dragged along it. CHECK looks at the order: the
 *            cards out of place shake;
 *   BETWEEN  a sign dropped between two numbers (ui_drag_slot, a slot placed
 *            in the layout like any piece);
 *   NAMES    three names dragged onto things: two sliders (slots beside
 *            their rows) and the bob of a pendulum, a point of the lab's
 *            world that MOVES (its slot's box is given anew in every pass).
 * A solved exercise rests a moment and the next one opens. The EXERCISE
 * panel chooses one by hand, counts the tries, and takes the glides away
 * (UiDrag.still).
 *
 * Try it: press a card and move it; or tap a card, then tap where it goes;
 * or use the keys alone: up / down to a card, confirm to pick it up, the
 * directions to a slot, confirm to drop, back to put it back.
 *
 * How it keeps its state: what the pieces may change is LabDragSet (the
 * UiDrag, the answer, the order, the exercise), handed as a copy to each
 * pass as lab_ui.c does; the frame's pass throws its copy away. The boxes
 * of the cards and the slots are noted in it for the bot, which points at
 * them.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns,
 * zeroed before start. (A UiDrag holds a pointer to the cards' words only
 * between ui_drag_begin and ui_drag_end.)
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_drag.h"
#include "ui/ui_teach.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"

enum { LAB_DRAG_KINDS = 4, LAB_DRAG_MAX = 4 };
enum { KIND_GAP, KIND_ORDER, KIND_BETWEEN, KIND_NAMES };

/* Ticks a solved exercise rests before the next opens. */
enum { LAB_DRAG_REST = 50 };

/* What the pieces may change, and the boxes noted for the bot. */
typedef struct LabDragSet {
    UiDrag       drag;
    UiDragAnswer answer;
    UiDragEvent  event;               /* what ui_drag_end reported in the last pass */
    int          order[LAB_DRAG_MAX]; /* ORDER: the card at each place */
    int          kind;                /* the exercise shown */
    int          checks;              /* ORDER: times CHECK was pressed */
    int          wrong_checks;        /* ...with the order wrong */
    int          solved_ticks;        /* 0: not solved; else ticks since it was */
    float        angle, length;       /* NAMES: the pendulum's two sliders */
    UiRect       card[LAB_DRAG_MAX];  /* where each card lies (the tick's pass) */
    UiRect       slot[LAB_DRAG_MAX];  /* each slot's box */
    UiRect       check;               /* ORDER's CHECK button */
    bool         coach_off;           /* GAP's coach card was closed */
    bool         checked;             /* CHECK was pressed in this pass */
    bool         lit;                 /* the lit-up slot was found in this pass */
    bool         spare;
} LabDragSet;

typedef struct LabDrag {
    Ui         ui;
    LabDragSet set;
    double     swing;                   /* NAMES: the pendulum's clock, seconds */
    int        act_ticks;               /* ticks since the bot's last move ended and the cards came to rest */
    int        solved[LAB_DRAG_KINDS];  /* times each exercise was solved */
    int        wrong[LAB_DRAG_KINDS];   /* wrong tries in each */
    int        by_keys;                 /* cards picked up with the keys */
    int        lit_found;               /* ticks the coach card's lit slot was found */
} LabDrag;

static void lab_ui_drag_start(LabDrag *s, Uint64 seed);
static void lab_ui_drag_update(LabDrag *s, const LabTick *t);
static void lab_ui_drag_draw(const LabDrag *s, Renderer *r, float alpha, float time);
static void lab_ui_drag_bot(const LabDrag *s, Input *in, Uint64 tick);

static const float TOP = 130.0f;        /* below the labs' header strip */
static const float SIDE = 110.0f;
static const float PIVOT_X = 1180.0f, PIVOT_Y = 250.0f;   /* NAMES: where the pendulum hangs */

/* Each exercise's cards, how many, and the card each slot wants. */
static const char *const CARDS[LAB_DRAG_KINDS][LAB_DRAG_MAX] = {
    { "6", "8", "9", "5" },
    { "2x + 3 = 11", "2x = 11 - 3", "2x = 8", "x = 4" },
    { "<", "=", ">", NULL },
    { "theta", "L", "m", NULL },
};
static const int CARD_COUNT[LAB_DRAG_KINDS] = { 4, 4, 3, 3 };
static const int SLOT_COUNT[LAB_DRAG_KINDS] = { 1, 0, 1, 3 };
static const int KEYS[LAB_DRAG_KINDS][LAB_DRAG_MAX] = { { 1, -1, -1, -1 }, { 0, 1, 2, 3 }, { 2, -1, -1, -1 }, { 0, 1, 2, -1 } };
static const char *const KIND_WORDS[LAB_DRAG_KINDS] = { "GAP", "ORDER", "BETWEEN", "NAMES" };

/* Opens exercise 'kind' afresh: nothing in the air, every slot empty, the
 * steps shuffled. (The glides' switch is the person's: it is kept.) */
static void start_kind(LabDragSet *set, int kind)
{
    const bool still = set->drag.still;
    SDL_zero(set->drag);
    set->drag.still = still;
    ui_drag_answer_init(&set->answer, CARD_COUNT[kind], SLOT_COUNT[kind], KEYS[kind]);
    set->order[0] = 2; set->order[1] = 0; set->order[2] = 3; set->order[3] = 1;
    set->kind = kind;
    set->checks = set->wrong_checks = set->solved_ticks = 0;
    set->event = (UiDragEvent){ UI_DRAG_NONE, -1, -1, -1 };
}

static void lab_ui_drag_start(LabDrag *s, Uint64 seed)
{
    (void)seed;
    UiStyle style = ui_style_clean();
    ui_init(&s->ui, &style);
    s->set.angle = 0.5f;
    s->set.length = 0.6f;
    start_kind(&s->set, KIND_GAP);
}

/* Where the pendulum's bob is in the picture. */
static Vec2 bob_at(const LabDrag *s)
{
    const float reach = 200.0f + 260.0f * s->set.length;
    const float phi = (0.15f + 0.6f * s->set.angle) * SDL_cosf((float)s->swing * 2.2f / SDL_sqrtf(0.4f + s->set.length));
    return vec2(PIVOT_X + reach * SDL_sinf(phi), PIVOT_Y + reach * SDL_cosf(phi));
}

/* ---- The four exercises ------------------------------------------------------------- */

/* GAP: "2 x 2 x 2 =" and a hole. The hole is a box of the lab's own making,
 * in the empty second column of the sum's row. */
static void pieces_gap(Ui *ui, LabDragSet *set)
{
    UiDrag *d = &set->drag;
    ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, 360.0f, "FILL THE GAP");
    ui_gap(ui, 14.0f);
    ui_row(ui, 2);
    ui_value(ui, "", "2 x 2 x 2  =");
    ui_label(ui, "");
    const UiRect cell = ui_last_box(ui);
    const Vec2 size = ui_drag_slot_size(ui, d);
    ui_drag_slot_at(ui, d, "GAP", 0, set->answer.in_slot[0], (UiRect){ cell.x + 6.0f, cell.y + (cell.h - size.y) * 0.5f, size.x, size.y });
    ui_gap(ui, 18.0f);
    ui_row(ui, 4);
    for (int c = 0; c < 4; c++) ui_drag_card(ui, d, c, ui_drag_answer_slot_of(&set->answer, c) < 0);
    ui_panel_end(ui);
}

/* ORDER: the steps one under another, and a button that looks at them. */
static void pieces_order(Ui *ui, LabDragSet *set)
{
    ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, 420.0f, "PUT THE STEPS IN ORDER");
    (void)ui_drag_sort(ui, &set->drag, set->order, 4, false);
    ui_gap(ui, 8.0f);
    set->checked = ui_button(ui, "CHECK");
    set->check = ui_last_box(ui);
    ui_panel_end(ui);
}

/* BETWEEN: a number, a slot, a number; three signs under them. */
static void pieces_between(Ui *ui, LabDragSet *set)
{
    UiDrag *d = &set->drag;
    ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, 360.0f, "WHICH SIGN GOES BETWEEN?");
    ui_row(ui, 3);
    ui_value(ui, "", "3 / 4");
    ui_drag_slot(ui, d, "SIGN", 0, set->answer.in_slot[0]);
    ui_label(ui, "2 / 3");
    ui_gap(ui, 14.0f);
    ui_row(ui, 3);
    for (int c = 0; c < 3; c++) ui_drag_card(ui, d, c, ui_drag_answer_slot_of(&set->answer, c) < 0);
    ui_panel_end(ui);
}

/* NAMES: two sliders with a slot beside each (boxes made from the rows'),
 * the names in a panel at the bottom, and a slot that goes with the bob. */
static void pieces_names(Ui *ui, const LabDrag *s, LabDragSet *set)
{
    UiDrag *d = &set->drag;
    const Vec2 size = ui_drag_slot_size(ui, d);
    static const char *const THINGS[2] = { "ANGLE", "LENGTH" };
    float *const values[2] = { &set->angle, &set->length };
    ui_panel_begin(ui, HUD_TOP_LEFT, SIDE, TOP, 420.0f, "A PENDULUM");
    for (int k = 0; k < 2; k++) {
        ui_gap(ui, 10.0f);
        (void)ui_slider(ui, THINGS[k], values[k], 0.0f, 1.0f, 0.05f);
        const UiRect row = ui_last_box(ui);
        const UiRect at = { row.x + row.w + 40.0f, row.y + (row.h - size.y) * 0.5f, size.x, size.y };
        ui_drag_slot_at(ui, d, k == 0 ? "NAME OF ANGLE" : "NAME OF LENGTH", k, set->answer.in_slot[k], at);
    }
    ui_gap(ui, 10.0f);
    ui_panel_end(ui);
    ui_panel_begin(ui, HUD_BOTTOM_CENTRE, 0.0f, 90.0f, 460.0f, "DRAG EACH NAME ONTO ITS THING");
    ui_row(ui, 3);
    for (int c = 0; c < 3; c++) ui_drag_card(ui, d, c, ui_drag_answer_slot_of(&set->answer, c) < 0);
    ui_panel_end(ui);
    /* A point of the lab's world, given anew in each pass: beside the bob, where it is NOW. */
    const Vec2 bob = bob_at(s);
    ui_drag_slot_at(ui, d, "NAME OF BOB", 2, set->answer.in_slot[2], (UiRect){ bob.x + 46.0f, bob.y - size.y * 0.5f, size.x, size.y });
}

/* The panel that chooses an exercise and counts. */
static void pieces_options(Ui *ui, LabDragSet *set)
{
    char text[32];
    ui_panel_begin(ui, HUD_BOTTOM_RIGHT, SIDE, 90.0f, 460.0f, "EXERCISE");
    int kind = set->kind;
    if (ui_choice(ui, NULL, KIND_WORDS, LAB_DRAG_KINDS, &kind)) start_kind(set, kind);
    snprintf(text, sizeof text, "%d", set->kind == KIND_ORDER ? set->checks : set->answer.tries);
    ui_value(ui, "TRIES", text);
    snprintf(text, sizeof text, "%d", set->kind == KIND_ORDER ? set->wrong_checks : set->answer.wrong);
    ui_value(ui, "WRONG", text);
    (void)ui_toggle(ui, "NO GLIDES", &set->drag.still);
    ui_panel_end(ui);
}

/* GAP's coach card: its arrow points at the hole, a slot lit by its name. */
static void pieces_coach(Ui *ui, LabDragSet *set)
{
    const UiCoach card = { .title = "Answer by dragging", .text = "Press a card and move it into the gap. Or tap the card, then "
                           "tap the gap. Or use the keys: up and down, confirm to pick up, confirm to drop.",
                           .task = "put the right card in the gap.", .step = 1, .steps = 1, .width = 400.0f,
                           .done = ui_drag_answer_right(&set->answer) };
    set->lit = ui_spotlight_box(ui, NULL);
    if (ui_coach(ui, &card) != UI_COACH_NONE) set->coach_off = true;
}

/* What became of the exercise this tick: the answer takes the event; a
 * solved exercise rests, then the next opens. */
static void settle(LabDragSet *set)
{
    bool right = false;
    if (set->kind == KIND_ORDER) {
        right = ui_drag_sort_right(set->order, NULL, 4);
        if (set->checked) {
            set->checks++;
            if (!right) set->wrong_checks++;
            for (int i = 0; i < 4 && !right; i++) {
                if (set->order[i] != i) ui_drag_reject(&set->drag, set->order[i]);
            }
        }
        right = right && set->checks > 0 && (set->checked || set->solved_ticks > 0);
    } else {
        (void)ui_drag_answer_take(&set->answer, &set->drag, set->event, true);
        right = ui_drag_answer_right(&set->answer);
    }
    if (!right) return;
    set->solved_ticks++;
    if (set->solved_ticks > LAB_DRAG_REST) start_kind(set, (set->kind + 1) % LAB_DRAG_KINDS);
}

/* Every piece of the lab, for both passes. */
static void lab_ui_drag_pieces(Ui *ui, const LabDrag *s, LabDragSet *set)
{
    const int kind = set->kind;
    const bool coach = kind == KIND_GAP && !set->coach_off;
    set->checked = set->lit = false;
    if (coach) ui_spotlight(ui, "GAP");
    ui_drag_begin(ui, &set->drag, CARDS[kind], CARD_COUNT[kind]);
    if (set->solved_ticks > 0) ui_drag_lock(&set->drag, true);   /* solved: the cards lie still */
    if (kind == KIND_GAP) pieces_gap(ui, set);
    else if (kind == KIND_ORDER) pieces_order(ui, set);
    else if (kind == KIND_BETWEEN) pieces_between(ui, set);
    else pieces_names(ui, s, set);
    pieces_options(ui, set);
    if (coach) pieces_coach(ui, set);
    set->event = ui_drag_end(ui, &set->drag);   /* after the panels and the coach card: over them all */
    for (int i = 0; i < LAB_DRAG_MAX; i++) {
        set->card[i] = ui_drag_card_box(&set->drag, i);
        set->slot[i] = ui_drag_slot_box(&set->drag, i);
    }
    if (set->kind == kind) settle(set);   /* (not when the choice has just opened another) */
}

static void lab_ui_drag_update(LabDrag *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabDragSet set = s->set;
    const int kind = set.kind;
    ui_begin(&s->ui, NULL, &in, t->dt);
    lab_ui_drag_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    /* Counted for the self-check, by what this tick changed. */
    if (set.event.act == UI_DRAG_PICKED && set.drag.carried) s->by_keys++;
    if (set.kind == kind && (set.answer.wrong > s->set.answer.wrong || set.wrong_checks > s->set.wrong_checks)) s->wrong[kind]++;
    if (set.kind == kind && set.solved_ticks == 1) s->solved[kind]++;
    if (set.lit) s->lit_found++;
    /* The bot's clock: it starts again when a move has ended, and waits for the cards to come to rest. */
    const UiDragAct act = set.event.act;
    const bool ended = act == UI_DRAG_DROPPED || act == UI_DRAG_HOME || act == UI_DRAG_BACK || set.checked || set.kind != kind;
    const bool settling = ui_drag_held(&set.drag) < 0 && ui_drag_busy(&set.drag);
    s->act_ticks = (ended || settling) ? 0 : s->act_ticks + 1;
    if (set.kind != kind) ui_set_focus(&s->ui, NULL);   /* another exercise: the keys start from the top */
    s->set = set;
    s->swing += (double)t->dt;
}

static void lab_ui_drag_draw(const LabDrag *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    if (s->set.kind == KIND_NAMES) {   /* the pendulum: a pivot, a rod, a bob */
        const Vec2 bob = bob_at(s), pivot = vec2(PIVOT_X, PIVOT_Y);
        renderer_rect(r, pivot, 120.0f, 8.0f, (Color){ 0.5f, 0.56f, 0.65f, 1.0f });
        renderer_line(r, pivot, bob, 3.0f, (Color){ 0.7f, 0.78f, 0.88f, 1.0f });
        renderer_rect(r, bob, 54.0f, 54.0f, (Color){ 1.0f, 0.8f, 0.4f, 1.0f });
    }
    Ui ui = s->ui;
    LabDragSet set = s->set;
    ui_begin(&ui, r, NULL, 0.0f);
    lab_ui_drag_pieces(&ui, s, &set);
    ui_end(&ui);
}

/* ---- The bot ------------------------------------------------------------------------ */

static Vec2 box_mid(UiRect b)
{
    return vec2(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
}

/* A drag by the clock 't': the pointer comes to 'from', presses at tick 10,
 * moves to 'to' over ticks 14 to 32, and lets go at 38. Both places are
 * given anew each tick (a slot that moves is followed). */
static void bot_drag(Input *in, int t, Vec2 from, Vec2 to)
{
    const float come = SDL_clamp((float)t / 8.0f, 0.0f, 1.0f), go = SDL_clamp((float)(t - 14) / 18.0f, 0.0f, 1.0f);
    in->mouse_seen = in->mouse_moved = true;
    in->mouse_x = t < 14 ? from.x - 120.0f * (1.0f - come) : from.x + (to.x - from.x) * go;
    in->mouse_y = t < 14 ? from.y : from.y + (to.y - from.y) * go;
    in->mouse_down[INPUT_MOUSE_LEFT] = t >= 10 && t < 38;
}

/* A click on 'at' at tick 16 of the clock. */
static void bot_click(Input *in, int t, Vec2 at)
{
    const float come = SDL_clamp((float)t / 10.0f, 0.0f, 1.0f);
    in->mouse_seen = in->mouse_moved = true;
    in->mouse_x = at.x - 120.0f * (1.0f - come);
    in->mouse_y = at.y;
    in->mouse_down[INPUT_MOUSE_LEFT] = t >= 16 && t < 19;
}

/* GAP and NAMES, with the pointer: a wrong card first, then each slot its own. */
static void bot_slots(const LabDrag *s, Input *in)
{
    const LabDragSet *set = &s->set;
    const UiDragAnswer *a = &set->answer;
    int card = -1, slot = -1;
    if (a->tries == 0) {   /* the wrong try: the first card that slot 0 does not want */
        card = a->key[0] == 0 ? 1 : 0;
        slot = 0;
    } else {
        for (int k = a->slots - 1; k >= 0; k--) {
            if (a->in_slot[k] != a->key[k]) slot = k;
        }
        if (slot >= 0) card = a->key[slot];
    }
    if (card < 0 || set->card[card].w <= 0.0f || set->slot[slot].w <= 0.0f) return;
    bot_drag(in, s->act_ticks, box_mid(set->card[card]), box_mid(set->slot[slot]));
}

/* ORDER, with the pointer: CHECK while it is wrong (once), then each step
 * dragged to its place, then CHECK. A place's box is the box of the card
 * that lies there. */
static void bot_order(const LabDrag *s, Input *in)
{
    const LabDragSet *set = &s->set;
    int step = ui_drag_held(&set->drag);   /* the step in the hand goes on to its place */
    for (int i = 3; i >= 0 && step < 0; i--) {
        if (set->order[i] != i) step = i;
    }
    if (set->checks == 0 || step < 0) {
        if (set->check.w > 0.0f) bot_click(in, s->act_ticks, box_mid(set->check));
        return;
    }
    const UiRect from = set->card[step], to = set->card[set->order[step]];
    if (from.w > 0.0f && to.w > 0.0f) bot_drag(in, s->act_ticks, box_mid(from), box_mid(to));
}

/* BETWEEN, with the keys alone: down until the focus is on the card wanted
 * ("<" first, the wrong one; then ">"), confirm to pick it up, and confirm
 * again once it hovers at the slot. */
static void bot_between(const LabDrag *s, Input *in)
{
    const LabDragSet *set = &s->set;
    const int t = s->act_ticks, want = set->answer.tries == 0 ? 0 : 2;
    if (ui_drag_held(&set->drag) >= 0) {
        if (ui_drag_over(&set->drag) == 0 && t % 16 == 10) in->down[ACTION_CONFIRM] = true;
        return;
    }
    if (s->ui.focus != ui_id(&s->ui, CARDS[KIND_BETWEEN][want])) {
        if (t % 8 == 4) in->menu_y = 1.0f;
    } else if (t % 16 == 10) {
        in->down[ACTION_CONFIRM] = true;
    }
}

static void lab_ui_drag_bot(const LabDrag *s, Input *in, Uint64 tick)
{
    (void)tick;
    if (s->set.solved_ticks > 0) return;   /* solved: it waits for the next */
    switch (s->set.kind) {
    case KIND_ORDER:   bot_order(s, in); break;
    case KIND_BETWEEN: bot_between(s, in); break;
    default:           bot_slots(s, in); break;
    }
}

/* The bot solved every exercise, each after a wrong try (a wrong card, or a
 * CHECK of a wrong order); one card was picked up with the keys; the coach
 * card's lit slot was found; a frame draws the lab; and the state holds no
 * pointer between passes. The pieces' own tests are tests/test_ui_drag.c. */
static void lab_ui_drag_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("ui_drag"), 5, LAB_TEST_TICKS * 3);
    const LabDrag *s = LAB_AS(LabDrag, &run.state);
    for (int k = 0; k < LAB_DRAG_KINDS; k++) {
        CHECK(s->solved[k] >= 1);
        CHECK(s->wrong[k] >= 1);
    }
    CHECK(s->by_keys >= 2);
    CHECK(s->lit_found > 30);
    CHECK(draw_lab(lab_find("ui_drag"), &run.state).vertices > 0u);
    CHECK(s->ui.r == NULL && s->set.drag.texts == NULL);
}

LAB_DEFINE(ui_drag, LabDrag, "UI DRAG", "CARDS DRAGGED INTO GAPS, INTO ORDER AND ONTO THINGS", "ui", lab_ui_drag_check);
