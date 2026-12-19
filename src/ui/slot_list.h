/* =============================================================================
 * ui/slot_list.h: a LIST OF SAVE SLOTS to choose from (NEW and LOAD), pure rules
 * and its drawing
 *
 * What a game with save slots (systems/slots.h) shows before it plays: one
 * row for each slot, the cursor on one, and a choice. Two modes:
 *
 *   SLOT_LIST_NEW    where a new story is KEPT. An empty slot is chosen at
 *                    once; a slot that holds anything (a story, a file that
 *                    cannot be read) first asks "OVERWRITE SLOT 2?" with NO
 *                    chosen to start with, so one press too many loses nothing.
 *   SLOT_LIST_LOAD   which story to GO ON WITH. A row the game refuses (an
 *                    empty slot, a damaged one, a finished story) is not
 *                    taken: its second line says why, for a moment, and the
 *                    "denied" sound is asked for.
 *   SLOT_LIST_ASK    no rows: only the question, with the game's own words
 *                    (slot_list_ask): a plain yes/no, such as the title's
 *                    "START A NEW GAME?". Always open, NO chosen to start
 *                    with; YES is SLOT_LIST_CHOSEN (nothing in 'chosen'),
 *                    NO, BACK, Esc and the right button are SLOT_LIST_BACK.
 *
 * Keys, pad and pointer: UP and DOWN (the stick, the d-pad) move the cursor,
 * LEFT and RIGHT choose between NO and YES, confirm (Enter, pad A, the
 * game's confirming actions or a click on a row) chooses, BACK, Esc or the
 * right mouse button leaves (in the question: answers NO).
 *
 * THE ROWS are plain data the GAME fills (SlotListRow): the slot's number, its
 * status, the two lines of words, and why it is refused in LOAD. slot_list_row
 * makes one from a SlotSummary with the engine's words (core/words.h,
 * GAME_WORD_SLOT_*); the game changes any field it wants after (a difficulty
 * and a date in the second line, "FINISHED" as the refusal).
 *
 * PURE: slot_list_tick reads an Input and a time step and changes the
 * SlotList, nothing else: no file, no clock, no sound. It RETURNS what
 * happened (a SlotListEvent) and the caller plays the sound that goes with
 * it (the engine's screen: app_ui_sound; a World showing the list itself:
 * EVT_MENU_MOVE, _PICK, _DENIED and _BACK, core/events.h). Drawing is
 * slot_list_draw (ui/slot_list_draw.c): in the theme's colours and face
 * (ui/theme.h), inside a box the caller sets with slot_list_place.
 * The engine's own screen for it is states/slots.c (STATE_SLOTS: a title row
 * answers FRONT_ROUTE_SLOTS, the game's GAME_SLOTS_OPEN fills the list and
 * GAME_SLOTS_CHOSEN starts play from the row chosen: ui/front_menu.h).
 *
 * Ownership: a SlotList is plain data with no pointer inside (about 1.9 KB):
 * keep it in a screen's struct or a World, copy it with '='. Nothing is
 * allocated; the words handed to slot_list_row are copied.
 *
 * Example (from labs/game/lab_slot_list.c):
 *     SlotListRow rows[3];
 *     for (int i = 0; i < 3; i++) slot_list_row(&rows[i], i + 1, &summary[i]);
 *     slot_list_open(&s->list, SLOT_LIST_LOAD, rows, 3, -1);
 *     slot_list_place(&s->list, (ScreenBox){ 470.0f, 250.0f, 980.0f, 0.0f });
 *     // each tick:
 *     const SlotListEvent e = slot_list_tick(&s->list, &t->input, t->dt);
 *     if (e == SLOT_LIST_CHOSEN) start_from(s->list.rows[s->list.chosen].number, s->list.overwrite);
 *     // each frame:
 *     slot_list_draw(r, &s->list, time);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "input/input.h"
#include "render/renderer.h"
#include "systems/slots.h"
#include "ui/screen_layout.h"   /* ScreenBox */

/* Capacities and the list's own measures (not tuning: the box the caller
 * places it in is what changes its place; units are the screen's 1920 x 1080). */
enum {
    SLOT_LIST_MAX      = SAVE_SLOTS_MAX,   /* rows */
    SLOT_LIST_LINE     = 64,               /* a line of words, '\0' included (longer is cut) */
    SLOT_LIST_ROW_H    = 104,              /* a row's height: two lines of words */
    SLOT_LIST_GAP      = 18,               /* between two rows */
    SLOT_LIST_INSET    = 30,               /* from a row's edge to its words */
    SLOT_LIST_TEXT_X   = 220,              /* from a row's left edge to its two lines, right of "SLOT 1" */
    SLOT_LIST_ANSWER_W = 170,              /* the NO and YES boxes of the question */
    SLOT_LIST_ANSWER_H = 56,
};

/* What the list is for. */
typedef enum SlotListMode {
    SLOT_LIST_NEW,    /* where to keep a new story: a used slot asks before it is written over */
    SLOT_LIST_LOAD,   /* which story to go on with: a refused row is not taken */
    SLOT_LIST_ASK,    /* no rows, only a yes/no question in the game's words (slot_list_ask) */
} SlotListMode;

/* What one tick of the list did, for the caller to answer (and make the
 * sound of). */
