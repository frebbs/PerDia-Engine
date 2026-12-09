/* =============================================================================
 * ui/ui_drag.c: cards, slots and what is in the air (see ui_drag.h)
 *
 * Three jobs:
 *   THE PASS. ui_drag_begin takes the cards' words and moves a held card
 *     under the pointer; ui_drag_end settles what could only be known once
 *     every slot had been called (which one a card let go falls into),
 *     moves every card a step towards where it belongs, and draws the
 *     cards that are in the air over everything.
 *   A CARD. Wherever a card lies (its home, a slot, a place of a sortable
 *     row) it goes through ONE function, ui_drag_internal_card: an acting
 *     piece like a button, except that a PRESS already takes it (a button
 *     waits for the click).
 *   A SLOT. A box that remembers itself for the end of the pass, and an
 *     acting piece only while a card is carried.
 *
 * WHERE A CARD IS DRAWN. Each card has ONE place that lasts from tick to
 * tick, UiDrag.x / y, its middle as drawn. A tick's pass moves it: to the
 * pointer while held, else a share of the way towards the middle of the
 * box the card lies at this pass (so it GLIDES: fast at first, then
 * settling), and exactly onto it once it is half a unit away. A card whose
 * place is its box's middle is AT REST and is drawn by its own piece, in
 * its panel; any other is IN THE AIR and is drawn by ui_drag_end, after
 * the panels, which is how it gets over everything. Nothing else is
 * animated: picking up, dropping, going home, making room in a sortable
 * row and coming back from a wrong answer are all this one glide towards
 * a box that changed.
 *
 * WHY THE DROP IS FOUND AT THE END. Slots are called in any order, before
 * or after the cards, so when a held card's piece is called the slots'
 * boxes may not be known yet. ui_drag_end has them all (UiDrag.slot_box).
 * The slot a card WOULD fall into is found there too and kept for the next
 * pass to light up (UiDrag.over), a tick late, as every pointer box of the
 * interface is.
 *
 * THE KEYS. The Ui walks its focus through acting pieces in the order they
 * are called (ui.c). While nothing is carried the cards are those pieces
 * and the slots are not; while one is carried it is the other way round
 * (plus the place the card came from), so the same up / down that walked
 * the cards now walks the places the card can go.
 * ============================================================================= */

#include "ui/ui_drag.h"
#include "ui/ui_drag_internal.h"
#include "ui/ui_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"

/* The pieces' numbers, logical units at size 1. */
static const float CARD_RADIUS = 7.0f;    /* a card's round corners */
static const float CARD_LIFT = 3.0f;      /* kept free above and below a card in its row */
static const float SLOT_INSET = 5.0f;     /* from a slot's edge to the card in it */
static const float DROP_REACH = 16.0f;    /* a card let go this close to a slot still falls into it */
static const float TAP_SLOP = 8.0f;       /* a press let go within this of where it went down is a tap */
static const float GLIDE_RATE = 16.0f;    /* the share of the way a card glides: 1 - e^(-rate x seconds) a tick */
static const float SHAKE_SWING = 10.0f;   /* how far a rejected card swings either way at first */
static const float SHAKE_SPEED = 44.0f;   /* radians a second: about seven swings a second */

/* The bit of card or slot 'i' in a Uint32 of flags. */
static Uint32 bit(int i)
{
    return 1u << (Uint32)i;
}

static bool card_ok(const UiDrag *d, int card)
{
    return card >= 0 && card < d->count;
}

static Vec2 middle(UiRect r)
{
    return vec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
}

/* The box 'w' x 'h' with its middle at 'mid'. */
static UiRect around(Vec2 mid, float w, float h)
{
    return (UiRect){ mid.x - w * 0.5f, mid.y - h * 0.5f, w, h };
}

/* 'a' with a share 't' of 'b' mixed in (the alpha too). */
static Color mixed(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
}

static Color faded(Color c, float a)
{
    c.a *= a;
    return c;
}

