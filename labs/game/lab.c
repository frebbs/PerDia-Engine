/* =============================================================================
 * game/lab.c: the labs' table, their groups and the list, and the calls that
 * go through the table (see lab.h)
 *
 * The table itself is written by CMake (game/lab_table.h): this file only
 * reads it. Nothing here names a lab. Then the leave hook (lab_on_leave) and,
 * at the end, the labs' sound hook: EVT_LAB_SOUND plays the sound its value names.
 * ============================================================================= */

#include "game/lab.h"

#include <SDL3/SDL.h>
#include "game/game_info.h"   /* labs_sound_for_event, the GAME_SOUND_FOR_EVENT hook defined at the end */
#include "game/lab_table.h"

int lab_count(void)
{
    return LAB_TABLE_COUNT;
}

const LabDef *lab_def(int index)
{
    return LAB_TABLE[(index >= 0 && index < LAB_TABLE_COUNT) ? index : 0];
}

LabId lab_find(const char *name)
{
    for (int i = 0; name != NULL && i < LAB_TABLE_COUNT; i++) {
        if (SDL_strcmp(LAB_TABLE[i]->name, name) == 0) return i;
    }
    return LAB_NONE;
}

int lab_group_count(void)
{
    return LAB_GROUP_COUNT;
}

const char *lab_group_name(int group)
{
    return (group >= 0 && group < LAB_GROUP_COUNT) ? LAB_GROUP_NAMES[group] : "";
}

int lab_group_find(const char *name)
{
    for (int g = 0; name != NULL && g < LAB_GROUP_COUNT; g++) {
        if (SDL_strcmp(LAB_GROUP_NAMES[g], name) == 0) return g;
    }
    return LAB_NONE;
}

int lab_group_of(LabId id)
{
    return lab_group_find(lab_def(id)->group);
}

int lab_group_size(int group)
{
    int n = 0;
    for (int i = 0; i < LAB_TABLE_COUNT; i++) n += lab_group_of(i) == group ? 1 : 0;
    return n;
}

LabId lab_group_first(int group)
{
    for (int i = 0; i < LAB_TABLE_COUNT; i++) {
        if (lab_group_of(i) == group) return i;
    }
    return LAB_NONE;
}

LabId lab_step_in(LabId id, int step, int group)
{
    const int n = LAB_TABLE_COUNT;
    const int dir = step < 0 ? -1 : 1;
    LabId at = id;
    for (int tries = 0; tries < n; tries++) {
        at = (((at + dir) % n) + n) % n;   /* % can be negative in C: add n and take it again */
        if (group == LAB_NONE || lab_group_of(at) == group) return at;
    }
    return id;   /* the group has no lab: stay */
}

LabId lab_step(LabId id, int step)
{
    return lab_step_in(id, step, LAB_NONE);
}

/* ---- The list ------------------------------------------------------------------ */

/* The list's rows, worked out the first time they are asked for and kept:
 * LIST_MAX rows is room for 256 labs and their groups' headings. A row holds
 * a lab's number, or -1 - group for a heading. */
enum { LIST_MAX = 320 };
static int g_rows[LIST_MAX];
static int g_row_count;
static int g_row_of[LIST_MAX];   /* a lab's row (indexed by the lab's number) */

static void list_build(void)
{
    if (g_row_count > 0) return;
    for (int g = 0; g < LAB_GROUP_COUNT; g++) {
        if (lab_group_size(g) == 0) continue;
        if (g_row_count < LIST_MAX) g_rows[g_row_count++] = -1 - g;
        for (int i = 0; i < LAB_TABLE_COUNT; i++) {
            if (lab_group_of(i) != g || g_row_count >= LIST_MAX) continue;
            g_row_of[i] = g_row_count;
            g_rows[g_row_count++] = i;
        }
    }
}

int lab_list_count(void)
{
    list_build();
    return g_row_count;
}

LabListRow lab_list_row(int row)
{
    list_build();
    const int v = g_rows[(row >= 0 && row < g_row_count) ? row : 0];
    if (v < 0) return (LabListRow){ .lab = LAB_NONE, .group = -1 - v, .group_size = lab_group_size(-1 - v) };
    const int g = lab_group_of(v);
    return (LabListRow){ .lab = v, .group = g, .group_size = lab_group_size(g) };
}

