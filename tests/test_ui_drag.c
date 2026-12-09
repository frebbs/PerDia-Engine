/* =============================================================================
 * tests/test_ui_drag.c: the dragging pieces (ui/ui_drag.h), with no window
 * and no GPU
 *
 * Interaction from UiInput values made by hand, one a tick, as
 * tests/test_ui_teach.c does. What is checked:
 *   - THE LOGIC (pure): which slot a card let go falls into (inside,
 *     within reach, out of reach, the nearer of two, an empty box); the
 *     place of a row a point belongs at, across and down; an order with a
 *     card moved forwards and backwards; the answer helper (a right drop, a
 *     wrong one rejected with 'strict' and kept without, two cards changing
 *     places, a card sent home, the sweep, the tries);
 *   - THE POINTER: a press takes a card (it is held, the Ui wants the
 *     pointer), the slot under it is the one it would fall into, letting go
 *     there reports the drop, and the card comes to rest in the slot; let
 *     go over nothing it glides home; a card in a slot is picked out again;
 *   - A WRONG ANSWER: rejected, the card shakes (in the air, swinging; still
 *     with REDUCE FLASHING) and is home again afterwards, the slot empty;
 *   - THE KEYS ALONE: the focus walks the cards, confirm carries one, left /
 *     right walk the slots, confirm drops; back puts a carried card back;
 *     the card's home place takes it out of its slot;
 *   - A TAP: pressed and let go in place, a card is carried and a click on a
 *     slot drops it;
 *   - A SORTABLE ROW: the order changes while a card is dragged along it,
 *     and with the keys while it is carried; ui_drag_sort_right;
 *   - A SLOT AT A BOX the caller gives, outside any panel;
 *   - NOT LIVE: a locked exercise and a Ui that is a readout pick nothing up;
 *   - THE FRAME'S PASS draws, reports nothing and writes nothing that lasts;
 *     UiDrag.still takes the glide away;
 *   - THE SPOTLIGHT finds a card by its words and a slot by its name;
 *   - A FACE OF THE CALLER'S: where to draw it, at rest and in the air.
 *
 * The names start with uid_ (UID_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_drag.h"
#include "ui/ui_teach.h"

static Renderer g_uid_r;
static Vertex   g_uid_batch[RENDERER_MAX_VERTICES];

static const float UID_DT = 1.0f / 60.0f;
static const char *const UID_CARDS[4] = { "6", "8", "9", "5" };
static const int UID_KEY[3] = { 1, 2, 3 };   /* GAP wants the "8", OTHER the "9", FREE the "5" */
static const UiRect UID_FREE = { 1200.0f, 600.0f, 170.0f, 90.0f };

/* One exercise: four cards in a row, two slots under them, and (if asked
 * for) a third at a box of the caller's outside the panel. */
typedef struct UidState {
    UiDrag        drag;
    UiDragAnswer  answer;
    UiDragEvent   event;       /* the last thing that happened */
    UiDragVerdict verdict;     /* the last verdict on a drop */
    int           seen[5];     /* how often each UiDragAct was reported */
    int           order[4];    /* the sortable row's */
    int           sorted;      /* ticks ui_drag_sort said the order changed */
    bool          strict, free_slot, locked, face, sort, across;
    const char   *lit;         /* ui_spotlight's name, or NULL */
    UiRect        lit_box, face_box[4];
    bool          lit_found, face_now[4], face_late[4];
} UidState;

static UiDragEvent uid_sort_hud(Ui *ui, UiDrag *d, UidState *s)
{
    static const char *const STEPS[4] = { "A", "B", "C", "D" };
    ui_drag_begin(ui, d, STEPS, 4);
    ui_panel_begin_at(ui, vec2(100.0f, 100.0f), 640.0f, "ORDER");
    if (ui_drag_sort(ui, d, s->order, 4, s->across)) s->sorted++;
    ui_panel_end(ui);
    return ui_drag_end(ui, d);
}

static UiDragEvent uid_hud(Ui *ui, UiDrag *d, UidState *s)
{
    if (s->sort) return uid_sort_hud(ui, d, s);
    ui_spotlight(ui, s->lit);
    ui_drag_begin(ui, d, UID_CARDS, 4);
    if (s->face) ui_drag_set_face(ui, d, 60.0f, 30.0f);
    if (s->locked) ui_drag_lock(d, true);
    ui_panel_begin_at(ui, vec2(100.0f, 100.0f), 640.0f, "EXERCISE");
    ui_row(ui, 4);
    for (int c = 0; c < 4; c++) {
        ui_drag_card(ui, d, c, ui_drag_answer_slot_of(&s->answer, c) < 0);
        if (ui_drag_answer_slot_of(&s->answer, c) < 0) s->face_now[c] = ui_drag_card_face(ui, d, c, &s->face_box[c]);
    }
    ui_row(ui, 2);
    ui_drag_slot(ui, d, "GAP", 0, s->answer.in_slot[0]);
    ui_drag_slot(ui, d, "OTHER", 1, s->answer.in_slot[1]);
    ui_panel_end(ui);
    if (s->free_slot) ui_drag_slot_at(ui, d, "FREE", 2, s->answer.in_slot[2], UID_FREE);
    s->lit_found = ui_spotlight_box(ui, &s->lit_box);
    const UiDragEvent e = ui_drag_end(ui, d);
    for (int c = 0; c < 4; c++) {
        UiRect box;
        s->face_late[c] = ui_drag_card_face(ui, d, c, &box);
        if (s->face_late[c]) s->face_box[c] = box;
    }
    return e;
}

