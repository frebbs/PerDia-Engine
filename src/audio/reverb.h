/* =============================================================================
 * audio/reverb.h: a small, cheap room reverb on the mixer's send bus
 *
 * A reverb is the room's answer to a sound: thousands of echoes off the
 * walls, arriving closer and closer together and dying away. This one is
 * the classic Schroeder/Moorer design that "Freeverb" made popular, cut
 * down to a size that costs almost nothing:
 *
 *     send (mono) --+--> 4 comb filters in parallel --> 2 all-passes --> left
 *                   +--> 4 comb filters in parallel --> 2 all-passes --> right
 *
 * A COMB is a delay line that feeds its own output back, a little quieter
 * each time round: one echo that repeats and fades. Four of them with
 * lengths that share no factor make a dense pattern. A one-pole low-pass in
 * each loop ('damp') makes the high notes die sooner, as soft rooms do. The
 * ALL-PASSES then smear each echo into many without changing the tone. The
 * right side's lines are a few samples longer than the left's, so the two
 * ears hear different echoes: the sound has width.
 *
 * The room's DECAY is the time to fall by 60 dB (RT60). A comb of L samples
 * goes round rate x RT60 / L times in that time, so its feedback g must
 * satisfy g^(rate x RT60 / L) = 10^-3, that is
 *     g = 10^(-3 L / (rate x RT60)).
 * Each comb's input is scaled by sqrt(1 - g^2), which makes its gain for
 * noise 1 whatever the decay (a comb's power gain is 1 / (1 - g^2)), so a
 * longer room is not also a louder one, and 'wet' alone sets the level.
 *
 * Pattern: plain fixed-size data embedded in the Audio (about 65 KB of
 * delay lines; no allocation, nothing owned). reverb_set runs on the main
 * thread under the stream's lock, reverb_process on the audio thread; the
 * level glides to a new 'wet' a sample at a time, so a change never clicks.
 *
 * Example (from tests/test_sound3d.c):
 *     static Reverb rv;                 // static: 65 KB is too much for the stack
 *     reverb_clear(&rv);
 *     reverb_set(&rv, (AudioRoom){ .wet = 1.0f, .decay = 1.0f }, AUDIO_SAMPLE_RATE);
 *     reverb_process(&rv, send, out, frames);   // adds the room to 'out'
 * ============================================================================= */
#pragma once

#include "audio/sound3d.h"   /* AudioRoom */

/* The lines' sizes, in samples at 48 kHz: Freeverb's tuning (chosen to share
 * no factors) scaled from 44.1 kHz, the right side 25 samples longer. */
enum {
    REVERB_COMBS      = 4,
    REVERB_ALLPASSES  = 2,
    REVERB_COMB_MAX   = 1720,   /* room for the longest comb, 1695 + 25 */
    REVERB_ALLPASS_MAX = 640,   /* room for the longest all-pass, 605 + 25 */
};

/* One ear's lines. */
typedef struct ReverbSide {
    float comb[REVERB_COMBS][REVERB_COMB_MAX];
    int   comb_len[REVERB_COMBS];
    int   comb_pos[REVERB_COMBS];
    float comb_low[REVERB_COMBS];       /* each loop's low-pass state */
    float feedback[REVERB_COMBS];       /* g for each comb, from the decay */
    float input_gain[REVERB_COMBS];     /* sqrt(1 - g^2) */
    float allpass[REVERB_ALLPASSES][REVERB_ALLPASS_MAX];
    int   allpass_len[REVERB_ALLPASSES];
    int   allpass_pos[REVERB_ALLPASSES];
} ReverbSide;

/* The whole reverb: two sides and the level. Zeroed it is silent and
 * stays silent (lengths of 0 are mended by reverb_clear). */
typedef struct Reverb {
    ReverbSide side[2];   /* [0] left, [1] right */
    float damp;           /* the loops' low-pass: 0 (bright) .. 0.4 */
    float wet;            /* the level now (audio thread) */
    float wet_target;     /* the level it glides to (set by reverb_set) */
} Reverb;

/* Empties every line and sets their lengths; the level is 0 (dry). Call
 * once before use (audio_init does; a hand-built Audio's test too). */
void reverb_clear(Reverb *r);

/* Takes a room's settings: the feedbacks from its decay (clamped to
 * 0.1 .. 10 s), the damping, and the level to glide to (wet, clamped to
 * 0..1). 'rate' is the sample rate. The lines keep their echoes, so a
 * change of room carries the tail over. */
void reverb_set(Reverb *r, AudioRoom room, int rate);

/* Runs 'frames' samples of the mono 'in' (only read) through the room and
 * ADDS the result, times the gliding level, to the stereo 'out' (frames x 2
 * floats, interleaved L R). The lines run even at a level of 0, so the
 * room's state never depends on whether it was heard. */
void reverb_process(Reverb *r, const float *in, float *out, int frames);
