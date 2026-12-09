/* =============================================================================
 * ui/ui_scroll.h: panels whose rows SCROLL, and the calls that steer them
 *
 * A panel of ui/ui.h is as tall as what is put in it. When that is taller
 * than the room the picture leaves it, the panel does not run off the
 * picture or cut its words: it stays as tall as its ROOM and its rows
 * SCROLL inside it (ui/ui_scroll.c). Nothing changes for the caller, who
 * puts in every row as before, and a panel that fits looks exactly as it
 * did. One that does not shows:
 *   - its rows cut cleanly at its edges (a scissor on the GPU,
 *     render/layer.h: renderer_set_clip), with a soft fade at an edge that
 *     has more beyond it; its title row (and a foot, ui_panel_footer) stays;
 *   - a slim SCROLL BAR at its right, only while there is more to see:
 *     dragged, or pressed on its track to jump there;
 *   - the WHEEL (or a touchpad's two fingers) over it scrolls it, unless a
 *     slider or stepper under the pointer takes the wheel (they always did);
 *   - the KEYS and a PAD: the focus walking to a piece out of sight scrolls
 *     to it, and the scroll bar is a stop of the focus of its own, after the
 *     panel's pieces: there up and down scroll, until an end, where they
 *     move the focus on as everywhere else;
 *   - ui_spotlight on a piece in it (ui/ui_teach.h), and a formula's lit
 *     part (ui/ui_formula.h), scroll it into view ONCE, when the light comes
 *     to it: the person may scroll away afterwards. ui_scroll_to and
 *     ui_scroll_to_last do the same on the caller's word, every pass they
 *     are called.
 * A piece that is scrolled out of sight is neither pointed at nor drawn;
 * one half in sight is cut at the edge.
 *
 * THE ROOM. A panel hanging from an anchor may be the picture's height less
 * its margin at the edge it hangs from and a small one (12 units) at the
 * other; a panel at a point, the picture's height less the small one at
 * both. ui_panel_max_height gives it less: a host that keeps a column for
 * two panels shares it out.
 *
 * THE TWO PASSES. Where a panel is scrolled lasts in its slot (Ui.panel_slot,
 * by the panel's id, as its height does): asked for (the wheel, the bar,
 * the keys, a light) and EASED towards, a little each tick, in a tick's pass
 * only; a frame's pass lays the rows out where the last tick left them, so
 * every frame between two ticks is alike and the pointer's boxes are where
 * the rows are drawn. A panel known by its title keeps its scroll while it
 * comes and goes (until its slot is given to another).
 *
 * Ownership: nothing is allocated; the state is fields of the Ui. Every
 * text is borrowed for its call.
 *
 * Example (from labs/game/lab_ui_scroll.c):
 *     ui_panel_begin(ui, HUD_TOP_LEFT, MARGIN, TOP, SIDE_W, "THE LONG READ");
 *     ui_panel_max_height(ui, HEIGHT);
 *     ui_paragraph(ui, LONG_READ);
 *     ui_panel_end(ui);
 *     ...
 *     ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, LIST_W, "A LONG LIST");
 *     ui_panel_max_height(ui, HEIGHT);
 *     (void)ui_list(ui, g_row_ptr, LAB_SCROLL_ITEMS, &set->chosen);
 *     seen->last_row = ui_last_box(ui);
 *     if (set->jump) ui_scroll_to_last(ui);
 *     ui_panel_footer(ui);
 *     set->jump = false;
 *     if (ui_button(ui, "TO THE END")) set->jump = true;
 *     ui_panel_end(ui);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "ui/ui.h"

/* The open panel may be at most 'height' tall (logical units at size 1,
 * scaled with the interface; title and foot included). Call it in every
 * pass, after the panel opens: it lasts for this panel this pass. Never
 * less than its title, its foot and three rows. */
void ui_panel_max_height(Ui *ui, float height);

/* The pieces called from here to ui_panel_end are the panel's FOOT: they
 * stay at its bottom and never scroll (a card's buttons, under long
 * words). A panel that fits shows them straight after its rows, as if this
 * call were not there. Once a pass, after the panel's other rows. */
void ui_panel_footer(Ui *ui);

/* Scrolls the piece called 'label' (under the salt in force, as
 * ui_spotlight names one) into view in its panel, in this pass: call it
 * before the piece. (A ui_list's rows mix their number into their ids:
 * reach one with ui_scroll_to_last after the list, as the lab does.) Each pass it is called it holds the piece in view (the
 * person cannot scroll it away), so call it on the tick it is wanted.
 * NULL: none. */
void ui_scroll_to(Ui *ui, const char *label);

/* Scrolls the last piece placed (ui_last_box, ui/ui_teach.h) into view in
 * the open panel: any piece, a paragraph too. Each pass it is called it
 * holds the piece in view. */
void ui_scroll_to_last(Ui *ui);

/* The last panel closed in this pass (ui.h: UiScrollView): its box, the
 * part its rows show in, how far they are scrolled and can be. For a test,
 * or a caller that draws beside a panel. */
UiScrollView ui_last_panel(const Ui *ui);
