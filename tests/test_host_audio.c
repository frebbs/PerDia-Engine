/* =============================================================================
 * tests/test_host_audio.c: a host's sound (audio/host_audio.h), with no
 * sound device
 *
 * Linked with the engine's library alone (perdia, no game), as test_host.c:
 * it is also the proof that a host's mixer needs no game's code. Nothing is
 * heard: every HostAudio here is OFFLINE (host_audio_init_offline), and the
 * test pulls the mix itself with host_audio_mix, so what a second of sound
 * holds is plain arithmetic on an array.
 *
 * THE DUCK (audio/duck.h): down in its attack, held, back in its release,
 * never past either end, never a jump; "at once" for 0 seconds.
 * OFF: a zeroed HostAudio answers "nothing" and refuses politely.
 * THE VOICE: the lab's clip (22050 Hz mono, about 6.3 s, PERDIA_VOICE_CLIP)
 * is decoded by the worker into 48 kHz stereo; its length, its position as
 * the mix is pulled, sound in both ears, its end; a missing file and a file
 * that is not Ogg Vorbis; pause and resume; a clip replaced and a clip
 * stopped without a click; narration switched off.
 * THE MIX: a live source's level with the voice silent, ducked while it
 * speaks, and back; the three volumes.
 * SOUNDS: a sound's samples at the pan's gains, its end, the oldest giving
 * way when every slot sounds.
 * LIVE SOURCES: pulled once a chunk with a zeroed buffer, their gain, and
 * never again after being removed.
 * FADES THAT FINISH: a stop then a play in one frame, two stops, a stop
 * then a missing file, narration off then a play, and three clips within
 * the fade: none cuts a clip that is fading (no step bigger than speech's).
 * THE CLOCK: a clip "playing" past its length and the margin (the sound
 * card stopped asking) is not playing; paused time does not count.
 * THE DUCK RESHAPED: a new depth glides from the present level and a hold
 * goes on; a voice nobody can hear (volume 0) ducks nothing.
 * NOT NUMBERS: a live source's or a sound's NaN and infinity are silence.
 * NOT STARTED: a voice channel whose thread could not be made does nothing.
 * THE AUDIO THREAD: the same through a real stream on SDL's "dummy" sound
 * driver (a device that plays to nowhere, at the speed of a real one): the
 * voice moves on by itself, holds when paused, starts again when replaced,
 * and a removed live source is not called again. Skipped, with a line, on
 * an SDL built without that driver.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "audio/audio_out.h"
#include "audio/duck.h"
#include "audio/host_audio.h"

static int g_failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

enum { SECOND = AUDIO_SAMPLE_RATE };

/* One mixer for the whole test and a second of scratch to mix into: static,
 * since both are too big for the stack. */
static HostAudio g_audio;
static float     g_out[SECOND * AUDIO_CHANNELS];

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* What the mix's last step (audio_out_finish at master 1) makes of 'x'. */
static float finished(float x)
{
    return x * (1.5f - 0.5f * x * x);
}

/* Pulls 'frames' (at most a second) of the mix into g_out and does the frame's housekeeping. */
static void pull(int frames)
{
    host_audio_mix(&g_audio, g_out, frames);
    host_audio_update(&g_audio);
}

/* The loudest sample of the first 'frames' frames of g_out. */
static float peak(int frames)
{
    float p = 0.0f;
    for (int i = 0; i < frames * AUDIO_CHANNELS; i++) p = SDL_max(p, SDL_fabsf(g_out[i]));
    return p;
}

/* The biggest step from one frame's left sample to the next's: a click is a big one. */
static float biggest_step(int frames)
{
    float step = 0.0f;
    for (int i = 1; i < frames; i++) step = SDL_max(step, SDL_fabsf(g_out[i * 2] - g_out[(i - 1) * 2]));
    return step;
}

/* Waits (at most five seconds) for the worker to finish the clip, so the
 * numbers below do not depend on how fast it decodes. */
static bool wait_decoded(void)
{
    for (int i = 0; i < 5000 && !narration_decoded(&g_audio.mix.voice); i++) SDL_Delay(1);
    return narration_decoded(&g_audio.mix.voice);
}