static void uid_start(Ui *ui, UidState *s)
{
    ui_init(ui, NULL);
    SDL_zerop(s);
    ui_drag_answer_init(&s->answer, 4, 3, UID_KEY);
    s->strict = true;
    s->order[0] = 2; s->order[1] = 0; s->order[2] = 3; s->order[3] = 1;
    s->event = (UiDragEvent){ UI_DRAG_NONE, -1, -1, -1 };
}

static void uid_tick(Ui *ui, UidState *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, UID_DT);
    const UiDragEvent e = uid_hud(ui, &s->drag, s);
    ui_end(ui);
    const UiDragVerdict v = ui_drag_answer_take(&s->answer, &s->drag, e, s->strict);
    if (e.act != UI_DRAG_NONE) {
        s->event = e;
        s->seen[e.act]++;
    }
    if (v != UI_DRAG_NOTHING) s->verdict = v;
}

static void uid_idle(Ui *ui, UidState *s, int ticks)
{
    UiInput none;
    SDL_zero(none);
    for (int i = 0; i < ticks; i++) uid_tick(ui, s, &none);
}

static UiInput uid_pointer(Vec2 at, bool held)
{
    UiInput in;
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = at.x;
    in.pointer_y = at.y;
    in.held = held;
    return in;
}

static Vec2 uid_mid(UiRect r)
{
    return vec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
}

/* The pointer comes to 'from', presses, and moves to 'to' with the button
 * down: ten ticks on the way, two more held there (so "the slot it would
 * fall into" is known). The button is still down afterwards. */
static void uid_carry(Ui *ui, UidState *s, Vec2 from, Vec2 to)
{
    UiInput in = uid_pointer(vec2(from.x - 150.0f, from.y), false);
    uid_tick(ui, s, &in);
    in = uid_pointer(from, false);
    uid_tick(ui, s, &in);
    for (int i = 0; i <= 10; i++) {
        const float t = (float)i / 10.0f;
        in = uid_pointer(vec2(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t), true);
        uid_tick(ui, s, &in);
    }
    uid_tick(ui, s, &in);
    uid_tick(ui, s, &in);
}

/* ...and lets go there. */
static void uid_drag(Ui *ui, UidState *s, Vec2 from, Vec2 to)
{
    uid_carry(ui, s, from, to);
    const UiInput in = uid_pointer(to, false);
    uid_tick(ui, s, &in);
}

/* One tick with a key: a direction, confirm or back; then one with nothing
 * held, so the next press is a new one. */
static void uid_key(Ui *ui, UidState *s, int nav_x, int nav_y, bool confirm, bool back)
{
    UiInput in;
    SDL_zero(in);
    in.nav_x = nav_x;
    in.nav_y = nav_y;
    in.confirm = confirm;
    in.back = back;
    uid_tick(ui, s, &in);
    uid_idle(ui, s, 1);
}

/* True when card 'c' has come to rest with its middle on the middle of 'box'. */
static bool uid_lies_in(const UidState *s, int c, UiRect box)
{
    const Vec2 a = uid_mid(ui_drag_card_box(&s->drag, c)), b = uid_mid(box);
    return SDL_fabsf(a.x - b.x) < 0.01f && SDL_fabsf(a.y - b.y) < 0.01f && SDL_fabsf(s->drag.x[c] - b.x) < 0.01f &&
           SDL_fabsf(s->drag.y[c] - b.y) < 0.01f;
}

static void test_pick_slot(void)
{
    const UiRect slots[4] = { { 100.0f, 100.0f, 80.0f, 40.0f }, { 0.0f, 0.0f, 0.0f, 0.0f }, { 200.0f, 100.0f, 80.0f, 40.0f },
                              { 600.0f, 600.0f, 80.0f, 40.0f } };
    const UiRect card = { 0.0f, 0.0f, 60.0f, 30.0f };
    UiRect at = card;
    at.x = 140.0f - 30.0f; at.y = 120.0f - 15.0f;                       /* its middle on slot 0's */
    CHECK(ui_drag_pick_slot(slots, 4, at, 0.0f) == 0);
    at.x = 90.0f - 30.0f;                                              /* its middle 10 left of slot 0 */
    CHECK(ui_drag_pick_slot(slots, 4, at, 0.0f) == -1);
    CHECK(ui_drag_pick_slot(slots, 4, at, 12.0f) == 0);
    at.x = 193.0f - 30.0f;                                             /* between 0 and 2, nearer 2's middle */
    CHECK(ui_drag_pick_slot(slots, 4, at, 20.0f) == 2);
    at.x = 187.0f - 30.0f;                                             /* nearer 0's */
    CHECK(ui_drag_pick_slot(slots, 4, at, 20.0f) == 0);
    at.x = 10.0f; at.y = 10.0f;                                        /* on the empty box: no slot there */
    CHECK(ui_drag_pick_slot(slots, 4, at, 5.0f) == -1);
    at.x = 640.0f - 30.0f; at.y = 620.0f - 15.0f;
    CHECK(ui_drag_pick_slot(slots, 4, at, 0.0f) == 3);
    CHECK(ui_drag_pick_slot(slots, 0, at, 0.0f) == -1);
}