/* ---- Ids ------------------------------------------------------------------------- */

Uint32 ui_drag_internal_card_id(const Ui *ui, const UiDrag *d, int card)
{
    const char *text = (d->texts != NULL && card_ok(d, card) && d->texts[card] != NULL) ? d->texts[card] : "";
    bool twin = text[0] == '\0';   /* no words: only its number tells it apart */
    for (int i = 0; i < card && !twin && d->texts != NULL; i++) {
        twin = d->texts[i] != NULL && SDL_strcmp(d->texts[i], text) == 0;
    }
    Uint32 id = ui_id(ui, text);
    if (twin) id = hash_mix_u32(id ^ ((Uint32)card + 1u) * 0x9E3779B1u);
    return id != 0u ? id : 1u;
}

/* A slot's number: its name's id, or with no name its number's. */
static Uint32 slot_id(const Ui *ui, const char *name, int slot)
{
    if (name != NULL && name[0] != '\0') return ui_id(ui, name);
    const Uint32 id = hash_mix_u32(ui_id(ui, "ui_drag slot") ^ ((Uint32)slot + 1u) * 0x9E3779B1u);
    return id != 0u ? id : 1u;
}

/* The number of a card's empty home place while the card is carried. */
static Uint32 home_id(Uint32 card)
{
    const Uint32 id = hash_mix_u32(card ^ 0x40E5EA7u);
    return id != 0u ? id : 1u;
}

/* Puts the keys' focus on 'id' now, in the middle of a pass: the Ui is
 * told that the focus moved by a key this tick (so the confirm that did it
 * does not also act on the piece it lands on) and that its piece is there
 * (so ui_end does not take the focus away as lost). */
static void set_focus(Ui *ui, Uint32 id)
{
    ui->focus = id;
    ui->focus_seen = true;
    ui->focus_moved = true;
}

/* ---- Sizes ----------------------------------------------------------------------- */

/* Every card of the pass has one size: as wide as the longest words need
 * (or as the caller's face asks), so a row of cards is even and a slot
 * fits whichever comes. */
static void card_size(const Ui *ui, UiDrag *d)
{
    const float s = ui_internal_scale(ui), size = ui->style.text_body * s;
    d->card_h = ui_internal_row(ui) * 1.2f;
    if (d->face_w > 0.0f) {
        d->card_w = d->face_w + 2.0f * SLOT_INSET * s;
        d->card_h = d->face_h + 2.0f * SLOT_INSET * s;
        return;
    }
    float widest = 0.0f;
    for (int c = 0; c < d->count; c++) {
        if (d->texts[c] != NULL) widest = SDL_max(widest, ui_internal_text_width(ui, d->texts[c], size));
    }
    d->card_w = SDL_max(widest + size * 1.8f, d->card_h * 1.5f);
}

void ui_drag_set_face(Ui *ui, UiDrag *d, float w, float h)
{
    const float s = ui_internal_scale(ui);
    const bool own = w > 0.0f && h > 0.0f;
    d->face_w = own ? w * s : 0.0f;
    d->face_h = own ? h * s : 0.0f;
    card_size(ui, d);
}

Vec2 ui_drag_card_size(const Ui *ui, const UiDrag *d)
{
    (void)ui;
    return vec2(d->card_w, d->card_h);
}

Vec2 ui_drag_slot_size(const Ui *ui, const UiDrag *d)
{
    const float inset = SLOT_INSET * ui_internal_scale(ui);
    return vec2(d->card_w + 2.0f * inset, d->card_h + 2.0f * inset);
}

/* ---- Drawing --------------------------------------------------------------------- */

/* Whether card 'c' is drawn at 'box' by its own piece: it is not in the
 * hand, not shaking, and its place is the box's middle. (A card not yet
 * seen by a tick's pass has no place: it is where its piece puts it.) */
