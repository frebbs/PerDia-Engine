/* =============================================================================
 * tests/test_slot_list.c: the list of save slots (ui/slot_list.h), with no window
 *
 * The rules are pure: an Input made by hand in, a SlotListEvent out. NEW asks
 * before a used slot is written over (and starts on NO); LOAD refuses what the
 * game refuses; the keys, the pad's push (one move a push) and the pointer
 * (hover, click, right click) all work; the drawing is looked at in a
 * collecting renderer (what it makes lies inside the placed box).
 * ============================================================================= */

#include <string.h>
#include <SDL3/SDL.h>
#include "core/words.h"
#include "render/renderer.h"
#include "states/screen_tables.h"   /* slots_layout_default, SLOTS_PART_LIST */
#include "render/layer.h"   /* renderer_run_layer */
#include "ui/slot_list.h"
#include "ui/theme.h"
#include "screen_test.h"

enum { ROWS = 3 };
static const ScreenBox AREA = { 470.0f, 250.0f, 980.0f, 0.0f };

/* Three slots: a story, an empty one, a damaged file. */
static void make_rows(SlotListRow rows[ROWS])
{
    SlotData d;
    slot_data_clear(&d, 1);
    slot_data_set_text(d.label, sizeof d.label, "LEVEL 2  THE TUNNELS");
    d.play_time = 3725.0;
    SlotSummary s[ROWS];
    slot_summary_make(&s[0], SLOT_OK, &d, NULL);
    slot_summary_make(&s[1], SLOT_EMPTY, NULL, NULL);
    slot_summary_make(&s[2], SLOT_DAMAGED, NULL, NULL);
    for (int i = 0; i < ROWS; i++) slot_list_row(&rows[i], i + 1, &s[i]);
}

static void open(SlotList *l, int mode, int cursor)
{
    SlotListRow rows[ROWS];
    make_rows(rows);
    slot_list_open(l, mode, rows, ROWS, cursor);
    slot_list_place(l, AREA);
}

/* An Input with nothing pressed. */
static Input quiet(void)
{
    Input in;
    SDL_memset(&in, 0, sizeof in);
    return in;
}

/* One tick with an Input made by 'set' (a few fields), and the next with nothing (a push is one move). */
static SlotListEvent tick_with(SlotList *l, Input in)
{
    const SlotListEvent e = slot_list_tick(l, &in, 1.0f / 60.0f);
    const Input none = quiet();
    (void)slot_list_tick(l, &none, 1.0f / 60.0f);   /* let go */
    return e;
}
static SlotListEvent push(SlotList *l, float x, float y)
{
    Input in = quiet();
    in.menu_x = x;
    in.menu_y = y;
    return tick_with(l, in);
}
static SlotListEvent confirm(SlotList *l)
{
    Input in = quiet();
    in.pressed[ACTION_CONFIRM] = true;
    return tick_with(l, in);
}
static SlotListEvent back(SlotList *l)
{
    Input in = quiet();
    in.pressed[ACTION_BACK] = true;
    return tick_with(l, in);
}
static SlotListEvent mouse(SlotList *l, float x, float y, bool moved, bool left, bool right)
{
    Input in = quiet();
    in.mouse_seen = true;
    in.mouse_x = x;
    in.mouse_y = y;
    in.mouse_moved = moved;
    in.mouse_pressed[INPUT_MOUSE_LEFT] = left;
    in.mouse_pressed[INPUT_MOUSE_RIGHT] = right;
    return tick_with(l, in);
}

static void test_rows(void)
{
    SlotListRow rows[ROWS];
    make_rows(rows);
    CHECK(rows[0].number == 1 && rows[0].status == SLOT_OK && strcmp(rows[0].title, "LEVEL 2  THE TUNNELS") == 0);
    CHECK(strcmp(rows[0].detail, GAME_WORD_SLOT_TIME " 1:02:05") == 0 && rows[0].refusal[0] == '\0');
    CHECK(strcmp(rows[1].title, GAME_WORD_SLOT_EMPTY) == 0 && strcmp(rows[1].refusal, GAME_WORD_SLOT_NOTHING_HERE) == 0);
    CHECK(strcmp(rows[2].title, GAME_WORD_SLOT_DAMAGED) == 0 && strcmp(rows[2].refusal, GAME_WORD_SLOT_CANNOT_READ) == 0);
    SlotListRow none;
    slot_list_row(&none, 9, NULL);
    CHECK(none.number == 9 && none.status == SLOT_EMPTY);
    SlotSummary newer = { .status = SLOT_TOO_NEW };
    slot_list_row(&none, 1, &newer);
    CHECK(strcmp(none.title, GAME_WORD_SLOT_OTHER_VERSION) == 0 && none.refusal[0] != '\0');
}