static void test_sort_logic(void)
{
    const UiRect row[4] = { { 0.0f, 0.0f, 100.0f, 40.0f }, { 110.0f, 0.0f, 100.0f, 40.0f }, { 220.0f, 0.0f, 100.0f, 40.0f },
                            { 330.0f, 0.0f, 100.0f, 40.0f } };
    const UiRect column[3] = { { 0.0f, 0.0f, 100.0f, 40.0f }, { 0.0f, 50.0f, 100.0f, 40.0f }, { 0.0f, 100.0f, 100.0f, 40.0f } };
    CHECK(ui_drag_sort_index(row, 4, vec2(40.0f, 900.0f), true) == 0);     /* y does not matter across */
    CHECK(ui_drag_sort_index(row, 4, vec2(104.0f, 0.0f), true) == 0);      /* just short of half way to place 1 */
    CHECK(ui_drag_sort_index(row, 4, vec2(106.0f, 0.0f), true) == 1);
    CHECK(ui_drag_sort_index(row, 4, vec2(-500.0f, 0.0f), true) == 0);
    CHECK(ui_drag_sort_index(row, 4, vec2(5000.0f, 0.0f), true) == 3);
    CHECK(ui_drag_sort_index(column, 3, vec2(900.0f, 72.0f), false) == 1);
    CHECK(ui_drag_sort_index(column, 3, vec2(0.0f, 130.0f), false) == 2);
    CHECK(ui_drag_sort_index(column, 0, vec2(0.0f, 0.0f), false) == 0);
    int order[5] = { 0, 1, 2, 3, 4 };
    ui_drag_sort_move(order, 5, 1, 3);                                     /* forwards: the two between step back */
    CHECK(order[0] == 0 && order[1] == 2 && order[2] == 3 && order[3] == 1 && order[4] == 4);
    ui_drag_sort_move(order, 5, 4, 0);                                     /* backwards: the others step on */
    CHECK(order[0] == 4 && order[1] == 0 && order[2] == 2 && order[3] == 3 && order[4] == 1);
    ui_drag_sort_move(order, 5, 2, 2);
    ui_drag_sort_move(order, 5, -1, 2);
    ui_drag_sort_move(order, 5, 2, 5);                                     /* out of range: untouched */
    CHECK(order[0] == 4 && order[1] == 0 && order[2] == 2 && order[3] == 3 && order[4] == 1);
    const int key[5] = { 4, 0, 2, 3, 1 };
    CHECK(ui_drag_sort_right(order, key, 5) && !ui_drag_sort_right(order, NULL, 5));
    const int straight[3] = { 0, 1, 2 };
    CHECK(ui_drag_sort_right(straight, NULL, 3));
}