static void test_duck(void)
{
    AudioDuck d;
    audio_duck_set(&d, 0.25f, 0.1f, 0.2f, 0.5f, 1000);   /* 1000 frames a second: the times are easy to count */
    CHECK(d.gain == 1.0f && d.depth == 0.25f && d.hold == 200);
    float last = 1.0f, biggest = 0.0f;
    bool in_range = true;
    for (int i = 0; i < 100; i++) {   /* the attack: a tenth of a second down */
        const float g = audio_duck_step(&d, true);
        biggest = SDL_max(biggest, last - g);
        in_range = in_range && g <= last && g >= 0.25f;
        last = g;
    }
    CHECK(in_range && near(last, 0.25f, 1e-3f) && biggest < 0.0076f);   /* 0.75 in 100 even steps */
    for (int i = 0; i < 300; i++) last = audio_duck_step(&d, true);
    CHECK(last == 0.25f);   /* stays at its depth, never under it */
    for (int i = 0; i < 200; i++) last = audio_duck_step(&d, false);
    CHECK(last == 0.25f);   /* the hold: still down */
    last = audio_duck_step(&d, false);
    CHECK(last > 0.25f && last < 0.26f);   /* the release starts, gently */
    for (int i = 0; i < 250; i++) last = audio_duck_step(&d, false);
    CHECK(near(last, 0.25f + 0.75f * 251.0f / 500.0f, 1e-3f));   /* half-way back in half the release */
    for (int i = 0; i < 400; i++) last = audio_duck_step(&d, false);
    CHECK(last == 1.0f);   /* and never over 1 */
    last = audio_duck_step(&d, true);   /* a word during the hold starts the hold again */
    for (int i = 0; i < 199; i++) (void)audio_duck_step(&d, false);
    const float held = audio_duck_step(&d, false);
    CHECK(held == last && audio_duck_step(&d, false) > held);

    audio_duck_set(&d, 0.5f, 0.0f, 0.0f, 0.0f, 1000);   /* no times: at once, both ways */
    CHECK(audio_duck_step(&d, true) == 0.5f && audio_duck_step(&d, false) == 1.0f);
    audio_duck_set(&d, 7.0f, 0.1f, 0.0f, 0.1f, 1000);   /* a depth out of range is clamped: no ducking */
    CHECK(d.depth == 1.0f && audio_duck_step(&d, true) == 1.0f);

    audio_duck_set(&d, 0.5f, 0.0f, 0.0f, 0.0f, 1000);
    float stereo[4] = { 1.0f, -1.0f, 0.5f, 0.25f };
    audio_duck_apply(&d, true, stereo, 2);   /* both channels of both frames */
    CHECK(stereo[0] == 0.5f && stereo[1] == -0.5f && stereo[2] == 0.25f && stereo[3] == 0.125f);
    AudioDuck e;
    audio_duck_default(&e, AUDIO_SAMPLE_RATE);
    CHECK(e.depth == AUDIO_DUCK_DEPTH && e.gain == 1.0f && e.hold == (int)(AUDIO_DUCK_HOLD * (float)AUDIO_SAMPLE_RATE));
}

/* A live source for the tests: a steady level, and a count of what was asked of it. */
typedef struct Steady {
    float level;
    int   calls, frames;
    bool  dirty;   /* a buffer handed over was not zeroed */
} Steady;

static void steady_pull(void *ctx, float *mono, int frames)
{
    Steady *s = ctx;
    s->calls++;
    s->frames += frames;
    for (int i = 0; i < frames; i++) {
        if (mono[i] != 0.0f) s->dirty = true;
        mono[i] = s->level;
    }
}

static void test_off(void)
{
    static HostAudio off;   /* zeroed: what a Host that asked for no audio holds */
    Steady st = { .level = 0.5f };
    const float one = 1.0f;
    CHECK(!host_audio_on(&off) && !host_audio_voice_play(&off, PERDIA_VOICE_CLIP) && !host_audio_voice_playing(&off));
    CHECK(!host_audio_voice_paused(&off) && host_audio_voice_position(&off) == 0.0f && host_audio_voice_length(&off) == 0.0f);
    CHECK(host_audio_sound_add(&off, &one, 1) == -1 && host_audio_live_add(&off, steady_pull, &st, 1.0f) == -1);
    CHECK(host_audio_duck_gain(&off) == 1.0f);
    host_audio_set_volumes(&off, 0.5f, 0.5f, 0.5f, 1.0f);
    host_audio_set_narration(&off, false);
    host_audio_set_duck(&off, 0.5f, 0.1f, 0.1f, 0.1f);
    host_audio_voice_stop(&off);
    host_audio_voice_pause(&off, true);
    host_audio_sound_play(&off, 0, 1.0f, 0.0f);
    host_audio_live_remove(&off, 0);
    host_audio_update(&off);
    host_audio_shutdown(&off);   /* safe when never started, and twice */
    host_audio_shutdown(&off);
    CHECK(!host_audio_on(&off) && st.calls == 0);
}

