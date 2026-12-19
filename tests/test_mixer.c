/* =============================================================================
 * tests/test_mixer.c: the mixer core (audio/mixer.h) and its music channel
 * (audio/mixer_music.h, audio/music_file.h, audio/music_synth.h), with no
 * sound device
 *
 * The core is OFFLINE: the test pulls the mix itself, and a streamed file is
 * decoded on this thread before each chunk, so every buffer below is the
 * same on every run. It checks:
 *   A LOOP of samples is exact: after the loop's end the next frame is the
 *     loop's start, frame for frame;
 *   A STREAMED FILE (the HOST AUDIO lab's clip, 22 kHz: converted) plays to
 *     its end and stops; looped, the sound after the first time round repeats
 *     every loop's length (the converter is never flushed at the seam), and
 *     two runs give the same samples;
 *   A CROSSFADE's powers add up to 1 at every frame and it lasts exactly
 *     its frames; a fourth track cuts the quietest deck;
 *   PAUSE holds the deck where it is and resumes on the next frame, with
 *     no click;
 *   the LAYER MIX blends a track and its layer and glides;
 *   the VOLUMES, and the DUCK lowering the music under the voice;
 *   a generated loop (music_synth) repeats exactly;
 *   NO ALLOCATION in the mix (core/heapcount.h);
 *   a mixer that is off does nothing; then, with SDL's dummy driver, an
 *     audio thread and the music's decoder thread running while the main
 *     thread changes everything (a ThreadSanitizer build runs this part).
 * The same buffer through a game's front and a host's is checked by
 * tests/test_sfx.c, which links a game.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "audio/audio_out.h"
#include "audio/mixer.h"
#include "audio/music_synth.h"
#include "core/heapcount.h"

static int g_failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

enum { SECOND = AUDIO_SAMPLE_RATE, FADE_MIN = AUDIO_SAMPLE_RATE * 12 / 1000 };   /* MIXER_MUSIC_MIN_FADE, 12 ms, in frames */

/* One mixer and four seconds of scratch: static, too big for the stack. */
static Mixer g_mix;
static float g_out[4 * SECOND * AUDIO_CHANNELS];
static float g_again[4 * SECOND * AUDIO_CHANNELS];

/* What the mix's last step (audio_out_finish at master 1) makes of 'x'. */
static float finished(float x)
{
    return x * (1.5f - 0.5f * x * x);
}

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* A fresh offline mixer, everything at full. */
static void fresh(void)
{
    mixer_close(&g_mix);   /* safe on a zeroed one */
    mixer_open_offline(&g_mix);
}

/* The biggest step from one frame's left sample to the next, over 'frames' of 'buf'. */
static float biggest_step(const float *buf, int frames)
{
    float step = 0.0f;
    for (int i = 1; i < frames; i++) step = SDL_max(step, SDL_fabsf(buf[i * 2] - buf[(i - 1) * 2]));
    return step;
}

/* ---- Loops ------------------------------------------------------------------------ */

enum { RAMP = 4000, LOOP_START = 300, LOOP_END = 800 };
static float g_ramp[RAMP * 2];   /* frame k: left (k + 1) / 40 000, right minus that */

