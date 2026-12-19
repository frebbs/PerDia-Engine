/* =============================================================================
 * game/world.c: moving between labs, and handing ticks to the open one
 * (see world.h)
 *
 * Every tick, in this order:
 *   the list, if it is open: up / down, the wheel or the pointer move its
 *     cursor (the keys and the wheel scroll it too, the pointer never),
 *     FIRE (or a click) opens the lab under it, LAB LIST or BACK
 *     (Backspace, pad B: handed over by world_wants_back) shuts it;
 *     the lab waits meanwhile;
 *   otherwise NEXT LAB, PREVIOUS LAB and LAB LIST; and if none of them, the
 *     open lab's own tick (lab_update), with its clock and its generator.
 * The World never plays a sound or draws: it emits events, as the labs do.
 * ============================================================================= */

#include "game/world.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "audio/audio3d.h"         /* AudioScene: labs_audio_scene */
#include "game/lab_ui_screen.h"    /* LabUiScreen, lab_def_ui_screen: this lab's own screen takes the page keys and BACK */
#include "game/lab_wants_back.h"   /* LabWantsBack, lab_def_wants_back */

static void emit(World *w, EventType type, int value)
{
    const GameEvent e = {
        .type = type, .value = value,   /* no place: heard centred */
        .difficulty = (int)w->difficulty, .mode = (int)w->mode, .cheated = w->cheated || w->demo,
    };
    events_push(&w->events, &e);   /* copied into the queue: 'e' may go when this returns */
}

void world_open_lab(World *w, LabId id)
{
    if (id < 0 || id >= lab_count()) id = 0;
    /* A seed of the lab's own: the run's seed mixed with the lab's number
     * (a large odd constant spreads neighbouring ids far apart). */
    const Uint64 seed = w->seed ^ ((Uint64)(id + 1) * 0x9E3779B97F4A7C15ull);
    w->lab = id;
    w->lab_time = 0.0f;
    w->lab_mouse_look = false;   /* every lab opens with the pointer free */
    SDL_zero(w->lab_ear);        /* ...and with no listener */
    w->list_open = false;
    rng_seed(&w->lab_rng, seed, 7u);
    lab_start(id, &w->lab_state, seed);
    emit(w, EVT_LAB_CHANGED, (int)id);
}

void world_start(World *w, const GameSetup *setup)
{
    /* Copy the setup FIRST: 'setup' may point at w->setup itself, which the
     * memset below would wipe. */
    const GameSetup s = *setup;
    SDL_memset(w, 0, sizeof *w);
    w->setup      = s;
    w->mode       = s.mode;
    w->difficulty = s.difficulty;
    w->seed       = s.seed;
    w->demo       = s.demo;
    w->speed_percent = s.speed_percent > 0 ? s.speed_percent : 100;
    w->cheated    = s.infinite_lives || s.cheat_ship;
    w->phase      = PHASE_PLAYING;
    w->shake_strength = 1.0f;
    emit(w, EVT_GAME_STARTED, 0);
    w->lab_group = LAB_NONE;
    world_open_lab(w, 0);
    if (s.demo) world_pin_group(w, labs_demo_group());   /* PERDIA_LAB_GROUP: the demo shows one group */
}

void world_pin_group(World *w, int group)
{
    if (group < 0 || group >= lab_group_count() || lab_group_size(group) == 0) return;
    w->lab_group = group;
    world_open_lab(w, lab_group_first(group));
}

int world_list_first_row(const World *w)
{
    return w->list_first;
}

/* Scrolls the list just far enough to show the cursor's row: up to it when
 * it is above the first row shown, down to it when it is below the last.
 * Called after the keys or the wheel moved the cursor, and when the list
 * opens. The last line keeps the scroll inside the list whatever
 * tune.list_rows is (Debug: F7 reads the tuning file again while running). */
