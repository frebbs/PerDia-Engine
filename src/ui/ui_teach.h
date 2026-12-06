/* =============================================================================
 * ui/ui_teach.h: pieces that TEACH: hover tips, sections behind "more", a
 * light on one piece, a coach card that walks a person through, and big
 * card buttons
 *
 * An interface that a newcomer meets needs more than readouts and sliders:
 * it must say what each thing is, keep the deep parts out of the way until
 * asked for, and show where to look. These are pieces of ui/ui.h's kind
 * (immediate mode, called in both passes, the same rules) for that:
 *
 *   ui_tip          words that appear beside the piece just placed when the
 *                   pointer rests on it (UI_TIP_DELAY), or when the keys'
 *                   focus is on it: what it is, what changing it does.
 *   ui_more         a row with an arrow that opens and closes a SECTION:
 *                   the caller puts the section's pieces in only while it
 *                   returns true. The Ui remembers which are open.
 *   ui_spotlight    names one piece (by its label) or panel (by its title)
 *                   to be lit up this pass: a soft pulsing frame round it,
 *                   drawn over everything by ui_end.
 *   ui_coach        a COACH CARD: one step of a guided tour (a title, the
 *                   words, a task with a mark that ticks when done, and
 *                   BACK / NEXT / END), placed beside the lit-up piece.
 *   ui_card_button  a tall button with a title, a line or two under it and
 *                   a badge: a browser's entry.
 *   ui_last_box     the box of the last piece placed, for a caller that
 *                   draws something of its own on it (an icon).
 *
 * THE WORDS. The pieces print no words of their own: the coach card's
 * buttons and its step counter come from a UiCoachWords table the caller
 * may replace (ui_coach_words_default gives English ones).
 *
 * HOW A TIP IS TIMED. The tick's pass notes which tip is under the pointer
 * (the box of the piece placed just before ui_tip) and ui_end counts how
 * long it has stayed there; the frame's pass draws it once that is
 * UI_TIP_DELAY. The words are COPIED into the Ui (at most UI_TIP_CHARS
 * bytes), so they may be a caller's local. A tip never shows while a piece
 * is held (a slider being dragged), nor on a Ui that is not live.
 *
 * Ownership: nothing is allocated. Every text is borrowed for its call (the
 * tip's is copied); the state these pieces keep is inside the Ui (ui.h:
 * tip_id, more_open, coach_key ...).
 *
 * Example (from labs/game/lab_ui_teach.c):
 *     ui_spotlight(ui, s->step == 1 ? "STRENGTH" : NULL);
 *     ui_panel_begin(ui, HUD_TOP_LEFT, MARGIN, MARGIN, WIDTH, "CONTROLS");
 *     (void)ui_slider(ui, "STRENGTH", &set->strength, 0.0f, 1.0f, 0.05f);
 *     ui_tip(ui, "How hard the spring pulls. Stronger: faster swings.");
 *     if (ui_more(ui, "THE MATHS")) ui_paragraph(ui, "F = -k x");
 *     ui_panel_end(ui);
 *     const UiCoach card = { .title = "Try the slider", .text = "...", .task = "Drag STRENGTH up",
 *                            .done = set->strength > 0.5f, .step = 2, .steps = 3 };
 *     switch (ui_coach(ui, &card)) { case UI_COACH_NEXT: ... }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "ui/ui.h"

/* How long the pointer rests on a piece before its tip shows, seconds. */
#define UI_TIP_DELAY 0.45f

/* ---- Tips -------------------------------------------------------------------- */

/* A tip for the piece placed just before (ui_last_box): 'text' (copied, at
 * most UI_TIP_CHARS - 1 bytes) in a small card beside it once the pointer
 * has rested on it for UI_TIP_DELAY, or while the keys' focus is on it.
 * Drawn by ui_end over everything. NULL or "": no tip. */
void ui_tip(Ui *ui, const char *text);

/* ---- Sections ---------------------------------------------------------------- */

/* A row that opens and closes a section: an arrow and 'label'. An acting
 * piece (a click, confirm, right opens, left closes). Returns whether the
 * section is open now: the caller puts its pieces in only then. Which are
 * open is kept in the Ui by the label's id (at most UI_MAX_MORE at once; a
 * new one past that takes the place of the first). */