static void test_open(void)
{
    SlotList l;
    open(&l, SLOT_LIST_NEW, -1);
    CHECK(l.cursor == 1 && l.count == ROWS && !l.confirm && l.refused == -1 && l.chosen == -1);   /* NEW: the first empty slot */
    open(&l, SLOT_LIST_LOAD, -1);
    CHECK(l.cursor == 0);   /* LOAD: the first that can be taken */
    open(&l, SLOT_LIST_LOAD, 2);
    CHECK(l.cursor == 2);
    open(&l, SLOT_LIST_LOAD, 99);
    CHECK(l.cursor == ROWS - 1);   /* clamped */
    SlotListRow rows[SLOT_LIST_MAX + 2];
    make_rows(rows);
    for (int i = ROWS; i < SLOT_LIST_MAX + 2; i++) rows[i] = rows[0];
    slot_list_open(&l, SLOT_LIST_NEW, rows, SLOT_LIST_MAX + 2, 0);
    CHECK(l.count == SLOT_LIST_MAX);   /* the rows are capped, not overrun */
    slot_list_open(&l, SLOT_LIST_NEW, rows, 0, -1);   /* no rows: nothing to choose, BACK still leaves */
    CHECK(l.count == 0 && confirm(&l) == SLOT_LIST_NOTHING && back(&l) == SLOT_LIST_BACK);
    open(&l, SLOT_LIST_LOAD, -1);
    CHECK(slot_list_refusal(&l, 0) == NULL && slot_list_refusal(&l, 1) != NULL && slot_list_refusal(&l, 7) == NULL);
    open(&l, SLOT_LIST_NEW, -1);
    CHECK(slot_list_refusal(&l, 1) == NULL);   /* NEW takes every row */
    l.mode = SLOT_LIST_LOAD;
    l.rows[1].refusal[0] = '\0';   /* a row the game left unexplained still says why */
    CHECK(strcmp(slot_list_refusal(&l, 1), GAME_WORD_SLOT_NOTHING_HERE) == 0);
    l.rows[0].refusal[0] = 'X';
    CHECK(strcmp(slot_list_refusal(&l, 0), "X") == 0);   /* the game's own refusal (a finished story) */
}

static void test_moving(void)
{
    SlotList l;
    open(&l, SLOT_LIST_NEW, 0);
    CHECK(push(&l, 0.0f, 1.0f) == SLOT_LIST_MOVED && l.cursor == 1);
    CHECK(push(&l, 0.0f, 1.0f) == SLOT_LIST_MOVED && l.cursor == 2);
    CHECK(push(&l, 0.0f, 1.0f) == SLOT_LIST_NOTHING && l.cursor == 2);   /* the end: no wrap, no sound */
    CHECK(push(&l, 0.0f, -1.0f) == SLOT_LIST_MOVED && l.cursor == 1);
    CHECK(push(&l, 0.2f, 0.2f) == SLOT_LIST_NOTHING && l.cursor == 1);   /* a stick barely touched */
    /* Held: one move, not one a tick. */
    Input held = quiet();
    held.menu_y = -1.0f;
    CHECK(slot_list_tick(&l, &held, 0.016f) == SLOT_LIST_MOVED && l.cursor == 0);
    CHECK(slot_list_tick(&l, &held, 0.016f) == SLOT_LIST_NOTHING && l.cursor == 0);
}

static void test_new(void)
{
    SlotList l;
    open(&l, SLOT_LIST_NEW, 1);
    CHECK(confirm(&l) == SLOT_LIST_CHOSEN && l.chosen == 1 && !l.overwrite);   /* an empty slot: at once, nothing lost */

    open(&l, SLOT_LIST_NEW, 0);
    CHECK(confirm(&l) == SLOT_LIST_ASKED && l.confirm && l.confirm_cursor == 0);   /* the question, and NO is chosen */
    CHECK(confirm(&l) == SLOT_LIST_NOTHING && !l.confirm && l.chosen == -1);      /* a press too many: NO */
    CHECK(confirm(&l) == SLOT_LIST_ASKED);
    CHECK(push(&l, 1.0f, 0.0f) == SLOT_LIST_MOVED && l.confirm_cursor == 1);       /* RIGHT: YES */
    CHECK(push(&l, 1.0f, 0.0f) == SLOT_LIST_NOTHING && l.confirm_cursor == 1);
    CHECK(push(&l, -1.0f, 0.0f) == SLOT_LIST_MOVED && l.confirm_cursor == 0);
    CHECK(push(&l, 0.0f, 1.0f) == SLOT_LIST_MOVED && l.confirm_cursor == 1);       /* UP / DOWN swap them */
    CHECK(l.cursor == 0);                                                          /* the cursor does not leave its row meanwhile */
    CHECK(confirm(&l) == SLOT_LIST_CHOSEN && l.chosen == 0 && l.overwrite && !l.confirm);

    open(&l, SLOT_LIST_NEW, 2);   /* a damaged file asks too: it is not written over unasked */
    CHECK(confirm(&l) == SLOT_LIST_ASKED);
    CHECK(back(&l) == SLOT_LIST_NOTHING && !l.confirm);   /* BACK in the question answers NO and stays */
    CHECK(back(&l) == SLOT_LIST_BACK);                     /* and BACK again leaves */
}

