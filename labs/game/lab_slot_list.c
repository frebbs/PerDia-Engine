/* =============================================================================
 * game/lab_slot_list.c: the SLOT LIST lab (ui/slot_list.h)
 *
 * What it shows: the list of save slots a game puts between its title and its
 * play. Four rows: a story, an empty slot, a damaged file and a FINISHED story
 * (a row the lab's "game" refuses). In NEW mode an empty slot is chosen at
 * once and a used one asks "OVERWRITE SLOT 1?" with NO chosen to start with; in
 * LOAD mode a refused row is not taken and its second line says why. Under
 * the list: how many times it said chosen, asked, denied and (back), which is
 * what the engine's screen turns into sounds; the lab emits them as the
 * engine's own menu events (EVT_MENU_MOVE, _PICK, _DENIED, core/events.h).
 *
 * Controls: UP / DOWN (WASD, the arrows, the sticks) move the cursor, LEFT /
 * RIGHT choose NO or YES in the question, FIRE chooses, ALT switches NEW and
 * LOAD. With the pointer: move onto a row, click it; click NO or YES; the right
 * button answers NO.
 *
 * Pure: slot_list_tick is handed an Input built here from the lab's own (the
 * lab's keys as a menu's keys), and the lab's rows are plain data.
 *
 * start / update: pure rules. The lab builds a menu's Input from its own
 * controls (so the list reads LEFT, RIGHT, UP, DOWN and a confirm the way a
 * game's screen would), ticks the engine's list and answers what it said:
 * the sound is an event (EVT_MENU_*), a choice rewrites a row.
 * draw: the list in the theme's colours inside a box, a heading over it and
 * a line of what the list has said under it.
 * bot: one round of the story in the header.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "ui/slot_list.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render/neon.h"

enum { LAB_SLOT_LIST_ROWS = 4 };

typedef struct LabSlotList {
    SlotList list;                       /* the engine's list: rows, cursor, question */
    SlotListRow rows[LAB_SLOT_LIST_ROWS];   /* the lab's slots as the game keeps them: a choice changes them */
    int   mode;                          /* a SlotListMode: NEW or LOAD */
    int   moved, asked, chosen, overwrites, denied, backs;   /* how often each event came (the tests read them) */
    int   last_number;                   /* the slot number last chosen (0: none yet) */
    int   last_event;                    /* the SlotListEvent last seen */
    float flash;                         /* 1 just after a choice, fading to 0 */
} LabSlotList;

/* Starts the lab: four rows, NEW mode, the cursor on the first empty slot. */
static void lab_slot_list_start(LabSlotList *s, Uint64 seed);

/* One tick: the lab's controls as the list's, the list's event counted and
 * emitted as a menu sound; a choice changes the rows (a new story is kept in
 * an empty slot, a used one written over). */
static void lab_slot_list_update(LabSlotList *s, const LabTick *t);

/* The heading, the list and what it said last. */
static void lab_slot_list_draw(const LabSlotList *s, Renderer *r, float alpha, float time);

/* Plays one round: a new story in the empty slot, a refused overwrite (NO),
 * an accepted one (YES), then LOAD: the damaged and the finished rows are
 * refused, the first slot is taken. */