static void list_show_cursor(World *w)
{
    const int rows = SDL_max(1, tune.list_rows);
    if (w->list_cursor < w->list_first) w->list_first = w->list_cursor;
    if (w->list_cursor >= w->list_first + rows) w->list_first = w->list_cursor - rows + 1;
    w->list_first = SDL_clamp(w->list_first, 0, SDL_max(0, lab_list_count() - rows));
}

/* The list: a held up / down key steps the cursor once (the menus' own
 * keys, Input.menu_y), the wheel and the pointer move it too, FIRE (or
 * Enter, the menus' CONFIRM) opens the lab under it.
 *
 * The pointer only sets the cursor, to the row it is over; it never
 * scrolls. If the scroll followed the cursor here, the row under a resting
 * pointer would be another lab every tick: the pointer picks a row, the
 * list scrolls to it, and a different lab is now under the pointer. */
static void update_list(World *w, const Input *in)
{
    if (input_pressed(in, ACTION_LAB_LIST) || input_pressed(in, ACTION_BACK)) {
        w->list_open = false;
        return;
    }
    int step = 0;
    if (in->menu_y != 0.0f && w->list_prev_y == 0.0f) step = in->menu_y > 0.0f ? 1 : -1;
    w->list_prev_y = in->menu_y;
    if (in->wheel != 0.0f) step = in->wheel > 0.0f ? -1 : 1;   /* the wheel up: the row above */
    if (step != 0) {
        w->list_cursor = lab_list_step(w->list_cursor, step);
        list_show_cursor(w);
        emit(w, EVT_LAB_PING, w->list_cursor);
    }
    if (in->mouse_moved) {   /* the row under the pointer, as scene_draw.c lays the rows out */
        const int first = world_list_first_row(w);
        const int row = (int)SDL_floorf((in->mouse_y - tune.list_top) / tune.list_row_height);
        if (row >= 0 && row < tune.list_rows && first + row < lab_list_count() && lab_list_row(first + row).lab != LAB_NONE) w->list_cursor = first + row;   /* a heading is no lab: the cursor stays */
    }
    if (input_pressed(in, ACTION_FIRE) || input_pressed(in, ACTION_CONFIRM)) world_open_lab(w, lab_list_row(w->list_cursor).lab);   /* Space, a click, Enter */
}

void world_update(World *w, const Input *in, int players, float dt)
{
    (void)players;   /* one player: 'in' is in[0] */
    events_clear(&w->events);
    w->time       += dt;
    w->phase_time += dt;

    if (w->list_open) {
        update_list(w, in);
        return;
    }
    /* NEXT LAB and PREVIOUS LAB share their pad buttons and Page Up / Page
     * Down with the engine's fixed page actions, which turn the pages of a
     * lab's own screen (ui/ui_screen.h). While such a screen is open
     * (ui_wants_keys: the keys are its own) a press of one of those is
     * the screen's alone; Tab still goes to the next lab. */
    const bool screen = lab_def(w->lab) == &lab_def_ui_screen && ui_wants_keys(&LAB_AS(LabUiScreen, &w->lab_state)->ui);
    const bool page_next = screen && input_down(in, ACTION_MENU_PAGE_NEXT);
    const bool page_prev = screen && input_down(in, ACTION_MENU_PAGE_PREV);
    if (input_pressed(in, ACTION_NEXT_LAB) && !page_next) {
        world_open_lab(w, lab_step_in(w->lab, 1, w->lab_group));
        return;
    }
    if (input_pressed(in, ACTION_PREV_LAB) && !page_prev) {
        world_open_lab(w, lab_step_in(w->lab, -1, w->lab_group));
        return;
    }
    if (input_pressed(in, ACTION_LAB_LIST)) {
        w->list_open = true;
        w->list_cursor = lab_list_row_of(w->lab);
        list_show_cursor(w);           /* scrolled as it was left, or to the open lab's row */
        w->list_prev_y = in->menu_y;   /* a key already held does not step at once */
        return;
    }
    const LabTick t = { .in = in, .dt = dt, .time = w->lab_time, .events = &w->events, .rng = &w->lab_rng, .mouse_look = &w->lab_mouse_look,
                       .ear = &w->lab_ear };
    lab_update(w->lab, &w->lab_state, &t);
    w->lab_time += dt;
}

