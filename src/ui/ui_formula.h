/* =============================================================================
 * ui/ui_formula.h: a FORMULA as a piece of the interface: typeset maths in a
 * panel or at a place, with parts that light up and can be pointed at
 *
 * render/formula.h turns a line of TeX-like markup into a formula drawn as
 * a textbook prints it (its header is the markup's reference). These are
 * pieces of ui/ui.h's kind for it (immediate mode, called in BOTH passes,
 * the same rules):
 *
 *   ui_formula       the formula as rows of the open panel, centred, at
 *                    UI_FORMULA_SCALE times the style's ordinary words;
 *   ui_formula_at    the formula with no panel, at a point and a size of
 *                    the caller's: a lesson's one big equation;
 *   ui_formula_part  the box of a named part, a UiRect in the picture: for
 *                    a light and a coach card's arrow (ui/ui_teach.h:
 *                    ui_spotlight_at takes it as it is), a label of the
 *                    caller's;
 *   ui_formula_hover which named part the pointer is on;
 *   ui_formula_tip   a hover tip (ui/ui_teach.h) for ONE named part.
 *
 * NAMED PARTS. The markup tags parts: "\\part{distance}{a^3}". Hand a name
 * as 'lit' and every part of that name is drawn in the style's accent on a
 * soft box: a narrator says "the distance, cubed" and that term lights up.
 * The call fills a UiFormula (the caller's) with where each part is, and,
 * in a tick's pass, which one is under the pointer: so the host shows what
 * the symbol means and lights the thing in its world that it measures.
 *
 * THE TWO PASSES. The pointer belongs to a tick: 'hover' is found in the
 * tick's pass and is -1 in a frame's. A host that lights the part under
 * the pointer keeps the hovered NAME in its own state in the update and
 * hands it as 'lit' in the draw (STATE THE DRAW MUST NOT WRITE, ui/ui.h).
 * The boxes are filled in both passes, the same.
 *
 * TOO WIDE for its panel (or for 'max_width'), a formula is first drawn
 * smaller, then broken into lines: render/formula.h, "TOO WIDE". MALFORMED
 * markup is drawn as its plain text and UiFormula.ok is false.
 *
 * THE FACE. A formula is always drawn in the real font (Greek and the
 * signs are glyphs of it), whatever face the style's words have; with a
 * renderer that cannot make that font, nothing is drawn. Colours are the
 * style's: 'text' for the formula, 'accent' for what is lit.
 *
 * IN A PANEL THAT SCROLLS (ui/ui_scroll.h) the part named 'lit' is
 * scrolled into view once, on the tick it lights up; a part scrolled out of
 * sight is not hovered.
 *
 * A BOX IN A PANEL THAT MOVES. A panel hanging from the bottom or the
 * middle of the picture is moved as it closes, when its height changed
 * since the pass before (ui/ui.h, ui_panel_end). The boxes in a UiFormula
 * are where the formula was LAID OUT; in such a panel they are right from
 * the second pass on, while the panel's height holds.
 *
 * Ownership: nothing is allocated and the Ui keeps nothing: a UiFormula is
 * the caller's plain value (about 1.4 KB), written by the call. 'markup',
 * 'lit' and every name are borrowed for the call.
 *
 * Example (from labs/game/lab_formula.c):
 *     UiFormula found;
 *     ui_formula(ui, "\\part{period}{P^2} = \\part{distance}{a^3}", s->lit_name, &found);
 *     ui_formula_tip(ui, &found, "distance", "How far the planet is from the Sun, on average.");
 *     if (ui_formula_hover(&found) != NULL) SDL_strlcpy(set->hover, ui_formula_hover(&found), sizeof set->hover);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/font.h"      /* FontAlign */
#include "render/formula.h"   /* FORMULA_MAX_PARTS, FORMULA_NAME_BYTES */
#include "ui/ui.h"

/* How much taller a panel's formula is than the style's ordinary words
 * (capitals' height against capitals' height). */
#define UI_FORMULA_SCALE 1.25f

/* What one call found: where the formula and its named parts are in the
 * picture (logical units), and the part under the pointer. A plain value
 * the caller owns; every field is written by each call. */
typedef struct UiFormula {
    UiRect box;                                   /* the whole formula (w 0: it was not placed or is empty) */
    UiRect part[FORMULA_MAX_PARTS];               /* each named part's box, in the markup's order */
    char   name[FORMULA_MAX_PARTS][FORMULA_NAME_BYTES];   /* ...and its name */
    int    parts;                                 /* how many */
    int    hover;                                 /* the part under the pointer, an index, or -1 (always -1 in a frame's pass) */
    float  size;                                  /* the capitals' height it was drawn at */
    bool   ok;                                    /* false: malformed markup, shown as plain text */
    bool   spare[3];                              /* always false */
} UiFormula;

/* The formula 'markup' as whole rows of the open panel (never a column of
 * a ui_row), centred. 'lit': the name of the parts to light up, or NULL.
 * 'out' (may be NULL) is filled as above. With no panel open it does
 * nothing and '*out' is zeroed with hover -1. */
void ui_formula(Ui *ui, const char *markup, const char *lit, UiFormula *out);

/* The same with no panel: capitals 'size' units tall (times the
 * interface's scale, ui_set_scale), the formula's top at pos.y and pos.x
 * its left edge, middle or right edge by 'align'; at most 'max_width' wide
 * (0: any width). It is not a row of anything and takes no place. */
void ui_formula_at(Ui *ui, Vec2 pos, FontAlign align, float max_width, float size, const char *markup, const char *lit,
                   UiFormula *out);

/* The box round every part called 'name' in '*out' (may be NULL). False
 * when 'f' holds no such part. */
bool ui_formula_part(const UiFormula *f, const char *name, UiRect *out);

/* The name of the part under the pointer, or NULL: none (and always in a
 * frame's pass). The string is inside '*f'. */
const char *ui_formula_hover(const UiFormula *f);

/* A hover tip (ui/ui_teach.h: ui_tip) for the part called 'part' of the
 * formula just placed: 'text' in a small card beside that part once the
 * pointer has rested on it. Call it after the formula, once for each part
 * that has something to say, in both passes. Nothing when 'f' has no such
 * part. Afterwards the last piece's box (ui_last_box) is the formula's
 * again. */
void ui_formula_tip(Ui *ui, const UiFormula *f, const char *part, const char *text);