/* A plain question (SLOT_LIST_ASK): no rows, open at once, NO first, and NO leaves in one step. */
static void test_ask(void)
{
    SlotList l;
    slot_list_ask(&l, "START A NEW GAME?", "THE SAVED LEVEL IS LOST");
    slot_list_place(&l, AREA);
    CHECK(l.mode == SLOT_LIST_ASK && l.count == 0 && l.confirm && l.confirm_cursor == 0);
    CHECK(strcmp(l.question, "START A NEW GAME?") == 0 && strcmp(l.note, "THE SAVED LEVEL IS LOST") == 0);
    const ScreenBox q = slot_list_confirm_box(&l);
    CHECK(q.w == AREA.w && q.y == AREA.y);   /* the panel is where the first row would be */
    CHECK(confirm(&l) == SLOT_LIST_BACK);    /* NO is the default: one press leaves */
    CHECK(back(&l) == SLOT_LIST_BACK);       /* Esc too, with nothing left open to close */
    CHECK(mouse(&l, 5.0f, 5.0f, true, false, true) == SLOT_LIST_BACK);   /* the right button */

    slot_list_ask(&l, NULL, NULL);
    CHECK(l.question[0] == '\0' && l.note[0] == '\0');
    slot_list_place(&l, AREA);
    slot_list_ask(&l, "A QUESTION?", "");
    slot_list_place(&l, AREA);
    CHECK(push(&l, 1.0f, 0.0f) == SLOT_LIST_MOVED && l.confirm_cursor == 1);   /* RIGHT: YES */
    CHECK(confirm(&l) == SLOT_LIST_CHOSEN && l.chosen == -1 && !l.overwrite);
    CHECK(l.confirm);   /* still the whole screen: the state leaves it */

    slot_list_ask(&l, "A QUESTION?", "");   /* a click on YES answers at once, on NO leaves */
    slot_list_place(&l, AREA);
    const ScreenBox yes = slot_list_answer_box(&l, 1), no = slot_list_answer_box(&l, 0);
    CHECK(mouse(&l, 5.0f, 5.0f, true, true, false) == SLOT_LIST_NOTHING && l.confirm);
    CHECK(mouse(&l, yes.x + 5.0f, yes.y + 5.0f, true, true, false) == SLOT_LIST_CHOSEN);
    slot_list_ask(&l, "A QUESTION?", "");
    slot_list_place(&l, AREA);
    CHECK(mouse(&l, no.x + 5.0f, no.y + 5.0f, true, true, false) == SLOT_LIST_BACK);

    char long_line[200];   /* longer than a line holds: cut, still ended */
    memset(long_line, 'X', sizeof long_line - 1);
    long_line[sizeof long_line - 1] = '\0';
    slot_list_ask(&l, long_line, long_line);
    CHECK(strlen(l.question) == SLOT_LIST_LINE - 1 && strlen(l.note) == SLOT_LIST_LINE - 1);
}

static void test_load(void)
{
    SlotList l;
    open(&l, SLOT_LIST_LOAD, 1);
    CHECK(confirm(&l) == SLOT_LIST_DENIED && l.refused == 1 && l.refused_age < 0.1f);   /* an empty slot: refused */
    (void)slot_list_tick(&l, &(Input){ 0 }, 1.0f);
    CHECK(l.refused_age >= 1.0f);
    CHECK(push(&l, 0.0f, 1.0f) == SLOT_LIST_MOVED && confirm(&l) == SLOT_LIST_DENIED && l.refused == 2);
    CHECK(!l.confirm);   /* LOAD never asks */
    CHECK(push(&l, 0.0f, -1.0f) == SLOT_LIST_MOVED && push(&l, 0.0f, -1.0f) == SLOT_LIST_MOVED && l.cursor == 0);
    CHECK(confirm(&l) == SLOT_LIST_CHOSEN && l.chosen == 0 && !l.overwrite);
    CHECK(back(&l) == SLOT_LIST_BACK);
    l.rows[0].refusal[0] = 'F';   /* the game refuses a finished story */
    CHECK(confirm(&l) == SLOT_LIST_DENIED);
}