typedef enum SlotListEvent {
    SLOT_LIST_NOTHING,
    SLOT_LIST_MOVED,    /* the cursor moved, or NO and YES swapped: a "move" sound */
    SLOT_LIST_ASKED,    /* a used slot was chosen in NEW: the question opened (a "move" sound) */
    SLOT_LIST_CHOSEN,   /* a slot was chosen: SlotList.chosen and .overwrite say which and how ("select"); in SLOT_LIST_ASK: YES (chosen is -1) */
    SLOT_LIST_DENIED,   /* a refused row was chosen in LOAD: its refusal shows ("denied") */
    SLOT_LIST_BACK,     /* the list was left, nothing chosen ("back"); in SLOT_LIST_ASK also NO */
} SlotListEvent;

/* One row: a slot as the list shows it. The game fills it (slot_list_row
 * does it from a SlotSummary) and may change any field. */
typedef struct SlotListRow {
    int  number;                      /* the slot's number as the player sees it ("SLOT 2"); what GAME_SLOTS_CHOSEN is given */
    int  status;                      /* a SlotStatus: SLOT_EMPTY, OK, DAMAGED or TOO_NEW */
    char title[SLOT_LIST_LINE];       /* the first line: what is kept ("LEVEL 2  THE TUNNELS", "EMPTY") */
    char detail[SLOT_LIST_LINE];      /* the second line ("NORMAL   TIME 0:42:10   2026-12-03"); may be "" */
    char refusal[SLOT_LIST_LINE];     /* LOAD: why this row cannot be taken, or "" if it can */
} SlotListRow;

/* The list: its rows, the cursor and the question. Plain data. */
typedef struct SlotList {
    int         mode;             /* a SlotListMode */
    int         count;            /* rows in use */
    int         cursor;           /* the row the cursor is on */
    int         chosen;           /* after SLOT_LIST_CHOSEN: the row (an index into 'rows') */
    bool        overwrite;        /* after SLOT_LIST_CHOSEN: the row held something (the question was answered YES) */
    bool        confirm;          /* the question "OVERWRITE?" is open */
    int         confirm_cursor;   /* 0: NO (where it starts), 1: YES */
    char        question[SLOT_LIST_LINE];   /* SLOT_LIST_ASK: the question's first line ("START A NEW GAME?") */
    char        note[SLOT_LIST_LINE];       /* SLOT_LIST_ASK: the line under it ("THE SAVED LEVEL IS LOST"); may be "" */
    int         refused;          /* the row last refused (LOAD), or -1 */
    float       refused_age;      /* seconds since */
    int         nav_x, nav_y;     /* the direction held last tick: a push moves once */
    ScreenBox   area;             /* where the rows are drawn: set by slot_list_place; w 0: the pointer is ignored */
    SlotListRow rows[SLOT_LIST_MAX];
} SlotList;

/* How long a refusal stays on its row's second line, seconds. */
#define SLOT_LIST_REFUSAL_SECONDS 2.5f

/* Fills '*row' for slot number 'number' from a summary, in the engine's
 * words (GAME_WORD_SLOT_*): an empty slot says EMPTY, a damaged one RECORD
 * DAMAGED, a newer one RECORD FROM ANOTHER VERSION; a good one shows its
 * label and, below it, its play time ("TIME 0:42:10"). The refusal for LOAD:
 * the first two give NOTHING IS STORED HERE and THIS RECORD CANNOT BE READ.
 * 'summary' NULL: an empty slot. */
void slot_list_row(SlotListRow *row, int number, const SlotSummary *summary);

/* Opens the list with 'count' rows (clamped to SLOT_LIST_MAX; copied from
 * 'rows', the caller's, only read). 'cursor' is the row the cursor starts on,
 * or -1 for the sensible one: in NEW the first empty slot, in LOAD the first
 * that is not refused (else row 0). The question is closed, nothing refused. */
void slot_list_open(SlotList *l, int mode, const SlotListRow *rows, int count, int cursor);

/* Opens the list as a plain question (SLOT_LIST_ASK): no rows, the question
 * panel open at once with NO chosen, 'question' on its first line and 'note'
 * under it (either may be NULL: ""; both copied, longer than
 * SLOT_LIST_LINE - 1 cut). It is drawn in the same panel as the overwrite
 * question, at the top of the placed area. */
void slot_list_ask(SlotList *l, const char *question, const char *note);

/* Tells the list where its rows are drawn (their top-left and width; the
 * height is the rows'): the pointer can then point at them. Call it when the
 * layout is made and when it changes. */
void slot_list_place(SlotList *l, ScreenBox area);

/* Row 'i''s rectangle, and the question's panel (under the last row) and its
 * NO ('answer' 0) and YES (1) boxes, in the placed area. A zeroed box when
 * there is no such thing. */
ScreenBox slot_list_row_box(const SlotList *l, int i);
ScreenBox slot_list_confirm_box(const SlotList *l);
ScreenBox slot_list_answer_box(const SlotList *l, int answer);

/* Why row 'i' cannot be taken in LOAD, in words; NULL if it can (or for NEW,
 * which takes every row). The string is inside '*l': valid while '*l' is. */
const char *slot_list_refusal(const SlotList *l, int i);

/* One tick: the keys, pad and pointer read from 'in' (only read), 'dt' the
 * seconds since the last tick. Returns what happened (SlotListEvent). */
SlotListEvent slot_list_tick(SlotList *l, const Input *in, float dt);

/* Draws the rows and, when it is open, the question, in the theme's colours
 * and face (ui/theme.h), in the box slot_list_place gave, 'time' the clock
 * for the cursor's pulse. Only reads the list. Words under the rows (a
 * heading, the keys) are the screen's. */
void slot_list_draw(Renderer *r, const SlotList *l, float time);
