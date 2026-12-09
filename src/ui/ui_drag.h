/* =============================================================================
 * ui/ui_drag.h: pieces a person ANSWERS with by dragging: cards that are
 * picked up, slots that take them, and a row of cards put in order
 *
 * A lesson asks and the learner answers. Typing an answer needs a keyboard
 * and spelling; DRAGGING one needs neither: the answers lie on the table as
 * CARDS, and the learner puts the right one where it belongs. These are
 * pieces of ui/ui.h's kind (immediate mode, called in both passes, nothing
 * allocated, every word the caller's) for four kinds of exercise:
 *
 *   a gap to fill     a formula with a hole in it and a few cards, one right:
 *                     ui_drag_card for each card, ui_drag_slot_at at the hole;
 *   an order          steps to put in the right order: ui_drag_sort, a row
 *                     (or a column) that reorders as a card is dragged along it;
 *   a thing between   a sign or a unit dropped between two numbers:
 *                     ui_drag_slot, a slot placed in the layout like any piece;
 *   names on things   labels dragged onto parts of the picture (a slider, a
 *                     stretch of a graph, a projected point of a 3D world):
 *                     ui_drag_slot_at with the caller's box, anew each pass.
 *
 * WHO OWNS WHAT. Which card lies in which slot is the CALLER's (an answer is
 * its business: a lesson may want to refuse it, count it, say something).
 * The pieces are told that state in every pass (ui_drag_card's 'home',
 * ui_drag_slot's 'card') and REPORT what the person did: ui_drag_end
 * returns "card C was dropped on slot S", and the caller keeps it or calls
 * ui_drag_reject (a wrong answer: the card shakes and goes back). For the
 * common exercise (N cards, M slots, one right card for each slot) a small
 * helper does the keeping: UiDragAnswer, ui_drag_answer_take, _right.
 * What the pieces keep is only what is in the air: a UiDrag, a plain struct
 * of the caller's, zeroed to start (which card is held, where each card is
 * drawn while it glides).
 *
 *     ui_drag_begin(ui, &drag, CARDS, 4);          // the cards' words, for this pass
 *     ... ui_drag_card / ui_drag_slot / ui_drag_slot_at / ui_drag_sort ...
 *     const UiDragEvent e = ui_drag_end(ui, &drag);   // after the last panel: what happened
 *
 * HOW IT FEELS. Pressed, a card is in the hand: it follows the pointer over
 * everything (ui_drag_end draws what is in the air, so call it after the
 * panels and after ui_coach), and the slot it would fall into lights up.
 * Let go over a slot: it is DROPPED there, and settles in if the caller
 * keeps it. Let go anywhere else: it glides back to where it lay (out of a
 * slot: to its home, UI_DRAG_HOME). A rejected card shakes at the slot and
 * glides back. A card lying in a slot is picked out again the same way.
 *
 * WITHOUT A MOUSE, AND WITHOUT HOLDING A BUTTON. Cards are acting pieces:
 * up / down walk the focus through them. Confirm on a card PICKS IT UP (it
 * is "carried"); the focus then walks the SLOTS (up / down, and left /
 * right from slot to slot), the card hovers at the slot in focus, confirm
 * drops it there, and back (or confirm on the place it came from) puts it
 * back. A TAP on a card with the pointer (pressed and let go without
 * moving) carries it the same way, and a click on a slot drops it: nobody
 * has to hold a button down while moving. In a sortable row the directions
 * move the carried card along the row and confirm sets it down.
 *
 * REDUCED MOTION. With REDUCE FLASHING (ui_set_access, the renderer's
 * style) nothing shakes or pulses: a rejected card stands still in the
 * warning colour for the same moment, and the slot that would accept is
 * lit steadily. UiDrag.still (the caller's switch) also takes the glides
 * away: cards are at once where they belong.
 *
 * WITH THE TEACHING PIECES (ui/ui_teach.h). A card is known by its words
 * and a slot by its name, as every piece is by its label: ui_spotlight(ui,
 * "8") lights the card, ui_spotlight(ui, "GAP") the slot, and the coach
 * card's arrow points at it. ui_tip after a card or a slot gives it a tip.
 *
 * A CARD'S FACE. A card shows its words. ui_drag_set_face asks instead for
 * cards with an EMPTY face of a given size, which the caller draws (a
 * typeset formula, a picture): ui_drag_card_face says where, at the moment
 * the face is to be drawn (just after the card's own call while it lies
 * still; after ui_drag_end while it is in the air).
 *
 * Limits, on purpose: at most UI_DRAG_CARDS cards and UI_DRAG_SLOTS slots
 * in one UiDrag; one UiDrag is ONE exercise (cards with slots, OR one
 * sortable row); two exercises on the screen are two UiDrags. One card is
 * in the hand at a time. Two cards with the same words are told apart (the
 * first keeps the plain name ui_spotlight finds).
 *
 * Ownership: nothing is allocated. The UiDrag is the caller's (zeroed; in a
 * frame's pass hand over a COPY, as with the Ui: ui.h, "STATE THE DRAW MUST
 * NOT WRITE"). The cards' words are BORROWED from ui_drag_begin to
 * ui_drag_end (the UiDrag keeps the pointer for that long and no longer);
 * a slot's name for its call.
 *
 * Example (from labs/game/lab_ui_drag.c, the GAP exercise, and its answer):
 *     static const char *const CARDS[4] = { "6", "8", "9", "5" };
 *     static const int KEY[1] = { 1 };                 // slot 0 wants card 1, the "8"
 *     ui_drag_answer_init(&set->answer, 4, 1, KEY);    // once, when the exercise opens
 *     ...
 *     ui_drag_begin(ui, d, CARDS, 4);
 *     ui_panel_begin(ui, HUD_TOP_CENTRE, 0.0f, TOP, 360.0f, "FILL THE GAP");
 *     ui_row(ui, 2);
 *     ui_value(ui, "", "2 x 2 x 2  =");
 *     ui_label(ui, "");                                // the hole: a box in the empty second column
 *     const UiRect cell = ui_last_box(ui);
 *     const Vec2 size = ui_drag_slot_size(ui, d);
 *     ui_drag_slot_at(ui, d, "GAP", 0, set->answer.in_slot[0],
 *                     (UiRect){ cell.x + 6.0f, cell.y + (cell.h - size.y) * 0.5f, size.x, size.y });
 *     ui_row(ui, 4);
 *     for (int c = 0; c < 4; c++) ui_drag_card(ui, d, c, ui_drag_answer_slot_of(&set->answer, c) < 0);
 *     ui_panel_end(ui);
 *     set->event = ui_drag_end(ui, &set->drag);        // after the panels: what is in the air, over them all
 *     (void)ui_drag_answer_take(&set->answer, &set->drag, set->event, true);   // a wrong card shakes and goes back
 *     right = ui_drag_answer_right(&set->answer);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "ui/ui.h"

/* The most cards and the most slots of one UiDrag. */
enum { UI_DRAG_CARDS = 16, UI_DRAG_SLOTS = 16 };