bool ui_more(Ui *ui, const char *label);

/* Opens or closes the section called 'label' (under the salt in force)
 * from the code: a tour that shows what is inside. */
void ui_more_set(Ui *ui, const char *label, bool open);

/* Whether the section called 'label' is open. */
bool ui_more_is_open(const Ui *ui, const char *label);

/* ---- The spotlight ----------------------------------------------------------- */

/* Lights up, this pass, the piece called 'label' (an acting piece by its
 * label, a readout or bar by its label, a panel by its title; under the
 * salt in force when the piece is called): a pulsing frame round it, drawn
 * by ui_end over everything (still with REDUCE FLASHING). Call it before
 * the pieces; NULL: nothing is lit. The first piece of that name wins. */
void ui_spotlight(Ui *ui, const char *label);

/* After the pieces: whether the lit-up piece was found this pass, and its
 * box in '*out' (may be NULL). */
bool ui_spotlight_box(const Ui *ui, UiRect *out);

/* The box of the last piece placed in this pass (w 0: none yet, or it had
 * no panel); just after a panel with a title opened, its title row. For a
 * caller that draws on a piece: an icon in a button or a title. */
UiRect ui_last_box(const Ui *ui);

/* ---- The coach card ---------------------------------------------------------- */

/* The words of a coach card, the caller's (borrowed for the call). */
typedef struct UiCoachWords {
    const char *step;      /* a printf format for the step and the steps: "STEP %d OF %d" */
    const char *back;      /* "BACK" */
    const char *next;      /* "NEXT" */
    const char *skip;      /* NEXT while a task is not done: "SKIP THIS STEP" */
    const char *finish;    /* NEXT on the last step: "FINISH" */
    const char *close;     /* ends the tour from any step: "END TOUR" */
    const char *task;      /* before the task's words: "YOUR TURN:" */
    const char *done;      /* ...once it is done: "DONE:" */
} UiCoachWords;

/* English words for a coach card. Returned by value. */
UiCoachWords ui_coach_words_default(void);

/* One step of a tour, as the caller has it this pass. */
typedef struct UiCoach {
    const char *title;     /* the step's heading */
    const char *text;      /* what to look at, a paragraph */
    const char *task;      /* NULL: nothing to do; else what to do, shown with a mark that ticks when 'done' */
    const char *extra;     /* NULL: none; else a button of the caller's on its own row ("SKIP THE BASICS") */
    const UiCoachWords *words;   /* NULL: ui_coach_words_default() */
    int   step, steps;     /* 1-based: this step, and how many */
    float width;           /* the card's width at size 1 (0: 470) */
    bool  done;            /* the task is done: NEXT is lit */
    bool  spare[3];        /* always false */
} UiCoach;

/* What the person did to the card this tick. */
typedef enum UiCoachAct {
    UI_COACH_NONE,
    UI_COACH_NEXT,         /* NEXT (or SKIP, or FINISH on the last step) */
    UI_COACH_BACK,
    UI_COACH_CLOSE,        /* END TOUR */
    UI_COACH_EXTRA,        /* the caller's own button */
} UiCoachAct;

/* The card for step 'c' as a panel of its own (a panel left open is closed
 * first), placed beside the piece ui_spotlight lit up this pass (to its
 * right, else its left, else below or above it), or at the bottom middle
 * when nothing is lit: so call it after the pieces it points at. A new
 * step fades and slides in. Returns what was pressed this tick. */
UiCoachAct ui_coach(Ui *ui, const UiCoach *c);

/* ---- Card buttons ------------------------------------------------------------ */

/* A tall button: 'title' (the row's words), 'sub' (may be NULL: up to two
 * lines of smaller words under it) and 'badge' (may be NULL: a short word
 * at the right of the title, in the accent). 'selected' marks it with the
 * accent. True on the tick it is clicked or confirmed. Its id is the
 * title's (two cards with one title need a salt). */
bool ui_card_button(Ui *ui, const char *title, const char *sub, const char *badge, bool selected);