static void test_answer(void)
{
    UiDrag d;
    UiDragAnswer a;
    SDL_zero(d);
    ui_drag_answer_init(&a, 4, 3, UID_KEY);
    CHECK(a.in_slot[0] == -1 && a.in_slot[2] == -1 && a.key[0] == 1 && a.key[2] == 3 && a.key[3] == -1);
    CHECK(!ui_drag_answer_right(&a) && ui_drag_answer_slot_of(&a, 1) == -1);
    /* A wrong card, strict: rejected, nothing kept, counted. */
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 0, 0, -1 }, true) == UI_DRAG_WRONG);
    CHECK(a.in_slot[0] == -1 && a.tries == 1 && a.wrong == 1 && d.shake == 1u && d.shake_time > 0.0f);
    /* The right one. */
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 1, 0, -1 }, true) == UI_DRAG_RIGHT);
    CHECK(a.in_slot[0] == 1 && a.tries == 2 && a.wrong == 1 && ui_drag_answer_slot_of(&a, 1) == 0);
    /* Not strict: a wrong card is kept, and counted as wrong. */
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 3, 1, -1 }, false) == UI_DRAG_WRONG);
    CHECK(a.in_slot[1] == 3 && a.wrong == 2);
    /* Card 1 (in slot 0) onto slot 1, where card 3 lies: they change places. */
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 1, 1, 0 }, false) == UI_DRAG_WRONG);
    CHECK(a.in_slot[0] == 3 && a.in_slot[1] == 1);
    /* Card 2 from home onto slot 0: card 3 lies in no slot now. */
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 2, 0, -1 }, false) == UI_DRAG_WRONG);
    CHECK(a.in_slot[0] == 2 && ui_drag_answer_slot_of(&a, 3) == -1);
    /* Events that are no drop change nothing but a card sent home. */
    const int tries = a.tries;
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_PICKED, 2, -1, 0 }, true) == UI_DRAG_NOTHING);
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_BACK, 2, -1, 0 }, true) == UI_DRAG_NOTHING);
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_NONE, -1, -1, -1 }, true) == UI_DRAG_NOTHING);
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_DROPPED, 9, 0, -1 }, true) == UI_DRAG_NOTHING);
    CHECK(a.in_slot[0] == 2 && a.in_slot[1] == 1 && a.tries == tries);
    CHECK(ui_drag_answer_take(&a, &d, (UiDragEvent){ UI_DRAG_HOME, 2, -1, 0 }, true) == UI_DRAG_NOTHING);
    CHECK(a.in_slot[0] == -1 && a.tries == tries);
    /* The sweep: slot 1 holds card 1 (it wants 2), slot 2 holds its own. */
    a.in_slot[2] = 3;
    d.shake = 0u;
    CHECK(ui_drag_answer_sweep(&a, &d) == 1 && a.in_slot[1] == -1 && a.in_slot[2] == 3 && d.shake == 2u);
    a.in_slot[0] = 1; a.in_slot[1] = 2;
    CHECK(ui_drag_answer_right(&a) && ui_drag_answer_sweep(&a, &d) == 0);
}

static void test_pointer(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    uid_idle(&ui, &s, 2);
    const UiRect card = ui_drag_card_box(&s.drag, 1), gap = ui_drag_slot_box(&s.drag, 0), other = ui_drag_slot_box(&s.drag, 1);
    REQUIRE(card.w > 0.0f && gap.w > 0.0f && other.w > 0.0f && gap.x + gap.w <= other.x);
    CHECK(ui_drag_held(&s.drag) == -1 && !ui_drag_busy(&s.drag));
    uid_carry(&ui, &s, uid_mid(card), uid_mid(gap));
    CHECK(ui_drag_held(&s.drag) == 1 && ui_drag_over(&s.drag) == 0 && ui_drag_busy(&s.drag));
    CHECK(s.seen[UI_DRAG_PICKED] == 1 && s.event.card == 1 && s.event.from == -1);
    CHECK(ui_wants_pointer(&ui));
    CHECK(SDL_fabsf(s.drag.x[1] - uid_mid(gap).x) < 0.01f);   /* taken by its middle: its middle is under the pointer */
    UiInput in = uid_pointer(uid_mid(gap), false);
    uid_tick(&ui, &s, &in);
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 1 && s.event.slot == 0 && s.event.from == -1);
    CHECK(s.verdict == UI_DRAG_RIGHT && s.answer.in_slot[0] == 1 && s.answer.tries == 1 && s.answer.wrong == 0);
    CHECK(ui_drag_held(&s.drag) == -1);
    uid_idle(&ui, &s, 40);
    CHECK(!ui_drag_busy(&s.drag) && uid_lies_in(&s, 1, gap));
    /* Let go over nothing, a card from home glides home and nothing changes. */
    const UiRect six = ui_drag_card_box(&s.drag, 0);
    uid_drag(&ui, &s, uid_mid(six), vec2(1500.0f, 800.0f));
    CHECK(s.event.act == UI_DRAG_HOME && s.event.card == 0 && s.event.from == -1 && ui_drag_busy(&s.drag));
    uid_idle(&ui, &s, 60);
    CHECK(!ui_drag_busy(&s.drag) && uid_lies_in(&s, 0, six) && s.answer.in_slot[0] == 1);
    /* Out of its slot onto the other: moved. Then out over nothing: home, its slot empty. */
    uid_drag(&ui, &s, uid_mid(gap), uid_mid(other));
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 1 && s.event.slot == 1 && s.event.from == 0);
    CHECK(s.verdict == UI_DRAG_WRONG && s.answer.in_slot[0] == 1);   /* strict: refused, it stays in GAP */
    uid_idle(&ui, &s, 80);
    CHECK(uid_lies_in(&s, 1, gap));
    uid_drag(&ui, &s, uid_mid(gap), vec2(1500.0f, 800.0f));
    CHECK(s.event.act == UI_DRAG_HOME && s.event.card == 1 && s.event.from == 0 && s.answer.in_slot[0] == -1);
    uid_idle(&ui, &s, 60);
    CHECK(uid_lies_in(&s, 1, card));
    /* Back onto the slot it came out of: put back, no try. */
    uid_drag(&ui, &s, uid_mid(card), uid_mid(gap));
    const int tries = s.answer.tries;
    uid_idle(&ui, &s, 40);
    uid_drag(&ui, &s, uid_mid(gap), vec2(uid_mid(gap).x + 14.0f, uid_mid(gap).y + 9.0f));
    CHECK(s.event.act == UI_DRAG_BACK && s.answer.tries == tries && s.answer.in_slot[0] == 1);
}