static void test_pointer(void)
{
    SlotList l;
    open(&l, SLOT_LIST_NEW, 0);
    const ScreenBox row1 = slot_list_row_box(&l, 1), row2 = slot_list_row_box(&l, 2);
    CHECK(row1.x == AREA.x && row1.y == AREA.y + (float)(SLOT_LIST_ROW_H + SLOT_LIST_GAP) && row1.w == AREA.w && row1.h == (float)SLOT_LIST_ROW_H);
    CHECK(row2.y > row1.y + row1.h && slot_list_row_box(&l, 3).w == 0.0f && slot_list_row_box(&l, -1).w == 0.0f);
    CHECK(mouse(&l, row2.x + 50.0f, row2.y + 20.0f, true, false, false) == SLOT_LIST_MOVED && l.cursor == 2);   /* hover selects */
    CHECK(mouse(&l, row2.x + 50.0f, row2.y + 20.0f, false, false, false) == SLOT_LIST_NOTHING);                 /* parked: no change */
    CHECK(mouse(&l, 5.0f, 5.0f, true, true, false) == SLOT_LIST_NOTHING && l.cursor == 2 && !l.confirm);        /* a click on no row does nothing */
    CHECK(mouse(&l, row1.x + 10.0f, row1.y + 10.0f, true, true, false) == SLOT_LIST_CHOSEN && l.chosen == 1);   /* a click on an empty row chooses it */
    open(&l, SLOT_LIST_NEW, 1);
    CHECK(mouse(&l, AREA.x + 10.0f, AREA.y + 10.0f, true, true, false) == SLOT_LIST_ASKED && l.cursor == 0 && l.confirm);
    const ScreenBox no = slot_list_answer_box(&l, 0), yes = slot_list_answer_box(&l, 1), q = slot_list_confirm_box(&l);
    CHECK(no.x + no.w <= yes.x && yes.x + yes.w <= q.x + q.w && no.y >= q.y && no.y + no.h <= q.y + q.h && slot_list_answer_box(&l, 2).w == 0.0f);
    CHECK(mouse(&l, 5.0f, 5.0f, true, true, false) == SLOT_LIST_NOTHING && l.confirm);                          /* a click elsewhere: the question stays */
    CHECK(mouse(&l, yes.x + 5.0f, yes.y + 5.0f, true, true, false) == SLOT_LIST_CHOSEN && l.overwrite);         /* YES by click */
    open(&l, SLOT_LIST_NEW, 0);
    (void)confirm(&l);
    CHECK(mouse(&l, no.x + 5.0f, no.y + 5.0f, true, true, false) == SLOT_LIST_NOTHING && !l.confirm);           /* NO by click */
    CHECK(mouse(&l, 5.0f, 5.0f, false, false, true) == SLOT_LIST_BACK);                                          /* the right button leaves */
    /* A list never placed (w 0) has no pointer. */
    SlotListRow rows[ROWS];
    make_rows(rows);
    slot_list_open(&l, SLOT_LIST_NEW, rows, ROWS, 0);
    CHECK(l.area.w == 0.0f && slot_list_row_box(&l, 0).w == 0.0f);
    CHECK(mouse(&l, 100.0f, 100.0f, true, true, false) == SLOT_LIST_NOTHING);
}

static Vertex g_buffer[RENDERER_MAX_VERTICES];

static void test_draw(void)
{
    SlotList l;
    open(&l, SLOT_LIST_NEW, 0);
    Renderer r;
    SDL_memset(&r, 0, sizeof r);
    renderer_begin_collect(&r, g_buffer, RENDERER_MAX_VERTICES);
    slot_list_draw(&r, &l, 0.0f);
    Uint32 rows_only = 0;
    renderer_collected(&r, &rows_only);
    CHECK(rows_only > 0);
    renderer_begin_collect(&r, g_buffer, RENDERER_MAX_VERTICES);
    l.confirm = true;
    slot_list_draw(&r, &l, 0.0f);
    Uint32 with_question = 0;
    renderer_collected(&r, &with_question);
    CHECK(with_question > rows_only);   /* the question is drawn over the rows */
    const RendererStats stats = renderer_stats(&r);
    CHECK(stats.dropped == 0 && stats.runs >= 1);
    for (Uint32 run = 0; run < stats.runs; run++) CHECK(renderer_run_layer(&r, run) == ui_theme()->layer);   /* bands, lines and words in the theme's layer */
    renderer_begin_collect(&r, g_buffer, RENDERER_MAX_VERTICES);
    l.area.w = 0.0f;   /* not placed: nothing */
    slot_list_draw(&r, &l, 0.0f);
    Uint32 none = 1;
    renderer_collected(&r, &none);
    CHECK(none == 0);
}