/* How long a rejected card shakes before it glides back, seconds. */
#define UI_DRAG_SHAKE 0.42f

/* What the person did this tick. */
typedef enum UiDragAct {
    UI_DRAG_NONE,
    UI_DRAG_PICKED,    /* 'card' was picked up (from 'from') */
    UI_DRAG_DROPPED,   /* 'card' was let go on 'slot': keep it there, or ui_drag_reject. In a sortable row: set
                        * down at place 'slot' of the row (the order is already changed) */
    UI_DRAG_HOME,      /* 'card' was let go over no slot, or set on its home place: it lies in no slot now
                        * ('from' 0 or more: empty that slot; -1: it came from home, nothing changes) */
    UI_DRAG_BACK,      /* 'card' was put back where it was picked up (back, or set on the place it came from):
                        * nothing changes. In a sortable row: set down by back, the order as it then is */
} UiDragAct;

/* One tick's report (ui_drag_end). A plain value. */
typedef struct UiDragEvent {
    UiDragAct act;
    int       card;    /* the card it is about, or -1 (UI_DRAG_NONE) */
    int       slot;    /* UI_DRAG_DROPPED: the slot it was let go on; else -1 */
    int       from;    /* the slot the card lay in when it was picked up, or -1: its home */
} UiDragEvent;