static void test_wrong(void)
{
    for (int reduced = 0; reduced < 2; reduced++) {
        Ui ui;
        UidState s;
        uid_start(&ui, &s);
        ui_set_access(&ui, false, reduced == 1);
        s.face = true;   /* so ui_drag_card_face says where the card is drawn in the air */
        uid_idle(&ui, &s, 2);
        const UiRect six = ui_drag_card_box(&s.drag, 0), gap = ui_drag_slot_box(&s.drag, 0);
        uid_drag(&ui, &s, uid_mid(six), vec2(uid_mid(gap).x + 11.0f, uid_mid(gap).y - 6.0f));
        CHECK(s.verdict == UI_DRAG_WRONG && s.answer.in_slot[0] == -1 && s.answer.tries == 1 && s.answer.wrong == 1);
        CHECK(s.drag.shake == 1u && ui_drag_busy(&s.drag));
        CHECK(SDL_fabsf(s.drag.x[0] - uid_mid(gap).x) < 0.01f);   /* it shakes squarely on the slot */
        float least = 1.0e9f, most = -1.0e9f;
        for (int i = 0; i < 12; i++) {
            uid_idle(&ui, &s, 1);
            CHECK(s.face_late[0] && !s.face_now[0]);              /* in the air: drawn by ui_drag_end */
            const float mid = s.face_box[0].x + s.face_box[0].w * 0.5f;
            least = SDL_min(least, mid);
            most = SDL_max(most, mid);
        }
        if (reduced == 1) CHECK(most - least < 0.001f);           /* REDUCE FLASHING: it stands still */
        else CHECK(most - least > 4.0f);                          /* else it swings */
        uid_idle(&ui, &s, (int)(UI_DRAG_SHAKE * 60.0f) + 60);
        CHECK(s.drag.shake == 0u && !ui_drag_busy(&s.drag) && uid_lies_in(&s, 0, six));
        CHECK(s.face_now[0] && !s.face_late[0]);                  /* at rest: drawn by its own piece */
        CHECK(SDL_fabsf(s.face_box[0].x + s.face_box[0].w * 0.5f - uid_mid(six).x) < 0.01f);
    }
}

static void test_keys(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    uid_idle(&ui, &s, 2);
    const UiRect card = ui_drag_card_box(&s.drag, 1), gap = ui_drag_slot_box(&s.drag, 0), other = ui_drag_slot_box(&s.drag, 1);
    uid_key(&ui, &s, 0, 1, false, false);
    CHECK(ui.focus == ui_id(&ui, "6"));
    uid_key(&ui, &s, 0, 1, false, false);
    CHECK(ui.focus == ui_id(&ui, "8"));
    uid_key(&ui, &s, 0, 0, true, false);                 /* confirm: carried, the focus on the first free slot */
    CHECK(ui_drag_held(&s.drag) == 1 && s.drag.carried && s.event.act == UI_DRAG_PICKED);
    CHECK(ui.focus == ui_id(&ui, "GAP") && ui_drag_over(&s.drag) == 0);
    uid_key(&ui, &s, 1, 0, false, false);                /* right: the next slot */
    CHECK(ui.focus == ui_id(&ui, "OTHER") && ui_drag_over(&s.drag) == 1 && ui_drag_held(&s.drag) == 1);
    uid_idle(&ui, &s, 40);
    CHECK(SDL_fabsf(s.drag.x[1] - uid_mid(other).x) < 12.0f && s.drag.y[1] < uid_mid(other).y);   /* it hovers at that slot */
    uid_key(&ui, &s, 1, 0, false, false);                /* right again: round to the first */
    CHECK(ui.focus == ui_id(&ui, "GAP"));
    uid_key(&ui, &s, -1, 0, false, false);
    CHECK(ui.focus == ui_id(&ui, "OTHER"));
    uid_key(&ui, &s, 0, -1, false, false);               /* up: the slot before, as the focus always walks */
    CHECK(ui.focus == ui_id(&ui, "GAP") && ui_drag_over(&s.drag) == 0);
    uid_key(&ui, &s, 0, 0, true, false);                 /* confirm: dropped */
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 1 && s.event.slot == 0 && s.verdict == UI_DRAG_RIGHT);
    CHECK(s.answer.in_slot[0] == 1 && ui_drag_held(&s.drag) == -1 && ui.focus == ui_id(&ui, "8"));
    uid_idle(&ui, &s, 40);
    CHECK(uid_lies_in(&s, 1, gap) && ui.focus == ui_id(&ui, "8"));
    /* Out again with confirm; back puts it back. */
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(ui_drag_held(&s.drag) == 1 && s.event.act == UI_DRAG_PICKED && s.event.from == 0);
    CHECK(ui.focus == ui_id(&ui, "OTHER"));              /* GAP is full: the first free one */
    uid_key(&ui, &s, 0, 0, false, true);
    CHECK(s.event.act == UI_DRAG_BACK && ui_drag_held(&s.drag) == -1 && s.answer.in_slot[0] == 1);
    CHECK(ui.focus == ui_id(&ui, "8"));
    /* Out again, and up to its empty home place: set down there, its slot is empty. */
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(ui_drag_held(&s.drag) == 1);
    int ups = 0;
    while (s.drag.over != UI_DRAG_SLOTS + 1 && ups < 8) {
        uid_key(&ui, &s, 0, -1, false, false);
        ups++;
    }
    CHECK(s.drag.over == UI_DRAG_SLOTS + 1 && ui_drag_over(&s.drag) == -1);
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(s.event.act == UI_DRAG_HOME && s.event.card == 1 && s.event.from == 0 && s.answer.in_slot[0] == -1);
    uid_idle(&ui, &s, 60);
    CHECK(uid_lies_in(&s, 1, card) && s.answer.tries == 1);
}

