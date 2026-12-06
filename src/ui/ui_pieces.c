/* =============================================================================
 * ui/ui_pieces.c: the interface's READING pieces (see ui.h)
 *
 * Each piece is the same three steps: ask the layout for its box
 * (ui_internal_place: the next row of the open panel, or a column of it),
 * leave if there is none, and draw into the box in the style's colours.
 * The drawing calls do nothing in a tick's pass (no renderer), so a
 * reading piece costs a tick only its place in the layout, which the
 * pieces after it need.
 * ============================================================================= */

#include "ui/ui_internal.h"

#include <SDL3/SDL.h>

/* One row of words: 'size' is the style's (unscaled). */
static void text_row(Ui *ui, const char *text, float size, Color color)
{
    ui_internal_count(ui);
    const float scaled = size * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_line(ui, size));
    if (at.w <= 0.0f) return;
    ui_internal_text(ui, text, vec2(at.x, ui_internal_text_y(at, scaled)), scaled, FONT_ALIGN_LEFT, color, at.w);
}

void ui_heading(Ui *ui, const char *text)
{
    text_row(ui, text, ui->style.text_heading, ui->style.heading);
}

void ui_label(Ui *ui, const char *text)
{
    text_row(ui, text, ui->style.text_body, ui->style.text);
}

void ui_note(Ui *ui, const char *text, UiRole role)
{
    text_row(ui, text, ui->style.text_small, ui_internal_role(ui, role));
}

void ui_value(Ui *ui, const char *label, const char *value)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_body));
    if (at.w <= 0.0f) return;
    ui_internal_spot(ui, ui_id(ui, label), at);   /* a readout lit up by its label */
    const float y = ui_internal_text_y(at, size);
    /* The value keeps its size if it can: it gets what it needs (at most
     * two thirds of the row) and the label fits into the rest. */
    const float value_width = SDL_min(ui_internal_text_width(ui, value != NULL ? value : "", size), at.w * 0.66f);
    ui_internal_text(ui, label, vec2(at.x, y), size, FONT_ALIGN_LEFT, ui->style.dim, at.w - value_width - size);
    ui_internal_text(ui, value, vec2(at.x + at.w, y), size, FONT_ALIGN_RIGHT, ui->style.value, value_width);
}

void ui_bar(Ui *ui, const char *label, float share, float low)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    const UiRect at = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_body));
    if (at.w <= 0.0f) return;
    ui_internal_spot(ui, ui_id(ui, label), at);
    share = SDL_clamp(share, 0.0f, 1.0f);
    /* The words take the left 45% of the row, the bar the right half. */
    ui_internal_text(ui, label, vec2(at.x, ui_internal_text_y(at, size)), size, FONT_ALIGN_LEFT, ui->style.dim, at.w * 0.45f);
    const UiRect bar = { at.x + at.w * 0.5f, at.y + (at.h - size * 0.7f) * 0.5f, at.w * 0.5f, size * 0.7f };
    ui_internal_box(ui, bar, ui->style.bar_back);
    const Color fill = (low > 0.0f && share < low) ? ui->style.warn : ui->style.bar_fill;
    ui_internal_box(ui, (UiRect){ bar.x, bar.y, bar.w * share, bar.h }, fill);
}

void ui_prompt(Ui *ui, const char *key, const char *what)
{
    ui_internal_count(ui);
    const float s = ui_internal_scale(ui);
    const float size = ui->style.text_small * s;
    const UiRect at = ui_internal_place(ui, ui_internal_line(ui, ui->style.text_small) + 4.0f * s);
    if (at.w <= 0.0f) return;
    /* The key's box: as wide as its name and a margin, at most half the row. */
    const float key_width = SDL_min(ui_internal_text_width(ui, key != NULL ? key : "", size) + size * 1.2f, at.w * 0.5f);
    const UiRect box = { at.x, at.y, key_width, at.h };
    const float y = ui_internal_text_y(at, size);
    ui_internal_box(ui, box, ui->style.bar_back);
    ui_internal_frame(ui, box, SDL_max(ui->style.edge_width * 0.5f, 1.0f) * s, ui->style.panel_edge);
    ui_internal_text(ui, key, vec2(box.x + box.w * 0.5f, y), size, FONT_ALIGN_CENTER, ui->style.value, box.w - size * 0.6f);
    ui_internal_text(ui, what, vec2(box.x + box.w + size * 0.7f, y), size, FONT_ALIGN_LEFT, ui->style.text,
                     at.w - box.w - size * 0.7f);
}

void ui_text_at(Ui *ui, HudAnchor anchor, float margin_x, float margin_y, const char *text, UiRole role)
{
    ui_internal_count(ui);
    const float size = ui->style.text_body * ui_internal_scale(ui);
    Vec2 at = hud_place(anchor, margin_x, margin_y);
    /* The words' TOP is asked for: from a top anchor they hang below the
     * margin, from a bottom one they stand on it, in the middle row they
     * are centred on it (ui/hud.h's hud_text does the same). */
    switch (hud_row(anchor)) {
    case 0:  break;
    case 2:  at.y -= size; break;
    default: at.y -= size * 0.5f; break;
    }
    ui_internal_text(ui, text, at, size, hud_align(anchor), ui_internal_role(ui, role), 0.0f);
}