static void test_voice(void)
{
    host_audio_init_offline(&g_audio);
    CHECK(host_audio_on(&g_audio) && !host_audio_voice_playing(&g_audio));
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    CHECK(host_audio_voice_playing(&g_audio) && host_audio_voice_position(&g_audio) == 0.0f);
    CHECK(wait_decoded());
    const float length = host_audio_voice_length(&g_audio);
    CHECK(length > 6.0f && length < 6.6f);   /* ffprobe says 6.31 s */

    pull(SECOND);   /* the second second of speech follows the first: the first holds a word */
    CHECK(near(host_audio_voice_position(&g_audio), 1.0f, 1e-4f) && peak(SECOND) > 0.05f && peak(SECOND) <= 1.0f);
    bool both_ears = true;   /* a mono file: the same in both */
    for (int i = 0; i < SECOND; i++) both_ears = both_ears && g_out[i * 2] == g_out[i * 2 + 1];
    CHECK(both_ears && near(g_out[0], 0.0f, 0.02f));   /* and it starts from silence (the fade in) */

    int seconds = 1;
    while (host_audio_voice_playing(&g_audio) && seconds < 10) {   /* to its end, and no further */
        pull(SECOND);
        seconds++;
    }
    CHECK(seconds == (int)length + 1 && !host_audio_voice_playing(&g_audio));
    CHECK(host_audio_voice_position(&g_audio) == 0.0f && host_audio_voice_length(&g_audio) == 0.0f);
    pull(SECOND);
    CHECK(peak(SECOND) == 0.0f);   /* nothing after the end */

    /* No such file: false, and silence (what spoke is stopped, with its fade). */
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND / 2);
    CHECK(!host_audio_voice_play(&g_audio, "no/such/clip.ogg") && !host_audio_voice_playing(&g_audio));
    pull(SECOND / 10);
    CHECK(peak(SECOND / 100) > 0.0f && biggest_step(SECOND / 10) < 0.2f);   /* the fade's first hundredth still sounds */
    pull(SECOND / 10);
    CHECK(peak(SECOND / 10) == 0.0f);
    CHECK(!host_audio_voice_play(&g_audio, NULL));

    /* A file that is there but is not Ogg Vorbis (this test's own source):
     * taken, then found out by the worker; it never plays. */
    CHECK(host_audio_voice_play(&g_audio, __FILE__) && wait_decoded());
    CHECK(!host_audio_voice_playing(&g_audio) && host_audio_voice_length(&g_audio) == 0.0f);
    pull(SECOND / 10);
    CHECK(peak(SECOND / 10) == 0.0f && !host_audio_voice_playing(&g_audio));
    host_audio_shutdown(&g_audio);
}

static void test_pause_replace(void)
{
    host_audio_init_offline(&g_audio);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    const float usual = biggest_step(SECOND);   /* how fast the speech itself moves from frame to frame */
    CHECK(usual > 0.0f && usual < 0.5f);

    host_audio_voice_pause(&g_audio, true);
    CHECK(host_audio_voice_paused(&g_audio) && host_audio_voice_playing(&g_audio));   /* held is still "playing" */
    pull(SECOND / 10);   /* the fade takes a hundredth of a second, then the position stays */
    const float held = host_audio_voice_position(&g_audio);
    CHECK(held > 1.0f && held < 1.0f + 2.0f * NARRATION_FADE_OUT && biggest_step(SECOND / 10) <= usual * 1.5f);
    pull(SECOND);
    CHECK(host_audio_voice_position(&g_audio) == held && peak(SECOND) == 0.0f);
    host_audio_voice_pause(&g_audio, false);
    CHECK(!host_audio_voice_paused(&g_audio));
    pull(SECOND / 2);
    CHECK(near(host_audio_voice_position(&g_audio), held + 0.5f, 1e-4f) && peak(SECOND / 2) > 0.02f);
    CHECK(biggest_step(SECOND / 2) <= usual * 1.5f);

    /* Replaced mid-word: the position starts again, and the join (the old
     * clip fading out under the new one's start) has no step bigger than
     * the speech's own. */
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    CHECK(host_audio_voice_position(&g_audio) == 0.0f && wait_decoded());
    pull(SECOND / 10);
    CHECK(near(host_audio_voice_position(&g_audio), 0.1f, 1e-4f) && biggest_step(SECOND / 10) <= usual * 1.5f);
    pull(SECOND);

    /* Stopped mid-word: silent within the fade, without a step. */
    host_audio_voice_stop(&g_audio);
    CHECK(!host_audio_voice_playing(&g_audio));
    pull(SECOND / 10);
    CHECK(biggest_step(SECOND / 10) <= usual * 1.5f && SDL_fabsf(g_out[(SECOND / 50) * 2]) == 0.0f);

    /* Narration off: what speaks stops, and nothing new is taken. */
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    host_audio_set_narration(&g_audio, false);
    CHECK(!host_audio_voice_playing(&g_audio) && !host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    host_audio_set_narration(&g_audio, true);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && host_audio_voice_playing(&g_audio));
    host_audio_shutdown(&g_audio);   /* with a clip speaking and others waiting to be freed: nothing leaks (ASan) */
}

