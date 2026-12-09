/* =============================================================================
 * ui/ui_drag_logic.c: the dragging pieces' logic alone (see ui_drag.h)
 *
 * What can be said without a Ui: which slot a card let go falls into,
 * which place of a row a card belongs at, how an order changes when a card
 * moves along it, and the bookkeeping of the common exercise (cards,
 * slots, an answer key). Pure functions of their arguments, so
 * tests/test_ui_drag.c checks them with numbers written by hand, and a
 * caller may use them for an exercise of its own making.
 * ============================================================================= */

#include "ui/ui_drag.h"

#include <SDL3/SDL.h>

int ui_drag_pick_slot(const UiRect *slots, int count, UiRect card, float reach)
{
    const float x = card.x + card.w * 0.5f, y = card.y + card.h * 0.5f;
    int best = -1;
    float nearest = 0.0f;
    for (int i = 0; i < count; i++) {
        const UiRect s = slots[i];
        if (!(s.w > 0.0f) || !(s.h > 0.0f)) continue;   /* no slot here (also a NaN) */
        if (x < s.x - reach || x > s.x + s.w + reach || y < s.y - reach || y > s.y + s.h + reach) continue;
        const float dx = x - (s.x + s.w * 0.5f), dy = y - (s.y + s.h * 0.5f);
        const float far = dx * dx + dy * dy;   /* the distance squared: enough to compare */
        if (best < 0 || far < nearest) {
            best = i;
            nearest = far;
        }
    }
    return best;
}

int ui_drag_sort_index(const UiRect *places, int count, Vec2 point, bool across)
{
    int best = 0;
    float nearest = 0.0f;
    for (int i = 0; i < count; i++) {
        const float mid = across ? places[i].x + places[i].w * 0.5f : places[i].y + places[i].h * 0.5f;
        const float far = SDL_fabsf((across ? point.x : point.y) - mid);
        if (i == 0 || far < nearest) {
            best = i;
            nearest = far;
        }
    }
    return best;
}

void ui_drag_sort_move(int *order, int count, int from, int to)
{
    if (order == NULL || from < 0 || to < 0 || from >= count || to >= count || from == to) return;
    const int moved = order[from];
    /* The entries between step one place towards where the card came from. */
    if (from < to) {
        for (int i = from; i < to; i++) order[i] = order[i + 1];
    } else {
        for (int i = from; i > to; i--) order[i] = order[i - 1];
    }
    order[to] = moved;
}

bool ui_drag_sort_right(const int *order, const int *key, int count)
{
    for (int i = 0; i < count; i++) {
        if (order[i] != (key != NULL ? key[i] : i)) return false;
    }
    return true;
}

/* ---- The common exercise ----------------------------------------------------------- */

void ui_drag_answer_init(UiDragAnswer *a, int cards, int slots, const int *key)
{
    SDL_zerop(a);   /* every byte of *a */
    a->cards = SDL_clamp(cards, 0, UI_DRAG_CARDS);
    a->slots = SDL_clamp(slots, 0, UI_DRAG_SLOTS);
    for (int s = 0; s < UI_DRAG_SLOTS; s++) {
        a->in_slot[s] = -1;
        a->key[s] = s < a->slots ? (key != NULL ? key[s] : s) : -1;
    }
}

int ui_drag_answer_slot_of(const UiDragAnswer *a, int card)
{
    for (int s = 0; s < a->slots && card >= 0; s++) {
        if (a->in_slot[s] == card) return s;
    }
    return -1;
}

UiDragVerdict ui_drag_answer_take(UiDragAnswer *a, UiDrag *d, UiDragEvent e, bool strict)
{
    if (e.card < 0 || e.card >= a->cards) return UI_DRAG_NOTHING;
    /* Where the card lay is read from the answer itself, not from the
     * event: the answer is the one record of it. */
    const int from = ui_drag_answer_slot_of(a, e.card);
    if (e.act == UI_DRAG_HOME) {
        if (from >= 0) a->in_slot[from] = -1;
        return UI_DRAG_NOTHING;
    }
    if (e.act != UI_DRAG_DROPPED || e.slot < 0 || e.slot >= a->slots || e.slot == from) return UI_DRAG_NOTHING;
    const bool right = a->key[e.slot] == e.card;
    a->tries++;
    if (!right) a->wrong++;
    if (!right && strict) {
        ui_drag_reject(d, e.card);
        return UI_DRAG_WRONG;
    }
    /* Kept. The card that lay there takes the dropped card's old slot; if
     * that was its home (from -1), the other simply lies in no slot now. */
    if (from >= 0) a->in_slot[from] = a->in_slot[e.slot];
    a->in_slot[e.slot] = e.card;
    return right ? UI_DRAG_RIGHT : UI_DRAG_WRONG;
}

bool ui_drag_answer_right(const UiDragAnswer *a)
{
    for (int s = 0; s < a->slots; s++) {
        if (a->in_slot[s] != a->key[s]) return false;
    }
    return true;
}

int ui_drag_answer_sweep(UiDragAnswer *a, UiDrag *d)
{
    int wrong = 0;
    for (int s = 0; s < a->slots; s++) {
        const int card = a->in_slot[s];
        if (card < 0 || card == a->key[s]) continue;
        ui_drag_reject(d, card);
        a->in_slot[s] = -1;
        wrong++;
    }
    return wrong;
}
