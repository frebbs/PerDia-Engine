/* =============================================================================
 * audio/sfx_internal.h: the synthesiser's data types
 *
 * A sound's DESIGN is plain data: one SfxDef of one or two Layers, each an
 * oscillator whose pitch slides, through a low-pass filter, under a volume
 * envelope. A layer may start late ('delay') and may strike its envelope
 * again on each note of a stepped pitch ('restrike'): a two-tone
 * "ding-dong" is two layers, the second delayed; a bell rung three times
 * is one layer of three restruck steps. audio/sfx.c holds the engine's
 * table of designs and also expands the game's game/sfx.def, so a game's
 * GAME_SFX lines are written in these types but compiled inside sfx.c.
 * The types are pure data, nothing owned. The three functions are for
 * the tests and the labs: sfx_design lends a design out to read, and
 * sfx_design_length / sfx_design_render make any design, one of the
 * table's or one written in place, as audio/sfx.h's sfx_length and
 * sfx_render make a sound by its id.
 *
 * Example (from labs/game/sfx.def: a ding-dong, its second tone struck
 * 0.32 s after the first):
 *     GAME_SFX(LAB_DING_DONG, "lab_ding_dong", { .layer_count = 2, .layers = {
 *         { .wave = WAVE_TRIANGLE, .freq_start = 659, .freq_end = 659, .duration = 0.9f,
 *           .attack = 0.004f, .decay_power = 1.8f, .volume = 0.42f,
 *           .filter_start = 1.0f, .filter_end = 1.0f },
 *         { .wave = WAVE_TRIANGLE, .freq_start = 523, .freq_end = 523, .duration = 1.1f,
 *           .attack = 0.004f, .decay_power = 1.8f, .volume = 0.42f,
 *           .filter_start = 1.0f, .filter_end = 1.0f, .delay = 0.32f } } })
 * ============================================================================= */
#pragma once

#include "audio/sfx.h"

/* An oscillator's shape. WAVE_NOISE holds a new random value once per
 * cycle, so its frequency sets how hissy (high) or rumbly (low) it is. */
typedef enum Wave { WAVE_SQUARE, WAVE_SAW, WAVE_TRIANGLE, WAVE_SINE, WAVE_NOISE } Wave;

/* One voice of a sound. Fields left out of a designated initialiser are 0;
 * mind that a filter of 0 is silence and a square's duty of 0 a flat line.
 * 'delay' and 'restrike' come last, so a design written in order without
 * them (and every design written before they existed) means what it did:
 * a layer that starts at once under one envelope. */
typedef struct Layer {
    Wave  wave;
    float freq_start, freq_end;   /* Hz; slides exponentially (sounds even to the ear) */
    float duration;               /* seconds */
    float attack;                 /* seconds to fade in (avoids a click) */
    float decay_power;            /* volume falls as (1 - t)^power: 1 = straight line,
                                     >1 drops fast then tails off, <1 holds then drops */
    float volume;                 /* the layer's peak, 0..1 (layers add, then clip) */
    float duty;                   /* square only: fraction of the cycle spent "high" */
    float filter_start, filter_end; /* low-pass amount, 1 = off, small = muffled */
    int   steps;                  /* >1: jump the pitch in 'steps' notes (an arpeggio)... */
    float step_ratio;             /* ...multiplying the frequency by this each note */
    float delay;                  /* seconds of silence before the layer starts (0: at once).
                                     The sound lasts until its last layer ends: delay + duration */
    bool  restrike;               /* with steps > 1: each note gets the whole envelope again
                                     (its attack, then its decay over the note's length), a
                                     struck note rather than one held tone that changes pitch */
} Layer;

/* A whole sound: its layers mixed together, as long as the one that ends
 * last. A design is read with care (audio/sfx.c): a layer_count past the
 * array counts as 2; a delay or duration is taken as 0 .. 60 seconds; a
 * pitch slide needs freq_start and freq_end above 0 (else the layer holds
 * one pitch). A design of no length makes no sound: audio_init logs it
 * and the sound stays silent. */
typedef struct SfxDef {
    Layer layers[2];
    int   layer_count;              /* how many of layers[] are used: 1 or 2 */
} SfxDef;

/* The design of sound 'id' (the engine's or the game's; for an engine sound
 * the game designs again, GAME_SFX_REDESIGN, the game's), to read: a pointer
 * into a static const table, never NULL (an id out of range gives the first
 * sound's), valid for the whole run. Never free it. */
const SfxDef *sfx_design(SfxId id);

/* sfx_length for a design: the samples 'def' lasts at 'sample_rate'
 * (until its last layer ends). 'def' is only read. */
int sfx_design_length(const SfxDef *def, int sample_rate);

/* sfx_render for a design: renders 'def' into the caller's 'out' (room for
 * 'capacity' floats) and returns how many samples it wrote. Allocates
 * nothing; 'def' is only read. */
int sfx_design_render(const SfxDef *def, int sample_rate, float *out, int capacity);