static void test_mix_and_duck(void)
{
    host_audio_init_offline(&g_audio);
    Steady st = { .level = 0.5f };
    const int source = host_audio_live_add(&g_audio, steady_pull, &st, 1.0f);
    CHECK(source == 0);
    pull(SECOND);   /* nobody speaks: the source at its own level */
    CHECK(near(g_out[0], finished(0.5f), 1e-6f) && near(g_out[SECOND * 2 - 1], finished(0.5f), 1e-6f));
    CHECK(host_audio_duck_gain(&g_audio) == 1.0f);

    /* The voice speaks, a millionth as loud so that only the rest is seen
     * in the mix (at volume 0 it would not duck at all: below): the rest
     * goes down to the duck's depth in the attack, with no jump on the way. */
    host_audio_set_volumes(&g_audio, 1.0f, 1e-6f, 1.0f, 1.0f);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));
    CHECK(near(g_out[SECOND * 2 - 2], finished(0.5f * AUDIO_DUCK_DEPTH), 1e-4f));
    CHECK(g_out[0] > g_out[SECOND / 20 * 2] && g_out[SECOND / 20 * 2] > g_out[SECOND * 2 - 2]);
    CHECK(biggest_step(SECOND) < 1e-3f);

    /* Paused, the voice is not speaking: the rest comes back (after the
     * hold, in the release), and goes down again when it goes on. */
    host_audio_voice_pause(&g_audio, true);
    pull(SECOND);
    pull(SECOND);
    CHECK(host_audio_duck_gain(&g_audio) == 1.0f && near(g_out[SECOND * 2 - 2], finished(0.5f), 1e-6f));
    host_audio_voice_pause(&g_audio, false);
    pull(SECOND / 2);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));

    /* Stopped: held for the hold, then back up in the release, smoothly. */
    host_audio_voice_stop(&g_audio);
    pull((int)(AUDIO_DUCK_HOLD * (float)SECOND) - SECOND / 20);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));
    pull(SECOND);
    CHECK(biggest_step(SECOND) < 1e-3f && host_audio_duck_gain(&g_audio) == 1.0f);
    CHECK(near(g_out[SECOND * 2 - 2], finished(0.5f), 1e-6f));

    /* A duck of the host's own: no ducking at depth 1. */
    host_audio_set_duck(&g_audio, 1.0f, 0.1f, 0.1f, 0.1f);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    CHECK(host_audio_duck_gain(&g_audio) == 1.0f && near(g_out[SECOND * 2 - 2], finished(0.5f), 1e-6f));
    host_audio_voice_stop(&g_audio);
    pull(SECOND / 10);

    /* The volumes: the sounds' on the live source, the master on everything, both clamped. */
    host_audio_set_volumes(&g_audio, 1.0f, 1.0f, 0.5f, 1.0f);
    pull(SECOND / 10);
    CHECK(near(g_out[100], finished(0.25f), 1e-6f));
    host_audio_set_volumes(&g_audio, 0.5f, 1.0f, 7.0f, 1.0f);
    pull(SECOND / 10);
    CHECK(near(g_out[100], finished(0.25f), 1e-6f) && g_audio.mix.sounds_volume == 1.0f);
    host_audio_set_volumes(&g_audio, -3.0f, 1.0f, 1.0f, 1.0f);
    pull(SECOND / 10);
    CHECK(peak(SECOND / 10) == 0.0f);
    host_audio_shutdown(&g_audio);
}