int lab_list_row_of(LabId id)
{
    list_build();
    return g_row_of[(id >= 0 && id < LAB_TABLE_COUNT) ? id : 0];
}

int lab_list_step(int row, int step)
{
    list_build();
    const int dir = step < 0 ? -1 : 1;
    int at = row;
    for (int tries = 0; tries < g_row_count; tries++) {
        at = (((at + dir) % g_row_count) + g_row_count) % g_row_count;
        if (g_rows[at] >= 0) return at;
    }
    return row;
}

/* ---- What a lab does ---------------------------------------------------------- */

/* The open lab's leave function (lab_on_leave), or NULL. */
static LabLeave g_leave;

void lab_on_leave(LabLeave leave)
{
    g_leave = leave;
}

void lab_leave(void)
{
    const LabLeave leave = g_leave;
    g_leave = NULL;   /* forgotten first: called once even if it registers again */
    if (leave != NULL) leave();
}

void lab_start(LabId id, LabState *s, Uint64 seed)
{
    lab_leave();   /* the lab that was open (or this one, started again) lets go of what it made */
    SDL_memset(s, 0, sizeof *s);   /* the whole arena, padding too: two starts give the same bytes */
    lab_def(id)->start(s->bytes, seed);
}

void lab_update(LabId id, LabState *s, const LabTick *t)
{
    lab_def(id)->update(s->bytes, t);
}

void lab_draw(LabId id, const LabState *s, Renderer *r, float alpha, float time)
{
    lab_def(id)->draw(s->bytes, r, alpha, time);
}

void lab_bot(LabId id, const LabState *s, Input *in, Uint64 tick)
{
    lab_def(id)->bot(s->bytes, in, tick);
}

void lab_input_begin(Input *in)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->was_down[a] = in->down[a];
        in->down[a] = false;
    }
    for (int k = 0; k < AXIS_COUNT; k++) in->axis[k] = 0.0f;
    in->mouse_dx = in->mouse_dy = 0.0f;
    in->wheel = in->wheel_x = in->pinch = 0.0f;
    in->menu_x = in->menu_y = 0.0f;
    in->typed_count = 0;   /* no key typed, no modifier held, unless the bot says so this tick */
    in->shift = in->ctrl = false;
    /* The pointer too: no place, not seen, not moved, no button. A bot that
     * uses it sets it again every tick. Without this, what one lab's bot
     * left here (a click, "the pointer moved") would still be set when the
     * demo opens the next lab, whose bot may never touch the pointer. */
    in->mouse_x = in->mouse_y = 0.0f;
    in->mouse_moved = in->mouse_seen = false;
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) {
        in->mouse_was_down[b] = in->mouse_down[b];
        in->mouse_down[b] = false;
        in->mouse_pressed[b] = false;
    }
}

void lab_input_end(Input *in)
{
    for (int a = 0; a < ACTION_COUNT; a++) in->pressed[a] = in->down[a] && !in->was_down[a];
    in->move_x = in->axis[AXIS_MOVE_X];
    in->move_y = in->axis[AXIS_MOVE_Y];
}

void lab_emit(const LabTick *t, EventType type, int value, float x)
{
    /* A compound literal: every field not named is zero. The queue copies
     * it, so it may go when this returns. */
    const GameEvent e = { .type = type, .value = value, .place = EVENT_PLACE_SCREEN, .screen_x = x, .wave = 1, .lives = 1 };
    events_push(t->events, &e);
}

void lab_emit_at(const LabTick *t, EventType type, int value, Vec3 at)
{
    const GameEvent e = { .type = type, .value = value, .place = EVENT_PLACE_WORLD, .at = at, .wave = 1, .lives = 1 };
    events_push(t->events, &e);
}

bool labs_sound_for_event(const GameEvent *e, SfxId *id, float *volume)
{
    (void)volume;   /* the table's loudness (game/sounds.def) stays */
    if (e->type == EVT_LAB_SOUND && e->value >= 0 && e->value < SFX_COUNT) {
        *id = (SfxId)e->value;   /* an int that names a sound: the lab emitted an SfxId */
    }
    return true;
}
