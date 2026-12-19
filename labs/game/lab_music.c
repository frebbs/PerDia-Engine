/* =============================================================================
 * game/lab_music.c: the MUSIC lab: two generated tracks that crossfade,
 * pause, and duck under the voice, with every channel's level drawn
 *
 * What it shows: the music channel of the mixer core (audio/mixer_music.h)
 * through a host's sound (audio/host_audio.h), with no music file at all:
 *   TRACK A, TRACK B  two loops of notes made as they play (audio/music_synth.h):
 *     pressing the other one CROSSFADES to it over CROSSFADE seconds (the
 *     two decks' bars show it: their powers always add up to 1), pressing
 *     the same one again starts it from its beginning with a crossfade;
 *   PAUSE             holds the music where it is (a short fade), and lets
 *     it go on from the same frame;
 *   STOP              fades it out;
 *   THE VOICE         speaks the HOST AUDIO lab's clip: while it speaks the
 *     music is DUCKED, and comes back after;
 *   the MUSIC VOLUME, with the others, as a host's options page has them.
 * The panel on the right draws what the mixer measured: the loudest sample
 * of each channel in the last chunk (sounds, music, voice, and what went
 * to the sound card) on a decibel scale, each deck's gain, and the duck's.
 *
 * THE STATE AND THE SOUND (as the HOST AUDIO lab): the state is what the
 * framework replays (buttons pressed, settings, counts); the mixer is
 * outside it (g_audio), opened by the first frame drawn on a real renderer
 * (never in a test: no device, no noise) and closed when the lab is left.
 * The update tells it what to do; what is heard is read by the draw.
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
#include "audio/music_synth.h"
#include "core/config.h"
#include "core/host_settings.h"
#include "ui/ui.h"
#include "ui/ui_settings.h"

typedef struct LabMusic {
    Ui           ui;
    HostSettings settings;   /* the sound page's: narration and the four volumes */
    bool         paused;     /* PAUSE is on */
    bool         spare[3];   /* always false: no hidden padding */
    int          track;      /* the track asked for last: 0 none, 1 A, 2 B */
    int          plays;      /* times TRACK A or TRACK B was pressed */
    int          stops;      /* times STOP was */
    int          voices;     /* times THE VOICE was */
    int          changes;    /* ticks on which a toggle or a volume changed */
} LabMusic;

/* Starts the lab: the default settings, nothing playing. */
static void lab_music_start(LabMusic *s, Uint64 seed);

/* One tick: the pieces act, and the mixer (when there is one) is told. */
static void lab_music_update(LabMusic *s, const LabTick *t);

/* Opens the mixer on the first real frame, then the pieces and the levels. */
static void lab_music_draw(const LabMusic *s, Renderer *r, float alpha, float time);