/* After the loop's end comes the loop's start, frame for frame, for as long as it plays. */
static void test_samples_loop(void)
{
    for (int k = 0; k < RAMP; k++) {
        g_ramp[k * 2] = (float)(k + 1) * 2.5e-5f;
        g_ramp[k * 2 + 1] = -g_ramp[k * 2];
    }
    fresh();
    const MixerTrack t = { .samples = g_ramp, .frames = RAMP, .loop = true, .loop_start = LOOP_START,
                           .loop_end = LOOP_END, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &t, 0.0f) && mixer_music_playing(&g_mix));
    mixer_mix(&g_mix, g_out, 4000);
    int wrong = 0;
    for (int f = FADE_MIN; f < 4000; f++) {   /* past the shortest fade in: the gain is exactly 1 */
        const int k = f < LOOP_END ? f : LOOP_START + (f - LOOP_END) % (LOOP_END - LOOP_START);
        if (!near(g_out[f * 2], finished(g_ramp[k * 2]), 1e-7f) || !near(g_out[f * 2 + 1], finished(g_ramp[k * 2 + 1]), 1e-7f)) wrong++;
    }
    CHECK(wrong == 0);
    CHECK(g_out[0] == 0.0f && g_out[2] > 0.0f && g_out[2] < finished(g_ramp[2]));   /* the fade in starts from silence */

    /* Not looped: it plays to its end once, the deck ends and is freed. */
    const MixerTrack once = { .samples = g_ramp, .frames = RAMP, .gain = 1.0f };
    fresh();
    CHECK(mixer_music_play(&g_mix, &once, 0.0f));
    mixer_mix(&g_mix, g_out, RAMP + 200);
    CHECK(g_out[(RAMP - 1) * 2] != 0.0f && g_out[RAMP * 2] == 0.0f && g_out[(RAMP + 199) * 2] == 0.0f);
    mixer_update(&g_mix);
    CHECK(!mixer_music_playing(&g_mix) && g_mix.music.deck[0].kind == 0);
}

/* A generated loop is the same every time round, and the same from the start. */
static void test_synth_loop(void)
{
    static MusicSynth synth = { .steps = 4, .step_frames = MUSIC_SYNTH_EIGHTH(120), .level = 0.2f, .bright = 0.5f,
                                .note = { { 57, 64, 69 }, { 0 }, { 60 }, { 62, 65 } } };
    const int loop = music_synth_loop_frames(&synth);
    CHECK(loop == 4 * 12000);
    SDL_memset(g_out, 0, sizeof g_out);
    music_synth_pull(&synth, g_out, loop + 500, 0);
    music_synth_pull(&synth, g_out + (size_t)(loop + 500) * 2, loop, loop + 500);
    CHECK(SDL_memcmp(g_out, g_out + (size_t)loop * 2, (size_t)(loop + 500) * 2 * sizeof(float)) == 0);
    float peak = 0.0f;
    for (int i = 0; i < loop * 2; i++) peak = SDL_max(peak, SDL_fabsf(g_out[i]));
    CHECK(peak > 0.1f && peak < 0.8f && g_out[0] == 0.0f && g_out[1] == 0.0f);   /* a step rises from nothing */
    CHECK(biggest_step(g_out, loop) < 0.05f);                                    /* no click between the steps */
}

/* ---- A streamed file ---------------------------------------------------------------- */

/* Plays the lab's clip as a file track and pulls 'frames' frames into 'buf'. */
static void play_clip(float *buf, int frames, bool loop, int loop_start, int loop_end)
{
    fresh();
    const MixerTrack t = { .path = PERDIA_VOICE_CLIP, .loop = loop, .loop_start = loop_start, .loop_end = loop_end, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &t, 0.0f));
    mixer_mix(&g_mix, buf, frames);
}