static bool at_rest(const UiDrag *d, int c, UiRect box)
{
    if (!(d->known & bit(c))) return true;
    if (d->hold == c + 1 || (d->shake & bit(c)) != 0u) return false;
    const Vec2 m = middle(box);
    return SDL_fabsf(d->x[c] - m.x) < 0.5f && SDL_fabsf(d->y[c] - m.y) < 0.5f;
}

/* One card at 'at': a rim, its face and its words. 'lifted': in the air,
 * with a shadow under it. The rim is the accent while it is pointed at, in
 * focus or in the air, and the warning colour while it is rejected. */
static void draw_card(Ui *ui, const UiDrag *d, int card, UiRect at, const UiTouch *t, bool lifted)
{
    if (ui->r == NULL) return;
    const UiStyle *st = &ui->style;
    const float s = ui_internal_scale(ui), size = st->text_body * s, radius = CARD_RADIUS * s;
    const float edge = SDL_max(1.0f, (lifted ? 2.5f : 1.5f) * s);
    const bool wrong = (d->shake & bit(card)) != 0u, lit = lifted || t->hot || t->focus || t->active;
    if (lifted) {
        const UiRect shadow = { at.x + 4.0f * s, at.y + 7.0f * s, at.w, at.h };
        ui_internal_round_box(ui, shadow, radius, (Color){ 0.0f, 0.0f, 0.0f, 0.38f });
    }
    Color rim = wrong ? st->warn : lit ? st->accent : mixed(st->panel, st->text, 0.42f);
    rim.a = 1.0f;
    /* The face is the panel's colour with some of the words' colour in it,
     * and solid: a card hides what it lies on. */
    Color face = mixed(st->panel, st->text, ui->disabled ? 0.07f : t->hot || lifted ? 0.2f : 0.13f);
    face.a = 1.0f;
    ui_internal_round_box(ui, at, radius, rim);
    ui_internal_round_box(ui, (UiRect){ at.x + edge, at.y + edge, at.w - 2.0f * edge, at.h - 2.0f * edge }, radius - edge, face);
    if (t->focus && !lifted) {   /* the keys' mark, breathing as every piece's does (ui_internal_back) */
        const float pulse = ui->reduce_flashing ? 1.0f : 0.8f + 0.2f * SDL_sinf(ui->time * 5.0f);
        const UiRect mark = { at.x - 3.0f * s, at.y - 3.0f * s, at.w + 6.0f * s, at.h + 6.0f * s };
        ui_internal_frame(ui, mark, SDL_max(st->edge_width, 1.0f) * s, color_scale(st->focus, pulse));
    }
    if (d->face_w > 0.0f || d->texts == NULL || d->texts[card] == NULL) return;   /* the caller draws the face */
    const Color ink = wrong ? st->warn : ui->disabled ? st->dim : st->text;
    ui_internal_text(ui, d->texts[card], vec2(at.x + at.w * 0.5f, ui_internal_text_y(at, size)), size, FONT_ALIGN_CENTER, ink,
                     at.w - size);
}

/* The empty place a card left ('aim': a carried card would be set down here). */
static void draw_place(Ui *ui, UiRect at, const UiTouch *t, bool aim)
{
    if (ui->r == NULL) return;
    const float s = ui_internal_scale(ui);
    ui_internal_round_box(ui, at, CARD_RADIUS * s, faded(ui->style.bar_back, aim ? 1.6f : 0.8f));
    if (aim || t->focus) ui_internal_frame(ui, at, SDL_max(1.0f, 2.0f * s), ui->style.accent);
}

/* A slot: a socket with square corners. Faint while nothing is in the air;
 * edged in the accent while a card is; filled and thickly edged when the
 * card would fall into it (breathing, unless REDUCE FLASHING). */