/* What is in the air, the caller's: zeroed to start (nothing held, every
 * card where its piece puts it), then only handed to the functions below.
 * Read 'still' and the per-pass boxes through the functions; set 'still'
 * freely. The fields down to 'still' last from pass to pass; the rest are
 * one pass's, written again by ui_drag_begin. */
typedef struct UiDrag {
    const char *const *texts;        /* the cards' words: BORROWED from ui_drag_begin to ui_drag_end, NULL between */
    float  x[UI_DRAG_CARDS];         /* each card's middle as drawn: it glides towards where the card belongs */
    float  y[UI_DRAG_CARDS];
    Uint32 slot_id[UI_DRAG_SLOTS];   /* the slots' ids in the order they were called in the last tick's pass */
    Uint32 known;                    /* bit c: x[c], y[c] hold a place */
    Uint32 slot_full;                /* bit k: the k-th slot called held a card then */
    Uint32 shake;                    /* bit c: card c is shaking (ui_drag_reject) */
    int    slot_calls;               /* how many slots were called then */
    int    hold;                     /* the card in the hand + 1 (0: none) */
    int    from;                     /* the slot it was picked out of + 1 (0: its home) */
    int    over;                     /* the slot it would be dropped into + 1 (0: none; UI_DRAG_SLOTS + 1: its home place) */
    float  shake_time;               /* seconds the shaking still lasts */
    float  grab_x, grab_y;           /* from the held card's middle to the pointer, as it was taken */
    float  press_x, press_y;         /* where the pointer was then: a press let go near there is a tap */
    bool   carried;                  /* in the hand without a button held: by the keys, or after a tap */
    bool   moved;                    /* the pointer left the place it pressed at: a drag, not a tap */
    bool   still;                    /* THE CALLER'S: true: no glides, cards are at once where they belong */
    bool   spare;                    /* always false */

    /* ---- one pass ---- */
    UiRect rest[UI_DRAG_CARDS];      /* where each card lies this pass (w 0: not called) */
    UiRect slot_box[UI_DRAG_SLOTS];  /* each slot's box this pass, by its number (w 0: not called) */
    UiRect home_box;                 /* the carried card's empty home place (w 0: none) */
    Uint32 placed;                   /* bit c: card c was called this pass */
    Uint32 late;                     /* bit c: it is in the air: ui_drag_end draws it */
    int    count;                    /* how many cards 'texts' has */
    int    calls;                    /* slots called so far */
    int    over_next;                /* 'over' as this pass finds it */
    int    held_at;                  /* a sortable row: the held card's place in it */
    float  card_w, card_h;           /* a card's size this pass (all the same) */
    float  face_w, face_h;           /* ui_drag_set_face's size, scaled (0: cards show their words) */
    UiDragEvent event;               /* what ui_drag_end will report */
    bool   sort;                     /* ui_drag_sort was called: the cards are a row to put in order */
    bool   locked;                   /* ui_drag_lock: nothing can be picked up */
    bool   nav_done;                 /* left / right has moved the focus among the slots this pass */
    bool   picked_now;               /* a card was picked up in this pass: the same confirm does not also drop it */
    bool   let_go;                   /* one was let go in this pass: the same press does not pick up another */
    bool   ended;                    /* ui_drag_end has run: ui_drag_card_face answers for the cards in the air */
    bool   spare2[6];                /* always false (the struct ends on a multiple of eight bytes) */
} UiDrag;

/* ---- The pass ---------------------------------------------------------------- */

/* Starts the dragging pieces of this pass, between ui_begin and ui_end:
 * 'cards' are the words of the 'count' cards (at most UI_DRAG_CARDS), a
 * card being known from then on by its number, 0 .. count - 1. Call it
 * before the pieces below, in both passes, with a panel open or none. */
void ui_drag_begin(Ui *ui, UiDrag *d, const char *const *cards, int count);

