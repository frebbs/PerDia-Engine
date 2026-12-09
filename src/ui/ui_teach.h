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
 *   ui_spotlight_at the same light on a box the CALLER gives this pass,
 *   ui_point_at     or on a point (rings round it): a place that is no
 *                   piece of the interface, such as a point of a 3D world
 *                   the caller projected, or a place on a graph.
 *   ui_coach        a COACH CARD: one step of a guided tour (a title, the
 *                   words, a task with a mark that ticks when done, and
 *                   BACK / NEXT / END), placed beside the lit-up piece,
 *                   with an ARROW from the card to it.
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
 * THE ARROW. A light says "this one"; an arrow says "here", and is what
 * a newcomer's eye follows from the words to the thing. When a coach card
 * is shown and something is lit this pass, ui_end draws an arrow over
 * everything, on the straight line between the two centres: its tail at
 * the card's edge, its head just outside the light's frames. It is the
 * style's accent with a thin rim of the opposite lightness, so it reads
 * on a dark and on a light picture, and its head nods a few units towards
 * the target in time with the light (held still with REDUCE FLASHING).
 * Where it goes is a pure function, ui_arrow_plan, so it can be tested
 * and a caller can draw an arrow of its own. On purpose:
 *   - nothing lit, the target under the card, or too close to it for an
 *     arrow to fit: no arrow;
 *   - a target that lies wholly BEYOND the picture: the arrow points
 *     towards it and stops at the picture's edge ("it is over there");
 *     one partly in the picture is pointed at where it shows;
 *   - UiCoach.no_arrow turns it off for a step (a step that lights a
 *     whole panel may read better without).
 *
 * A FREE TARGET MOVES. ui_spotlight_at and ui_point_at take the place
 * anew in every pass, so the light and the arrow's head are where the
 * caller's point is in that very pass: no lag. The CARD does not chase it:
 * it is placed beside the target once, then stands still while the target
 * stays clear of it and within reach, and only the arrow swings (a card
 * that swam about could not be read, nor its buttons clicked). A target
 * that comes at the card pushes it away; one that goes far is followed.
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
 * and a step that points into the world (the caller's own point, each pass):
 *     ui_point_at(ui, block.x, block.y, 62.0f);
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

/* Lights up, this pass, the box 'at' of the picture (logical units): a
 * place that is no piece, the caller's own (a part of its world, of a
 * graph). Lit, pointed at and stood beside as a piece is. Call it in both
 * passes with the place as it is in that pass, anywhere before ui_coach;
 * it takes the place of ui_spotlight's piece (the later call wins). A box
 * with no width or height: nothing is lit. */
void ui_spotlight_at(Ui *ui, UiRect at);

/* The same for a POINT (x, y) of the picture: rings of 'radius' round it
 * (logical units, not scaled; 0 or less: 14 times the interface's scale),
 * and the arrow's head stops just outside them. */
void ui_point_at(Ui *ui, float x, float y, float radius);

/* After the pieces: whether the lit-up piece was found this pass (or a
 * box or point was given), and its box in '*out' (may be NULL). */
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
    bool  no_arrow;        /* true: no arrow from the card to what is lit, this step */
    bool  spare[2];        /* always false */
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
 * first), placed beside what is lit this pass (ui_spotlight's piece,
 * ui_spotlight_at's box, ui_point_at's point: to its right, else its
 * left, else below or above it), or at the bottom middle when nothing is
 * lit: so call it after the pieces it points at. An arrow goes from the
 * card to what is lit (THE ARROW, above; the card then stands a little
 * further off, to leave it room), unless 'no_arrow'. A new step fades and
 * slides in. Returns what was pressed this tick. */
UiCoachAct ui_coach(Ui *ui, const UiCoach *c);

/* ---- The arrow --------------------------------------------------------------- */

/* Where an arrow from a card to a target goes. A plain value. */
typedef struct UiArrow {
    Vec2 tail;       /* where it starts: on the line between the two centres, just outside the card */
    Vec2 head;       /* its tip: just outside the target (its frames, its rings), or at the picture's edge */
    bool shown;      /* false: there is no arrow (tail and head are then zero) */
    bool beyond;     /* the target lies wholly outside the picture: the head is at the edge it lies beyond */
    bool spare[2];   /* always false */
} UiArrow;

/* The arrow from the box 'card' to the box 'target' (both in the picture's
 * logical units) at the interface's size 'scale' (the clearances grow with
 * it). 'round': the target is a circle in that box (ui_point_at), met on
 * its rim. Pure: no Ui, nothing drawn. Not shown when either box is empty,
 * when the target's middle is under the card, or when less than a short
 * arrow's length (44 units at size 1) lies between the two. */
UiArrow ui_arrow_plan(UiRect card, UiRect target, bool round, float scale);

/* After ui_coach: the arrow of this pass (as ui_end draws it, without the
 * nod) in '*out' (may be NULL), and whether there is one. */
bool ui_coach_arrow(const Ui *ui, UiArrow *out);

/* ---- Card buttons ------------------------------------------------------------ */

/* A tall button: 'title' (the row's words), 'sub' (may be NULL: up to four
 * lines of smaller words under it; longer, the fourth ends in "..." at a
 * word, and the whole text is the card's hover tip) and 'badge' (may be NULL: a short word
 * at the right of the title, in the accent). 'selected' marks it with the
 * accent. True on the tick it is clicked or confirmed. Its id is the
 * title's (two cards with one title need a salt). */
bool ui_card_button(Ui *ui, const char *title, const char *sub, const char *badge, bool selected);