static void draw_slot(Ui *ui, const UiDrag *d, int slot, UiRect at)
{
    if (ui->r == NULL) return;
    const UiStyle *st = &ui->style;
    const float s = ui_internal_scale(ui);
    const bool air = d->hold != 0 && !d->sort && !ui->disabled, aim = air && d->over == slot + 1;
    const float pulse = ui->reduce_flashing ? 1.0f : 0.75f + 0.25f * SDL_sinf(ui->time * 6.0f);
    ui_internal_box(ui, at, aim ? faded(st->accent, 0.3f * pulse) : st->bar_back);
    Color edge = st->panel_edge;
    edge.a = SDL_max(edge.a, 0.7f);
    if (air) edge = faded(st->accent, aim ? 1.0f : 0.55f);
    ui_internal_frame(ui, at, SDL_max(1.0f, (aim ? 3.0f : 1.5f) * s), edge);
}

/* Where a card in the air is drawn: its place, swung to and fro while it
 * shakes (less and less; not at all with REDUCE FLASHING), a little bigger
 * while it is in the hand. */
static UiRect flying_box(const Ui *ui, const UiDrag *d, int c)
{
    const float s = ui_internal_scale(ui);
    float x = d->x[c], grow = 1.0f;
    if ((d->shake & bit(c)) != 0u && !ui->reduce_flashing) {
        const float left = SDL_clamp(d->shake_time / UI_DRAG_SHAKE, 0.0f, 1.0f);
        x += SHAKE_SWING * s * left * SDL_sinf((UI_DRAG_SHAKE - d->shake_time) * SHAKE_SPEED);
    }
    if (d->hold == c + 1) grow = 1.05f;
    return around(vec2(x, d->y[c]), d->rest[c].w * grow, d->rest[c].h * grow);
}

/* The cards in the air, over everything drawn so far: the one in the hand last. */
static void draw_late(Ui *ui, const UiDrag *d)
{
    if (ui->r == NULL || d->late == 0u) return;
    const UiTouch none = { 0 };
    for (int pass = 0; pass < 2; pass++) {
        for (int c = 0; c < d->count; c++) {
            const bool held = d->hold == c + 1;
            if ((d->late & bit(c)) == 0u || held != (pass == 1)) continue;
            draw_card(ui, d, c, flying_box(ui, d, c), &none, true);
        }
    }
}

/* ---- A card ---------------------------------------------------------------------- */

/* The keys' focus to a slot as a card is picked up by them: the first empty
 * one of the last tick's pass, or the first of all. */
static void focus_a_slot(Ui *ui, const UiDrag *d)
{
    if (d->slot_calls <= 0) return;
    int k = 0;
    while (k < d->slot_calls && (d->slot_full & bit(k)) != 0u) k++;
    set_focus(ui, d->slot_id[k < d->slot_calls ? k : 0]);
}

void ui_drag_internal_let_go(Ui *ui, UiDrag *d, UiDragAct act, int slot)
{
    const int card = d->hold - 1;
    if (card < 0) return;
    if (act == UI_DRAG_DROPPED && !d->sort && slot == d->from - 1) act = UI_DRAG_BACK;   /* on the slot it came out of */
    d->event = (UiDragEvent){ act, card, act == UI_DRAG_DROPPED ? slot : -1, d->from - 1 };
    d->hold = d->from = d->over = d->over_next = 0;
    d->carried = false;
    d->let_go = true;
    if (card_ok(d, card)) set_focus(ui, ui_drag_internal_card_id(ui, d, card));
}

/* What the person did to card 'card' this tick. Nothing in the hand: a
 * press takes it (held: it follows the pointer), confirm with the focus on
 * it takes it too (carried). It is the carried card: a click or confirm on
 * the place it lies puts it back (in a sortable row: sets it down). */