/* Ends them: draws what is in the air over everything drawn so far (a
 * panel left open is closed first), and returns what the person did this
 * tick (UI_DRAG_NONE in a frame's pass, and when nothing happened). Call
 * it after the last panel and after ui_coach, before ui_end. */
UiDragEvent ui_drag_end(Ui *ui, UiDrag *d);

/* ---- Cards and slots --------------------------------------------------------- */

/* Card 'card' in the layout, like any piece (a row of its own, or a column
 * of a ui_row): its HOME, where it lies until it is put in a slot. 'home'
 * true: it lies here now. False: it lies in a slot (which draws it), and
 * its place here is an empty outline, to which a carried card can be
 * brought back. */
void ui_drag_card(Ui *ui, UiDrag *d, int card, bool home);

/* Slot 'slot' (0 .. UI_DRAG_SLOTS - 1) in the layout, like any piece: a
 * socket a card fits in. 'name' is what it is known by (its id, for
 * ui_spotlight and the focus; never drawn; NULL: its number). 'card': the
 * card that lies in it now, or -1: empty. */
void ui_drag_slot(Ui *ui, UiDrag *d, const char *name, int slot, int card);

/* The same at a box the CALLER gives this pass ('at', the picture's
 * logical units): a gap inside a drawn formula, a place on a graph, the
 * place of a projected point of a 3D world. Call it in both passes with
 * the box as it is in that pass. With a panel open it is drawn in that
 * panel (and moves with it as the panel closes, as a box taken from
 * ui_last_box does); with none, over the picture. The card in it is drawn
 * at its own size, on the box's middle. */
void ui_drag_slot_at(Ui *ui, UiDrag *d, const char *name, int slot, int card, UiRect at);

/* A SORTABLE ROW of all the cards: 'order[i]' is the card at place i
 * ('count' places, the caller's array, a permutation of 0 .. count - 1).
 * 'across' true: side by side on one row; false: one under another. A card
 * dragged along it (or carried with the keys: the directions move it)
 * takes the place it is over and the others make room, at once: 'order' is
 * read in both passes and written only in a tick's pass, on the tick it
 * changed, which is when this returns true. ui_drag_end reports the card
 * set down (UI_DRAG_DROPPED, 'slot' its place). */
bool ui_drag_sort(Ui *ui, UiDrag *d, int *order, int count, bool across);

/* A wrong answer: 'card' shakes for UI_DRAG_SHAKE seconds where it was
 * dropped (in a sortable row: where it lies), in the warning colour, and
 * then glides to wherever the caller's state has it. Call it in the tick's
 * pass, after ui_drag_end. */
void ui_drag_reject(UiDrag *d, int card);

/* From now on in this pass (ui_drag_begin unlocks) no card can be picked
 * up: an exercise that is solved, or not yet open. A card in the hand is
 * not taken away. */
void ui_drag_lock(UiDrag *d, bool locked);

/* Cards with a face the caller draws: every card of this pass is 'w' x 'h'
 * units inside (at size 1; scaled as the interface is) and its words are
 * not drawn (they are still its name). Call it just after ui_drag_begin.
 * 0, 0: cards show their words again. */
void ui_drag_set_face(Ui *ui, UiDrag *d, float w, float h);

/* ---- Reading it ---------------------------------------------------------------- */

/* The card in the hand (held by the pointer or carried), or -1. */
int ui_drag_held(const UiDrag *d);

/* The slot the card in the hand would be dropped into, as of the last
 * tick, or -1. */
int ui_drag_over(const UiDrag *d);

/* True while any card is in the hand, gliding or shaking: a caller that
 * waits for things to come to rest before it moves on. */
bool ui_drag_busy(const UiDrag *d);

/* The size of every card in this pass, and of a slot that fits one (after
 * ui_drag_begin and ui_drag_set_face): for a caller that makes a gap. */
Vec2 ui_drag_card_size(const Ui *ui, const UiDrag *d);
Vec2 ui_drag_slot_size(const Ui *ui, const UiDrag *d);

/* Where card 'card' lies in this pass (its home or its slot, not where it
 * flies), and slot 'slot''s box: after their pieces were called. w 0: not
 * called. For a bot or a test that points at them. */
