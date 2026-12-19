/* =============================================================================
 * tests/test_tone_note.c: a note of pure tones played live (audio/tone_note.h),
 * headless
 *
 * Through an OFFLINE mixer (audio/host_audio.h: no device, no audio thread:
 * the test pulls the samples itself):
 *   - a note of one tone at 440 Hz is heard at 440 Hz (its zero crossings
 *     counted over a second) and at its size (its peak), starting at the
 *     top of its swing after a 2 ms rise;
 *   - its fade: after one second a tone fading 2 a second is e^-2 of its
 *     size, within 1 %;
 *   - a new strike starts it again at full size; the same strike with a
 *     smaller size is taken smoothly (no step from one sample to the next
 *     larger than the tone's own);
 *   - silence (no note) comes within 20 ms and stays silent; a tone that is
 *     not a number, or above 20 kHz, is left out;
 *   - a SWEEP: a frequency set anew every tick is glided, its phase carried
 *     on: the zero crossings follow the frequency's integral, with no click.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <SDL3/SDL.h>
#include "audio/tone_note.h"
#include "audio/audio_out.h"

static int g_failed;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                        \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

enum { RATE = AUDIO_SAMPLE_RATE, CHUNK = 512 };

/* 'seconds' of the source's samples into 'out' (zeroed first), pulled a chunk at a time as the mixer would. */
static void pull(TonePlayer *s, float *out, int frames)
{
    SDL_memset(out, 0, sizeof(float) * (size_t)frames);
    for (int at = 0; at < frames; at += CHUNK) tone_player_pull(s, out + at, SDL_min(CHUNK, frames - at));
}

static void tones(void)
{
    static HostAudio audio;
    static TonePlayer s;
    static float buf[RATE];
    host_audio_init_offline(&audio);
    ToneNote note = { .strike = 1, .count = 1 };
    note.tone[0] = (TonePartial){ .hz = 440.0f, .amp = 0.5f, .fade = 0.0f };
    tone_player_tick(&s, &audio, &note, 1);
    CHECK(s.added, "no live source was made");
    pull(&s, buf, RATE);
    int crossings = 0;
    float peak = 0.0f;
    for (int k = 1; k < RATE; k++) {
        crossings += (buf[k - 1] < 0.0f) != (buf[k] < 0.0f);
        peak = SDL_max(peak, SDL_fabsf(buf[k]));
    }
    CHECK(SDL_abs(crossings - 880) <= 2, "440 Hz crossed zero %d times in a second", crossings);
    CHECK(SDL_fabsf(peak - 0.5f) < 0.005f, "its size %.4f, not 0.5", (double)peak);
    CHECK(buf[0] < 0.05f && buf[109] > 0.45f, "it does not rise from silence to the top of its swing in 2 ms (%.3f, then %.3f a period on)",
          (double)buf[0], (double)buf[109]);   /* (109 samples: one period of 440 Hz) */
    /* A fading tone, struck anew. */
    note.strike = 2;
    note.tone[0].fade = 2.0f;
    tone_player_tick(&s, &audio, &note, 1);
    pull(&s, buf, RATE);
    float late = 0.0f;
    for (int k = RATE - 200; k < RATE; k++) late = SDL_max(late, SDL_fabsf(buf[k]));
    CHECK(SDL_fabsf(late / (0.5f * SDL_expf(-2.0f)) - 1.0f) < 0.01f, "after 1 s a fade of 2/s leaves %.4f, not %.4f", (double)late,
          0.5 * exp(-2.0));
    /* The same strike, a smaller size: taken smoothly. */
    note.tone[0].amp = 0.1f;
    tone_player_tick(&s, &audio, &note, 1);
    float first = buf[RATE - 1];
    pull(&s, buf, CHUNK);
    float jump = SDL_fabsf(buf[0] - first);
    for (int k = 1; k < CHUNK; k++) jump = SDL_max(jump, SDL_fabsf(buf[k] - buf[k - 1]));
    CHECK(jump < 0.5f * 0.5f * 2.0f * (float)SDL_PI_D * 440.0f / (float)RATE * 1.2f, "a smaller size stepped by %.4f", (double)jump);
    /* Silence, and what is left out. */
    tone_player_tick(&s, &audio, NULL, 1);
    pull(&s, buf, RATE / 10);
    float tail = 0.0f;
    for (int k = RATE / 50; k < RATE / 10; k++) tail = SDL_max(tail, SDL_fabsf(buf[k]));
    CHECK(tail == 0.0f, "still %.5f after 20 ms of silence", (double)tail);
    note.strike = 3;
    note.count = 2;
    note.tone[0] = (TonePartial){ .hz = NAN, .amp = 0.5f };
    note.tone[1] = (TonePartial){ .hz = 22000.0f, .amp = 0.5f };
    tone_player_tick(&s, &audio, &note, 1);
    pull(&s, buf, RATE / 10);
    float left = 0.0f;
    for (int k = 0; k < RATE / 10; k++) left = SDL_max(left, SDL_fabsf(buf[k]));
    CHECK(left == 0.0f, "a tone not a number or above 20 kHz was heard (%.4f)", (double)left);
    host_audio_shutdown(&audio);
    printf("tone_note: 440 Hz crossed zero %d times, peak %.4f, faded to %.4f\n", crossings, (double)peak, (double)late);
}

/* A SWEEP: the same note, its frequency set anew every tick (60 a second) from 200 to 400 Hz over a second. The
 * frequency is glided across each chunk with the phase carried on: the zero crossings count twice the integral of
 * the frequency (600), and no sample steps further from the last than the top frequency's own slope allows. */
static void sweep(void)
{
    static HostAudio audio;
    static TonePlayer s;
    static float buf[RATE];
    host_audio_init_offline(&audio);
    ToneNote note = { .strike = 1, .count = 1 };
    const int per_tick = RATE / 60;
    for (int k = 0; k < 60; k++) {
        note.tone[0] = (TonePartial){ .hz = 200.0f + 200.0f * (float)k / 59.0f, .amp = 0.5f };
        tone_player_tick(&s, &audio, &note, 1);
        SDL_memset(buf + k * per_tick, 0, sizeof(float) * (size_t)per_tick);
        tone_player_pull(&s, buf + k * per_tick, per_tick);
    }
    int crossings = 0;
    float jump = 0.0f;
    for (int k = 1; k < 60 * per_tick; k++) {
        crossings += (buf[k - 1] < 0.0f) != (buf[k] < 0.0f);
        if (k > RATE / 100) jump = SDL_max(jump, SDL_fabsf(buf[k] - buf[k - 1]));
    }
    CHECK(SDL_abs(crossings - 600) <= 4, "a sweep from 200 to 400 Hz over a second crossed zero %d times, not about 600", crossings);
    CHECK(jump < 0.5f * 2.0f * (float)SDL_PI_D * 400.0f / (float)RATE * 1.05f, "the sweep stepped by %.4f (a click)", (double)jump);
    host_audio_shutdown(&audio);
    printf("tone_note: a 200 to 400 Hz sweep crossed zero %d times (600), largest step %.4f\n", crossings, (double)jump);
}

int main(void)
{
    tones();
    sweep();
    if (g_failed == 0) printf("tone_note: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