static void card_act(Ui *ui, UiDrag *d, int card, int from, const UiTouch *t)
{
    if (d->hold == 0) {
        const bool by_keys = t->clicked && !t->by_pointer;
        if (d->let_go || (!t->pressed && !by_keys)) return;
        d->hold = card + 1;
        d->from = from + 1;
        d->carried = by_keys;
        d->moved = false;
        d->picked_now = true;
        d->press_x = ui->in.pointer_x;
        d->press_y = ui->in.pointer_y;
        d->grab_x = ui->in.pointer_x - d->x[card];
        d->grab_y = ui->in.pointer_y - d->y[card];
        d->event = (UiDragEvent){ UI_DRAG_PICKED, card, -1, from };
        if (by_keys && !d->sort) focus_a_slot(ui, d);
        return;
    }
    if (d->hold == card + 1 && d->carried && !d->picked_now && t->clicked) {
        ui_drag_internal_let_go(ui, d, d->sort ? UI_DRAG_DROPPED : UI_DRAG_BACK, d->sort ? d->held_at : -1);
    }
}

void ui_drag_internal_card(Ui *ui, UiDrag *d, int card, UiRect box, int from)
{
    if (!card_ok(d, card) || box.w <= 0.0f || (d->placed & bit(card)) != 0u) return;
    const Uint32 b = bit(card), id = ui_drag_internal_card_id(ui, d, card);
    d->rest[card] = box;
    d->placed |= b;
    if (ui->acting && (d->known & b) == 0u) {   /* first seen: it is where it lies */
        d->x[card] = middle(box).x;
        d->y[card] = middle(box).y;
        d->known |= b;
    }
    /* An acting piece while nothing is in the hand, or it is the one in
     * the hand; otherwise only a thing that can be lit by its name. */
    const bool mine = d->hold == card + 1;
    const bool touched = mine || (d->hold == 0 && !d->locked);
    UiTouch t;
    SDL_zero(t);
    if (touched) t = ui_internal_touch(ui, id, box);
    else ui_internal_spot(ui, id, box);
    if (ui->in.pointer_valid && ui_internal_inside(box, ui->in.pointer_x, ui->in.pointer_y)) ui->over_panel = true;
    if (ui->acting && !ui->disabled && touched) card_act(ui, d, card, from, &t);
    if (at_rest(d, card, box)) {
        draw_card(ui, d, card, box, &t, false);
    } else {
        d->late |= b;
        draw_place(ui, box, &t, false);
    }
}

/* The home of a card that lies in a slot: an empty place. While that card
 * is carried it is a place to set it down: back home, out of its slot. */
static void home_place(Ui *ui, UiDrag *d, int card, UiRect box)
{
    UiTouch t;
    SDL_zero(t);
    const bool mine = d->hold == card + 1 && d->carried && !ui->disabled;
    if (mine) {
        d->home_box = box;
        t = ui_internal_touch(ui, home_id(ui_drag_internal_card_id(ui, d, card)), box);
        if (ui->acting && (t.hot || t.focus)) d->over_next = UI_DRAG_SLOTS + 1;
        if (ui->acting && !d->picked_now && t.clicked) ui_drag_internal_let_go(ui, d, UI_DRAG_HOME, -1);
    }
    draw_place(ui, box, &t, mine && d->over == UI_DRAG_SLOTS + 1);
}

void ui_drag_card(Ui *ui, UiDrag *d, int card, bool home)
{
    ui_internal_count(ui);
    const float lift = CARD_LIFT * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, d->card_h + 2.0f * lift);
    if (at.w <= 0.0f || !card_ok(d, card)) return;
    const float w = SDL_min(at.w, d->card_w);
    const UiRect box = { at.x + (at.w - w) * 0.5f, at.y + lift, w, d->card_h };
    if (home) ui_drag_internal_card(ui, d, card, box, -1);
    else home_place(ui, d, card, box);
}

/* ---- A slot ---------------------------------------------------------------------- */

/* A carried card and the slot 'slot' (the 'k'-th called): pointed at or in
 * focus, the card would fall into it; a click or confirm drops it; left /
 * right take the focus to the slot before or after, round again. */
