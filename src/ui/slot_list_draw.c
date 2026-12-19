/* =============================================================================
 * ui/slot_list_draw.c: the list of save slots: its drawing (see slot_list.h)
 *
 * In the theme's colours and face (ui/theme.h), so it restyles with every
 * other screen: a row is a band (UiTheme.row_panel); the one under the cursor
 * has the theme's frame colour round it and a short tab in the selected
 * colour at its left end. Each row says "SLOT 2" at the left, then its two
 * lines. The question, when open, is a darker panel under the rows with the
 * slot, a note and the NO and YES boxes.
 *
 *     | SLOT 1    LEVEL 2  THE TUNNELS                           |
 *     |           NORMAL   TIME 0:42:10   2026-12-03             |
 *     | SLOT 2    EMPTY                                          |
 *       OVERWRITE SLOT 1?   WHAT IS STORED THERE IS LOST    NO  YES
 *
 * A list opened as a plain question (SLOT_LIST_ASK) has no rows: only that
 * panel, with the game's own two lines.
 *
 * It only reads the SlotList. Every place comes from slot_list.h's measures
 * and the box the caller placed it in.
 * ============================================================================= */
#include "ui/slot_list.h"

#include <stdio.h>      /* snprintf */
#include <SDL3/SDL.h>
#include "core/words.h"       /* GAME_WORD_SLOT_* */
#include "render/layer.h"
#include "render/neon.h"      /* color_with_alpha */
#include "ui/screen_layout.h" /* screen_text: words in the theme's face and layer */
#include "ui/theme.h"

enum { SIZE = 26, SMALL = 18 };   /* a row's first line, its second (units) */

/* The outline of a box. */
static void outline(Renderer *r, ScreenBox b, float width, Color c)
{
    renderer_line(r, vec2(b.x, b.y), vec2(b.x + b.w, b.y), width, c);
    renderer_line(r, vec2(b.x, b.y + b.h), vec2(b.x + b.w, b.y + b.h), width, c);
    renderer_line(r, vec2(b.x, b.y), vec2(b.x, b.y + b.h), width, c);
    renderer_line(r, vec2(b.x + b.w, b.y), vec2(b.x + b.w, b.y + b.h), width, c);
}

/* A band filling a box (renderer_rect takes the MIDDLE). */
static void band(Renderer *r, ScreenBox b, Color c)
{
    renderer_rect(r, vec2(b.x + b.w * 0.5f, b.y + b.h * 0.5f), b.w, b.h, c);
}

/* The colour of a row's first line: by what the slot is, selected when under the cursor. */
static Color title_color(const SlotListRow *row, bool chosen)
{
    const UiTheme *t = ui_theme();
    if (row->status == SLOT_DAMAGED || row->status == SLOT_TOO_NEW) return t->warning;
    if (row->status == SLOT_EMPTY) return chosen ? t->hint : t->empty;
    return chosen ? t->selected : t->item;
}

