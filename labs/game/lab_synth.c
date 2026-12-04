/* =============================================================================
 * game/lab_synth.c: the SYNTH lab, a layer's delay and restrike (audio/sfx_internal.h)
 *
 * What it shows: three sounds of the labs' own (game/sfx.def), each beside
 * the same sound as it had to be written before a synthesiser layer could
 * start late ('delay') or strike its envelope again on each note
 * ('restrike'): a ding-dong, a bell rung three times, a blip and its echo.
 * Each sound's waveform is drawn (its loudest sample in each sliver of
 * time), so the second strike can be SEEN as well as heard: the top panel
 * is the sound, the bottom one the sound before. The arrows (or W / S, or a
 * click on a row) pick one; FIRE plays it, ALT plays the before; a cursor
 * runs along the waveform being heard.
 *
 * The waveforms are rendered once, when the lab starts, with sfx_render
 * (audio/sfx.h: into a buffer of the lab's, no allocation), and kept as
 * columns of peaks in the state. The sounds are played by events
 * (EVT_LAB_SOUND, its value the SfxId: game/game_info.h).
 *
 * Example (from labs/game/lab_synth.c: FIRE plays the picked sound):
 *     lab_emit(t, EVT_LAB_SOUND, (int)EXAMPLES[s->pick].with, PAN_X);
 *
 * start renders each of the six sounds (game/sfx.def) into one scratch
 * buffer with sfx_render and keeps only its shape: for each column of the
 * drawing, the loudest sample in that sliver of time. update picks and
 * plays (events); draw reads the columns and the sounds' designs
 * (sfx_design: where a layer starts, where a note is struck again).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "audio/sound_events.h"   /* sound_for_event: the check asks what sound an event plays */
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "audio/sfx.h"
#include "audio/sfx_internal.h"
#include "core/config.h"
#include "render/font.h"
#include "render/neon.h"

enum {
    LAB_SYNTH_EXAMPLES = 3,     /* the pairs of sounds the lab shows */
    LAB_SYNTH_COLUMNS  = 260,   /* slivers of time in a drawn waveform */
};

/* Which of a pair: the sound with the new field, or the sound before it. */
enum { LAB_SYNTH_WITH, LAB_SYNTH_BEFORE, LAB_SYNTH_KINDS };

typedef struct LabSynth {
    /* Each sound's waveform: the loudest sample (0..1) in each column of
     * LAB_SYNTH_COLUMNS, over the lab's fixed time scale. [example][kind][column]. */
    float peaks[LAB_SYNTH_EXAMPLES][LAB_SYNTH_KINDS][LAB_SYNTH_COLUMNS];
    float seconds[LAB_SYNTH_EXAMPLES][LAB_SYNTH_KINDS];   /* each sound's length */
    int   pick;            /* the example picked, 0..LAB_SYNTH_EXAMPLES-1 */
    int   playing;         /* 0: none; 1 + LAB_SYNTH_WITH or 1 + LAB_SYNTH_BEFORE: the one sounding */
    float play_time;       /* seconds since it started */
    float prev_step;       /* last tick's pick axis (-1..1): a pick moves once per push */
    int   plays;           /* how many sounds FIRE and ALT played (the tests read it) */
} LabSynth;

/* Starts the lab: renders every example's two waveforms, picks the first. */
static void lab_synth_start(LabSynth *s, Uint64 seed);

/* One tick: a push of the arrows (or a click on a row) picks, FIRE / ALT play. */
static void lab_synth_update(LabSynth *s, const LabTick *t);

/* The list on the left, the two waveforms on the right, a line of help. */
static void lab_synth_draw(const LabSynth *s, Renderer *r, float alpha, float time);

