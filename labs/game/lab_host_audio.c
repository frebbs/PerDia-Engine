/* =============================================================================
 * game/lab_host_audio.c: the HOST AUDIO lab: a narrating voice over a tone
 * and a chime, with the duck and the volumes
 *
 * What it shows: audio/host_audio.h, the mixer of a HOST (a program that is
 * not an arcade game: core/host.h), and the sound settings of
 * core/host_settings.h with their ready-made page (ui/ui_settings.h):
 *   PLAY THE VOICE  speaks a short clip (labs/data/lab_voice.ogg, 22 kHz mono
 *     Ogg Vorbis, decoded on a worker thread); pressed again while it
 *     speaks, the clip starts again with no click;
 *   PAUSE and STOP  hold it where it is, or end it, with a short fade;
 *   TONE            a LIVE SOURCE: a soft chord the mixer pulls from this
 *     lab's callback on the audio thread;
 *   CHIME           a SOUND: samples made once and handed to the mixer;
 *   the DUCK        while the voice speaks, the tone and the chime are
 *     lowered, and come back after: heard, and shown as the OTHER SOUNDS bar;
 *   NARRATION and the VOLUMES, as a host's options page has them (the
 *     music's is the MUSIC lab's).
 *
 * TWO MIXERS. The labs are a game: the program's own sounds come from the
 * App's mixer (audio/audio.h). This lab opens a host's mixer beside it, as
 * a host would have it in its Host (HostDesc.audio); SDL adds the two
 * together at the device.
 *
 * THE STATE AND THE SOUND. The lab's state is what the framework replays
 * and compares: which buttons were pressed, the settings, a count of each.
 * The mixer is NOT in it: it lives outside the state (g_audio), is opened by
 * the first frame drawn on a real renderer (never in a test, which has no
 * device and must make no noise) and closed when the lab is left
 * (lab_on_leave). The update tells it what to do; with the mixer off every
 * call is a no-op, so the state comes out the same with or without sound.
 * What is HEARD (the voice's position, the duck's gain) is read from the
 * mixer by the draw and never stored.
 *
 * The interface is lab_ui.c's pattern: one function of pieces called from
 * the update (the tick's pass, which acts) and from the draw (the frame's
 * pass, on a copy, which draws).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "audio/host_audio.h"
#include "core/config.h"
#include "core/host_settings.h"
#include "ui/ui.h"
#include "ui/ui_settings.h"

typedef struct LabHostAudio {
    Ui           ui;
    HostSettings settings;   /* the sound page's: narration and the four volumes */
    bool         paused;     /* PAUSE is on */
    bool         tone;       /* TONE is on */
    bool         spare[2];   /* always false: no hidden padding */
    int          plays;      /* times PLAY THE VOICE was pressed */
    int          stops;      /* times STOP was */
    int          chimes;     /* times CHIME was */
    int          changes;    /* ticks on which a toggle or a volume changed */
} LabHostAudio;

/* Starts the lab: the engine's default settings, the tone on, nothing speaking. */
static void lab_host_audio_start(LabHostAudio *s, Uint64 seed);

/* One tick: the pieces act, and the mixer (when there is one) is told. */
static void lab_host_audio_update(LabHostAudio *s, const LabTick *t);

/* Opens the mixer on the first real frame, then the pieces and what is heard. */
static void lab_host_audio_draw(const LabHostAudio *s, Renderer *r, float alpha, float time);