static void lab_slot_list_bot(const LabSlotList *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float LIST_X      = 470.0f;    /* the rows' left edge and width */
static const float LIST_Y      = 300.0f;
static const float LIST_W      = 980.0f;
static const float HEAD_Y      = 180.0f;
static const float HEAD_SIZE   = 56.0f;
static const float SAID_Y      = 830.0f;
static const float HELP_SIZE   = 24.0f;
static const float FLASH_TIME  = 0.6f;      /* seconds a choice's note lights */
static const float PUSH        = 0.5f;      /* how far an axis must go to count as a push */

static const Color HEAD = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color HELP = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color SAID = { 1.0f, 0.85f, 0.3f, 1.0f };

/* The rows as the lab's "game" keeps them: a story with its second line (a
 * difficulty and the time, which it writes itself), an empty slot, a damaged
 * file and a finished story that LOAD refuses with the game's own words. */
static void make_rows(LabSlotList *s)
{
    SlotData d;
    slot_data_clear(&d, 1);
    slot_data_set_text(d.label, sizeof d.label, "LEVEL 2  THE TUNNELS");
    d.play_time = 2530.0;
    SlotSummary sum;
    slot_summary_make(&sum, SLOT_OK, &d, NULL);
    slot_list_row(&s->rows[0], 1, &sum);
    (void)snprintf(s->rows[0].detail, sizeof s->rows[0].detail, "NORMAL   TIME 0:42:10   2026-12-03");   /* the game's own line */
    slot_list_row(&s->rows[1], 2, NULL);
    slot_list_row(&s->rows[2], 3, &(SlotSummary){ .status = SLOT_DAMAGED });
    slot_list_row(&s->rows[3], 4, &sum);
    SDL_strlcpy(s->rows[3].title, "STORY COMPLETE", sizeof s->rows[3].title);
    SDL_strlcpy(s->rows[3].refusal, "THIS STORY IS FINISHED", sizeof s->rows[3].refusal);
}

/* Opens the list in 'mode' over the lab's rows, the cursor where the list would put it. */
static void open_list(LabSlotList *s, int mode)
{
    s->mode = mode;
    slot_list_open(&s->list, mode, s->rows, LAB_SLOT_LIST_ROWS, -1);
    slot_list_place(&s->list, (ScreenBox){ LIST_X, LIST_Y, LIST_W, 0.0f });
}

static void lab_slot_list_start(LabSlotList *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    make_rows(s);
    open_list(s, SLOT_LIST_NEW);
}

/* The lab's controls as a menu's Input: a stick or the arrows past PUSH
 * point the way, FIRE confirms, the pointer is the lab's own. */
static Input menu_input(const LabTick *t)
{
    const Input *in = t->in;
    Input m;   /* a menu's view of the controls: only the fields the list reads */
    SDL_memset(&m, 0, sizeof m);
    const float x = SDL_fabsf(in->axis[AXIS_MOVE_X]) > SDL_fabsf(in->axis[AXIS_LOOK_X]) ? in->axis[AXIS_MOVE_X] : in->axis[AXIS_LOOK_X];
    const float y = SDL_fabsf(in->axis[AXIS_MOVE_Y]) > SDL_fabsf(in->axis[AXIS_LOOK_Y]) ? in->axis[AXIS_MOVE_Y] : in->axis[AXIS_LOOK_Y];
    m.menu_x = SDL_fabsf(x) > PUSH ? x : 0.0f;
    m.menu_y = SDL_fabsf(y) > PUSH ? y : 0.0f;
    m.pressed[ACTION_CONFIRM] = input_pressed(in, ACTION_FIRE);
    m.mouse_seen = in->mouse_seen;
    m.mouse_moved = in->mouse_moved;
    m.mouse_x = in->mouse_x;
    m.mouse_y = in->mouse_y;
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) m.mouse_pressed[b] = in->mouse_pressed[b];
    return m;
}

/* A slot chosen in NEW: a new story is kept there (it was empty, or written over). */
static void keep_story(LabSlotList *s, int row)
{
    SlotListRow *r = &s->rows[row];
    r->status = SLOT_OK;
    SDL_strlcpy(r->title, "NEW STORY", sizeof r->title);
    SDL_strlcpy(r->detail, "NORMAL   TIME 0:00", sizeof r->detail);
    r->refusal[0] = '\0';
}

static void lab_slot_list_update(LabSlotList *s, const LabTick *t)
{
    s->flash = SDL_max(0.0f, s->flash - t->dt / FLASH_TIME);
    if (input_pressed(t->in, ACTION_ALT)) {   /* NEW <-> LOAD */
        open_list(s, s->mode == SLOT_LIST_NEW ? SLOT_LIST_LOAD : SLOT_LIST_NEW);
        lab_emit(t, EVT_MENU_MOVE, 0, LIST_X);
        return;
    }
    const Input m = menu_input(t);
    const SlotListEvent e = slot_list_tick(&s->list, &m, t->dt);
    s->last_event = (int)e;
    const float x = LIST_X + LIST_W * 0.5f;
    switch (e) {
    case SLOT_LIST_MOVED:   s->moved++;  lab_emit(t, EVT_MENU_MOVE, s->list.cursor, x); break;
    case SLOT_LIST_ASKED:   s->asked++;  lab_emit(t, EVT_MENU_MOVE, s->list.cursor, x); break;
    case SLOT_LIST_DENIED:  s->denied++; lab_emit(t, EVT_MENU_DENIED, s->list.cursor, x); break;
    case SLOT_LIST_BACK:    s->backs++;  lab_emit(t, EVT_MENU_BACK, 0, x); break;
    case SLOT_LIST_CHOSEN:
        s->chosen++;
        s->overwrites += s->list.overwrite ? 1 : 0;
        s->last_number = s->list.rows[s->list.chosen].number;
        s->flash = 1.0f;
        lab_emit(t, EVT_MENU_PICK, s->list.chosen, x);
        if (s->mode == SLOT_LIST_NEW) {
            keep_story(s, s->list.chosen);
            const int at = s->list.chosen;
            open_list(s, SLOT_LIST_NEW);   /* the list again, over the rows as they are now, the cursor kept */
            s->list.cursor = at;
        }
        break;
    case SLOT_LIST_NOTHING: break;
    }
}