static void test_tap(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    s.free_slot = true;
    uid_idle(&ui, &s, 2);
    const UiRect five = ui_drag_card_box(&s.drag, 3);
    CHECK(ui_drag_slot_box(&s.drag, 2).x == UID_FREE.x && ui_drag_slot_box(&s.drag, 2).w == UID_FREE.w);
    /* Pressed and let go in place: carried, no button held. */
    UiInput in = uid_pointer(vec2(uid_mid(five).x - 150.0f, uid_mid(five).y), false);
    uid_tick(&ui, &s, &in);
    in = uid_pointer(uid_mid(five), true);
    uid_tick(&ui, &s, &in);
    uid_tick(&ui, &s, &in);
    CHECK(ui_drag_held(&s.drag) == 3 && !s.drag.carried);
    in.held = false;
    uid_tick(&ui, &s, &in);
    CHECK(ui_drag_held(&s.drag) == 3 && s.drag.carried && s.seen[UI_DRAG_PICKED] == 1);
    /* The pointer moves to the slot outside the panel (nothing held): it would fall in there. */
    in = uid_pointer(uid_mid(UID_FREE), false);
    uid_tick(&ui, &s, &in);
    uid_tick(&ui, &s, &in);
    CHECK(ui_drag_over(&s.drag) == 2 && ui_drag_held(&s.drag) == 3 && ui_wants_pointer(&ui));
    in.held = true;
    uid_tick(&ui, &s, &in);
    in.held = false;
    uid_tick(&ui, &s, &in);
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 3 && s.event.slot == 2 && s.verdict == UI_DRAG_RIGHT);
    uid_idle(&ui, &s, 60);
    CHECK(uid_lies_in(&s, 3, UID_FREE) && s.answer.in_slot[2] == 3);
    /* A tap on the carried card's own place puts it back. */
    const UiRect six = ui_drag_card_box(&s.drag, 0);
    for (int tap = 0; tap < 2; tap++) {
        in = uid_pointer(vec2(uid_mid(six).x + 30.0f, uid_mid(six).y), false);
        uid_tick(&ui, &s, &in);
        in = uid_pointer(uid_mid(six), true);
        uid_tick(&ui, &s, &in);
        in.held = false;
        uid_tick(&ui, &s, &in);
        if (tap == 0) CHECK(ui_drag_held(&s.drag) == 0 && s.drag.carried);
    }
    CHECK(ui_drag_held(&s.drag) == -1 && s.event.act == UI_DRAG_BACK && s.event.card == 0);
}