static void test_sounds(void)
{
    host_audio_init_offline(&g_audio);
    float level[100];
    for (int i = 0; i < 100; i++) level[i] = 0.5f;
    const int sound = host_audio_sound_add(&g_audio, level, 100);
    level[0] = 9.0f;   /* the mixer kept a COPY: changing ours changes nothing */
    CHECK(sound == 0 && host_audio_sound_add(&g_audio, NULL, 10) == -1 && host_audio_sound_add(&g_audio, level, 0) == -1);
    CHECK(host_audio_sound_load(&g_audio, "no/such/sound.wav") == -1);

    const float half = 0.5f * SDL_cosf(SDL_PI_F * 0.25f);   /* the middle: both ears at cos 45 degrees */
    host_audio_sound_play(&g_audio, sound, 1.0f, 0.0f);
    pull(200);
    CHECK(near(g_out[0], finished(half), 1e-6f) && near(g_out[1], finished(half), 1e-6f));
    CHECK(near(g_out[99 * 2], finished(half), 1e-6f) && g_out[100 * 2] == 0.0f);   /* 100 samples, then its end */
    host_audio_sound_play(&g_audio, sound, 1.0f, -1.0f);   /* hard left */
    pull(200);
    CHECK(near(g_out[0], finished(0.5f), 1e-6f) && near(g_out[1], 0.0f, 1e-6f));
    host_audio_sound_play(&g_audio, sound, 0.5f, 1.0f);    /* hard right, at half volume */
    pull(200);
    CHECK(near(g_out[0], 0.0f, 1e-6f) && near(g_out[1], finished(0.25f), 1e-6f));
    host_audio_sound_play(&g_audio, 5, 1.0f, 0.0f);        /* no such sound: nothing */
    host_audio_sound_play(&g_audio, -1, 1.0f, 0.0f);
    pull(200);
    CHECK(peak(200) == 0.0f);

    /* Copies of ONE sound started together: the core starts three (more
     * would only add up in phase). */
    for (int i = 0; i < 5; i++) host_audio_sound_play(&g_audio, sound, 0.05f, 0.0f);
    int active = 0;
    for (int i = 0; i < MIXER_MAX_VOICES; i++) active += g_audio.mix.voices[i].active ? 1 : 0;
    CHECK(active == MIXER_SAME_START && g_audio.mix.voice_counter == 3 + MIXER_SAME_START);

    /* More different sounds at once than there are voices: the oldest give
     * way, nothing breaks. */
    level[0] = 0.5f;   /* as it was: these copies are of the steady level */
    for (int i = 1; i <= MIXER_MAX_VOICES + 2; i++) CHECK(host_audio_sound_add(&g_audio, level, 100) == i);
    for (int i = 1; i <= MIXER_MAX_VOICES + 2; i++) host_audio_sound_play(&g_audio, i, 0.05f, 0.0f);
    active = 0;
    for (int i = 0; i < MIXER_MAX_VOICES; i++) active += g_audio.mix.voices[i].active ? 1 : 0;
    CHECK(active == MIXER_MAX_VOICES && g_audio.mix.voice_counter == 3 + MIXER_SAME_START + MIXER_MAX_VOICES + 2);
    pull(200);
    CHECK(near(g_out[0], finished(0.05f * half * (float)MIXER_MAX_VOICES), 1e-5f));   /* every voice's, added up */

    for (int i = MIXER_MAX_VOICES + 3; i < HOST_AUDIO_MAX_SOUNDS; i++) CHECK(host_audio_sound_add(&g_audio, level, 100) == i);
    CHECK(host_audio_sound_add(&g_audio, level, 100) == -1);   /* full */
    host_audio_shutdown(&g_audio);   /* every copy freed (ASan) */
}

static void test_live(void)
{
    host_audio_init_offline(&g_audio);
    Steady a = { .level = 0.25f }, b = { .level = 0.5f };
    CHECK(host_audio_live_add(&g_audio, NULL, &a, 1.0f) == -1);
    const int first = host_audio_live_add(&g_audio, steady_pull, &a, 1.0f);
    const int second = host_audio_live_add(&g_audio, steady_pull, &b, 0.5f);
    CHECK(first == 0 && second == 1);
    pull(AUDIO_MIX_FRAMES * 2 + 10);   /* three chunks: two whole and a short one */
    CHECK(a.calls == 3 && a.frames == AUDIO_MIX_FRAMES * 2 + 10 && b.calls == 3 && !a.dirty && !b.dirty);
    CHECK(near(g_out[0], finished(0.25f + 0.5f * 0.5f), 1e-6f) && g_out[0] == g_out[1]);   /* mono, in both ears */
    host_audio_live_set_gain(&g_audio, second, 0.0f);
    host_audio_live_set_gain(&g_audio, 3, 5.0f);   /* no such source: nothing */
    pull(10);
    CHECK(near(g_out[0], finished(0.25f), 1e-6f));
    host_audio_live_remove(&g_audio, first);
    const int calls = a.calls;
    pull(10);
    CHECK(a.calls == calls && b.calls == 5 && peak(10) == 0.0f);   /* removed: never called again */
    CHECK(host_audio_live_add(&g_audio, steady_pull, &a, 1.0f) == first);   /* its slot is free again */
    for (int i = 2; i < MIXER_MAX_LIVE; i++) CHECK(host_audio_live_add(&g_audio, steady_pull, &a, 1.0f) == i);
    CHECK(host_audio_live_add(&g_audio, steady_pull, &a, 1.0f) == -1);      /* full */
    host_audio_shutdown(&g_audio);
}

/* Starts the clip and pulls sound, 64 frames at a time, until the last
 * frame pulled is LOUD: over 0.65, when speech's own biggest step from one
 * frame to the next, and half again, is under 0.6 (checked), so a clip cut there
 * drops by more than speech ever does. Returns that frame's left sample,
 * 0 if none was found in three seconds of sound. */
static float speak_until_loud(void)
{
    if (!host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) || !wait_decoded()) return 0.0f;
    for (int i = 0; i < 3 * SECOND / 64; i++) {
        pull(64);
        if (SDL_fabsf(g_out[63 * 2]) > 0.65f) return g_out[63 * 2];
    }
    return 0.0f;
}

/* After something that must not click: the next tenth of a second joins
 * on to 'last' (the sample before it) and has no step bigger than 'most'. */
static bool smooth_after(float last, float most)
{
    pull(SECOND / 10);
    return SDL_fabsf(g_out[0] - last) <= most && biggest_step(SECOND / 10) <= most;
}