static void lab_slot_list_draw(const LabSlotList *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks */
    const float mid = (float)GAME_WIDTH * 0.5f;
    font_draw_text(r, s->mode == SLOT_LIST_NEW ? "NEW GAME" : "LOAD", vec2(mid, HEAD_Y), HEAD_SIZE, FONT_ALIGN_CENTER, HEAD);
    slot_list_draw(r, &s->list, time);
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    (void)snprintf(line, sizeof line, "MOVED %d   ASKED %d   CHOSEN %d (OVERWRITES %d)   DENIED %d   BACK %d", s->moved, s->asked, s->chosen,
                   s->overwrites, s->denied, s->backs);
    font_draw_text(r, line, vec2(mid, SAID_Y), HELP_SIZE, FONT_ALIGN_CENTER, HELP);
    if (s->last_number > 0) {
        (void)snprintf(line, sizeof line, "%s SLOT %d", s->mode == SLOT_LIST_NEW ? "KEPT IN" : "GO ON WITH", s->last_number);
        font_draw_text(r, line, vec2(mid, SAID_Y + 50.0f), HELP_SIZE + 4.0f, FONT_ALIGN_CENTER, color_scale(SAID, 0.5f + 0.5f * s->flash));
    }
    font_draw_text(r, "UP / DOWN: ROW   LEFT / RIGHT: NO - YES   FIRE: CHOOSE   ALT: NEW / LOAD", vec2(mid, SAID_Y + 100.0f), HELP_SIZE - 4.0f,
                   FONT_ALIGN_CENTER, HELP);
}

/* The bot's round, one step each BOT_STEP ticks: a short push at its start. */
enum { BOT_DOWN, BOT_UP, BOT_RIGHT, BOT_CHOOSE, BOT_SWITCH, BOT_WAIT };
static const int BOT_STEPS[] = {
    BOT_CHOOSE,                          /* NEW: the empty slot 2 is chosen at once */
    BOT_UP, BOT_CHOOSE, BOT_CHOOSE,      /* slot 1 is used: asked, and a second press answers NO */
    BOT_CHOOSE, BOT_RIGHT, BOT_CHOOSE,   /* asked again; YES: written over */
    BOT_SWITCH,                          /* LOAD: the cursor on the first row that can be taken */
    BOT_DOWN, BOT_DOWN, BOT_CHOOSE,      /* slot 3, damaged: refused */
    BOT_DOWN, BOT_CHOOSE,                /* slot 4, finished: refused with the game's words */
    BOT_UP, BOT_UP, BOT_UP, BOT_CHOOSE,  /* slot 1: taken */
    BOT_SWITCH, BOT_WAIT,                /* and back to NEW */
};
enum { BOT_STEP_COUNT = sizeof BOT_STEPS / sizeof BOT_STEPS[0], BOT_STEP = 30, BOT_HOLD = 4 };

static void lab_slot_list_bot(const LabSlotList *s, Input *in, Uint64 tick)
{
    (void)s;   /* the round is fixed; the list follows from it */
    if (tick % BOT_STEP >= BOT_HOLD) return;
    switch (BOT_STEPS[(tick / BOT_STEP) % BOT_STEP_COUNT]) {
    case BOT_DOWN:   in->axis[AXIS_LOOK_Y] = 1.0f; break;
    case BOT_UP:     in->axis[AXIS_LOOK_Y] = -1.0f; break;
    case BOT_RIGHT:  in->axis[AXIS_LOOK_X] = 1.0f; break;
    case BOT_CHOOSE: in->down[ACTION_FIRE] = true; break;
    case BOT_SWITCH: in->down[ACTION_ALT] = true; break;
    default: break;
    }
}

/* The SLOT LIST lab's own checks: one round of its bot (19 steps of 30 ticks)
 * keeps a story in the empty slot at once, is asked about slot 1 and
 * answers NO, is asked again and answers YES, then in LOAD has the damaged
 * and the finished rows refused and takes slot 1. */
static void lab_slot_list_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("slot_list"), 1, 19 * 30);
    const LabSlotList *s = LAB_AS(LabSlotList, &run.state);
    CHECK(s->chosen == 3 && s->overwrites == 1 && s->asked == 2 && s->denied == 2 && s->backs == 0);
    CHECK(s->moved == 8 && s->last_number == 1 && s->mode == SLOT_LIST_NEW);   /* the round ends back in NEW */
    CHECK(s->rows[1].status == SLOT_OK && strcmp(s->rows[1].title, "NEW STORY") == 0);   /* slot 2 holds the new story */
    CHECK(s->list.count == LAB_SLOT_LIST_ROWS && !s->list.confirm);
    LabState copy = run.state;
    CHECK(draw_lab(lab_find("slot_list"), &copy).dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(slot_list, LabSlotList, "SLOT LIST", "THE SAVE SLOTS SCREEN: NEW ASKS BEFORE IT OVERWRITES, LOAD REFUSES WHAT THE GAME REFUSES", "save", lab_slot_list_check);
