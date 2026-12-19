/* =============================================================================
 * ui/slot_list.c: the list of save slots: its rules (see slot_list.h)
 *
 * Everything here is a plain function of a SlotList and an Input: the keys,
 * the pad and the pointer in, one SlotListEvent out. The sounds are the
 * caller's. The drawing is ui/slot_list_draw.c.
 * ============================================================================= */
#include "ui/slot_list.h"

#include <stdio.h>      /* snprintf */
#include <SDL3/SDL.h>
#include "core/tuning.h"   /* tune.menu_stick_threshold: how far a stick is pushed to count */
#include "core/words.h"    /* GAME_WORD_SLOT_* */

/* A line of words copied into a row's field ('size': the ARRAY's sizeof). */
static void put(char *field, size_t size, const char *text)
{
    SDL_strlcpy(field, text != NULL ? text : "", size);
}

void slot_list_row(SlotListRow *row, int number, const SlotSummary *summary)
{
    SDL_memset(row, 0, sizeof *row);   /* 'sizeof *row': the struct's bytes, not the pointer's */
    row->number = number;
    row->status = summary != NULL ? summary->status : SLOT_EMPTY;
    switch (row->status) {
    case SLOT_OK: {
        char time[24];   /* "1:02:05": written by slot_time_text */
        put(row->title, sizeof row->title, summary->label);
        slot_time_text(summary->play_time, time, sizeof time);
        (void)snprintf(row->detail, sizeof row->detail, "%s %s", GAME_WORD_SLOT_TIME, time);   /* never writes past 'sizeof row->detail' */
        break;
    }
    case SLOT_DAMAGED:
        put(row->title, sizeof row->title, GAME_WORD_SLOT_DAMAGED);
        put(row->refusal, sizeof row->refusal, GAME_WORD_SLOT_CANNOT_READ);
        break;
    case SLOT_TOO_NEW:
        put(row->title, sizeof row->title, GAME_WORD_SLOT_OTHER_VERSION);
        put(row->refusal, sizeof row->refusal, GAME_WORD_SLOT_CANNOT_READ);
        break;
    default:
        row->status = SLOT_EMPTY;
        put(row->title, sizeof row->title, GAME_WORD_SLOT_EMPTY);
        put(row->refusal, sizeof row->refusal, GAME_WORD_SLOT_NOTHING_HERE);
        break;
    }
}

const char *slot_list_refusal(const SlotList *l, int i)
{
    if (l->mode != SLOT_LIST_LOAD || i < 0 || i >= l->count) return NULL;
    const SlotListRow *row = &l->rows[i];
    if (row->refusal[0] != '\0') return row->refusal;
    if (row->status == SLOT_OK) return NULL;
    return row->status == SLOT_EMPTY ? GAME_WORD_SLOT_NOTHING_HERE : GAME_WORD_SLOT_CANNOT_READ;   /* a row the game left unexplained */
}

void slot_list_open(SlotList *l, int mode, const SlotListRow *rows, int count, int cursor)
{
    SDL_memset(l, 0, sizeof *l);
    l->mode = mode;
    l->count = SDL_clamp(count, 0, (int)SLOT_LIST_MAX);
    if (l->count > 0) SDL_memcpy(l->rows, rows, (size_t)l->count * sizeof l->rows[0]);
    l->refused = -1;
    l->chosen = -1;
    if (cursor >= 0) {
        l->cursor = SDL_min(cursor, SDL_max(l->count - 1, 0));
        return;
    }
    for (int i = l->count - 1; i >= 0; i--) {   /* backwards: the FIRST fit is the one left standing */
        const bool fits = mode == SLOT_LIST_NEW ? l->rows[i].status == SLOT_EMPTY : slot_list_refusal(l, i) == NULL;
        if (fits) l->cursor = i;
    }
}

void slot_list_ask(SlotList *l, const char *question, const char *note)
{
    slot_list_open(l, SLOT_LIST_ASK, NULL, 0, 0);
    l->confirm = true;        /* always open: the question is all there is */
    l->confirm_cursor = 0;    /* NO */
    put(l->question, sizeof l->question, question);
    put(l->note, sizeof l->note, note);
}

void slot_list_place(SlotList *l, ScreenBox area)
{
    l->area = area;
}

ScreenBox slot_list_row_box(const SlotList *l, int i)
{
    if (i < 0 || i >= l->count || l->area.w <= 0.0f) return (ScreenBox){ 0 };
    return (ScreenBox){ l->area.x, l->area.y + (float)i * (float)(SLOT_LIST_ROW_H + SLOT_LIST_GAP), l->area.w, (float)SLOT_LIST_ROW_H };
}

ScreenBox slot_list_confirm_box(const SlotList *l)
{
    if (l->area.w <= 0.0f) return (ScreenBox){ 0 };
    return (ScreenBox){ l->area.x, l->area.y + (float)l->count * (float)(SLOT_LIST_ROW_H + SLOT_LIST_GAP), l->area.w, (float)SLOT_LIST_ROW_H };
}