static void slot_act(Ui *ui, UiDrag *d, int k, int slot, const UiTouch *t)
{
    if (t->hot || t->focus) d->over_next = slot + 1;
    if (d->picked_now) return;
    if (t->clicked) {
        ui_drag_internal_let_go(ui, d, UI_DRAG_DROPPED, slot);
        return;
    }
    if (t->adjust != 0 && !d->nav_done && d->slot_calls > 1) {
        d->nav_done = true;   /* once a tick: the slot it lands on does not pass it on */
        set_focus(ui, d->slot_id[(k + t->adjust + d->slot_calls) % d->slot_calls]);
    }
}

/* The shared part of the two slots: 'box' is the socket; 'fit': the card in
 * it is kept inside (a slot of the layout), else drawn at its own size. */
static void slot_piece(Ui *ui, UiDrag *d, const char *name, int slot, int card, UiRect box, bool fit)
{
    if (slot < 0 || slot >= UI_DRAG_SLOTS || box.w <= 0.0f || d->slot_box[slot].w > 0.0f || d->calls >= UI_DRAG_SLOTS) return;
    const int k = d->calls++;
    const Uint32 id = slot_id(ui, name, slot);
    const bool full = card_ok(d, card) && (d->placed & bit(card)) == 0u;
    d->slot_box[slot] = box;
    if (ui->acting) {   /* for the keys, next tick: which slots there are, in order, and which are free */
        d->slot_id[k] = id;
        d->slot_full = full ? (d->slot_full | bit(k)) : (d->slot_full & ~bit(k));
    }
    const bool carrying = d->hold != 0 && d->carried && !d->sort && !ui->disabled;
    UiTouch t;
    SDL_zero(t);
    if (carrying) t = ui_internal_touch(ui, id, box);
    else ui_internal_spot(ui, id, box);
    if (ui->in.pointer_valid && ui_internal_inside(box, ui->in.pointer_x, ui->in.pointer_y)) ui->over_panel = true;
    if (ui->acting && carrying) slot_act(ui, d, k, slot, &t);
    draw_slot(ui, d, slot, box);
    if (!full) return;
    const float inset = SLOT_INSET * ui_internal_scale(ui);
    const float w = fit ? SDL_min(d->card_w, box.w - 2.0f * inset) : d->card_w;
    const float h = fit ? SDL_min(d->card_h, box.h - 2.0f * inset) : d->card_h;
    ui_drag_internal_card(ui, d, card, around(middle(box), w, h), slot);
}

void ui_drag_slot(Ui *ui, UiDrag *d, const char *name, int slot, int card)
{
    ui_internal_count(ui);
    const float inset = SLOT_INSET * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, d->card_h + 2.0f * inset);
    if (at.w <= 0.0f) return;
    const float w = SDL_min(at.w, d->card_w + 2.0f * inset);
    slot_piece(ui, d, name, slot, card, (UiRect){ at.x + (at.w - w) * 0.5f, at.y, w, at.h }, true);
}

void ui_drag_slot_at(Ui *ui, UiDrag *d, const char *name, int slot, int card, UiRect at)
{
    ui_internal_count(ui);
    if (!(at.w > 0.0f) || !(at.h > 0.0f)) return;   /* written this way round, a NaN is refused too */
    ui->last_box = at;      /* for a tip that follows */
    ui->last_touch = 0u;
    slot_piece(ui, d, name, slot, card, at, false);
}

/* ---- The pass -------------------------------------------------------------------- */