static void test_sort(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    s.sort = true;   /* C A D B, one under another */
    uid_idle(&ui, &s, 2);
    const UiRect first = ui_drag_card_box(&s.drag, 2), last = ui_drag_card_box(&s.drag, 1);
    REQUIRE(first.w > 0.0f && last.y > first.y);
    /* C held and brought down to the last place: the order changes while it is held. */
    uid_carry(&ui, &s, uid_mid(first), uid_mid(last));
    CHECK(ui_drag_held(&s.drag) == 2 && s.sorted >= 1);
    CHECK(s.order[0] == 0 && s.order[1] == 3 && s.order[2] == 1 && s.order[3] == 2);
    UiInput in = uid_pointer(uid_mid(last), false);
    uid_tick(&ui, &s, &in);
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 2 && s.event.slot == 3 && ui_drag_held(&s.drag) == -1);
    uid_idle(&ui, &s, 60);
    CHECK(!ui_drag_busy(&s.drag) && uid_lies_in(&s, 2, last) && uid_lies_in(&s, 0, first));
    CHECK(!ui_drag_sort_right(s.order, NULL, 4));
    /* The keys: the focus to D (the second place), carried, moved up one and set down. */
    uid_key(&ui, &s, 0, 1, false, false);
    uid_key(&ui, &s, 0, 1, false, false);
    CHECK(ui.focus == ui_id(&ui, "D"));
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(ui_drag_held(&s.drag) == 3 && s.drag.carried);
    const int before = s.sorted;
    uid_key(&ui, &s, 0, -1, false, false);
    CHECK(s.order[0] == 3 && s.order[1] == 0 && s.sorted == before + 1 && ui.focus == ui_id(&ui, "D"));
    uid_key(&ui, &s, 0, -1, false, false);               /* at the end already: it stays, and so does the focus */
    CHECK(s.order[0] == 3 && s.sorted == before + 1 && ui.focus == ui_id(&ui, "D"));
    uid_key(&ui, &s, 0, 1, false, false);
    uid_key(&ui, &s, 0, 1, false, false);
    uid_key(&ui, &s, 0, 1, false, false);                /* down three: the last place */
    CHECK(s.order[0] == 0 && s.order[1] == 1 && s.order[2] == 2 && s.order[3] == 3);
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(s.event.act == UI_DRAG_DROPPED && s.event.card == 3 && s.event.slot == 3 && ui_drag_held(&s.drag) == -1);
    CHECK(ui_drag_sort_right(s.order, NULL, 4));
    /* Side by side: left / right move a carried card. */
    s.across = true;
    uid_idle(&ui, &s, 60);
    CHECK(ui_drag_card_box(&s.drag, 1).x > ui_drag_card_box(&s.drag, 0).x && ui_drag_card_box(&s.drag, 1).y == ui_drag_card_box(&s.drag, 0).y);
    uid_key(&ui, &s, 0, 0, true, false);                 /* D, still in focus */
    uid_key(&ui, &s, -1, 0, false, false);
    CHECK(s.order[2] == 3 && s.order[3] == 2);
    uid_key(&ui, &s, 0, 0, false, true);                 /* back sets it down where it is */
    CHECK(ui_drag_held(&s.drag) == -1 && s.event.act == UI_DRAG_BACK && s.order[2] == 3);
}

static void test_not_live(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    s.locked = true;
    uid_idle(&ui, &s, 2);
    const UiRect card = ui_drag_card_box(&s.drag, 1), gap = ui_drag_slot_box(&s.drag, 0);
    uid_drag(&ui, &s, uid_mid(card), uid_mid(gap));
    uid_key(&ui, &s, 0, 1, false, false);
    uid_key(&ui, &s, 0, 0, true, false);
    CHECK(s.seen[UI_DRAG_PICKED] == 0 && s.answer.in_slot[0] == -1 && ui_drag_held(&s.drag) == -1);
    s.locked = false;
    ui_set_enabled(&ui, false);
    uid_drag(&ui, &s, uid_mid(card), uid_mid(gap));
    CHECK(s.seen[UI_DRAG_PICKED] == 0 && ui_drag_held(&s.drag) == -1);
    /* Made a readout while a card is held: it is let go of, with no report. */
    ui_set_enabled(&ui, true);
    uid_carry(&ui, &s, uid_mid(card), uid_mid(gap));
    CHECK(ui_drag_held(&s.drag) == 1);
    ui_set_enabled(&ui, false);
    uid_idle(&ui, &s, 2);
    CHECK(ui_drag_held(&s.drag) == -1 && s.seen[UI_DRAG_DROPPED] == 0 && s.answer.in_slot[0] == -1);
}

/* A frame's pass on copies: the vertices it draws; the copies must come
 * back with everything that lasts as it went in. */
static Uint32 uid_frame(const Ui *ui, const UidState *s)
{
    Ui drawn_ui = *ui;
    UidState drawn = *s;
    renderer_begin_collect(&g_uid_r, g_uid_batch, RENDERER_MAX_VERTICES);
    ui_begin(&drawn_ui, &g_uid_r, NULL, 0.0f);
    const UiDragEvent e = uid_hud(&drawn_ui, &drawn.drag, &drawn);
    ui_end(&drawn_ui);
    Uint32 count = 0;
    (void)renderer_collected(&g_uid_r, &count);
    CHECK(e.act == UI_DRAG_NONE);
    CHECK(SDL_memcmp(&drawn.drag, &s->drag, offsetof(UiDrag, rest)) == 0);   /* the fields that last (ui_drag.h) */
    CHECK(SDL_memcmp(&drawn.answer, &s->answer, sizeof drawn.answer) == 0);
    CHECK(SDL_memcmp(drawn.order, s->order, sizeof drawn.order) == 0 && drawn.sorted == s->sorted);
    CHECK(drawn_ui.focus == ui->focus && drawn_ui.active == ui->active && drawn_ui.hot == ui->hot);
    return count;
}