/* ---- The engine's other questions, and the dev cheats -------------------- */

/* How many drawn frames the engine has handed to labs_frame_input. On the
 * draw side, so not in the World (the rules never see it): a file-scope
 * static, zero when the program starts. */
static int g_frame_inputs;

void labs_frame_input(World *w, const Input *in)
{
    (void)w;
    (void)in;
    g_frame_inputs++;
}

int labs_frame_inputs(void)
{
    return g_frame_inputs;
}

/* How many times the engine has called GAME_BETWEEN_TICKS (labs_between_ticks). */
static int g_between_ticks;

void labs_between_ticks(World *w)
{
    (void)w;
    g_between_ticks++;
}

int labs_between_tick_calls(void)
{
    return g_between_ticks;
}

/* How many times the engine has called GAME_PLAY_LEFT (labs_play_left), and the last reason. */
static int g_play_left;
static int g_play_left_last = -1;

void labs_play_left(World *w, GamePlayLeft why)
{
    (void)w;
    g_play_left++;
    g_play_left_last = (int)why;
}

int labs_play_left_calls(void)
{
    return g_play_left;
}

int labs_play_left_last(void)
{
    return g_play_left_last;
}

/* The occluder the engine is handed: asks the open lab's own (LabEar), with
 * its state. 'user' is the World, only read. */
static float lab_occlusion(void *user, Vec3 ear, Vec3 at)
{
    const World *w = user;
    return w->lab_ear.occlusion != NULL ? w->lab_ear.occlusion(&w->lab_state, ear, at) : 0.0f;
}

bool labs_audio_scene(const World *w, AudioScene *out)
{
    if (!w->lab_ear.on || w->list_open) return false;   /* no listener: placed sounds play centred */
    out->listener = w->lab_ear.listener;
    out->occluder = lab_occlusion;
    out->user = (void *)w;            /* the occluder only reads it; the cast drops 'const' for the callback's pointer */
    out->outside = w->lab_ear.room;   /* no zones: the lab picked its room itself */
    return true;
}

bool labs_mouse_look(const World *w)
{
    return w->lab_mouse_look && !w->list_open;   /* the list is picked with a free pointer */
}

GameBack world_wants_back(const World *w)
{
    if (w->list_open) return GAME_BACK_TO_WORLD;   /* BACK shuts the list; Esc still pauses */
    /* A lab whose own screen takes BACK answers for itself (one line each). */
    if (lab_def(w->lab) == &lab_def_wants_back) return lab_wants_back_answer(LAB_CONST_AS(LabWantsBack, &w->lab_state));
    if (lab_def(w->lab) == &lab_def_ui_screen) return lab_ui_screen_answer(LAB_CONST_AS(LabUiScreen, &w->lab_state));
    return GAME_BACK_PAUSES;
}

void world_set_speed(World *w, int percent)
{
    w->speed_percent = percent;
}

float world_music_intensity(const World *w)
{
    (void)w;
    return 0.3f;
}

void world_apply_autofire(const World *w, Input *in)
{
    if (w->list_open) return;   /* there FIRE opens a lab: never pressed for the player */
    input_autofire(in, ACTION_FIRE, false);
}

void world_cheat_set_infinite_lives(World *w, bool on)
{
    w->cheated = w->cheated || on;
}

void world_cheat_set_immortal(World *w, bool on)
{
    w->cheat_immortal = on;
    w->cheated = w->cheated || on;
}

int world_cheat_skip_wave(World *w)
{
    world_open_lab(w, lab_step_in(w->lab, 1, w->lab_group));
    return 0;   /* no waves: a skip to one never gets there (app_skip_to_wave) */
}

void world_cheat_clear_wave(World *w)
{
    world_open_lab(w, w->lab);
}
