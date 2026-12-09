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

/* The slot that remembers panel 'id' (its height, its scroll), or NULL. A
 * pointer into the Ui's own table: valid as long as the Ui is. */
UiPanelSlot *ui_internal_slot(Ui *ui, Uint32 id);

/* ---- ui_number.c ---- */

/* A slider's or a stepper's number, as its number part sees it (a plain
 * value made by the piece every pass; 'shown' is BORROWED for the call). */
typedef struct UiNumberPart {
    double      min, max;   /* the range */
    double      step;       /* the step from min (0 or less: any value) */
    double      origin;     /* where a held key's big steps count their round multiples from */
    double      value;      /* the value now */
    const char *shown;      /* the value as the piece prints it: what its text field opens with */
    UiRect      box;        /* where the number is: pressed and scrubbed there, double-clicked to type */
    UiRect      field;      /* where its text field is drawn when open (as wide as the piece wants) */
} UiNumberPart;

/* The start and the end of a tick's pass for the numbers (ui/ui_number.h):
 * BEGIN, after the input is copied: an open field takes Enter, Esc, the
 * directions and the pages. END, before ui_wants_keys is settled: a field
 * whose piece was not called closes, and the pointer's shape is set. */
void ui_internal_number_begin(Ui *ui);
void ui_internal_number_end(Ui *ui);

/* The number part of piece 'id' this pass: a press on p->box, a scrub, a
 * double click or Enter that opens the field, the field's typing. True
 * when it used this tick's pointer or keys: the piece then does nothing
 * else with them (no click, no step), and '*out' is the value it asks for
 * (p->value when none). False in a frame's pass. */
bool ui_internal_number(Ui *ui, Uint32 id, const UiTouch *t, const UiNumberPart *p, double *out);

/* Draws piece 'id''s open text field in 'field' (a frame's pass). True
 * when the field is open (in either pass): the piece then draws no number
 * of its own there. */
bool ui_internal_number_field(Ui *ui, Uint32 id, UiRect field);

/* A stepper's ARROWS held: 'under' is the arrow under the pointer this
 * tick (-1, +1, 0 none). Returns the direction to step this tick: a click
 * that did not repeat (on its release), or a repeat while held, after
 * UI_REPEAT_DELAY every UI_REPEAT_INTERVAL; '*held' is then how long it has
 * been held, for ui_hold_multiplier (0 for a click). */
int ui_internal_arrows(Ui *ui, Uint32 id, const UiTouch *t, int under, float *held);

/* The WHEEL's whole notches for the number 'id' under the pointer ('hot'),
 * a touchpad's parts carried from tick to tick until they make one. Takes
 * the wheel from the panel when there is any. */
int ui_internal_wheel(Ui *ui, Uint32 id, bool hot);

/* ---- ui_scroll.c ---- */

/* A panel's scrolled part (ui/ui_scroll.h). OPEN, after its title: its rows
 * start scrolled as 'slot' (the pass before's, may be NULL) says, and the
 * renderer's clip for them is put in force. FULL: how tall the panel's rows
 * make it, foot included. FIT: the height it is given (FULL, or its room).
 * FINISH, once its box is settled: the clip's box, the scroll bar, the
 * scroll moved (a tick's pass). WHEEL, at ui_end: the wheel scrolls the
 * last panel under the pointer. RESET: panel 'id' back at its top. */
void ui_internal_scroll_open(Ui *ui, const UiPanelSlot *slot);
float ui_internal_scroll_full(Ui *ui);
float ui_internal_scroll_fit(const Ui *ui, float full);
void ui_internal_scroll_finish(Ui *ui, UiRect box, float full);
void ui_internal_scroll_wheel(Ui *ui);
void ui_internal_scroll_reset(Ui *ui, Uint32 id);

/* Whether a point at height 'y' of the open panel is in its part that
 * shows (always, in a panel that does not scroll or in its foot): the
 * pointer counts on a piece only there. */
bool ui_internal_visible(const Ui *ui, float y);

/* Whether a shape from 'y0' to 'y1' lies wholly outside the open panel's
 * part that shows: it is not drawn at all (the clip would hide it). */
bool ui_internal_culled(const Ui *ui, float y0, float y1);

/* 'at' cut to the part of the open panel that shows (a thin box at its
 * edge when none of it does): where a light on a piece is drawn. */
UiRect ui_internal_seen(const Ui *ui, UiRect at);

/* Scrolls the open panel so that 'at' shows (a tick's pass only). 'key' 0:
 * now; otherwise only the first pass in a row that asks with that key (a
 * light that came to the piece: the person may scroll away after). */
void ui_internal_reveal(Ui *ui, Uint32 key, UiRect at);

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
 * lines (and at most 33) written to 'out' (the caller's array), the number
 * written returned. */
int ui_internal_wrap(const Ui *ui, const char *text, float size, float width, SdfSpan *out, int max);

/* How many lines the whole of 'text' needs, broken the same way. */
int ui_internal_wrap_count(const Ui *ui, const char *text, float size, float width);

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