/* With the keys alone: track A, then B over it, a pause, the voice, STOP. */
static void lab_music_bot(const LabMusic *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units and seconds. */
static const char  VOICE_PATH[] = "data/lab_voice.ogg";   /* beside the program (the labs' data folder) */
static const float MARGIN       = 80.0f;
static const float ACT_WIDTH    = 700.0f;
static const float HEARD_WIDTH  = 700.0f;
static const float HELP_Y       = 130.0f;   /* the help line, from the bottom (clear of the demo's strip) */
static const float CROSSFADE    = 2.0f;     /* seconds from one track to the other */
static const float STOP_FADE    = 1.5f;     /* seconds STOP takes */
static const float METER_DB     = 48.0f;    /* a meter's range: its empty end is this many decibels under full scale */

/* The two tracks: a slow minor arpeggio, and a brighter, busier one at the
 * same tempo. Static and only read by the mixer (music_synth.h). */
static const MusicSynth TRACK_A = {
    .steps = 8, .step_frames = MUSIC_SYNTH_EIGHTH(96), .level = 0.14f, .bright = 0.2f,
    .note = { { 57, 64 }, { 60 }, { 64 }, { 60 }, { 53, 60 }, { 57 }, { 60 }, { 64 } },
};
static const MusicSynth TRACK_B = {
    .steps = 8, .step_frames = MUSIC_SYNTH_EIGHTH(96), .level = 0.11f, .bright = 0.7f,
    .note = { { 60, 67, 72 }, { 76 }, { 72 }, { 67 }, { 62, 69, 74 }, { 77 }, { 74 }, { 69 } },
};

/* ---- The mixer, outside the state -------------------------------------------------- */

static HostAudio g_audio;    /* the host's sound; zeroed = off (every call a no-op) */
static bool      g_opened;   /* the draw tried to open it (once for each visit of the lab) */

/* lab_on_leave: the mixer closed (no thread pulls a track after this). */
static void close_audio(void)
{
    host_audio_shutdown(&g_audio);
    g_opened = false;
}

/* The mixer, opened once for each visit. No device: it stays off and the lab is silent. */
static void open_audio(void)
{
    if (g_opened) return;
    g_opened = true;
    lab_on_leave(close_audio);
    (void)host_audio_init(&g_audio);
}

/* A track of the lab as the mixer plays it: 1 A, 2 B. */
static MixerTrack track_of(int which)
{
    const MusicSynth *synth = which == 1 ? &TRACK_A : &TRACK_B;
    return (MixerTrack){ .generate = music_synth_pull, .ctx = (void *)synth, .gain = 1.0f };   /* only read: the cast drops const */
}

/* The settings into the mixer: every tick, so a mixer opened late catches up. */
static void tell_mixer(const LabMusic *s)
{
    const HostSettings *v = &s->settings;
    host_audio_set_volumes(&g_audio, host_settings_gain(v->volume_master), host_settings_gain(v->volume_voice),
                           host_settings_gain(v->volume_sounds), host_settings_gain(v->volume_music));
    host_audio_set_narration(&g_audio, v->narration);
}

/* ---- The pieces ---------------------------------------------------------------------- */

/* What the mixer measured: read by the draw, never stored in the state. */
typedef struct Heard {
    bool       device, playing;
    MixerMeter meter;
    float      deck[MIXER_MUSIC_DECKS];
    float      duck;
} Heard;

/* What the acting pieces did this tick. */
typedef struct Pressed {
    bool a, b, stop, voice, changed;
} Pressed;

/* A meter's fill for a peak 0..1: on a DECIBEL scale (the ear hears
 * ratios), full scale full, METER_DB under it empty. Only drawn. */
static float meter_fill(float peak)
{
    if (peak <= 0.0f) return 0.0f;
    const float db = 20.0f * SDL_log10f(peak);
    return SDL_clamp((db + METER_DB) / METER_DB, 0.0f, 1.0f);
}

/* The panel of what is heard: the channels (in decibels), the decks' and the duck's gains. */
static void heard_panel(Ui *ui, const Heard *h)
{
    char label[32];   /* snprintf never writes past 'sizeof label' bytes */
    ui_panel_begin(ui, HUD_MIDDLE_RIGHT, MARGIN, 0.0f, HEARD_WIDTH, "WHAT IS HEARD");
    ui_value(ui, "DEVICE", h->device ? (h->playing ? "OPEN, MUSIC PLAYING" : "OPEN") : "NONE: SILENT");
    ui_bar(ui, "SOUNDS", meter_fill(h->meter.sounds), 0.0f);
    ui_bar(ui, "MUSIC", meter_fill(h->meter.music), 0.0f);
    ui_bar(ui, "VOICE", meter_fill(h->meter.voice), 0.0f);
    ui_bar(ui, "TO THE SPEAKERS", meter_fill(h->meter.out), 0.0f);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        snprintf(label, sizeof label, "DECK %d", i + 1);
        ui_bar(ui, label, h->deck[i], 0.0f);
    }
    ui_bar(ui, "THE MUSIC UNDER THE VOICE", h->duck, 0.0f);
    ui_note(ui, "A CROSSFADE MOVES ONE DECK DOWN AS THE OTHER COMES UP; WHILE THE VOICE SPEAKS THE MUSIC IS LOWERED.",
            UI_ROLE_DIM);
    ui_panel_end(ui);
}

/* The interface, whole: the acting panel on 'set' (the state, or the
 * draw's copy of it), then what is heard. */
static Pressed lab_pieces(Ui *ui, LabMusic *set, const Heard *heard)
{
    Pressed p = { 0 };
    ui_panel_begin(ui, HUD_MIDDLE_LEFT, MARGIN, 0.0f, ACT_WIDTH, "MUSIC");
    p.a = ui_button(ui, "TRACK A");
    p.b = ui_button(ui, "TRACK B");
    p.changed = ui_toggle(ui, "PAUSE", &set->paused);
    p.stop = ui_button(ui, "STOP");
    p.voice = ui_button(ui, "THE VOICE");
    ui_heading(ui, "A HOST'S SOUND SETTINGS");
    p.changed = ui_settings_sound(ui, &set->settings, NULL) || p.changed;   /* the piece first: || would skip it */
    ui_panel_end(ui);
    heard_panel(ui, heard);
    return p;
}

static void lab_music_start(LabMusic *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    ui_init(&s->ui, NULL);
    host_settings_default(&s->settings);
}

/* Plays track 'which' (1 A, 2 B) over what plays: a crossfade. */
static void play_track(LabMusic *s, int which)
{
    const MixerTrack t = track_of(which);
    s->plays++;
    s->track = which;
    s->paused = false;   /* a new track always plays */
    (void)host_audio_music_play(&g_audio, &t, CROSSFADE);
}