static void test_file(void)
{
    /* Missing: refused, and nothing changes. Not Ogg: taken, then it fails
     * in the decoder and its deck ends. */
    fresh();
    const MixerTrack missing = { .path = "no/such/track.ogg", .gain = 1.0f };
    CHECK(!mixer_music_play(&g_mix, &missing, 0.0f) && !mixer_music_playing(&g_mix));
    const MixerTrack bad = { .path = __FILE__, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &bad, 0.0f));
    mixer_mix(&g_mix, g_out, 256);
    mixer_update(&g_mix);
    CHECK(!mixer_music_playing(&g_mix));

    /* Once through: 6.31 s at 22 050 Hz, about 302 000 frames at 48 kHz, the last tenths silent. */
    static float whole[7 * SECOND * AUDIO_CHANNELS];
    play_clip(whole, 7 * SECOND, false, 0, 0);
    int last = 0;
    for (int f = 0; f < 7 * SECOND; f++) {
        if (whole[f * 2] != 0.0f) last = f;
    }
    CHECK(last > (int)(5.9f * (float)SECOND) && last < (int)(6.35f * (float)SECOND));   /* the clip ends in a little silence */
    mixer_update(&g_mix);
    CHECK(!mixer_music_playing(&g_mix));

    /* Looped on 1.0 .. 1.5 s of the file: 11 025 source frames, exactly 24 000
     * of ours. After the first seam the sound repeats every 24 000 frames. */
    play_clip(g_out, 4 * SECOND, true, 22050, 33075);
    float worst = 0.0f, loudest = 0.0f;
    for (int f = 2 * SECOND; f < 3 * SECOND; f++) {
        worst = SDL_max(worst, SDL_fabsf(g_out[f * 2] - g_out[(f + 24000) * 2]));
        loudest = SDL_max(loudest, SDL_fabsf(g_out[f * 2]));
    }
    CHECK(loudest > 0.05f && worst < 1e-4f);
    CHECK(mixer_music_playing(&g_mix));
    play_clip(g_again, 4 * SECOND, true, 22050, 33075);   /* the same calls: the same samples */
    CHECK(SDL_memcmp(g_out, g_again, (size_t)4 * SECOND * AUDIO_CHANNELS * sizeof(float)) == 0);
    if (worst >= 1e-4f) printf("  the looped file differs from itself a loop later by %g\n", (double)worst);
}

/* ---- Crossfades ------------------------------------------------------------------------ */

static float g_left[64 * 2], g_right[64 * 2];   /* a steady 0.3 in one ear each */

/* At every frame of a crossfade the two decks' powers add up to 1; it lasts
 * exactly its frames; then the old deck is gone. */
static void test_crossfade(void)
{
    for (int k = 0; k < 64; k++) {
        g_left[k * 2] = 0.3f;
        g_right[k * 2 + 1] = 0.3f;
    }
    fresh();
    const MixerTrack a = { .samples = g_left, .frames = 64, .loop = true, .gain = 1.0f };
    const MixerTrack b = { .samples = g_right, .frames = 64, .loop = true, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &a, 0.0f));
    mixer_mix(&g_mix, g_out, AUDIO_MIX_FRAMES);
    enum { CROSS = 4800 };   /* 0.1 s */
    CHECK(mixer_music_play(&g_mix, &b, 0.1f));
    float level[MIXER_MUSIC_DECKS], worst = 0.0f;
    for (int k = 1; k <= CROSS; k++) {
        mixer_mix(&g_mix, g_out, 1);
        mixer_music_levels(&g_mix, level);
        worst = SDL_max(worst, SDL_fabsf(level[0] * level[0] + level[1] * level[1] - 1.0f));
        if (k == CROSS / 2) CHECK(near(level[0], SDL_sqrtf(0.5f), 1e-6f) && near(level[1], SDL_sqrtf(0.5f), 1e-6f));
        if (k == CROSS - 1) CHECK(level[0] > 0.0f && level[1] < 1.0f);
    }
    CHECK(worst < 1e-6f && level[0] == 0.0f && level[1] == 1.0f);
    mixer_update(&g_mix);
    CHECK(g_mix.music.deck[0].kind == 0 && mixer_music_playing(&g_mix));
    mixer_mix(&g_mix, g_out, 8);
    CHECK(g_out[0] == 0.0f && near(g_out[1], finished(0.3f), 1e-7f));

    /* A fourth track while three decks sound: the quietest is cut, three play on. */
    CHECK(mixer_music_play(&g_mix, &a, 1.0f));
    mixer_mix(&g_mix, g_out, 100);
    CHECK(mixer_music_play(&g_mix, &b, 1.0f));
    mixer_mix(&g_mix, g_out, 100);
    CHECK(mixer_music_play(&g_mix, &a, 1.0f));
    int busy = 0;
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) busy += g_mix.music.deck[i].kind != 0 ? 1 : 0;
    CHECK(busy == MIXER_MUSIC_DECKS && mixer_music_playing(&g_mix));

    /* Stop: everything fades out over its time, then silence. */
    mixer_music_stop(&g_mix, 0.05f);
    CHECK(!mixer_music_playing(&g_mix));
    mixer_mix(&g_mix, g_out, SECOND / 10);
    CHECK(g_out[(SECOND / 10 - 1) * 2 + 1] == 0.0f && biggest_step(g_out, SECOND / 10) < 0.01f);
}

