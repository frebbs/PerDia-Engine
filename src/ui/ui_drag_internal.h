/* =============================================================================
 * ui/ui_drag_internal.h: what the dragging pieces' own files share (not for
 * a game or a host)
 *
 * ui/ui_drag.h is cut into three files by job: ui_drag.c (the pass, cards,
 * slots, what is in the air), ui_drag_sort.c (the sortable row) and
 * ui_drag_logic.c (the pure functions and the answer helper). The sortable
 * row is made of the same cards as the slots' exercises, so the two files
 * share the seams below. A game or a host includes ui/ui_drag.h, never this.
 *
 * Pattern: every function takes the Ui and the UiDrag of the pass in
 * progress (between ui_drag_begin and ui_drag_end). Nothing is owned.
 *
 * Example (from src/ui/ui_drag_sort.c): each place of the row hands its card over:
 *     ui_drag_internal_card(ui, d, order[i], place[i], -1);
 * ============================================================================= */
#pragma once

#include "ui/ui_drag.h"

/* The number card 'card' is known by: its words' id (ui_id, under the salt
 * in force), so ui_spotlight finds it by them; a card with no words, or
 * with the words of an earlier card, gets its number mixed in. Never 0. */
Uint32 ui_drag_internal_card_id(const Ui *ui, const UiDrag *d, int card);

/* Card 'card' lies at 'box' this pass ('from': the slot that holds it, or
 * -1): it is touched (picked up by a press or by confirm), and drawn there
 * if it is at rest; a card in the air leaves an empty place and is drawn
 * by ui_drag_end. A card called twice in one pass is drawn once. */
void ui_drag_internal_card(Ui *ui, UiDrag *d, int card, UiRect box, int from);

/* The card in the hand leaves it, reported as 'act' ('slot': where it was
 * dropped, for UI_DRAG_DROPPED); the keys' focus goes to the card. */
void ui_drag_internal_let_go(Ui *ui, UiDrag *d, UiDragAct act, int slot);