static void test_fades_finish(void)
{
    host_audio_init_offline(&g_audio);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    const float most = biggest_step(SECOND) * 1.5f;   /* speech's own biggest step, and half again */
    CHECK(most > 0.0f && most < 0.6f);                /* under the loud sample a cut would drop from (below) */

    float last = speak_until_loud();   /* a stop and a play in the same frame (a tour's NEXT) */
    host_audio_voice_stop(&g_audio);
    CHECK(last != 0.0f && host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    CHECK(smooth_after(last, most) && host_audio_voice_playing(&g_audio));

    last = speak_until_loud();         /* stopped twice */
    host_audio_voice_stop(&g_audio);
    host_audio_voice_stop(&g_audio);
    CHECK(last != 0.0f && smooth_after(last, most) && !host_audio_voice_playing(&g_audio));

    last = speak_until_loud();         /* a stop, then a file that is not there */
    host_audio_voice_stop(&g_audio);
    CHECK(last != 0.0f && !host_audio_voice_play(&g_audio, "no/such/clip.ogg") && smooth_after(last, most));

    last = speak_until_loud();         /* narration off, then a play it refuses */
    host_audio_set_narration(&g_audio, false);
    CHECK(last != 0.0f && !host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && smooth_after(last, most));
    host_audio_set_narration(&g_audio, true);

    /* Three clips within the fade: the first still fades under the second's
     * start (two milliseconds in, already heard) when the third replaces it. */
    last = speak_until_loud();
    CHECK(last != 0.0f && host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND / 500);
    last = g_out[(SECOND / 500 - 1) * 2];
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    CHECK(g_audio.mix.voice.out[0].clip != NULL && g_audio.mix.voice.out[1].clip != NULL);   /* both fading, neither cut */
    CHECK(smooth_after(last, most) && near(host_audio_voice_position(&g_audio), 0.1f, 1e-4f));
    for (int i = 0; i < NARRATION_FADING; i++) CHECK(g_audio.mix.voice.out[i].clip == NULL);   /* faded, and taken away */
    host_audio_shutdown(&g_audio);
}

static void test_clock(void)
{
    const Uint64 long_ns = 20ull * 1000000000ull;   /* 20 s: far past the clip's 6.3 s and the margin */
    host_audio_init_offline(&g_audio);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND / 2);
    CHECK(host_audio_voice_playing(&g_audio) && near(host_audio_voice_position(&g_audio), 0.5f, 1e-4f));
    /* The sound card stops asking (nothing pulls the mix), and the clip was
     * started 20 seconds ago: it cannot still be playing. */
    g_audio.mix.voice.started_ns -= long_ns;
    CHECK(!host_audio_voice_playing(&g_audio) && !host_audio_voice_paused(&g_audio));
    CHECK(host_audio_voice_position(&g_audio) == 0.0f && host_audio_voice_length(&g_audio) == 0.0f);
    host_audio_update(&g_audio);
    CHECK(g_audio.mix.voice.now.clip == NULL);   /* taken away */

    /* Paused time is not counted: paused for those 20 seconds it is still there... */
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND / 2);
    host_audio_voice_pause(&g_audio, true);
    g_audio.mix.voice.started_ns -= long_ns;
    g_audio.mix.voice.pause_began_ns -= long_ns;
    host_audio_update(&g_audio);
    CHECK(host_audio_voice_playing(&g_audio) && host_audio_voice_paused(&g_audio));
    host_audio_voice_pause(&g_audio, false);   /* ...and goes on when let go */
    host_audio_update(&g_audio);
    pull(SECOND / 2);
    CHECK(host_audio_voice_playing(&g_audio) && host_audio_voice_position(&g_audio) > 0.9f);
    g_audio.mix.voice.started_ns -= long_ns;       /* but not for ever after */
    CHECK(!host_audio_voice_playing(&g_audio));
    host_audio_shutdown(&g_audio);
}