/* ---- Pause, the layer, volumes, the duck --------------------------------------------- */

/* Paused: the fade, then the deck holds its frame; resumed: the next frame follows. */
static void test_pause(void)
{
    fresh();
    const MixerTrack t = { .samples = g_ramp, .frames = RAMP, .loop = true, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &t, 0.0f));
    mixer_mix(&g_mix, g_out, 100);
    mixer_music_pause(&g_mix, true);
    CHECK(mixer_music_paused(&g_mix) && mixer_music_playing(&g_mix));
    mixer_mix(&g_mix, g_out, 1000);
    const int held = g_mix.music.deck[0].pos;
    CHECK(held >= 100 + FADE_MIN && held <= 101 + FADE_MIN);   /* the fade's frames, counted in floats: one either way */
    CHECK(g_out[999 * 2] == 0.0f && biggest_step(g_out, 1000) < 2e-4f);   /* the ramp's own steps are 2.5e-5 */
    mixer_mix(&g_mix, g_out, 1000);
    CHECK(g_mix.music.deck[0].pos == held && g_out[0] == 0.0f);   /* held: nothing moves, nothing sounds */
    mixer_music_pause(&g_mix, false);
    mixer_mix(&g_mix, g_out, 1000);
    CHECK(g_mix.music.deck[0].pos == held + 1000 && biggest_step(g_out, 1000) < 2e-4f);
    CHECK(g_out[0] > 0.0f && g_out[0] < 1e-3f);   /* the frame after the one held, coming back from silence */
    CHECK(near(g_out[999 * 2], finished(g_ramp[(held + 999) * 2]), 1e-7f));   /* back at full, frame for frame */
}

/* The layer mix: layer + (track - layer) x t, gliding. */
static void test_layer(void)
{
    static float full[64 * 2], calm[64 * 2];
    for (int k = 0; k < 64; k++) {
        full[k * 2] = 0.4f;
        calm[k * 2] = 0.2f;
    }
    fresh();
    const MixerTrack t = { .samples = full, .layer_samples = calm, .frames = 64, .loop = true, .gain = 1.0f, .layer_gain = 1.0f };
    mixer_music_set_layer(&g_mix, 0.0f, 0.0f, 0.0f);   /* the layer alone, at once */
    CHECK(mixer_music_play(&g_mix, &t, 0.0f));
    mixer_mix(&g_mix, g_out, AUDIO_MIX_FRAMES);
    CHECK(near(g_out[(AUDIO_MIX_FRAMES - 1) * 2], finished(0.2f), 1e-7f));
    mixer_music_set_layer(&g_mix, 1.0f, 0.01f, 0.0f);   /* the track, over a hundredth of a second (480 frames) */
    mixer_mix(&g_mix, g_out, 480);
    CHECK(near(g_out[239 * 2], finished(0.3f), 1e-3f) && near(g_out[479 * 2], finished(0.4f), 1e-6f));
    CHECK(biggest_step(g_out, 480) < 1e-3f);
}

/* The music volume scales the music only; the master everything. */
static void test_volumes(void)
{
    fresh();
    static float tone[64];
    for (int i = 0; i < 64; i++) tone[i] = 0.2f;
    const MixerTrack t = { .samples = g_left, .frames = 64, .loop = true, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &t, 0.0f));
    mixer_set_volumes(&g_mix, 1.0f, 0.5f, 1.0f, 0.5f);
    mixer_mix(&g_mix, g_out, AUDIO_MIX_FRAMES);
    CHECK(near(g_out[(AUDIO_MIX_FRAMES - 1) * 2], finished(0.15f), 1e-7f));
    CHECK(mixer_play(&g_mix, tone, 64, 1.0f, 1.0f, false));   /* hard right: 0.2 x the sounds volume */
    mixer_mix(&g_mix, g_out, 8);
    const MixerMeter m = mixer_meter(&g_mix);
    CHECK(near(g_out[1], finished(0.1f), 1e-6f) && near(m.sounds, 0.1f, 1e-6f) && near(m.music, 0.15f, 1e-6f));
    mixer_set_volumes(&g_mix, 0.5f, 7.0f, -1.0f, 1.0f);   /* clamped: sounds 1, voice 0 */
    CHECK(g_mix.sounds_volume == 1.0f && g_mix.voice_volume == 0.0f && g_mix.master == 0.5f);
    mixer_mix(&g_mix, g_out, 8);
    CHECK(near(g_out[0], finished(0.15f), 1e-7f));   /* 0.3 x master 0.5 */
}