void ui_drag_begin(Ui *ui, UiDrag *d, const char *const *cards, int count)
{
    d->texts = cards;
    d->count = cards != NULL ? SDL_clamp(count, 0, UI_DRAG_CARDS) : 0;
    SDL_zero(d->rest);
    SDL_zero(d->slot_box);
    SDL_zero(d->home_box);
    d->placed = d->late = 0u;
    d->calls = d->over_next = 0;
    d->held_at = -1;
    d->face_w = d->face_h = 0.0f;
    d->event = (UiDragEvent){ UI_DRAG_NONE, -1, -1, -1 };
    d->sort = d->locked = d->nav_done = d->picked_now = d->let_go = d->ended = false;
    card_size(ui, d);
    if (!ui->acting) return;
    if (d->hold > d->count || ui->disabled) d->hold = 0;   /* its card is gone, or the Ui is a readout: nothing is held */
    const int card = d->hold - 1;
    if (card < 0) {
        d->carried = false;
        d->from = 0;
        return;
    }
    if (d->carried) {   /* back puts a carried card down where it was */
        if (ui_take_back(ui)) ui_drag_internal_let_go(ui, d, UI_DRAG_BACK, -1);
        return;
    }
    /* Held by the pointer: under it again, before anything is laid out. */
    const UiInput *in = &ui->in;
    if (!in->pointer_valid) return;
    d->x[card] = in->pointer_x - d->grab_x;
    d->y[card] = in->pointer_y - d->grab_y;
    const float dx = in->pointer_x - d->press_x, dy = in->pointer_y - d->press_y, slop = TAP_SLOP * ui_internal_scale(ui);
    if (dx * dx + dy * dy > slop * slop) d->moved = true;
}

/* A card held by the pointer, at the end of a tick: which slot it is over,
 * and, if the button was let go, what becomes of it. */
static void held_end(Ui *ui, UiDrag *d, int card)
{
    int target = -1;
    if (!d->sort) {
        const UiRect at = around(vec2(d->x[card], d->y[card]), d->rest[card].w, d->rest[card].h);
        target = ui_drag_pick_slot(d->slot_box, UI_DRAG_SLOTS, at, DROP_REACH * ui_internal_scale(ui) + d->card_h * 0.25f);
        d->over_next = target + 1;
    }
    if (ui->in.held) return;
    if (!d->moved) {   /* a tap: it is carried now, no button to hold */
        d->carried = true;
        return;
    }
    if (d->sort) ui_drag_internal_let_go(ui, d, UI_DRAG_DROPPED, d->held_at);
    else if (target >= 0) ui_drag_internal_let_go(ui, d, UI_DRAG_DROPPED, target);
    else ui_drag_internal_let_go(ui, d, UI_DRAG_HOME, -1);
}

/* Where a carried card hovers: over the slot (or the home place) it would
 * be set down in, else lifted a little off where it lies. */
static Vec2 carry_place(const Ui *ui, const UiDrag *d, int card)
{
    const float s = ui_internal_scale(ui);
    UiRect at = d->rest[card];
    float up = 0.3f;
    if (d->over_next == UI_DRAG_SLOTS + 1 && d->home_box.w > 0.0f) at = d->home_box;
    else if (d->over_next > 0 && d->over_next <= UI_DRAG_SLOTS && d->slot_box[d->over_next - 1].w > 0.0f) at = d->slot_box[d->over_next - 1];
    if (d->sort) up = 0.18f;
    return vec2(middle(at).x + 5.0f * s, middle(at).y - d->card_h * up);
}

/* One tick of card 'c''s glide towards where it belongs (the file's header). */
static void glide(const Ui *ui, UiDrag *d, int c)
{
    const Uint32 b = bit(c);
    if ((d->placed & b) == 0u || (d->known & b) == 0u) return;
    const bool in_hand = d->hold == c + 1;
    if (in_hand && !d->carried) return;              /* under the pointer */
    if ((d->shake & b) != 0u) return;                /* shaking: it stands where it was dropped */
    if (d->let_go && d->event.card == c) return;     /* let go this tick: the caller has yet to say where it belongs */
    const Vec2 to = in_hand ? carry_place(ui, d, c) : middle(d->rest[c]);
    const float k = d->still ? 1.0f : 1.0f - SDL_expf(-GLIDE_RATE * ui->dt);
    d->x[c] += (to.x - d->x[c]) * k;
    d->y[c] += (to.y - d->y[c]) * k;
    if (SDL_fabsf(to.x - d->x[c]) < 0.5f && SDL_fabsf(to.y - d->y[c]) < 0.5f) {
        d->x[c] = to.x;
        d->y[c] = to.y;
    }
}

