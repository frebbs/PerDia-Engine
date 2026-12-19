/* =============================================================================
 * audio/reverb.c: a small room reverb, four combs and two all-passes a side
 * (see reverb.h)
 * ============================================================================= */

#include "audio/reverb.h"

#include <string.h>            /* memset */
#include <SDL3/SDL_stdinc.h>   /* SDL_powf, SDL_sqrtf, SDL_clamp */

/* Freeverb's lengths (samples at 44.1 kHz) times 48000 / 44100, and the
 * extra length of the right side's lines (Freeverb's 23, scaled). */
static const int COMB_LEN[REVERB_COMBS] = { 1215, 1390, 1548, 1695 };
static const int ALLPASS_LEN[REVERB_ALLPASSES] = { 605, 371 };
static const int RIGHT_SPREAD = 25;

/* An all-pass's own feedback (Freeverb's), and how far 'damp' 0..1 goes
 * into the loops' low-pass (Freeverb's 0.4: more turns the tail to mud). */
static const float ALLPASS_FEEDBACK = 0.5f;
static const float DAMP_SCALE       = 0.4f;

/* How the level glides: a step of 1 / (rate x 20 ms) of the gap a sample. */
static const float WET_GLIDE = 1.0f / (48000.0f * 0.02f);

/* Four combs' outputs add to twice one's noise level (their echoes are not
 * in step), so half of the sum keeps the reverb's noise gain near 1. */
static const float COMB_MIX = 0.5f;

/* A number so small it only costs time: the CPU's "denormal" floats are
 * slow, and a tail dying away makes them. Below this it is 0. */
static float flush(float x)
{
    return (x > -1.0e-18f && x < 1.0e-18f) ? 0.0f : x;
}

void reverb_clear(Reverb *r)
{
    memset(r, 0, sizeof *r);
    for (int s = 0; s < 2; s++) {
        ReverbSide *side = &r->side[s];
        for (int c = 0; c < REVERB_COMBS; c++) side->comb_len[c] = COMB_LEN[c] + s * RIGHT_SPREAD;
        for (int p = 0; p < REVERB_ALLPASSES; p++) side->allpass_len[p] = ALLPASS_LEN[p] + s * RIGHT_SPREAD;
    }
}

void reverb_set(Reverb *r, AudioRoom room, int rate)
{
    const float decay = SDL_clamp(room.decay, 0.1f, 10.0f);
    for (int s = 0; s < 2; s++) {
        ReverbSide *side = &r->side[s];
        for (int c = 0; c < REVERB_COMBS; c++) {
            /* g^(rate x decay / L) = 10^-3: 60 dB down after 'decay' seconds. */
            const float g = SDL_powf(10.0f, -3.0f * (float)side->comb_len[c] / ((float)rate * decay));
            side->feedback[c] = g;
            side->input_gain[c] = SDL_sqrtf(1.0f - g * g);
        }
    }
    r->damp = SDL_clamp(room.damp, 0.0f, 1.0f) * DAMP_SCALE;
    r->wet_target = SDL_clamp(room.wet, 0.0f, 1.0f);
}

/* One sample through one side: the combs side by side, then the all-passes
 * one after the other. A zeroed side (lengths 0) gives 0. */
static float side_step(ReverbSide *side, float x, float damp)
{
    float sum = 0.0f;
    for (int c = 0; c < REVERB_COMBS; c++) {
        const int len = side->comb_len[c];
        if (len <= 0) return 0.0f;
        float *line = side->comb[c];
        int *pos = &side->comb_pos[c];
        const float echo = line[*pos];
        /* The loop's low-pass: the echo keeps (1 - damp) of its new self. */
        side->comb_low[c] = flush(echo * (1.0f - damp) + side->comb_low[c] * damp);
        line[*pos] = x * side->input_gain[c] + side->comb_low[c] * side->feedback[c];
        if (++*pos >= len) *pos = 0;
        sum += echo;
    }
    float y = sum * COMB_MIX;
    for (int p = 0; p < REVERB_ALLPASSES; p++) {
        float *line = side->allpass[p];
        int *pos = &side->allpass_pos[p];
        const float held = line[*pos];
        line[*pos] = flush(y + held * ALLPASS_FEEDBACK);
        y = held - y;
        if (++*pos >= side->allpass_len[p]) *pos = 0;
    }
    return y;
}

void reverb_process(Reverb *r, const float *in, float *out, int frames)
{
    for (int i = 0; i < frames; i++) {
        r->wet += (r->wet_target - r->wet) * WET_GLIDE;
        const float left = side_step(&r->side[0], in[i], r->damp);
        const float right = side_step(&r->side[1], in[i], r->damp);
        out[i * 2 + 0] += left * r->wet;
        out[i * 2 + 1] += right * r->wet;
    }
}