ScreenBox slot_list_answer_box(const SlotList *l, int answer)
{
    const ScreenBox q = slot_list_confirm_box(l);
    if (q.w <= 0.0f || answer < 0 || answer > 1) return (ScreenBox){ 0 };
    /* NO on the left, YES on the right, together at the panel's right end. */
    const float w = (float)SLOT_LIST_ANSWER_W, h = (float)SLOT_LIST_ANSWER_H, gap = (float)SLOT_LIST_INSET;
    const float yes_x = q.x + q.w - (float)SLOT_LIST_INSET - w;
    return (ScreenBox){ answer == 1 ? yes_x : yes_x - gap - w, q.y + (q.h - h) * 0.5f, w, h };
}

/* -1, 0 or 1: which way a pushed axis (a stick, a d-pad, the menu keys) points. */
static int way(float axis)
{
    if (axis < -tune.menu_stick_threshold) return -1;
    if (axis > tune.menu_stick_threshold) return 1;
    return 0;
}

static bool inside(ScreenBox b, float x, float y)
{
    return b.w > 0.0f && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

/* The row the pointer is on, or -1. */
static int row_at(const SlotList *l, float x, float y)
{
    for (int i = 0; i < l->count; i++) {
        if (inside(slot_list_row_box(l, i), x, y)) return i;
    }
    return -1;
}

/* Chooses the row under the cursor. */
static SlotListEvent choose(SlotList *l)
{
    const SlotListRow *row = &l->rows[l->cursor];
    if (l->mode == SLOT_LIST_NEW && row->status != SLOT_EMPTY) {
        l->confirm = true;   /* something is there: ask before it is written over */
        l->confirm_cursor = 0;   /* NO */
        return SLOT_LIST_ASKED;
    }
    if (slot_list_refusal(l, l->cursor) != NULL) {
        l->refused = l->cursor;
        l->refused_age = 0.0f;
        return SLOT_LIST_DENIED;
    }
    l->chosen = l->cursor;
    l->overwrite = false;
    return SLOT_LIST_CHOSEN;
}

/* The question's tick: NO and YES by LEFT / RIGHT (x; UP / DOWN swap them) or the
 * pointer, a choice answers it, BACK answers NO. */
static SlotListEvent tick_confirm(SlotList *l, const Input *in, int x, bool new_dir, bool ok, bool back)
{
    const bool ask = l->mode == SLOT_LIST_ASK;   /* a plain question: NO leaves it */
    if (back) {
        l->confirm = ask;   /* the overwrite question closes; a plain one is all the screen has */
        return ask ? SLOT_LIST_BACK : SLOT_LIST_NOTHING;
    }
    SlotListEvent moved = SLOT_LIST_NOTHING;
    if (new_dir) {
        const int to = x != 0 ? (x > 0 ? 1 : 0) : 1 - l->confirm_cursor;   /* NO on the left, YES on the right; UP / DOWN swap */
        if (to != l->confirm_cursor) moved = SLOT_LIST_MOVED;
        l->confirm_cursor = to;
    }
    if (in->mouse_seen && in->mouse_pressed[INPUT_MOUSE_LEFT]) {   /* a click on NO or YES answers at once, one elsewhere does nothing */
        ok = false;
        for (int a = 0; a < 2; a++) {
            if (!inside(slot_list_answer_box(l, a), in->mouse_x, in->mouse_y)) continue;
            l->confirm_cursor = a;
            ok = true;
        }
    }
    if (!ok) return moved;
    if (l->confirm_cursor == 0) {   /* NO */
        l->confirm = ask;
        return ask ? SLOT_LIST_BACK : SLOT_LIST_NOTHING;
    }
    l->confirm = ask;
    if (ask) {   /* YES to a plain question: no row, nothing to overwrite */
        l->chosen = -1;
        l->overwrite = false;
        return SLOT_LIST_CHOSEN;
    }
    l->chosen = l->cursor;
    l->overwrite = true;
    return SLOT_LIST_CHOSEN;
}

SlotListEvent slot_list_tick(SlotList *l, const Input *in, float dt)
{
    l->refused_age += dt;
    const int x = way(in->menu_x), y = way(in->menu_y);
    const bool new_x = x != 0 && x != l->nav_x, new_y = y != 0 && y != l->nav_y;   /* a push moves once */
    l->nav_x = x;
    l->nav_y = y;
    const bool click = in->mouse_seen && in->mouse_pressed[INPUT_MOUSE_LEFT];
    bool ok = input_confirm_pressed(in);
    const bool back = input_pressed(in, ACTION_BACK) || input_pressed(in, ACTION_MENU) ||
                      (in->mouse_seen && in->mouse_pressed[INPUT_MOUSE_RIGHT]);
    if (l->count <= 0 && !l->confirm) return back ? SLOT_LIST_BACK : SLOT_LIST_NOTHING;
    if (l->confirm) return tick_confirm(l, in, x, new_x || new_y, ok, back);
    if (back) return SLOT_LIST_BACK;

    SlotListEvent event = SLOT_LIST_NOTHING;
    int to = l->cursor;
    if (new_y) to = SDL_clamp(l->cursor + y, 0, l->count - 1);
    const int under = in->mouse_seen ? row_at(l, in->mouse_x, in->mouse_y) : -1;
    if (under >= 0 && in->mouse_moved) to = under;   /* the pointer moved onto a row */
    if (click) {   /* a click chooses the row it is on, and nothing when it is on none (the action it is bound to is not taken) */
        ok = under >= 0;
        if (ok) to = under;
    }
    if (to != l->cursor) {
        l->cursor = to;
        event = SLOT_LIST_MOVED;
    }
    return ok ? choose(l) : event;
}
