/* =============================================================================
 * ui/ui_drag_sort.c: a row of cards put in order by dragging (see ui_drag.h)
 *
 * The row is 'count' PLACES, laid out like any pieces (side by side in one
 * ui_row, or one under another), and the caller's 'order' says which card
 * lies at which place. Nothing here animates: when a held card's middle
 * comes nearest to another place, 'order' is changed at once (the card is
 * taken out and put in there, the ones between closing up), every card's
 * box of this pass is then its new place, and the cards GLIDE there by the
 * one rule of ui_drag.c. So the others "make room" with no code of their
 * own, and the caller's array is always the order the person sees.
 *
 * Three steps, in this order, every pass:
 *   1. the places are laid out (they do not depend on the order);
 *   2. in a tick's pass, the card in the hand is moved along the order: by
 *      where the pointer has it, or by a direction key while it is carried
 *      (the key is taken from the Ui, so the focus does not also walk);
 *   3. each place hands its card to ui_drag_internal_card, which touches
 *      and draws it as it does a card in a slot.
 * Step 2 comes before step 3 so that the cards are touched and drawn in
 * the order the tick ends with.
 * ============================================================================= */

#include "ui/ui_drag.h"
#include "ui/ui_drag_internal.h"
#include "ui/ui_internal.h"

#include <SDL3/SDL.h>

/* Step 2: moves the card in the hand along 'order' as the person has it.
 * True when the order changed. */
static bool sort_act(Ui *ui, UiDrag *d, int *order, int n, const UiRect *place, bool across)
{
    const int card = d->hold - 1;
    int from = -1;
    for (int i = 0; i < n; i++) {
        if (order[i] == card) from = i;
    }
    if (card < 0 || from < 0) return false;
    int to = from;
    bool set_down = false;
    if (!d->carried) {   /* held by the pointer: the place its middle is nearest to */
        to = ui_drag_sort_index(place, n, vec2(d->x[card], d->y[card]), across);
    } else {
        /* Carried: a direction moves it one place (and is used up: the
         * focus stays on the card); a press on another place sets it down there. */
        const int step = ui->fire_y != 0 ? ui->fire_y : ui->fire_x;
        if (step != 0 && ui->focus == ui_drag_internal_card_id(ui, d, card)) {
            ui->nav_used = true;
            to = SDL_clamp(from + step, 0, n - 1);
        }
        for (int i = 0; i < n && ui->in.pressed && ui->pointer_live; i++) {
            if (i != from && ui_internal_inside(place[i], ui->in.pointer_x, ui->in.pointer_y)) {
                to = i;
                set_down = true;
            }
        }
    }
    d->held_at = to;
    if (to != from) ui_drag_sort_move(order, n, from, to);
    if (set_down) ui_drag_internal_let_go(ui, d, UI_DRAG_DROPPED, to);
    return to != from;
}

bool ui_drag_sort(Ui *ui, UiDrag *d, int *order, int count, bool across)
{
    d->sort = true;
    const int n = SDL_min(count, d->count);
    if (n <= 0 || order == NULL) return false;
    if (n > UI_MAX_COLUMNS) across = false;   /* more than one row holds: one under another */
    UiRect place[UI_DRAG_CARDS];
    if (across) ui_row(ui, n);
    for (int i = 0; i < n; i++) {
        ui_internal_count(ui);
        place[i] = ui_internal_place(ui, d->card_h);
    }
    if (place[0].w <= 0.0f) return false;   /* no panel is open */
    bool changed = false;
    if (ui->acting && !ui->disabled) changed = sort_act(ui, d, order, n, place, across);
    for (int i = 0; i < n; i++) {
        if (d->hold != 0 && order[i] == d->hold - 1) d->held_at = i;
        ui_drag_internal_card(ui, d, order[i], place[i], -1);
    }
    return changed;
}
