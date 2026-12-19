/* =============================================================================
 * audio/music_synth.c: a loop of notes made as it plays (see music_synth.h)
 * ============================================================================= */

#include "audio/music_synth.h"

#include <SDL3/SDL.h>

/* The twelve equal-tempered ratios above A (2^(k/12)), written out so no
 * machine's pow() is asked: the same pitches everywhere. */
static const double SEMITONE[12] = {
    1.0, 1.0594630943592953, 1.122462048309373, 1.189207115002721, 1.2599210498948732, 1.3348398541700344,
    1.4142135623730951, 1.4983070768766815, 1.5874010519681994, 1.681792830507429, 1.7817974362806785, 1.8877486253633868,
};

/* Pan shares (left, right) of a step's first, second and third note. */
static const float PAN[MUSIC_SYNTH_NOTES][2] = { { 0.7071f, 0.7071f }, { 0.85f, 0.53f }, { 0.53f, 0.85f } };

enum { ATTACK_FRAMES = AUDIO_SAMPLE_RATE / 200 };   /* 5 ms */

/* The frequency of MIDI note 'n' (69 is A at 440 Hz): a ratio from the
 * table, and whole octaves by halving or doubling (exact in binary). */
static double note_hz(int n)
{
    int from_a = n - 69;
    double hz = 440.0;
    while (from_a < 0) {
        from_a += 12;
        hz *= 0.5;
    }
    while (from_a >= 12) {
        from_a -= 12;
        hz *= 2.0;
    }
    return hz * SEMITONE[from_a];
}

/* sin(2 pi turn) for 'turn' in 0 .. 1, by a parabola through the five
 * points where sine is 0 or 1, then one correction (the largest error is
 * about a thousandth). Plain arithmetic: the same on every machine. */
static float sine_turn(double turn)
{
    const float x = (float)(turn - 0.5);   /* -0.5 .. 0.5: sin(2 pi turn) = -sin(2 pi x) */
    const float ax = x < 0.0f ? -x : x;
    float p = 8.0f * x - 16.0f * x * ax;   /* the parabola: 0 at 0 and +-0.5, +-1 at +-0.25 */
    p = 0.225f * (p * (p < 0.0f ? -p : p) - p) + p;
    return -p;
}

/* The fraction of a number: what is left after its whole turns. */
static double fraction(double v)
{
    return v - SDL_floor(v);
}

int music_synth_loop_frames(const MusicSynth *s)
{
    const int steps = SDL_clamp(s->steps, 0, MUSIC_SYNTH_STEPS);
    return steps * SDL_max(s->step_frames, 1);
}

/* One frame of the loop, at frame 'k' of it, added to 'lr' (two floats). */
static void frame_at(const MusicSynth *s, int k, float *lr)
{
    const int len = SDL_max(s->step_frames, 1);
    const int step = k / len, t = k % len;
    const float rise = t < ATTACK_FRAMES ? (float)t / (float)ATTACK_FRAMES : 1.0f;
    const float left = 1.0f - (float)t / (float)len;
    const float envelope = s->level * rise * left * left;
    for (int n = 0; n < MUSIC_SYNTH_NOTES; n++) {
        const int note = s->note[step][n];
        if (note <= 0) continue;
        const double turns = (double)t * note_hz(note) / (double)AUDIO_SAMPLE_RATE;   /* from the strike: no drift */
        const float v = envelope * (sine_turn(fraction(turns)) + s->bright * 0.5f * sine_turn(fraction(2.0 * turns)));
        lr[0] += v * PAN[n][0];
        lr[1] += v * PAN[n][1];
    }
}

void music_synth_pull(void *ctx, float *stereo, int frames, Sint64 at)
{
    const MusicSynth *s = ctx;
    const int loop = music_synth_loop_frames(s);
    if (loop <= 0 || at < 0) return;
    int pos = (int)(at % loop);   /* where in the loop the first frame is */
    for (int i = 0; i < frames; i++) {
        frame_at(s, pos, &stereo[i * 2]);
        pos = pos + 1 == loop ? 0 : pos + 1;   /* the loop: exactly 'loop' frames round */
    }
}
