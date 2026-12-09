/* =============================================================================
 * audio/audio_out.h: the format every mixer of the engine works in, and the
 * last step of a mix
 *
 * The engine has two mixers: the arcade App's (audio/audio.h: a game's
 * sounds and music) and a host's (audio/host_audio.h: narration, sounds and
 * live sources). Both hand the sound card 48 kHz stereo floats, mix in
 * chunks of the same size, and finish a chunk the same way: the master
 * volume, then a SOFT CLIP, so many loud things at once are squashed
 * smoothly instead of crackling. That format and that step are here, once,
 * so the pieces written for one mixer (the narration channel, the duck)
 * fit the other.
 *
 * Header-only and pure: constants and one small function, no state. It
 * depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/audio.c, the end of audio_mix):
 *     audio_out_finish(out, frames * AUDIO_CHANNELS, a->master_volume);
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