/* What only the end of a tick's pass can settle. */
static void end_acting(Ui *ui, UiDrag *d)
{
    const int card = d->hold - 1;
    if (card >= 0 && (d->placed & bit(card)) == 0u) {   /* its piece was not called: the exercise changed under it */
        d->hold = d->from = 0;
        d->carried = false;
    } else if (card >= 0 && !d->carried) {
        held_end(ui, d, card);
    }
    d->over = d->hold != 0 ? d->over_next : 0;
    d->slot_calls = d->calls;
    if (d->shake != 0u) {
        d->shake_time -= ui->dt;
        if (d->shake_time <= 0.0f) {
            d->shake = 0u;
            d->shake_time = 0.0f;
        }
    }
    for (int c = 0; c < d->count; c++) glide(ui, d, c);
    d->known &= d->placed;   /* a card not called this pass has no place: it appears where it lies */
}

UiDragEvent ui_drag_end(Ui *ui, UiDrag *d)
{
    if (ui->panel.open) ui_panel_end(ui);
    UiDragEvent e = { UI_DRAG_NONE, -1, -1, -1 };
    if (ui->acting && !ui->disabled) {
        end_acting(ui, d);
        e = d->event;
    }
    draw_late(ui, d);
    d->texts = NULL;   /* borrowed until here: no pointer is kept between passes */
    d->ended = true;
    return e;
}

/* ---- Small things ---------------------------------------------------------------- */

void ui_drag_reject(UiDrag *d, int card)
{
    if (card < 0 || card >= UI_DRAG_CARDS) return;
    d->shake |= bit(card);
    d->shake_time = UI_DRAG_SHAKE;
    /* Dropped on a slot this tick: it shakes squarely on that slot. */
    const UiDragEvent *e = &d->event;
    if (e->act == UI_DRAG_DROPPED && e->card == card && !d->sort && e->slot >= 0 && e->slot < UI_DRAG_SLOTS &&
        d->slot_box[e->slot].w > 0.0f) {
        d->x[card] = middle(d->slot_box[e->slot]).x;
        d->y[card] = middle(d->slot_box[e->slot]).y;
    }
}

void ui_drag_lock(UiDrag *d, bool locked)
{
    d->locked = locked;
}

int ui_drag_held(const UiDrag *d)
{
    return d->hold - 1;
}

int ui_drag_over(const UiDrag *d)
{
    return (d->over > 0 && d->over <= UI_DRAG_SLOTS) ? d->over - 1 : -1;
}

bool ui_drag_busy(const UiDrag *d)
{
    if (d->hold != 0 || d->shake != 0u) return true;
    for (int c = 0; c < d->count; c++) {
        if ((d->placed & d->known & bit(c)) != 0u && !at_rest(d, c, d->rest[c])) return true;
    }
    return false;
}

UiRect ui_drag_card_box(const UiDrag *d, int card)
{
    return card_ok(d, card) ? d->rest[card] : (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
}

UiRect ui_drag_slot_box(const UiDrag *d, int slot)
{
    return (slot >= 0 && slot < UI_DRAG_SLOTS) ? d->slot_box[slot] : (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
}

bool ui_drag_card_face(const Ui *ui, const UiDrag *d, int card, UiRect *out)
{
    if (out != NULL) *out = (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    if (!card_ok(d, card) || (d->placed & bit(card)) == 0u) return false;
    const bool late = (d->late & bit(card)) != 0u;
    if (late != d->ended) return false;   /* at rest: asked for after its piece; in the air: after ui_drag_end */
    const UiRect box = late ? flying_box(ui, d, card) : d->rest[card];
    const float inset = SLOT_INSET * ui_internal_scale(ui);
    if (out != NULL) *out = (UiRect){ box.x + inset, box.y + inset, box.w - 2.0f * inset, box.h - 2.0f * inset };
    return true;
}