/* Picks the next example now and then, plays it, then its before. */
static void lab_synth_bot(const LabSynth *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const float WAVE_SECONDS = 1.5f;     /* the time across a waveform panel */
static const float LIST_X       = 110.0f;   /* the list's left edge */
static const float LIST_W       = 560.0f;
static const float LIST_Y       = 230.0f;   /* the first row's top */
static const float ROW_H        = 150.0f;   /* from one row's top to the next */
static const float PANEL_X      = 760.0f;   /* the waveform panels' left edge */
static const float PANEL_W      = 1040.0f;
static const float PANEL_H      = 270.0f;
static const float TOP_PANEL_Y  = 210.0f;   /* the top panel's top edge */
static const float LOW_PANEL_Y  = 560.0f;
static const float PAN_X        = 960.0f;   /* the sounds play in the middle (no pan) */
static const float STEP_PUSH    = 0.5f;     /* how far an axis is pushed to pick the next */
static const float HELP_Y       = 950.0f;
static const float WAVE_GAIN    = 1.6f;     /* bars drawn this much taller: the sounds peak at 0.3 to 0.6 */
enum { RENDER_RATE = 24000 };               /* samples a second the waveforms are rendered at */

static const Color LIST_COLOR = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color WITH_COLOR = { 1.0f, 0.4f, 0.85f, 1.0f };
static const Color OLD_COLOR  = { 0.55f, 0.65f, 0.8f, 1.0f };
static const Color MARK_COLOR = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color HELP       = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The examples: the sound, the same sound before, and what to call them. */
typedef struct SynthExample {
    SfxId       with, before;
    const char *title;     /* its row in the list */
    const char *how;       /* the row's second line: which field does it */
    const char *uses;      /* the top panel's label */
} SynthExample;

static const SynthExample EXAMPLES[LAB_SYNTH_EXAMPLES] = {
    { SFX_LAB_DING_DONG, SFX_LAB_DING_DONG_BEFORE, "DING-DONG", "THE DONG: DELAY 0.32 S", "WITH DELAY" },
    { SFX_LAB_BELL_THRICE, SFX_LAB_BELL_THRICE_BEFORE, "A BELL RUNG THRICE", "3 STEPS WITH RESTRIKE", "WITH RESTRIKE" },
    { SFX_LAB_ECHO, SFX_LAB_ECHO_BEFORE, "A BLIP AND ITS ECHO", "THE ECHO: DELAY 0.2 S", "WITH DELAY" },
};

/* The scratch buffer start renders each sound into, one after another.
 * Static: 36,000 floats are too many for the stack, and the lab's state
 * keeps only the columns, so it stays small and holds no pointer. Only
 * lab_synth_start writes it, and nothing reads it after. */
enum { SCRATCH_SAMPLES = 36000 };   /* WAVE_SECONDS at RENDER_RATE */
static float g_scratch[SCRATCH_SAMPLES];

/* Renders sound 'id' and writes its waveform's columns; returns its length in seconds. */
static float render_columns(SfxId id, float *columns)
{
    const int count = sfx_render(id, RENDER_RATE, g_scratch, SCRATCH_SAMPLES);
    const float per_column = WAVE_SECONDS * (float)RENDER_RATE / (float)LAB_SYNTH_COLUMNS;
    for (int c = 0; c < LAB_SYNTH_COLUMNS; c++) {
        const int from = (int)((float)c * per_column);
        const int to = SDL_min((int)((float)(c + 1) * per_column), count);
        float peak = 0.0f;
        for (int i = from; i < to; i++) peak = SDL_max(peak, SDL_fabsf(g_scratch[i]));
        columns[c] = peak;
    }
    return (float)sfx_length(id, RENDER_RATE) / (float)RENDER_RATE;
}

static void lab_synth_start(LabSynth *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the synthesiser makes the same sound every time */
    for (int e = 0; e < LAB_SYNTH_EXAMPLES; e++) {
        s->seconds[e][LAB_SYNTH_WITH] = render_columns(EXAMPLES[e].with, s->peaks[e][LAB_SYNTH_WITH]);
        s->seconds[e][LAB_SYNTH_BEFORE] = render_columns(EXAMPLES[e].before, s->peaks[e][LAB_SYNTH_BEFORE]);
    }
}

/* The picked example, kept inside the table whatever the state holds. */
static int picked(const LabSynth *s)
{
    return SDL_clamp(s->pick, 0, LAB_SYNTH_EXAMPLES - 1);
}

/* The row under the pointer, or -1. */
static int row_at(float x, float y)
{
    if (x < LIST_X || x > LIST_X + LIST_W || y < LIST_Y) return -1;
    const int row = (int)((y - LIST_Y) / ROW_H);
    return row < LAB_SYNTH_EXAMPLES ? row : -1;
}

/* Plays one of the picked example's pair and starts its cursor. */
static void play(LabSynth *s, const LabTick *t, int kind)
{
    const SynthExample *ex = &EXAMPLES[picked(s)];
    lab_emit(t, EVT_LAB_SOUND, (int)(kind == LAB_SYNTH_WITH ? ex->with : ex->before), PAN_X);
    s->playing = 1 + kind;
    s->play_time = 0.0f;
    s->plays++;
}

static void lab_synth_update(LabSynth *s, const LabTick *t)
{
    const Input *in = t->in;
    /* One pick a push: down or right is the next, up or left the one before. */
    const float push = in->axis[AXIS_LOOK_Y] + in->axis[AXIS_LOOK_X] + in->move_y + in->move_x;
    const int step = push > STEP_PUSH ? 1 : (push < -STEP_PUSH ? -1 : 0);
    const int prev = s->prev_step > STEP_PUSH ? 1 : (s->prev_step < -STEP_PUSH ? -1 : 0);
    if (step != 0 && step != prev) {
        s->pick = (s->pick + step + LAB_SYNTH_EXAMPLES) % LAB_SYNTH_EXAMPLES;
        s->playing = 0;   /* the cursor belonged to the last pick's waveform */
    }
    s->prev_step = push;
    if (in->mouse_pressed[INPUT_MOUSE_LEFT]) {
        const int row = row_at(in->mouse_x, in->mouse_y);
        if (row >= 0) {
            s->pick = row;   /* the click is FIRE too: it plays the row it picked */
            s->playing = 0;
        }
    }

    if (s->playing != 0) {
        s->play_time += t->dt;
        if (s->play_time > s->seconds[picked(s)][s->playing - 1]) s->playing = 0;
    }
    if (input_pressed(in, ACTION_FIRE)) play(s, t, LAB_SYNTH_WITH);
    if (input_pressed(in, ACTION_ALT)) play(s, t, LAB_SYNTH_BEFORE);
}

/* The list of examples, the picked one framed. */
static void draw_list(const LabSynth *s, Renderer *r)
{
    for (int e = 0; e < LAB_SYNTH_EXAMPLES; e++) {
        const float top = LIST_Y + (float)e * ROW_H;
        const bool picked = e == s->pick;
        const Color c = picked ? LIST_COLOR : color_scale(LIST_COLOR, 0.5f);
        if (picked) {
            neon_panel(r, vec2(LIST_X + LIST_W * 0.5f, top + ROW_H * 0.4f), vec2(LIST_W, ROW_H * 0.8f), LIST_COLOR, 0.3f);
        }
        font_draw_text(r, EXAMPLES[e].title, vec2(LIST_X + 24.0f, top + 24.0f), 26.0f, FONT_ALIGN_LEFT, c);
        font_draw_text(r, EXAMPLES[e].how, vec2(LIST_X + 24.0f, top + 72.0f), 20.0f, FONT_ALIGN_LEFT, color_scale(c, 0.8f));
    }
}

/* The x of 'seconds' into a panel. */
static float time_x(float seconds)
{
    return PANEL_X + seconds / WAVE_SECONDS * PANEL_W;
}

/* Marks where each layer of 'id' starts and, with restrike, where each of
 * its notes is struck: short ticks along the panel's top edge. */
static void draw_strikes(Renderer *r, SfxId id, float top)
{
    const SfxDef *def = sfx_design(id);
    for (int l = 0; l < def->layer_count; l++) {
        const Layer *L = &def->layers[l];
        const int notes = (L->restrike && L->steps > 1) ? L->steps : 1;
        for (int k = 0; k < notes; k++) {
            const float x = time_x(L->delay + L->duration * (float)k / (float)notes);
            neon_line(r, vec2(x, top - 18.0f), vec2(x, top + 14.0f), 3.0f, MARK_COLOR);
        }
    }
}

/* One panel: the sound's columns as bars about a middle line, a cursor if it sounds. */
static void draw_wave(const LabSynth *s, Renderer *r, int kind, float top, float time)
{
    const SynthExample *ex = &EXAMPLES[picked(s)];
    const float *peaks = s->peaks[picked(s)][kind];
    const Color c = kind == LAB_SYNTH_WITH ? WITH_COLOR : OLD_COLOR;
    const float mid = top + PANEL_H * 0.5f, col_w = PANEL_W / (float)LAB_SYNTH_COLUMNS;
    neon_panel(r, vec2(PANEL_X + PANEL_W * 0.5f, mid), vec2(PANEL_W + 40.0f, PANEL_H + 40.0f), c, 0.25f);
    renderer_line(r, vec2(PANEL_X, mid), vec2(PANEL_X + PANEL_W, mid), 1.0f, color_scale(c, 0.4f));
    for (int col = 0; col < LAB_SYNTH_COLUMNS; col++) {
        const float h = SDL_min(peaks[col] * WAVE_GAIN, 1.0f) * PANEL_H;   /* a bar about the middle line */
        if (h < 0.5f) continue;
        renderer_rect(r, vec2(PANEL_X + ((float)col + 0.5f) * col_w, mid), col_w * 0.7f, h, color_scale(c, 1.4f));
    }
    if (kind == LAB_SYNTH_WITH) draw_strikes(r, ex->with, top);
    if (s->playing == 1 + kind) {
        const float x = time_x(s->play_time);
        const float pulse = 0.8f + 0.2f * SDL_sinf(time * 20.0f);
        neon_line(r, vec2(x, top - 6.0f), vec2(x, top + PANEL_H + 6.0f), 3.0f, color_scale(MARK_COLOR, pulse));
    }
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "%s  %.2f S", kind == LAB_SYNTH_WITH ? ex->uses : "BEFORE: NO DELAY NO RESTRIKE",
             (double)s->seconds[picked(s)][kind]);
    font_draw_text(r, text, vec2(PANEL_X, top - 52.0f), 22.0f, FONT_ALIGN_LEFT, c);
}