/* One row. */
static void draw_row(Renderer *r, const SlotList *l, int i)
{
    const UiTheme *t = ui_theme();
    const SlotListRow *row = &l->rows[i];
    const ScreenBox b = slot_list_row_box(l, i);
    const bool chosen = i == l->cursor && !l->confirm;
    band(r, b, chosen ? color_with_alpha(t->row_panel, SDL_min(t->row_panel.a * 1.6f, 1.0f)) : t->row_panel);
    if (chosen) {
        outline(r, b, t->line_width, color_with_alpha(t->line, 0.7f));
        renderer_rect(r, vec2(b.x + 3.0f, b.y + b.h * 0.5f), 6.0f, b.h, t->selected);   /* the tab at its left end */
    }
    char text[SLOT_LIST_LINE + 16];
    (void)snprintf(text, sizeof text, "%s %d", GAME_WORD_SLOT, row->number);   /* never writes past 'sizeof text' */
    screen_text(r, text, vec2(b.x + (float)SLOT_LIST_INSET, b.y + (b.h - (float)SIZE) * 0.5f), (float)SIZE, FONT_ALIGN_LEFT,
                chosen ? t->selected : t->hint);

    /* The second line: why the row was refused just now, or its detail. */
    const char *second = row->detail;
    Color second_color = t->subtitle;
    const char *why = slot_list_refusal(l, i);
    if (l->refused == i && l->refused_age < SLOT_LIST_REFUSAL_SECONDS && why != NULL) {
        second = why;
        second_color = t->warning;
    }
    const float gap = (float)SMALL * 0.9f, x = b.x + (float)SLOT_LIST_TEXT_X;
    const float top = second[0] != '\0' ? b.y + (b.h - (float)SIZE - gap - (float)SMALL) * 0.5f : b.y + (b.h - (float)SIZE) * 0.5f;
    screen_text(r, row->title, vec2(x, top), (float)SIZE, FONT_ALIGN_LEFT, title_color(row, chosen));
    if (second[0] != '\0') screen_text(r, second, vec2(x, top + (float)SIZE + gap), (float)SMALL, FONT_ALIGN_LEFT, second_color);
}

/* The question under the rows: is the chosen slot to be written over? */
static void draw_confirm(Renderer *r, const SlotList *l)
{
    const UiTheme *t = ui_theme();
    const ScreenBox b = slot_list_confirm_box(l);
    band(r, b, color_with_alpha(t->panel, 0.92f));
    outline(r, b, t->line_width, color_with_alpha(t->warning, 0.9f));
    char text[SLOT_LIST_LINE + 32];
    const bool ask = l->mode == SLOT_LIST_ASK;
    if (ask) (void)snprintf(text, sizeof text, "%s", l->question);
    else (void)snprintf(text, sizeof text, "%s %s %d?", GAME_WORD_SLOT_OVERWRITE, GAME_WORD_SLOT, l->rows[l->cursor].number);
    const float gap = (float)SMALL * 0.9f, top = b.y + (b.h - (float)SIZE - gap - (float)SMALL) * 0.5f, x = b.x + (float)SLOT_LIST_INSET;
    screen_text(r, text, vec2(x, top), (float)SIZE, FONT_ALIGN_LEFT, t->warning);
    screen_text(r, ask ? l->note : GAME_WORD_SLOT_OVERWRITE_NOTE, vec2(x, top + (float)SIZE + gap), (float)SMALL, FONT_ALIGN_LEFT, t->hint);
    const char *const answers[2] = { GAME_WORD_SLOT_NO, GAME_WORD_SLOT_YES };
    for (int a = 0; a < 2; a++) {
        const ScreenBox ab = slot_list_answer_box(l, a);
        const bool on = l->confirm_cursor == a;
        if (on) outline(r, ab, t->line_width, color_with_alpha(t->line, 0.7f));
        screen_text(r, answers[a], vec2(ab.x + ab.w * 0.5f, ab.y + (ab.h - (float)SIZE) * 0.5f), (float)SIZE, FONT_ALIGN_CENTER,
                    on ? t->selected : t->hint);
        if (on) renderer_line(r, vec2(ab.x + 20.0f, ab.y + ab.h - 6.0f), vec2(ab.x + ab.w - 20.0f, ab.y + ab.h - 6.0f), 3.0f, t->selected);
    }
}

void slot_list_draw(Renderer *r, const SlotList *l, float time)
{
    (void)time;   /* the cursor does not pulse: the theme's own line work is steady */
    if (l->area.w <= 0.0f) return;
    /* The bands and lines go where the theme puts its words (the scene, bloomed, or the interface's layer, crisp); the layer in force is put back. */
    const RenderLayer before = renderer_set_layer(r, ui_theme()->layer);
    for (int i = 0; i < l->count; i++) draw_row(r, l, i);
    if (l->confirm) draw_confirm(r, l);
    renderer_set_layer(r, before);
}
