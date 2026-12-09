/* =============================================================================
 * ui/ui_formula.c: the interface's formula pieces (see ui_formula.h)
 *
 * Both pieces do the same three things: LAY the formula out (pure:
 * render/formula.h, the same in a tick's pass as in a frame's, so the rows
 * after it land in the same place), NOTE where it and its named parts are
 * and which part the pointer is on, and, in a pass with a renderer, DRAW
 * it. The laid-out Formula is a local of about 16 KB: on the stack for the
 * call, gone when it returns; what the caller keeps is the small UiFormula.
 * ============================================================================= */

#include "ui/ui_formula.h"

#include <SDL3/SDL.h>
#include "ui/ui_internal.h"
#include "ui/ui_teach.h"

/* Room above and below a panel's formula, in capitals' heights of it. */
static const float ROW_PAD = 0.45f;
/* A pointer this close to a part counts as on it (a share of the size): a
 * single thin letter is a small target. */
static const float HOVER_PAD = 0.12f;

/* Fills '*out' from the formula 'f' drawn with its corner at 'at', finds
 * the part under the pointer, and draws. */
static void place(Ui *ui, const Formula *f, Vec2 at, const char *lit, UiFormula *out)
{
    UiFormula found;
    SDL_zero(found);
    found.box = (UiRect){ at.x, at.y, f->width, f->height };
    found.size = f->size;
    found.ok = f->ok;
    found.parts = f->part_count;
    found.hover = -1;
    for (int i = 0; i < f->part_count; i++) {
        found.part[i] = (UiRect){ at.x + f->parts[i].x, at.y + f->parts[i].y, f->parts[i].w, f->parts[i].h };
        SDL_strlcpy(found.name[i], f->parts[i].name, sizeof found.name[i]);
    }
    if (ui->acting && ui->pointer_live && !ui->disabled && ui_internal_visible(ui, ui->in.pointer_y)) {
        found.hover = formula_part_at(f, ui->in.pointer_x - at.x, ui->in.pointer_y - at.y, HOVER_PAD * f->size);
    }
    if (out != NULL) *out = found;   /* a struct assignment copies the whole value */
    if (ui->r != NULL && !ui_internal_culled(ui, at.y, at.y + f->height)) formula_draw(ui->r, f, at, ui->style.text, lit, ui->style.accent);
}

void ui_formula(Ui *ui, const char *markup, const char *lit, UiFormula *out)
{
    if (out != NULL) {
        SDL_zerop(out);
        out->hover = -1;
    }
    if (!ui->panel.open || markup == NULL || markup[0] == '\0') return;
    ui_internal_count(ui);
    ui_gap(ui, 0.0f);   /* ends a row of columns left unfilled: a formula takes whole rows */
    const float size = ui->style.text_body * UI_FORMULA_SCALE * ui_internal_scale(ui);
    const float width = ui_internal_width(ui);
    Formula f;
    (void)formula_layout(&f, markup, size, width);
    const float pad = ROW_PAD * f.size;
    const UiRect at = ui_internal_place(ui, f.height + 2.0f * pad);
    if (at.w <= 0.0f) return;
    UiFormula found;
    place(ui, &f, vec2(at.x + (at.w - f.width) * 0.5f, at.y + pad), lit, &found);
    UiRect part;
    if (lit != NULL && ui_formula_part(&found, lit, &part)) {
        /* In a panel that scrolls, the lit part is brought into view once, when it lights up (ui/ui_scroll.h). */
        ui_internal_reveal(ui, ui_id(ui, lit) ^ 0xF0E3A1A5u, part);
    }
    if (out != NULL) *out = found;
}

void ui_formula_at(Ui *ui, Vec2 pos, FontAlign align, float max_width, float size, const char *markup, const char *lit,
                   UiFormula *out)
{
    if (out != NULL) {
        SDL_zerop(out);
        out->hover = -1;
    }
    if (markup == NULL || markup[0] == '\0') return;
    ui_internal_count(ui);
    Formula f;
    (void)formula_layout(&f, markup, size * ui_internal_scale(ui), max_width);
    if (align == FONT_ALIGN_CENTER) pos.x -= f.width * 0.5f;
    else if (align == FONT_ALIGN_RIGHT) pos.x -= f.width;
    place(ui, &f, pos, lit, out);
    ui->last_box = (UiRect){ pos.x, pos.y, f.width, f.height };
    ui->last_touch = 0u;
}

bool ui_formula_part(const UiFormula *f, const char *name, UiRect *out)
{
    if (f == NULL || name == NULL) return false;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    bool found = false;
    for (int i = 0; i < f->parts; i++) {
        if (SDL_strcmp(f->name[i], name) != 0) continue;
        const UiRect b = f->part[i];
        x0 = found ? SDL_min(x0, b.x) : b.x;
        y0 = found ? SDL_min(y0, b.y) : b.y;
        x1 = found ? SDL_max(x1, b.x + b.w) : b.x + b.w;
        y1 = found ? SDL_max(y1, b.y + b.h) : b.y + b.h;
        found = true;
    }
    if (found && out != NULL) *out = (UiRect){ x0, y0, x1 - x0, y1 - y0 };
    return found;
}

const char *ui_formula_hover(const UiFormula *f)
{
    return f != NULL && f->hover >= 0 && f->hover < f->parts ? f->name[f->hover] : NULL;
}

void ui_formula_tip(Ui *ui, const UiFormula *f, const char *part, const char *text)
{
    UiRect box;
    if (f == NULL || f->box.w <= 0.0f || !ui_formula_part(f, part, &box)) return;
    /* ui_tip speaks for "the piece placed just before": for the length of
     * the call that piece is the part's box, made a little larger as the
     * hover's is. Then the formula's own box is the last piece's again. */
    const float pad = HOVER_PAD * f->size;
    const UiRect whole = ui->last_box;
    const Uint32 touch = ui->last_touch;
    ui->last_box = (UiRect){ box.x - pad, box.y - pad, box.w + 2.0f * pad, box.h + 2.0f * pad };
    ui->last_touch = 0u;   /* a reading piece: the keys' focus never calls its tip */
    ui_tip(ui, text);
    ui->last_box = whole;
    ui->last_touch = touch;
}