static void lab_synth_draw(const LabSynth *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks but the cursor, a few pixels a tick */
    draw_list(s, r);
    draw_wave(s, r, LAB_SYNTH_WITH, TOP_PANEL_Y, time);
    draw_wave(s, r, LAB_SYNTH_BEFORE, LOW_PANEL_Y, time);
    /* The time scale under the lower panel, every half second. */
    for (int k = 0; k <= 3; k++) {
        char text[16];
        const float sec = 0.5f * (float)k;
        snprintf(text, sizeof text, "%.1f S", (double)sec);
        font_draw_text(r, text, vec2(time_x(sec), LOW_PANEL_Y + PANEL_H + 34.0f), 20.0f, FONT_ALIGN_CENTER, HELP);
    }
    font_draw_text(r, "UP / DOWN OR CLICK: PICK    FIRE: PLAY IT    ALT: PLAY THE BEFORE", vec2((float)GAME_WIDTH * 0.5f, HELP_Y),
                   24.0f, FONT_ALIGN_CENTER, HELP);
}

static void lab_synth_bot(const LabSynth *s, Input *in, Uint64 tick)
{
    (void)s;   /* a fixed script: the next example, play it, play its before */
    const Uint64 at = tick % 200;
    in->axis[AXIS_LOOK_Y] = (at >= 2 && at < 6) ? 1.0f : 0.0f;   /* the Down arrow: the next */
    in->down[ACTION_FIRE] = at >= 10 && at < 13;
    in->down[ACTION_ALT] = at >= 110 && at < 113;
}