/* With the keys alone: plays the voice, pauses and resumes it, sounds the chime, turns the master volume down. */
static void lab_host_audio_bot(const LabHostAudio *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, seconds, hertz, gains. */
static const char  VOICE_PATH[] = "data/lab_voice.ogg";   /* beside the program (the labs' data folder) */
static const float MARGIN       = 80.0f;
static const float ACT_WIDTH    = 700.0f;
static const float HEARD_WIDTH  = 700.0f;
static const float HELP_Y       = 130.0f;     /* the help line, from the bottom (clear of the demo's strip) */
static const float TONE_GAIN    = 0.2f;       /* the live source's gain in the mixer */
static const float TONE_LOW     = 220.0f;     /* the chord: an A and the E above it */
static const float TONE_HIGH    = 330.0f;
static const float TONE_FADE    = 0.05f;      /* seconds the tone takes to come and go */
static const float CHIME_HZ     = 880.0f;
static const float CHIME_DECAY  = 7.0f;       /* how fast it dies away: e to the minus this, a second */
enum { CHIME_SAMPLES = AUDIO_SAMPLE_RATE * 6 / 10 };   /* 0.6 s */

/* ---- The mixer, outside the state -------------------------------------------------- */

/* The tone's state. 'on' is written by the main thread and read by the
 * audio thread: an SDL_AtomicInt, a number read and written whole by any
 * thread without a lock. The rest only the callback touches. */
typedef struct Tone {
    SDL_AtomicInt on;
    float         phase_low, phase_high;   /* radians: where each wave is */
    float         level;                   /* 0..1, glides towards 'on' so the tone never clicks */
} Tone;

static HostAudio g_audio;    /* the host's mixer; zeroed = off (every call a no-op) */
static bool      g_opened;   /* the draw tried to open it (once for each visit of the lab) */
static Tone      g_tone;
static int       g_chime = -1;   /* the chime's number in the mixer, -1: none */

/* THE LIVE SOURCE's callback: the next 'frames' samples of a soft chord.
 * It RUNS ON THE AUDIO THREAD (audio/host_audio.h has the rules): no
 * allocation, no log, nothing that waits; it reads 'on' atomically and
 * keeps its phases to itself. */
static void tone_pull(void *ctx, float *mono, int frames)
{
    Tone *t = ctx;
    const float want = SDL_GetAtomicInt(&t->on) ? 1.0f : 0.0f;
    const float glide = 1.0f / ((float)AUDIO_SAMPLE_RATE * TONE_FADE);
    const float step_low = 2.0f * SDL_PI_F * TONE_LOW / (float)AUDIO_SAMPLE_RATE;
    const float step_high = 2.0f * SDL_PI_F * TONE_HIGH / (float)AUDIO_SAMPLE_RATE;
    for (int i = 0; i < frames; i++) {
        if (t->level < want) t->level = SDL_min(t->level + glide, want);
        if (t->level > want) t->level = SDL_max(t->level - glide, want);
        mono[i] = (SDL_sinf(t->phase_low) + 0.6f * SDL_sinf(t->phase_high)) * 0.5f * t->level;
        t->phase_low += step_low;
        t->phase_high += step_high;
        if (t->phase_low > 2.0f * SDL_PI_F) t->phase_low -= 2.0f * SDL_PI_F;   /* kept small: a float loses precision as it grows */
        if (t->phase_high > 2.0f * SDL_PI_F) t->phase_high -= 2.0f * SDL_PI_F;
    }
}

/* The chime's samples: a note and its fifth, dying away. */
static void make_chime(float *out, int count)
{
    for (int i = 0; i < count; i++) {
        const float sec = (float)i / (float)AUDIO_SAMPLE_RATE;
        const float body = SDL_sinf(2.0f * SDL_PI_F * CHIME_HZ * sec) + 0.5f * SDL_sinf(2.0f * SDL_PI_F * CHIME_HZ * 1.5f * sec);
        out[i] = 0.4f * body * SDL_expf(-CHIME_DECAY * sec);
    }
}

/* lab_on_leave: the mixer closed (its thread stopped: the tone's callback
 * cannot be running after this), so the next lab is quiet. */
static void close_audio(void)
{
    host_audio_shutdown(&g_audio);
    g_opened = false;
    g_chime = -1;
}

/* The mixer, opened once for each visit: a device, the tone as a live
 * source, the chime as a sound. No device: it stays off and the lab is silent. */
static void open_audio(void)
{
    if (g_opened) return;
    g_opened = true;
    lab_on_leave(close_audio);
    if (!host_audio_init(&g_audio)) return;
    static float chime[CHIME_SAMPLES];   /* static: too big for the stack; the mixer keeps a copy */
    make_chime(chime, CHIME_SAMPLES);
    g_chime = host_audio_sound_add(&g_audio, chime, CHIME_SAMPLES);
    g_tone.level = 0.0f;
    (void)host_audio_live_add(&g_audio, tone_pull, &g_tone, TONE_GAIN);
}

/* The settings and the tone's switch, into the mixer: every tick, so a
 * mixer opened after the lab started catches up. */
static void tell_mixer(const LabHostAudio *s)
{
    SDL_SetAtomicInt(&g_tone.on, s->tone ? 1 : 0);
    host_audio_set_volumes(&g_audio, host_settings_gain(s->settings.volume_master), host_settings_gain(s->settings.volume_voice),
                           host_settings_gain(s->settings.volume_sounds), host_settings_gain(s->settings.volume_music));
    host_audio_set_narration(&g_audio, s->settings.narration);
}

/* ---- The pieces ---------------------------------------------------------------------- */

/* What the mixer says is heard now: read by the draw, never stored in the state. */
typedef struct Heard {
    bool  device, playing, paused;
    float position, length, duck;
} Heard;

/* What the acting pieces did this tick. */
typedef struct Pressed {
    bool play, stop, chime, changed;
} Pressed;

/* The panel of what is heard. */
static void heard_panel(Ui *ui, const Heard *h)
{
    char text[48];   /* snprintf never writes past 'sizeof text' bytes */
    ui_panel_begin(ui, HUD_MIDDLE_RIGHT, MARGIN, 0.0f, HEARD_WIDTH, "WHAT IS HEARD");
    ui_value(ui, "DEVICE", h->device ? "OPEN" : "NONE: SILENT");
    if (h->playing && h->paused) {
        snprintf(text, sizeof text, "HELD AT %.1f S", (double)h->position);
    } else if (h->playing) {
        snprintf(text, sizeof text, "SPEAKING %.1f OF %.1f S", (double)h->position, (double)h->length);
    } else {
        snprintf(text, sizeof text, "SILENT");
    }
    ui_value(ui, "VOICE", text);
    ui_bar(ui, "THE CLIP", h->length > 0.0f ? h->position / h->length : 0.0f, 0.0f);
    ui_bar(ui, "OTHER SOUNDS", h->duck, 0.0f);
    ui_note(ui, "WHILE THE VOICE SPEAKS, THE TONE AND THE CHIME ARE LOWERED (THE DUCK) AND COME BACK AFTER.", UI_ROLE_DIM);
    ui_panel_end(ui);
}

/* The interface, whole: the acting panel on 'set' (the state, or the
 * draw's copy of it), then what is heard. */
static Pressed lab_pieces(Ui *ui, LabHostAudio *set, const Heard *heard)
{
    Pressed p = { 0 };
    ui_panel_begin(ui, HUD_MIDDLE_LEFT, MARGIN, 0.0f, ACT_WIDTH, "A HOST'S SOUND");
    p.play = ui_button(ui, "PLAY THE VOICE");
    p.changed = ui_toggle(ui, "PAUSE", &set->paused);
    p.stop = ui_button(ui, "STOP");
    p.changed = ui_toggle(ui, "TONE (A LIVE SOURCE)", &set->tone) || p.changed;   /* the piece first: || would skip it */
    p.chime = ui_button(ui, "CHIME (A SOUND)");
    ui_heading(ui, "A HOST'S SOUND SETTINGS");
    p.changed = ui_settings_sound(ui, &set->settings, NULL) || p.changed;
    ui_panel_end(ui);
    heard_panel(ui, heard);
    return p;
}

static void lab_host_audio_start(LabHostAudio *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    host_settings_default(&s->settings);
    s->tone = true;
}

static void lab_host_audio_update(LabHostAudio *s, const LabTick *t)
{
    UiInput in;
    ui_input_from_actions(&in, t->in);
    const Heard nothing = { .duck = 1.0f };   /* the tick's pass draws nothing: the layout is the same */
    ui_begin(&s->ui, NULL, &in, t->dt);
    const bool was_paused = s->paused;
    const Pressed p = lab_pieces(&s->ui, s, &nothing);
    ui_end(&s->ui);

    /* The mixer is told; its answers are not kept (the state must not
     * depend on whether there is a sound device). */
    if (p.play) {
        s->plays++;
        s->paused = false;   /* a new clip always speaks */
        (void)host_audio_voice_play(&g_audio, VOICE_PATH);
    }
    if (p.stop) {
        s->stops++;
        s->paused = false;
        host_audio_voice_stop(&g_audio);
    }
    if (s->paused != was_paused) host_audio_voice_pause(&g_audio, s->paused);
    if (p.chime) {
        s->chimes++;
        host_audio_sound_play(&g_audio, g_chime, 1.0f, 0.0f);
    }
    if (p.changed) s->changes++;
    tell_mixer(s);
}

static void lab_host_audio_draw(const LabHostAudio *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between two ticks */
    (void)time;
    if (!renderer_is_collecting(r)) open_audio();   /* a real frame: somebody may be listening */
    host_audio_update(&g_audio);                    /* the voice's finished clips freed (a Host: host_run does it) */
    const Heard heard = { .device = host_audio_on(&g_audio),
                          .playing = host_audio_voice_playing(&g_audio),
                          .paused = host_audio_voice_paused(&g_audio),
                          .position = host_audio_voice_position(&g_audio),
                          .length = host_audio_voice_length(&g_audio),
                          .duck = host_audio_duck_gain(&g_audio) };
    /* The frame's pass on a copy: the draw must leave the state as it was. */
    LabHostAudio now = *s;
    ui_begin(&now.ui, r, NULL, 0.0f);
    (void)lab_pieces(&now.ui, &now, &heard);
    ui_text_at(&now.ui, HUD_BOTTOM_CENTRE, 0.0f, HELP_Y, "UP / DOWN: PICK    FIRE: PRESS    LEFT / RIGHT: A VOLUME    OR THE POINTER",
               UI_ROLE_DIM);
    ui_end(&now.ui);
}

/* ---- The bot ---------------------------------------------------------------------- */

/* A key the bot taps: held for three ticks from tick 'at' of the lap. */
static bool tap(Uint64 now, Uint64 at)
{
    return now >= at && now < at + 3;
}

static void lab_host_audio_bot(const LabHostAudio *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 at = tick % 600;   /* a lap of ten seconds */
    if ((tick / 600) % 2 == 0) {
        /* Down to PLAY THE VOICE and press it; a second and a half in, PAUSE
         * for a second; the CHIME under the voice (ducked); then down to
         * MASTER VOLUME and a step lower. */
        in->menu_y = (tap(at, 10) || tap(at, 110) || tap(at, 200) || tap(at, 210) || tap(at, 220) || tap(at, 280) ||
                      tap(at, 290)) ? 1.0f : 0.0f;
        in->down[ACTION_FIRE] = tap(at, 30) || tap(at, 120) || tap(at, 180) || tap(at, 240);
        in->menu_x = tap(at, 320) ? -1.0f : 0.0f;
    } else {
        /* The step back, up to STOP (the voice ended by itself long before)
         * and to the top again. */
        in->menu_x = tap(at, 30) ? 1.0f : 0.0f;
        in->menu_y = (tap(at, 60) || tap(at, 70) || tap(at, 80) || tap(at, 90) || tap(at, 130) || tap(at, 140)) ? -1.0f : 0.0f;
        in->down[ACTION_FIRE] = tap(at, 110);
    }
}

/* Pulls 'frames' frames of an offline mixer's sound and throws them away. */
static void pull(HostAudio *a, int frames)
{
    static float out[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    while (frames > 0) {
        const int n = SDL_min(frames, AUDIO_MIX_FRAMES);
        host_audio_mix(a, out, n);
        frames -= n;
    }
    host_audio_update(a);
}

/* HOST AUDIO: in its first lap the bot plays the voice, pauses and resumes
 * it, sounds the chime and turns the master volume a step down, and the
 * mixer stayed off (a test opens no device). Then, on a mixer with no
 * device whose sound the check pulls by hand: the lab's clip is found
 * beside the program and decoded, the voice moves on as the sound is
 * pulled, and the duck lowers the rest while it speaks and lets it back. */
static void lab_host_audio_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("host_audio"), 1, LAB_TEST_TICKS);
    const LabHostAudio *s = LAB_AS(LabHostAudio, &run.state);
    CHECK(s->plays == 1 && s->chimes == 1 && s->stops == 0 && !s->paused && s->tone);
    CHECK(s->changes == 3 && s->settings.volume_master == 80 - UI_SETTINGS_VOLUME_STEP && s->settings.narration);
    CHECK(!host_audio_on(&g_audio) && !g_opened);
    run_lab(&run, lab_find("host_audio"), 1, LAB_TEST_TICKS * 2);
    HostSettings defaults;
    host_settings_default(&defaults);
    CHECK(SDL_memcmp(&s->settings, &defaults, sizeof defaults) == 0 && s->stops == 1 && s->changes == 4);

    static HostAudio offline;
    host_audio_init_offline(&offline);
    Tone tone = { 0 };
    SDL_SetAtomicInt(&tone.on, 1);
    CHECK(host_audio_live_add(&offline, tone_pull, &tone, TONE_GAIN) == 0);
    pull(&offline, AUDIO_SAMPLE_RATE / 2);
    CHECK(tone.level == 1.0f && host_audio_duck_gain(&offline) == 1.0f);
    CHECK(host_audio_voice_play(&offline, VOICE_PATH));
    for (int i = 0; i < 5000 && !narration_decoded(&offline.mix.voice); i++) SDL_Delay(1);   /* the worker, at most 5 s */
    CHECK(narration_decoded(&offline.mix.voice) && host_audio_voice_length(&offline) > 6.0f);
    pull(&offline, AUDIO_SAMPLE_RATE);
    CHECK(host_audio_voice_playing(&offline) && SDL_fabsf(host_audio_voice_position(&offline) - 1.0f) < 1e-3f);
    CHECK(SDL_fabsf(host_audio_duck_gain(&offline) - AUDIO_DUCK_DEPTH) < 1e-3f);
    host_audio_voice_stop(&offline);
    pull(&offline, AUDIO_SAMPLE_RATE * 2);
    CHECK(!host_audio_voice_playing(&offline) && host_audio_duck_gain(&offline) == 1.0f);
    host_audio_shutdown(&offline);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(host_audio, LabHostAudio, "HOST AUDIO", "A HOST'S MIXER: A VOICE CLIP, A LIVE TONE AND A CHIME, THE DUCK AND THE VOLUMES", "sound",
           lab_host_audio_check);