/* While the voice speaks, the music is lowered with the sounds, and comes back. */
static void test_duck_music(void)
{
    fresh();
    const MixerTrack t = { .samples = g_left, .frames = 64, .loop = true, .gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &t, 0.0f));
    mixer_set_volumes(&g_mix, 1.0f, 1.0f, 1e-6f, 1.0f);   /* the voice too quiet to matter, but heard */
    CHECK(narration_play(&g_mix.voice, PERDIA_VOICE_CLIP));
    for (int i = 0; i < 5000 && !narration_decoded(&g_mix.voice); i++) SDL_Delay(1);
    mixer_mix(&g_mix, g_out, SECOND);
    CHECK(near(mixer_duck_gain(&g_mix), AUDIO_DUCK_DEPTH, 1e-4f));
    CHECK(near(g_out[(SECOND - 1) * 2], finished(0.3f * AUDIO_DUCK_DEPTH), 1e-4f));
    CHECK(biggest_step(g_out + FADE_MIN * 2, SECOND - FADE_MIN) < 1e-4f);   /* past the music's fade in: the duck glides */
    narration_stop(&g_mix.voice);
    mixer_mix(&g_mix, g_out, 2 * SECOND);
    mixer_update(&g_mix);
    CHECK(mixer_duck_gain(&g_mix) == 1.0f && near(g_out[(2 * SECOND - 1) * 2], finished(0.3f), 1e-6f));
}

/* ---- No allocation, off ---------------------------------------------------------------- */

static void live_tone(void *ctx, float *mono, int frames)
{
    (void)ctx;
    for (int i = 0; i < frames; i++) mono[i] = 0.05f;
}

/* Sounds, a live source, two music decks crossfading and a layer: a second
 * of mixing allocates nothing. */
static void test_no_allocation(void)
{
    static MusicSynth synth = { .steps = 2, .step_frames = 6000, .level = 0.1f, .note = { { 60 }, { 67 } } };
    static float tone[4800];
    for (int i = 0; i < 4800; i++) tone[i] = 0.1f;
    fresh();
    const MixerTrack gen = { .generate = music_synth_pull, .ctx = &synth, .gain = 1.0f };
    const MixerTrack pcm = { .samples = g_left, .layer_samples = g_right, .frames = 64, .loop = true, .gain = 1.0f, .layer_gain = 1.0f };
    CHECK(mixer_music_play(&g_mix, &gen, 0.0f) && mixer_music_play(&g_mix, &pcm, 0.5f));
    CHECK(mixer_live_add(&g_mix, live_tone, NULL, 1.0f) == 0 && mixer_play(&g_mix, tone, 4800, 0.5f, 0.0f, false));
    mixer_music_set_layer(&g_mix, 0.3f, 0.2f, 0.2f);
    const Uint64 before = heapcount_allocs() + heapcount_reallocs();
    for (int i = 0; i < SECOND / AUDIO_MIX_FRAMES; i++) mixer_mix(&g_mix, g_out, AUDIO_MIX_FRAMES);
    CHECK(heapcount_installed() && heapcount_allocs() + heapcount_reallocs() == before);
    mixer_close(&g_mix);
}