UiRect ui_drag_card_box(const UiDrag *d, int card);
UiRect ui_drag_slot_box(const UiDrag *d, int slot);

/* Where to draw card 'card''s face NOW, in '*out' (may be NULL), and
 * whether to: true just after the card's own call (ui_drag_card, its slot,
 * ui_drag_sort) while it lies still, and after ui_drag_end while it is in
 * the air. A caller with faces of its own asks at both moments and draws
 * when told. */
bool ui_drag_card_face(const Ui *ui, const UiDrag *d, int card, UiRect *out);

/* ---- The logic alone (pure: no Ui, nothing drawn) ------------------------------ */

/* The slot a card let go at 'card' (its box) falls into: of the 'count'
 * boxes 'slots' (w 0: no slot), one that the card's middle lies in, or
 * within 'reach' of; of several, the one whose middle is nearest. -1: none. */
int ui_drag_pick_slot(const UiRect *slots, int count, UiRect card, float reach);

/* The place of a sortable row a card whose middle is 'point' belongs at:
 * of the 'count' boxes 'places', the one whose middle is nearest along the
 * row ('across': by x, else by y). 0 when 'count' is 0 or less. */
int ui_drag_sort_index(const UiRect *places, int count, Vec2 point, bool across);

/* Moves the entry at place 'from' of 'order' to place 'to', the ones
 * between closing up (as a card taken out of a row and put in elsewhere).
 * Out of range: nothing happens. */
void ui_drag_sort_move(int *order, int count, int from, int to);

/* Whether 'order' is the right one: equal to 'key' ('count' entries), or
 * with 'key' NULL to 0, 1, 2 ... */
bool ui_drag_sort_right(const int *order, const int *key, int count);

/* ---- The common exercise: cards, slots, one right card for each slot ----------- */

/* Which card lies in which slot, the answer key, and the tries. The
 * caller's; ui_drag_answer_init fills it. */
typedef struct UiDragAnswer {
    int in_slot[UI_DRAG_SLOTS];   /* the card in each slot, -1: empty */
    int key[UI_DRAG_SLOTS];       /* the card that belongs in each slot, -1: it is to stay empty */
    int cards, slots;             /* how many there are */
    int tries;                    /* cards dropped on slots so far, right or wrong */
    int wrong;                    /* the wrong ones among them */
} UiDragAnswer;

/* What ui_drag_answer_take made of an event. */
typedef enum UiDragVerdict {
    UI_DRAG_NOTHING,   /* no card was dropped on a slot this tick */
    UI_DRAG_RIGHT,     /* one was, where it belongs */
    UI_DRAG_WRONG,     /* one was, where it does not belong */
} UiDragVerdict;

/* An exercise of 'cards' cards and 'slots' slots, every slot empty, no
 * tries: 'key[s]' is the card that belongs in slot s (copied; NULL: slot s
 * wants card s). */
void ui_drag_answer_init(UiDragAnswer *a, int cards, int slots, const int *key);

/* The slot card 'card' lies in, or -1: at home (ui_drag_card's 'home' is
 * this below 0). */
int ui_drag_answer_slot_of(const UiDragAnswer *a, int card);

/* Applies what ui_drag_end reported. A card dropped on a slot counts as a
 * try; if it does not belong there it counts as wrong too, and with
 * 'strict' it is REJECTED (ui_drag_reject: it shakes and goes back, the
 * state is unchanged). Otherwise it is kept: the card that lay there
 * changes places with it (or goes home, if the dropped card came from
 * home). A card sent home leaves its slot. Returns the verdict on a drop.
 * Safe in a frame's pass (the event is then UI_DRAG_NONE). */
UiDragVerdict ui_drag_answer_take(UiDragAnswer *a, UiDrag *d, UiDragEvent e, bool strict);

/* Whether every slot holds the card that belongs in it. */
bool ui_drag_answer_right(const UiDragAnswer *a);

/* For an exercise checked on request (not 'strict'): every card that lies
 * in a slot it does not belong in is rejected and sent home. Returns how
 * many there were; the caller counts the try. */
int ui_drag_answer_sweep(UiDragAnswer *a, UiDrag *d);