static void test_duck_reshape(void)
{
    AudioDuck d;
    audio_duck_set(&d, 0.25f, 0.1f, 0.2f, 0.5f, 1000);
    for (int i = 0; i < 200; i++) (void)audio_duck_step(&d, true);
    CHECK(d.gain == 0.25f);
    audio_duck_reshape(&d, 0.75f, 0.1f, 0.2f, 0.5f, 1000);   /* a shallower duck while ducked */
    CHECK(d.gain == 0.25f && d.depth == 0.75f && d.hold_left == 200);   /* no jump, and the hold kept */
    float last = d.gain, biggest = 0.0f;
    for (int i = 0; i < 600; i++) {
        const float g = audio_duck_step(&d, true);
        biggest = SDL_max(biggest, SDL_fabsf(g - last));
        last = g;
    }
    CHECK(last == 0.75f && biggest < 0.004f);   /* up to the new depth, in small steps */
    for (int i = 0; i < 100; i++) (void)audio_duck_step(&d, false);   /* half the hold */
    audio_duck_reshape(&d, 0.5f, 0.1f, 0.2f, 0.5f, 1000);
    CHECK(d.hold_left == 100 && d.gain == 0.75f);
    for (int i = 0; i < 100; i++) last = audio_duck_step(&d, false);
    CHECK(last == 0.75f && audio_duck_step(&d, false) > 0.75f);   /* the rest of the hold, then the release */
    audio_duck_reshape(&d, 0.5f, 0.1f, 0.05f, 0.5f, 1000);       /* a shorter hold cuts the wait */
    (void)audio_duck_step(&d, true);
    audio_duck_reshape(&d, 0.5f, 0.1f, 0.05f, 0.5f, 1000);
    CHECK(d.hold == 50 && d.hold_left == 50);
    audio_duck_set(&d, 0.25f, 0.1f, 0.0f, 0.5f, 1000);
    for (int i = 0; i < 200; i++) (void)audio_duck_step(&d, true);
    audio_duck_reshape(&d, 1.0f, 0.1f, 0.0f, 0.5f, 1000);        /* no ducking any more: it still gets back */
    for (int i = 0; i < 600; i++) last = audio_duck_step(&d, true);
    CHECK(last == 1.0f);

    /* Through the mixer: the depth raised while the voice speaks. */
    host_audio_init_offline(&g_audio);
    Steady st = { .level = 0.5f };
    CHECK(host_audio_live_add(&g_audio, steady_pull, &st, 1.0f) == 0);
    host_audio_set_volumes(&g_audio, 1.0f, 1e-6f, 1.0f, 1.0f);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));
    host_audio_set_duck(&g_audio, 0.8f, AUDIO_DUCK_ATTACK, AUDIO_DUCK_HOLD, AUDIO_DUCK_RELEASE);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));   /* not jumped */
    pull(SECOND);
    CHECK(biggest_step(SECOND) < 1e-3f && near(host_audio_duck_gain(&g_audio), 0.8f, 1e-4f));
    /* A change during the hold does not let the rest back at once. */
    host_audio_voice_stop(&g_audio);
    pull(SECOND / 10);
    host_audio_set_duck(&g_audio, 0.8f, AUDIO_DUCK_ATTACK, AUDIO_DUCK_HOLD, AUDIO_DUCK_RELEASE);
    pull(SECOND / 10);
    CHECK(near(host_audio_duck_gain(&g_audio), 0.8f, 1e-4f));
    pull(SECOND);
    pull(SECOND);
    CHECK(host_audio_duck_gain(&g_audio) == 1.0f);

    /* A voice nobody can hear ducks nothing: its volume at 0, or the master's. */
    host_audio_set_duck(&g_audio, AUDIO_DUCK_DEPTH, AUDIO_DUCK_ATTACK, AUDIO_DUCK_HOLD, AUDIO_DUCK_RELEASE);
    host_audio_set_volumes(&g_audio, 1.0f, 0.0f, 1.0f, 1.0f);
    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && wait_decoded());
    pull(SECOND);
    CHECK(host_audio_voice_playing(&g_audio) && host_audio_duck_gain(&g_audio) == 1.0f);
    CHECK(near(g_out[SECOND * 2 - 2], finished(0.5f), 1e-6f));
    host_audio_set_volumes(&g_audio, 0.0f, 1.0f, 1.0f, 1.0f);
    pull(SECOND);
    CHECK(host_audio_duck_gain(&g_audio) == 1.0f);
    host_audio_set_volumes(&g_audio, 1.0f, 1.0f, 1.0f, 1.0f);   /* heard again: now it ducks */
    pull(SECOND);
    CHECK(near(host_audio_duck_gain(&g_audio), AUDIO_DUCK_DEPTH, 1e-4f));
    host_audio_shutdown(&g_audio);
}

/* A live source that has blown up: not-a-number, then both infinities, then a real sample. */
static void broken_pull(void *ctx, float *mono, int frames)
{
    const float *bad = ctx;   /* four values, the test's */
    for (int i = 0; i < frames; i++) mono[i] = bad[i % 4];
}

static void test_not_numbers(void)
{
    host_audio_init_offline(&g_audio);
    const float zero = 0.0f;
    const float nan = zero / zero, inf = 1.0f / zero;   /* made at run time: no compiler folds or warns */
    static float bad[4];
    bad[0] = nan;
    bad[1] = inf;
    bad[2] = -inf;
    bad[3] = 0.5f;
    CHECK(host_audio_live_add(&g_audio, broken_pull, bad, 1.0f) == 0);
    pull(400);
    bool silent = true;
    for (int i = 0; i < 400; i++) {
        const float want = i % 4 == 3 ? finished(0.5f) : 0.0f;   /* the real sample still plays */
        silent = silent && near(g_out[i * 2], want, 1e-6f) && g_out[i * 2] == g_out[i * 2 + 1];
    }
    CHECK(silent);
    host_audio_live_remove(&g_audio, 0);
    const int sound = host_audio_sound_add(&g_audio, bad, 4);   /* the same as a sound */
    host_audio_sound_play(&g_audio, sound, 1.0f, -1.0f);
    pull(8);
    CHECK(g_out[0] == 0.0f && g_out[2] == 0.0f && g_out[4] == 0.0f && near(g_out[6], finished(0.5f), 1e-6f) && g_out[8] == 0.0f);
    host_audio_shutdown(&g_audio);
}

