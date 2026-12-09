/* =============================================================================
 * audio/duck.c: the duck's envelope (see duck.h)
 * ============================================================================= */

#include "audio/duck.h"

/* The step a frame that crosses 'span' (a part of the gain's range) in
 * 'seconds': span / (rate x seconds). 0 seconds or less means "at once":
 * the whole range in one step, not a division by zero. */
static float glide_step(float span, float seconds, int sample_rate)
{
    if (seconds <= 0.0f || sample_rate <= 0) return 1.0f;
    return span / ((float)sample_rate * seconds);
}

void audio_duck_set(AudioDuck *d, float depth, float attack, float hold, float release, int sample_rate)
{
    depth = depth < 0.0f ? 0.0f : (depth > 1.0f ? 1.0f : depth);
    const float span = 1.0f - depth;   /* how far the gain travels */
    d->gain = 1.0f;
    d->depth = depth;
    d->step_down = glide_step(span, attack, sample_rate);
    d->step_up = glide_step(span, release, sample_rate);
    d->hold = hold > 0.0f && sample_rate > 0 ? (int)(hold * (float)sample_rate) : 0;
    d->hold_left = 0;
}

void audio_duck_reshape(AudioDuck *d, float depth, float attack, float hold, float release, int sample_rate)
{
    const float gain = d->gain;
    const int hold_left = d->hold_left;
    audio_duck_set(d, depth, attack, hold, release, sample_rate);
    d->gain = gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain);
    d->hold_left = hold_left < d->hold ? hold_left : d->hold;
    /* The steps were sized for the new shape's own range (1 - depth). The
     * gain may now be outside it (under a depth that was raised): size them
     * for the longer way, so it still arrives in the attack's or the
     * release's time, and a depth of 1 (no range at all) can still be reached. */
    const float below = d->depth - d->gain;   /* above 0: the gain must RISE to the depth */
    const float span = 1.0f - d->depth, longest = below > 0.0f ? span + below : span;
    d->step_down = glide_step(longest, attack, sample_rate);
    d->step_up = glide_step(longest, release, sample_rate);
}

void audio_duck_default(AudioDuck *d, int sample_rate)
{
    audio_duck_set(d, AUDIO_DUCK_DEPTH, AUDIO_DUCK_ATTACK, AUDIO_DUCK_HOLD, AUDIO_DUCK_RELEASE, sample_rate);
}

float audio_duck_step(AudioDuck *d, bool speaking)
{
    /* Where the gain should be heading: the depth while the voice speaks; in
     * the hold, where it is (a pause between sentences: stay down), but not
     * under the depth (a shape changed meanwhile); after it, back to 1. */
    float target = 1.0f;
    if (speaking) {
        d->hold_left = d->hold;   /* the hold starts again from the voice's last frame */
        target = d->depth;
    } else if (d->hold_left > 0) {
        d->hold_left--;
        target = d->gain > d->depth ? d->gain : d->depth;
    }
    if (d->gain > target) {
        d->gain -= d->step_down;
        if (d->gain < target) d->gain = target;
    } else if (d->gain < target) {
        d->gain += d->step_up;
        if (d->gain > target) d->gain = target;
    }
    return d->gain;
}

void audio_duck_apply(AudioDuck *d, bool speaking, float *stereo, int frames)
{
    for (int i = 0; i < frames; i++) {
        const float g = audio_duck_step(d, speaking);
        stereo[i * 2 + 0] *= g;
        stereo[i * 2 + 1] *= g;
    }
}