static void test_frame(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    uid_idle(&ui, &s, 2);
    const UiRect card = ui_drag_card_box(&s.drag, 1), gap = ui_drag_slot_box(&s.drag, 0);
    const Uint32 at_rest = uid_frame(&ui, &s);
    CHECK(at_rest > 0u);
    uid_carry(&ui, &s, uid_mid(card), uid_mid(gap));
    CHECK(uid_frame(&ui, &s) > at_rest);   /* the empty place, the card in the air and its shadow */
    /* Sorting too: a frame's pass moves nothing in the caller's order. */
    UiInput in = uid_pointer(uid_mid(gap), false);
    uid_tick(&ui, &s, &in);
    s.sort = true;
    uid_idle(&ui, &s, 2);
    uid_carry(&ui, &s, uid_mid(ui_drag_card_box(&s.drag, 2)), uid_mid(ui_drag_card_box(&s.drag, 1)));
    CHECK(uid_frame(&ui, &s) > 0u);
    /* UiDrag.still: let go, a card is at once where it belongs. */
    uid_start(&ui, &s);
    s.drag.still = true;
    uid_idle(&ui, &s, 2);
    uid_drag(&ui, &s, uid_mid(card), uid_mid(gap));
    uid_idle(&ui, &s, 1);
    CHECK(!ui_drag_busy(&s.drag) && uid_lies_in(&s, 1, gap));
}

static void test_spotlight(void)
{
    Ui ui;
    UidState s;
    uid_start(&ui, &s);
    s.free_slot = true;
    s.lit = "9";
    uid_idle(&ui, &s, 2);
    const UiRect nine = ui_drag_card_box(&s.drag, 2);
    CHECK(s.lit_found && s.lit_box.x == nine.x && s.lit_box.y == nine.y && s.lit_box.w == nine.w);
    s.lit = "GAP";
    uid_idle(&ui, &s, 1);
    const UiRect gap = ui_drag_slot_box(&s.drag, 0);
    CHECK(s.lit_found && s.lit_box.x == gap.x && s.lit_box.w == gap.w && s.lit_box.h == gap.h);
    s.lit = "FREE";
    uid_idle(&ui, &s, 1);
    CHECK(s.lit_found && s.lit_box.x == UID_FREE.x && s.lit_box.y == UID_FREE.y);
    /* A card is found where it lies: in its slot, and while another is held. */
    s.lit = "8";
    uid_drag(&ui, &s, uid_mid(ui_drag_card_box(&s.drag, 1)), uid_mid(gap));
    uid_idle(&ui, &s, 40);
    CHECK(s.lit_found && SDL_fabsf(s.lit_box.x + s.lit_box.w * 0.5f - uid_mid(gap).x) < 0.01f);
    uid_carry(&ui, &s, uid_mid(nine), vec2(1500.0f, 800.0f));
    CHECK(ui_drag_held(&s.drag) == 2 && s.lit_found);
    s.lit = "NOTHING OF THAT NAME";
    uid_idle(&ui, &s, 1);
    CHECK(!s.lit_found);
}

/* Two cards with the same words are two pieces, and the sizes follow the scale. */
static void test_small_things(void)
{
    static const char *const TWINS[3] = { "2", "2", NULL };
    Ui ui;
    UiDrag d;
    UiInput none;
    ui_init(&ui, NULL);
    SDL_zero(d);
    SDL_zero(none);
    Vec2 card[2], slot[2];
    for (int big = 0; big < 2; big++) {
        ui_set_scale(&ui, big == 1 ? 2.0f : 1.0f);
        ui_begin(&ui, NULL, &none, UID_DT);
        ui_drag_begin(&ui, &d, TWINS, 3);
        card[big] = ui_drag_card_size(&ui, &d);
        slot[big] = ui_drag_slot_size(&ui, &d);
        ui_panel_begin_at(&ui, vec2(50.0f, 50.0f), 500.0f, NULL);
        ui_row(&ui, 3);
        for (int c = 0; c < 3; c++) ui_drag_card(&ui, &d, c, true);
        ui_drag_card(&ui, &d, 7, true);                       /* no such card: a row is taken, nothing more */
        ui_drag_slot(&ui, &d, NULL, UI_DRAG_SLOTS, -1);       /* no such slot */
        CHECK(ui.acting_pieces == 3);
        (void)ui_drag_end(&ui, &d);
        CHECK(d.texts == NULL);                               /* borrowed until the end, not kept */
        ui_end(&ui);
    }
    CHECK(slot[0].x > card[0].x && slot[0].y > card[0].y);
    CHECK(SDL_fabsf(card[1].x - 2.0f * card[0].x) < 0.01f && SDL_fabsf(slot[1].y - 2.0f * slot[0].y) < 0.01f);
    CHECK(ui_drag_card_box(&d, 0).w > 0.0f && ui_drag_card_box(&d, 7).w == 0.0f && ui_drag_slot_box(&d, -1).w == 0.0f);
}

int main(void)
{
    test_pick_slot();
    test_sort_logic();
    test_answer();
    test_pointer();
    test_wrong();
    test_keys();
    test_tap();
    test_sort();
    test_not_live();
    test_frame();
    test_spotlight();
    test_small_things();
    return test_finish();
}
