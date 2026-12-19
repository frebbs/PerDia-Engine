/* =============================================================================
 * audio/duck.h: DUCKING, lowering everything else while a voice speaks
 *
 * When narration plays over sounds and music at their usual level, the
 * words are hard to follow. A DUCK lowers the rest while the voice speaks
 * and lets it come back after: radio does it under a presenter. It is one
 * number, a GAIN between 'depth' (ducked) and 1 (not), that the mixer
 * multiplies everything but the voice by.
 *
 * THE ENVELOPE. The gain never jumps (a jump in level is heard as a click):
 * it GLIDES in a straight line, one small step every frame of sound,
 *   down to 'depth' in 'attack' seconds once the voice speaks (quick, so
 *   the first word is clear),
 *   staying there for 'hold' seconds after the voice stops (so the gap
 *   between two sentences does not pump the level up and down),
 *   then back to 1 in 'release' seconds (slow: the ear accepts a slow rise).
 *
 * Pure: an AudioDuck is a plain value (no pointers) the caller owns, and
 * every function is arithmetic on it, so the envelope is tested with no
 * sound device (tests/test_host_audio.c). The mixer's audio thread steps it;
 * whoever changes its numbers while that thread runs holds the mixer's
 * lock. This file depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/mixer.c, the audio thread's mix):
 *     const bool audible = m->voice_volume > 0.0f && m->master > 0.0f;
 *     audio_duck_apply(&m->duck, audible && narration_speaking(&m->voice), out, frames);   // all so far is "the rest"
 *     narration_mix(&m->voice, m->bus, frames, m->voice_volume);   // the voice, added on top unducked
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The engine's envelope (audio_duck_default): the rest at about a third
 * of its level (-10 dB), down in an eighth of a second, back in under one. */
#define AUDIO_DUCK_DEPTH   0.3f
#define AUDIO_DUCK_ATTACK  0.12f
#define AUDIO_DUCK_HOLD    0.35f
#define AUDIO_DUCK_RELEASE 0.8f

/* One duck. A value: copy it, compare it. Set by audio_duck_set (never by
 * hand: the steps are worked out from the seconds there). */
typedef struct AudioDuck {
    float gain;        /* what the rest is multiplied by now: depth .. 1 */
    float depth;       /* the gain while the voice speaks, 0..1 (1: no ducking) */
    float step_down;   /* the gain's fall in one frame of sound */
    float step_up;     /* its rise in one frame */
    int   hold;        /* frames it stays down after the voice stops */
    int   hold_left;   /* frames of that hold still to wait */
} AudioDuck;

/* Sets '*d' (out) to an envelope: 'depth' (clamped to 0..1), and the three
 * times in seconds at 'sample_rate' frames a second (0 or less: at once).
 * The gain starts at 1, not ducked. */
void audio_duck_set(AudioDuck *d, float depth, float attack, float hold, float release, int sample_rate);

/* A NEW SHAPE for a duck that is running: the same numbers as
 * audio_duck_set, but the gain stays where it is and glides to wherever the
 * new shape wants it (never a jump in level, even when the depth is raised
 * while the rest is ducked), and a hold being waited out goes on (cut to
 * the new hold when that is shorter), so a change between two sentences
 * does not let the rest back early. */
void audio_duck_reshape(AudioDuck *d, float depth, float attack, float hold, float release, int sample_rate);

/* The engine's envelope (the AUDIO_DUCK_ numbers above) at 'sample_rate'. */
void audio_duck_default(AudioDuck *d, int sample_rate);

/* Moves the gain on by one frame of sound and returns it: towards 'depth'
 * while 'speaking' (down by the attack's step, or up by the release's when
 * a new shape left it under the depth), else waiting out the hold and then
 * towards 1. */
float audio_duck_step(AudioDuck *d, bool speaking);

/* Steps the gain once for each of 'frames' stereo frames of 'stereo' (an
 * array of frames x 2 floats the caller owns) and multiplies the frame's
 * two samples by it, in place. */
void audio_duck_apply(AudioDuck *d, bool speaking, float *stereo, int frames);