/* A mixer that was never opened: every call is safe and silent. */
static void test_off(void)
{
    static Mixer off;   /* zeroed */
    const MixerTrack t = { .samples = g_left, .frames = 64, .gain = 1.0f };
    CHECK(!mixer_on(&off) && !mixer_music_play(&off, &t, 1.0f) && !mixer_music_playing(&off));
    CHECK(!mixer_play(&off, g_left, 64, 1.0f, 0.0f, false) && mixer_live_add(&off, live_tone, NULL, 1.0f) == -1);
    mixer_music_stop(&off, 1.0f);
    mixer_music_pause(&off, true);
    mixer_set_volumes(&off, 1.0f, 1.0f, 1.0f, 1.0f);
    mixer_update(&off);
    g_out[0] = 1.0f;
    mixer_mix(&off, g_out, 16);
    CHECK(g_out[0] == 0.0f && mixer_duck_gain(&off) == 1.0f && mixer_meter(&off).out == 0.0f);
    mixer_close(&off);
    /* A track that names no source, or two: refused. */
    fresh();
    const MixerTrack none = { .gain = 1.0f }, two = { .samples = g_left, .frames = 64, .generate = music_synth_pull };
    CHECK(!mixer_music_play(&g_mix, &none, 0.0f) && !mixer_music_play(&g_mix, &two, 0.0f) && !mixer_music_play(&g_mix, NULL, 0.0f));
}

/* ---- The threads -------------------------------------------------------------------------- */

/* With SDL's dummy driver the audio thread mixes for real (nothing is
 * heard) and the music's decoder thread streams the clip, while this thread
 * crossfades, pauses, changes the volumes and the layer, adds and removes a
 * live source and plays sounds. What is checked here is that it runs and
 * ends cleanly; a ThreadSanitizer build checks the rest. */
static void test_threads(void)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    static Mixer live;
    if (!mixer_open(&live)) {
        printf("test_mixer: this SDL has no dummy sound driver: the threads' part is skipped\n");
        return;
    }
    static MusicSynth synth = { .steps = 2, .step_frames = 6000, .level = 0.1f, .note = { { 60 }, { 67 } } };
    static float tone[4800];
    for (int i = 0; i < 4800; i++) tone[i] = 0.1f;
    const MixerTrack file = { .path = PERDIA_VOICE_CLIP, .loop = true, .gain = 1.0f };
    const MixerTrack gen = { .generate = music_synth_pull, .ctx = &synth, .gain = 1.0f };
    float loudest = 0.0f;
    for (int i = 0; i < 60; i++) {
        if (i % 12 == 0) CHECK(mixer_music_play(&live, &file, 0.05f));
        if (i % 12 == 6) CHECK(mixer_music_play(&live, &gen, 0.05f));
        if (i % 12 == 9) mixer_music_pause(&live, true);
        if (i % 12 == 10) mixer_music_pause(&live, false);
        mixer_set_volumes(&live, 1.0f, 1.0f, 1.0f, (float)(i % 5) / 4.0f);
        mixer_music_set_layer(&live, (float)(i % 2), 0.01f, 0.01f);
        const int source = mixer_live_add(&live, live_tone, NULL, 0.5f);
        (void)mixer_play(&live, tone, 4800, 0.5f, 0.0f, false);
        SDL_Delay(10);
        mixer_live_remove(&live, source);
        mixer_update(&live);
        loudest = SDL_max(loudest, mixer_meter(&live).out);
    }
    CHECK(loudest > 0.0f);
    mixer_close(&live);
    CHECK(!mixer_on(&live));
}

int main(void)
{
    heapcount_install();   /* first: before SDL allocates anything */
    if (!SDL_Init(0)) {    /* no audio subsystem: the offline mixer needs none */
        printf("SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    test_samples_loop();
    test_synth_loop();
    test_file();
    test_crossfade();
    test_pause();
    test_layer();
    test_volumes();
    test_duck_music();
    test_no_allocation();
    test_off();
    mixer_close(&g_mix);
    test_threads();
    SDL_Quit();
    if (g_failures > 0) {
        printf("test_mixer: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("test_mixer: all passed\n");
    return 0;
}