static void test_not_started(void)
{
    /* What is left when the decoder's thread could not be made: the mixer
     * on, its voice channel zeroed. Every call does nothing and WRITES
     * nothing (the channel's lock is gone with the rest). */
    host_audio_init_offline(&g_audio);
    narration_shutdown(&g_audio.mix.voice);
    static const Narration zeroed;
    CHECK(!host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP) && !host_audio_voice_playing(&g_audio));
    host_audio_voice_stop(&g_audio);
    host_audio_voice_pause(&g_audio, true);
    host_audio_set_narration(&g_audio, false);
    host_audio_update(&g_audio);
    CHECK(!host_audio_voice_paused(&g_audio) && host_audio_voice_position(&g_audio) == 0.0f);
    CHECK(host_audio_voice_length(&g_audio) == 0.0f && narration_decoded(&g_audio.mix.voice));
    pull(100);
    CHECK(peak(100) == 0.0f && SDL_memcmp(&g_audio.mix.voice, &zeroed, sizeof zeroed) == 0);
    host_audio_shutdown(&g_audio);
}

/* Waits until the voice is at least 'seconds' in, at most three seconds of real time. */
static bool wait_position(float seconds)
{
    for (int i = 0; i < 600 && host_audio_voice_position(&g_audio) < seconds; i++) {
        SDL_Delay(5);
        host_audio_update(&g_audio);
    }
    return host_audio_voice_position(&g_audio) >= seconds;
}

static void test_audio_thread(void)
{
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");   /* no sound card is asked for, and nothing is heard */
    if (!host_audio_init(&g_audio)) {
        printf("test_host_audio: this SDL has no dummy sound driver: the audio thread's part is skipped\n");
        return;
    }
    CHECK(host_audio_on(&g_audio) && g_audio.mix.stream != NULL);
    static Steady st;   /* static: the audio thread writes it until the source is removed */
    st = (Steady){ .level = 0.1f };
    const int source = host_audio_live_add(&g_audio, steady_pull, &st, 1.0f);
    CHECK(source == 0 && host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));
    CHECK(wait_position(0.2f) && host_audio_voice_playing(&g_audio) && host_audio_voice_length(&g_audio) > 6.0f);
    CHECK(host_audio_duck_gain(&g_audio) < 1.0f);   /* the voice speaks: the rest is on its way down */

    /* Paused: after the fade (a hundredth of a second of sound, whenever
     * the audio thread gets to it) the position stays. Looked at until two
     * looks agree, so a busy machine cannot fail it. */
    host_audio_voice_pause(&g_audio, true);
    float held = -1.0f;
    for (int i = 0; i < 50 && held < 0.0f; i++) {
        const float before = host_audio_voice_position(&g_audio);
        SDL_Delay(40);
        if (host_audio_voice_position(&g_audio) == before) held = before;
    }
    CHECK(held >= 0.2f && host_audio_voice_paused(&g_audio) && host_audio_voice_playing(&g_audio));
    host_audio_voice_pause(&g_audio, false);
    CHECK(wait_position(held + 0.05f));

    CHECK(host_audio_voice_play(&g_audio, PERDIA_VOICE_CLIP));   /* replaced while the audio thread plays it */
    CHECK(host_audio_voice_position(&g_audio) < held && wait_position(0.05f));
    CHECK(!host_audio_voice_play(&g_audio, "no/such/clip.ogg") && !host_audio_voice_playing(&g_audio));

    host_audio_live_remove(&g_audio, source);   /* from here the callback is not running: 'st' is ours alone */
    const int frames = st.frames;
    SDL_Delay(60);
    CHECK(frames > 0 && st.frames == frames && !st.dirty);
    host_audio_shutdown(&g_audio);
    CHECK(!host_audio_on(&g_audio));
}

int main(void)
{
    if (!SDL_Init(0)) {   /* no audio subsystem: the offline mixer and the decoder need none */
        printf("SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    test_duck();
    test_off();
    test_voice();
    test_pause_replace();
    test_mix_and_duck();
    test_sounds();
    test_live();
    test_fades_finish();
    test_clock();
    test_duck_reshape();
    test_not_numbers();
    test_not_started();
    test_audio_thread();
    SDL_Quit();
    if (g_failures > 0) {
        printf("test_host_audio: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("test_host_audio: all passed\n");
    return 0;
}
