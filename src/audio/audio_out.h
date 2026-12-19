/* =============================================================================
 * audio/audio_out.h: the format the engine's mixer works in, and the last
 * step of a mix
 *
 * The mixer core (audio/mixer.h, under a game's audio/audio.h and a host's
 * audio/host_audio.h) hands the sound card 48 kHz stereo floats, mixes in
 * chunks of AUDIO_MIX_FRAMES, and finishes a chunk with the master volume,
 * then a SOFT CLIP, so many loud things at once are squashed smoothly
 * instead of crackling. The format and that step are here, apart from the
 * core, so the pieces it is built from (the narration channel, the duck,
 * the music decoder) can use them without it.
 *
 * Header-only and pure: constants and one small function, no state. It
 * depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/mixer.c, the end of a chunk):
 *     audio_out_finish(out, count, m->master);
 * ============================================================================= */
#pragma once

/* The mixers' format and chunk: buffers are sized from these at compile
 * time, so mixing never allocates. */
enum {
    AUDIO_SAMPLE_RATE = 48000,
    AUDIO_CHANNELS    = 2,      /* stereo: samples are stored L, R, L, R... */
    AUDIO_MIX_FRAMES  = 1024,   /* frames mixed per chunk (1 frame = L + R) */
};

/* The last step of a mix, in place, on 'count' samples (frames x channels)
 * of 'out', an array the caller owns: each sample times 'master', kept
 * within -1..1, then through the curve x(1.5 - 0.5 x x), which is straight
 * for quiet samples and bends flat towards full scale. */
static inline void audio_out_finish(float *out, int count, float master)
{
    for (int i = 0; i < count; i++) {
        float x = out[i] * master;
        x = x < -1.0f ? -1.0f : (x > 1.0f ? 1.0f : x);
        out[i] = x * (1.5f - 0.5f * x * x);
    }
}