/* How many times a drawn waveform jumps up: a column louder than the
 * quieter of the two before it by a quarter of the loudest column (a strike
 * may be heard over the last one's tail, and take two columns to rise). */
static int column_strikes(const float *peaks)
{
    float loudest = 0.0f;
    for (int c = 0; c < LAB_SYNTH_COLUMNS; c++) loudest = SDL_max(loudest, peaks[c]);
    int strikes = 0;
    bool rising = false;   /* counted already: a strike over two columns counts once */
    for (int c = 0; c < LAB_SYNTH_COLUMNS; c++) {
        const float a = c > 0 ? peaks[c - 1] : 0.0f, b = c > 1 ? peaks[c - 2] : 0.0f;
        const bool jump = peaks[c] - SDL_min(a, b) > 0.25f * loudest;
        if (jump && !rising) strikes++;
        rising = jump;
    }
    return strikes;
}

/* The SYNTH lab: its waveforms show each strike (two for the ding-dong, three
 * for the bell, one for each sound before), its bot plays every example and
 * its before, and an EVT_LAB_SOUND plays the sound its value names. */
static void lab_synth_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("synth"), 1, LAB_TEST_TICKS);
    const LabSynth *s = LAB_AS(LabSynth, &run.state);
    CHECK(column_strikes(s->peaks[0][LAB_SYNTH_WITH]) == 2 && column_strikes(s->peaks[0][LAB_SYNTH_BEFORE]) == 1);
    CHECK(column_strikes(s->peaks[1][LAB_SYNTH_WITH]) == 3 && column_strikes(s->peaks[1][LAB_SYNTH_BEFORE]) == 1);
    CHECK(column_strikes(s->peaks[2][LAB_SYNTH_WITH]) == 2 && column_strikes(s->peaks[2][LAB_SYNTH_BEFORE]) == 1);
    CHECK(s->seconds[0][LAB_SYNTH_WITH] > 1.4f && s->seconds[2][LAB_SYNTH_WITH] > s->seconds[2][LAB_SYNTH_BEFORE]);
    /* Every 200 ticks the bot picks the next and plays it, then its before. */
    CHECK(s->plays == 2 * (LAB_TEST_TICKS / 200) && run.events_seen == s->plays);
    CHECK(s->pick == (LAB_TEST_TICKS / 200) % LAB_SYNTH_EXAMPLES);

    GameEvent e;
    SDL_zero(e);
    e.type = EVT_LAB_SOUND;
    e.value = (int)SFX_LAB_ECHO;
    SfxId id;
    float volume, pan;
    CHECK(sound_for_event(&e, &id, &volume, &pan) && id == SFX_LAB_ECHO && volume > 0.0f);
    e.type = EVT_LAB_PING;   /* the other labs' events keep their own sound */
    CHECK(sound_for_event(&e, &id, &volume, &pan) && id == SFX_POP);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(synth, LabSynth, "SYNTH", "A SOUND LAYER STARTS LATE OR STRIKES EACH NOTE AGAIN", "sound", lab_synth_check);
