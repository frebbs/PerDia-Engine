/* =============================================================================
 * ui/ui_internal.h: what the interface's own files share (not for a game)
 *
 * ui/ui.h is cut into files by job (ui.c the passes and the pointer, keys
 * and focus; ui_layout.c panels and rows; ui_style.c the styles and ALL
 * text; ui_pieces.c the reading pieces; ui_act.c the acting ones;
 * ui_text.c a paragraph; ui_pin.c the pins; ui_style_file.c a style as
 * text), and ui/ui_screen.h's screen is built on the same seams. The
 * functions here are the seams between those files: a row's place, a
 * piece's touch, the one way words are drawn and measured, flat boxes. A
 * game or a host includes ui/ui.h and never this.
 *
 * Pattern: every function takes the Ui of the pass in progress (between
 * ui_begin and ui_end). Drawing ones do nothing in a pass with no renderer
 * (ui->r == NULL), so a piece is written once and serves both passes.
 * Nothing is owned or kept: a UiRect and a UiTouch are plain values.
 *
 * Example (from src/ui/ui_act.c): a button, whole:
 *     const UiRect at = ui_internal_place(ui, ui_internal_row(ui));
 *     const UiTouch t = ui_internal_touch(ui, ui_id(ui, label), at);
 *     ui_internal_back(ui, at, &t);
 *     ui_internal_text(ui, label, vec2(at.x + at.w * 0.5f, ui_internal_text_y(at, size)), size,
 *                      FONT_ALIGN_CENTER, ui->style.text, at.w - size);
 *     return t.clicked;
 * ============================================================================= */
#pragma once

#include "render/font.h"   /* FontAlign */
#include "render/sdffont.h" /* SdfSpan: one line of wrapped words */
#include "ui/ui.h"

/* (A UiRect, a box in the picture, is ui.h's: the Ui keeps a few. w 0: no
 * place, as a piece called with no panel open gets.) */

/* What happened to one acting piece this pass. In a frame's pass only
 * hot, focus and active are set (as the last tick left them); with a Ui
 * that is not live (ui_set_enabled) every field is false in both passes. */
typedef struct UiTouch {
    bool hot;          /* the pointer is on it */
    bool focus;        /* the keys act on it */
    bool active;       /* the button went down on it and is still held */
    bool pressed;      /* ...on this very tick */
    bool clicked;      /* it was clicked (pressed and let go on it) or confirmed this tick */
    bool by_pointer;   /* that was a click: the pointer's place says where */
    int  adjust;       /* left / right (or adjust) fired with the focus on it: -1 / +1, else 0 */
} UiTouch;

/* ---- ui.c ---- */

/* The scale everything is laid out at: the Ui's own (ui_set_scale) times
 * style.large_scale with the large HUD. */
float ui_internal_scale(const Ui *ui);

/* Counts a piece (Ui.pieces); every piece calls it once. */
void ui_internal_count(Ui *ui);

/* The acting piece 'id' at 'at': moves hot, active and the focus as this
 * tick's input says (a tick's pass), and tells the piece what to do and
 * how to look. Call it once a piece a pass, in the pieces' order. */
UiTouch ui_internal_touch(Ui *ui, Uint32 id, UiRect at);

/* Remembers 'box' as taken in this pass (a closed panel, a pin's label):
 * the pins called later keep clear of it. Past UI_MAX_TAKEN boxes it is
 * not remembered. */
void ui_internal_take(Ui *ui, UiRect box);

/* True when the point is inside the box (its right and bottom edges are
 * outside, so two boxes side by side never both hold a point). */
bool ui_internal_inside(UiRect at, float x, float y);

/* The piece 'id' was laid out at 'at': if it is the one ui_spotlight
 * named, its box is remembered for the light and the coach card. */
void ui_internal_spot(Ui *ui, Uint32 id, UiRect at);

/* ---- ui_layout.c ---- */

/* The next piece's box, 'height' tall, in the open panel: the whole row,
 * or the next column of a ui_row. w is 0 when no panel is open (the piece
 * then returns at once). */
UiRect ui_internal_place(Ui *ui, float height);

/* The heights of a row of ordinary words and of an acting piece's row, at
 * the scale in force. */
float ui_internal_line(const Ui *ui, float size);
float ui_internal_row(const Ui *ui);

/* How wide a whole row of the open panel is (0: no panel is open), and how
 * far its rows have come: the top of the next row, below the panel's top. */
float ui_internal_width(const Ui *ui);
float ui_internal_depth(const Ui *ui);

/* ---- ui_teach.c ---- */

/* The end of a pass for the teaching pieces: a tick's pass times the tip
 * under the pointer; a frame's draws the spotlight and the tip over
 * everything else. Called by ui_end after the last panel closed. */
void ui_internal_teach_end(Ui *ui);

/* The open panel was moved by 'move' as it closed: boxes found in it go
 * with it. Called by ui_panel_end. */
void ui_internal_teach_shift(Ui *ui, Vec2 move);

/* ---- ui_text.c ---- */

/* 'text' broken for 'width' at 'size' in the style's face: at most 'max'
 * lines written to 'out' (the caller's array), the number written returned. */
int ui_internal_wrap(const Ui *ui, const char *text, float size, float width, SdfSpan *out, int max);

/* ---- ui_style.c ---- */

/* The width of 'text' at 'size' in the style's face (logical units). */
float ui_internal_text_width(const Ui *ui, const char *text, float size);

/* Draws 'text' in the style's face with its top (the cap height) at pos.y,
 * pos.x its left edge, middle or right edge by 'align'. 'max_width' above
 * 0: a text wider than that is drawn smaller so it fits. Every word of the
 * interface goes through here. */
void ui_internal_text(Ui *ui, const char *text, Vec2 pos, float size, FontAlign align, Color color, float max_width);

/* The y to hand ui_internal_text so words of 'size' sit in the middle of 'at'. */
float ui_internal_text_y(UiRect at, float size);

/* The first 'length' bytes of 'text' (stopping early at a '\0') as one
 * line, as ui_internal_text draws: one line of a wrapped paragraph. */
void ui_internal_span(Ui *ui, const char *text, int length, Vec2 pos, float size, FontAlign align, Color color);

/* The style's colour for 'role' (ui.h: UiRole); one out of range: the
 * ordinary words'. */
Color ui_internal_role(const Ui *ui, UiRole role);

/* A filled box with round corners of 'radius' (0 or less: square). */
void ui_internal_round_box(Ui *ui, UiRect at, float radius, Color color);

/* A filled box, and a line 'width' thick just inside a box's edge. */
void ui_internal_box(Ui *ui, UiRect at, Color color);
void ui_internal_frame(Ui *ui, UiRect at, float width, Color color);

/* An acting piece's own background and, in focus, its frame: brighter
 * while hot, brighter still while active. Nothing at all when the Ui is
 * not live: the piece is then a readout. */
void ui_internal_back(Ui *ui, UiRect at, const UiTouch *t);