/* The engine's screen: its default table has the list's part where the pointer's boxes are, the
 * state draws the rows, and BACK goes back (to what is below it on the stack). */
static void test_state(void)
{
    ScreenLayout lay;
    slots_layout_default(&lay);
    const int at = screen_layout_find(&lay, (ScreenPartKind)SLOTS_PART_LIST, -1);
    REQUIRE(at >= 0 && screen_layout_find(&lay, SCREEN_PART_HEADING, -1) >= 0 && screen_layout_find(&lay, SCREEN_PART_HINT, -1) >= 0);
    const ScreenBox box = screen_part_box(&lay.parts[at]);
    CHECK(box.x == AREA.x && box.y == AREA.y && box.w == AREA.w);   /* the rows' top-left and width */
    CHECK(box.y + box.h <= (float)GAME_HEIGHT);

    SlotsScreen *s = &st_app.screens.slots;
    SlotListRow rows[ROWS];
    make_rows(rows);
    slot_list_open(&s->list, SLOT_LIST_LOAD, rows, ROWS, -1);
    state_reset(&st_app, STATE_SLOTS);   /* enter: the table, the list placed */
    CHECK(state_top(&st_app.states) == STATE_SLOTS && s->list.area.x == box.x && s->list.area.y == box.y && s->list.area.w == box.w);
    st_clock(0);
    STATE_DEF_SLOTS.draw(&st_app, 0.0f);
    Uint32 drawn = 0;   /* the state draws into the App's own renderer */
    (void)renderer_collected(&st_app.renderer, &drawn);
    CHECK(drawn > 0);
    const ScreenBox rows_box = st_bounds(0, drawn);
    /* The whole screen lies inside the picture, give or take what a game's own backdrop (the labs': a
     * drifting field) draws past its edge: 64 units, the glow's reach. */
    CHECK(st_inside(rows_box, 64.0f));

    st_app.input.pressed[ACTION_BACK] = true;
    STATE_DEF_SLOTS.update(&st_app, 1.0f / 60.0f);
    st_app.input.pressed[ACTION_BACK] = false;
    CHECK(state_top(&st_app.states) == STATE_COUNT);   /* popped: nothing below it in this test */
    CHECK(slot_list_tick(&s->list, &st_app.input, 0.0f) == SLOT_LIST_NOTHING);

    /* A plain question: drawn with the game's words, and NO / Esc pop it in one step. */
    front_question_set(&s->ask, "NEW GAME", "START A NEW GAME?", "THE SAVED LEVEL IS LOST", FRONT_ACTION_GAME + 3);
    slot_list_ask(&s->list, s->ask.line, s->ask.note);
    state_reset(&st_app, STATE_SLOTS);
    CHECK(state_top(&st_app.states) == STATE_SLOTS && s->list.area.w == box.w);
    STATE_DEF_SLOTS.draw(&st_app, 0.0f);
    drawn = 0;
    (void)renderer_collected(&st_app.renderer, &drawn);
    CHECK(drawn > 0 && st_inside(st_bounds(0, drawn), 64.0f));
    st_app.input.pressed[ACTION_BACK] = true;
    STATE_DEF_SLOTS.update(&st_app, 1.0f / 60.0f);
    st_app.input.pressed[ACTION_BACK] = false;
    CHECK(state_top(&st_app.states) == STATE_COUNT);   /* one Esc: gone (the title is below it in a game) */
    slot_list_ask(&s->list, s->ask.line, s->ask.note);
    state_reset(&st_app, STATE_SLOTS);
    st_app.input.pressed[ACTION_CONFIRM] = true;       /* NO is chosen to start with */
    STATE_DEF_SLOTS.update(&st_app, 1.0f / 60.0f);
    st_app.input.pressed[ACTION_CONFIRM] = false;
    CHECK(state_top(&st_app.states) == STATE_COUNT);
}

int main(void)
{
    printf("test_slot_list\n");
    test_rows();
    test_open();
    test_moving();
    test_new();
    test_ask();
    test_load();
    test_pointer();
    test_draw();
    test_state();
    return test_finish();
}