static void lab_music_update(LabMusic *s, const LabTick *t)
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
    if (p.a) play_track(s, 1);
    if (p.b) play_track(s, 2);
    if (p.stop) {
        s->stops++;
        s->track = 0;
        s->paused = false;
        host_audio_music_stop(&g_audio, STOP_FADE);
    }
    if (s->paused != was_paused) host_audio_music_pause(&g_audio, s->paused);
    if (p.voice) {
        s->voices++;
        (void)host_audio_voice_play(&g_audio, VOICE_PATH);
    }
    if (p.changed) s->changes++;
    tell_mixer(s);
}

static void lab_music_draw(const LabMusic *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing here moves between two ticks */
    (void)time;
    if (!renderer_is_collecting(r)) open_audio();   /* a real frame: somebody may be listening */
    host_audio_update(&g_audio);                    /* ended decks and clips freed (a Host: host_run does it) */
    Heard heard = { .device = host_audio_on(&g_audio), .playing = host_audio_music_playing(&g_audio),
                    .meter = mixer_meter(&g_audio.mix), .duck = host_audio_duck_gain(&g_audio) };
    mixer_music_levels(&g_audio.mix, heard.deck);
    /* The frame's pass on a copy: the draw must leave the state as it was. */
    LabMusic now = *s;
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

static void lab_music_bot(const LabMusic *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 at = tick % 600;   /* a lap of ten seconds */
    /* Down to TRACK A and press it; down to TRACK B and press it (the
     * crossfade); down to PAUSE, on and, a second later, off; down past
     * STOP to THE VOICE and press it; up to STOP and press it; back up to
     * TRACK A. */
    const bool down = tap(at, 10) || tap(at, 80) || tap(at, 200) || tap(at, 300) || tap(at, 310);
    const bool up = tap(at, 480) || tap(at, 540) || tap(at, 550) || tap(at, 560);
    in->menu_y = down ? 1.0f : (up ? -1.0f : 0.0f);
    in->down[ACTION_FIRE] = tap(at, 20) || tap(at, 90) || tap(at, 210) || tap(at, 260) || tap(at, 320) || tap(at, 490);
}

/* Pulls 'frames' frames of an offline mixer's sound into 'out' (at least
 * frames x 2 floats) and does the frame's housekeeping. */
static void pull(HostAudio *a, float *out, int frames)
{
    host_audio_mix(a, out, frames);
    host_audio_update(a);
}

/* MUSIC: in its first lap the bot plays A, crossfades to B, pauses and
 * resumes, plays the voice and stops, and the mixer stayed off (a test
 * opens no device). Then, on a mixer with no device: the crossfade's two
 * decks add up to full power at every chunk and end with B alone, the
 * pause holds the music silent, and the voice ducks it. */
static void lab_music_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("music"), 1, LAB_TEST_TICKS);
    const LabMusic *s = LAB_AS(LabMusic, &run.state);
    CHECK(s->plays == 2 && s->stops == 1 && s->voices == 1 && s->track == 0 && !s->paused && s->changes == 2);
    CHECK(!host_audio_on(&g_audio) && !g_opened);

    static HostAudio offline;
    static float out[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    host_audio_init_offline(&offline);
    MixerTrack a = track_of(1), b = track_of(2);
    CHECK(host_audio_music_play(&offline, &a, 0.0f));
    pull(&offline, out, AUDIO_MIX_FRAMES);
    CHECK(host_audio_music_play(&offline, &b, 0.5f));
    float level[MIXER_MUSIC_DECKS], worst = 0.0f;
    for (int i = 0; i < 24; i++) {   /* half a second, a chunk at a time */
        pull(&offline, out, AUDIO_MIX_FRAMES);
        mixer_music_levels(&offline.mix, level);
        worst = SDL_max(worst, SDL_fabsf(level[0] * level[0] + level[1] * level[1] - 1.0f));
    }
    CHECK(worst < 1e-5f && level[0] == 0.0f && level[1] == 1.0f && mixer_meter(&offline.mix).music > 0.01f);
    host_audio_music_pause(&offline, true);
    pull(&offline, out, AUDIO_MIX_FRAMES);
    pull(&offline, out, AUDIO_MIX_FRAMES);
    CHECK(host_audio_music_paused(&offline) && mixer_meter(&offline.mix).music == 0.0f);
    host_audio_music_pause(&offline, false);
    CHECK(host_audio_voice_play(&offline, VOICE_PATH));
    for (int i = 0; i < 5000 && !narration_decoded(&offline.mix.voice); i++) SDL_Delay(1);   /* the worker, at most 5 s */
    for (int i = 0; i < 24; i++) pull(&offline, out, AUDIO_MIX_FRAMES);
    CHECK(SDL_fabsf(host_audio_duck_gain(&offline) - AUDIO_DUCK_DEPTH) < 1e-3f && host_audio_music_playing(&offline));
    host_audio_shutdown(&offline);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(music, LabMusic, "MUSIC", "TWO GENERATED TRACKS: A CROSSFADE, A PAUSE, THE VOICE'S DUCK AND EVERY CHANNEL'S LEVEL", "sound",
           lab_music_check);
