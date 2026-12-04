/* =============================================================================
 * audio/sfx.c: the retro sound synthesiser (see sfx.h)
 *
 * Each sound is made of one or two LAYERS mixed together. A layer is:
 *
 *   oscillator (square/saw/triangle/sine/noise) at a frequency that slides
 *   from freq_start to freq_end   ->  low-pass filter  ->  volume envelope
 *
 * starting 'delay' seconds into the sound; with 'restrike' the envelope
 * starts again on each note of a stepped pitch.
 *
 * All values are plain data in the SFX_DEFS table below: to change how a
 * sound feels, change its numbers, not the code.
 * ============================================================================= */

#include "audio/sfx.h"

#include <SDL3/SDL.h>
#include "audio/sfx_internal.h"

/* Designated initialisers ([SFX_X] = ...) tie each entry to its enum value,
 * so the table can't get out of order. Unmentioned fields are zero.
 * M16: these are the sounds' designs (waveforms, pitches, envelopes), not
 * tuning, so they stay here rather than in data/tuning.cfg. */
static const SfxDef SFX_DEFS[SFX_COUNT] = {
    [SFX_ENEMY_EXPLODE] = { .layer_count = 2, .layers = {
        { .wave = WAVE_NOISE, .freq_start = 2400, .freq_end = 200, .duration = 0.38f,
          .attack = 0.001f, .decay_power = 1.8f, .volume = 0.45f,
          .filter_start = 0.9f, .filter_end = 0.15f },
        { .wave = WAVE_SQUARE, .freq_start = 220, .freq_end = 55, .duration = 0.2f,
          .attack = 0.001f, .decay_power = 2.0f, .volume = 0.15f, .duty = 0.5f,
          .filter_start = 0.4f, .filter_end = 0.2f } } },
    [SFX_PLAYER_EXPLODE] = { .layer_count = 2, .layers = {
        { .wave = WAVE_NOISE, .freq_start = 1800, .freq_end = 60, .duration = 1.3f,
          .attack = 0.002f, .decay_power = 1.3f, .volume = 0.6f,
          .filter_start = 0.8f, .filter_end = 0.05f },
        { .wave = WAVE_SINE, .freq_start = 90, .freq_end = 30, .duration = 0.9f,
          .attack = 0.002f, .decay_power = 1.0f, .volume = 0.6f,
          .filter_start = 1.0f, .filter_end = 1.0f } } },
    /* M12: the three-note rise, over a filtered noise whoosh that opens and
     * closes like the warp jump the stars make at the same moment. */
    [SFX_WAVE_START] = { .layer_count = 2, .layers = {
        { .wave = WAVE_TRIANGLE, .freq_start = 220, .freq_end = 220, .duration = 0.6f,
          .attack = 0.005f, .decay_power = 0.7f, .volume = 0.35f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 3, .step_ratio = 1.5f },
        { .wave = WAVE_NOISE, .freq_start = 3000, .freq_end = 600, .duration = 1.4f,
          .attack = 0.45f, .decay_power = 1.4f, .volume = 0.10f,
          .filter_start = 0.08f, .filter_end = 0.5f } } },
    [SFX_WAVE_CLEAR] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 523, .freq_end = 523, .duration = 0.5f,
          .attack = 0.003f, .decay_power = 0.6f, .volume = 0.22f, .duty = 0.5f,
          .filter_start = 0.5f, .filter_end = 0.5f, .steps = 4, .step_ratio = 1.26f } } },
    /* UI: a short, soft blip for moving and a two-note rise for confirming. */
    [SFX_MENU_MOVE] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 880, .freq_end = 880, .duration = 0.045f,
          .attack = 0.002f, .decay_power = 1.0f, .volume = 0.12f, .duty = 0.25f,
          .filter_start = 0.4f, .filter_end = 0.4f } } },
    [SFX_MENU_SELECT] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.14f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.16f, .duty = 0.5f,
          .filter_start = 0.45f, .filter_end = 0.45f, .steps = 2, .step_ratio = 1.5f } } },
    /* Achievement: a bright rising arpeggio (4 notes, each a major third up
     * = x1.26) over a softer triangle an octave below, held a little. */
    [SFX_ACHIEVEMENT] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 784, .freq_end = 784, .duration = 0.72f,
          .attack = 0.003f, .decay_power = 0.5f, .volume = 0.17f, .duty = 0.25f,
          .filter_start = 0.5f, .filter_end = 0.35f, .steps = 4, .step_ratio = 1.26f },
        { .wave = WAVE_TRIANGLE, .freq_start = 392, .freq_end = 392, .duration = 0.72f,
          .attack = 0.003f, .decay_power = 0.7f, .volume = 0.22f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 4, .step_ratio = 1.26f } } },
    /* Ground blast: a deep thump (falling sine) under a rumble of noise
     * whose filter closes as it fades, so it sounds heavy and far-reaching. */
    [SFX_BLAST] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SINE, .freq_start = 140, .freq_end = 40, .duration = 0.5f,
          .attack = 0.002f, .decay_power = 1.2f, .volume = 0.5f,
          .filter_start = 1.0f, .filter_end = 1.0f },
        { .wave = WAVE_NOISE, .freq_start = 1500, .freq_end = 200, .duration = 0.45f,
          .attack = 0.002f, .decay_power = 1.4f, .volume = 0.3f,
          .filter_start = 0.6f, .filter_end = 0.15f } } },
    /* Boss alarm: four falling notes (steps = 4, each x0.75 of the last) of
     * a square wave over a triangle an octave down: a warning klaxon. */
    [SFX_BOSS_ALARM] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.9f,
          .attack = 0.005f, .decay_power = 0.4f, .volume = 0.16f, .duty = 0.5f,
          .filter_start = 0.4f, .filter_end = 0.35f, .steps = 4, .step_ratio = 0.75f },
        { .wave = WAVE_TRIANGLE, .freq_start = 330, .freq_end = 330, .duration = 0.9f,
          .attack = 0.005f, .decay_power = 0.5f, .volume = 0.2f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 4, .step_ratio = 0.75f } } },
    /* M9 power-ups. A drop is a quiet "ting-ting" (a fifth up), so the
     * player notices a capsule without it being a big moment. */
    [SFX_PICKUP_DROP] = { .layer_count = 1, .layers = {
        { .wave = WAVE_TRIANGLE, .freq_start = 1175, .freq_end = 1175, .duration = 0.22f,
          .attack = 0.002f, .decay_power = 1.2f, .volume = 0.22f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 2, .step_ratio = 1.5f } } },
    /* Caught: six quick notes climbing a whole tone each (x1.122), with a
     * square on top and a triangle an octave down for body. */
    [SFX_POWERUP] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 523, .freq_end = 523, .duration = 0.36f,
          .attack = 0.002f, .decay_power = 0.6f, .volume = 0.16f, .duty = 0.25f,
          .filter_start = 0.55f, .filter_end = 0.45f, .steps = 6, .step_ratio = 1.122f },
        { .wave = WAVE_TRIANGLE, .freq_start = 262, .freq_end = 262, .duration = 0.36f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.2f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 6, .step_ratio = 1.122f } } },
    /* Ran out: two notes going DOWN (step ratio below 1), soft and short. */
    [SFX_POWER_DOWN] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.3f,
          .attack = 0.003f, .decay_power = 0.9f, .volume = 0.15f, .duty = 0.5f,
          .filter_start = 0.4f, .filter_end = 0.3f, .steps = 2, .step_ratio = 0.667f } } },
    /* M9 stage 2: specials. */
    [SFX_SPECIAL_USE] = { .layer_count = 2, .layers = {
        { .wave = WAVE_NOISE, .freq_start = 800, .freq_end = 6000, .duration = 0.35f,
          .attack = 0.05f, .decay_power = 1.2f, .volume = 0.18f,
          .filter_start = 0.2f, .filter_end = 0.7f },
        { .wave = WAVE_TRIANGLE, .freq_start = 660, .freq_end = 660, .duration = 0.4f,
          .attack = 0.002f, .decay_power = 0.7f, .volume = 0.22f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 3, .step_ratio = 1.335f } } },
    [SFX_SMART_BOMB] = { .layer_count = 2, .layers = {
        { .wave = WAVE_NOISE, .freq_start = 2500, .freq_end = 40, .duration = 1.8f,
          .attack = 0.002f, .decay_power = 1.1f, .volume = 0.7f,
          .filter_start = 0.9f, .filter_end = 0.04f },
        { .wave = WAVE_SINE, .freq_start = 120, .freq_end = 25, .duration = 1.4f,
          .attack = 0.002f, .decay_power = 0.9f, .volume = 0.7f,
          .filter_start = 1.0f, .filter_end = 1.0f } } },
    [SFX_SHIELD_BREAK] = { .layer_count = 2, .layers = {
        { .wave = WAVE_NOISE, .freq_start = 9000, .freq_end = 2500, .duration = 0.3f,
          .attack = 0.001f, .decay_power = 1.6f, .volume = 0.3f,
          .filter_start = 0.9f, .filter_end = 0.5f },
        { .wave = WAVE_TRIANGLE, .freq_start = 1800, .freq_end = 600, .duration = 0.25f,
          .attack = 0.001f, .decay_power = 1.4f, .volume = 0.25f,
          .filter_start = 1.0f, .filter_end = 1.0f } } },
    [SFX_COMBO_UP] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 988, .freq_end = 988, .duration = 0.12f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.13f, .duty = 0.25f,
          .filter_start = 0.5f, .filter_end = 0.5f, .steps = 2, .step_ratio = 1.335f } } },
    /* Extra life: eight notes up a major arpeggio-ish ladder, held at the end. */
    [SFX_EXTRA_LIFE] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 523, .freq_end = 523, .duration = 0.9f,
          .attack = 0.003f, .decay_power = 0.4f, .volume = 0.17f, .duty = 0.5f,
          .filter_start = 0.5f, .filter_end = 0.4f, .steps = 8, .step_ratio = 1.19f },
        { .wave = WAVE_TRIANGLE, .freq_start = 262, .freq_end = 262, .duration = 0.9f,
          .attack = 0.003f, .decay_power = 0.5f, .volume = 0.22f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 4, .step_ratio = 1.26f } } },
    [SFX_MEDAL] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SINE, .freq_start = 2093, .freq_end = 2093, .duration = 0.18f,
          .attack = 0.001f, .decay_power = 1.4f, .volume = 0.25f,
          .filter_start = 1.0f, .filter_end = 1.0f, .steps = 2, .step_ratio = 1.5f },
        { .wave = WAVE_NOISE, .freq_start = 9000, .freq_end = 6000, .duration = 0.05f,
          .attack = 0.001f, .decay_power = 2.0f, .volume = 0.05f,
          .filter_start = 0.8f, .filter_end = 0.6f } } },
    [SFX_DENIED] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 140, .freq_end = 130, .duration = 0.12f,
          .attack = 0.003f, .decay_power = 0.8f, .volume = 0.14f, .duty = 0.5f,
          .filter_start = 0.3f, .filter_end = 0.3f } } },
    /* ---- The shot and the pop ------------------------------------------------ */
    /* The shot: a triangle dropping fast (soft and glassy) with a quiet
     * square under it for a little bite. Heard constantly, so kept short. */
    [SFX_SHOT] = { .layer_count = 2, .layers = {
        { .wave = WAVE_TRIANGLE, .freq_start = 2100, .freq_end = 700, .duration = 0.09f,
          .attack = 0.001f, .decay_power = 1.6f, .volume = 0.30f,
          .filter_start = 1.0f, .filter_end = 0.6f },
        { .wave = WAVE_SQUARE, .freq_start = 1050, .freq_end = 350, .duration = 0.06f,
          .attack = 0.001f, .decay_power = 2.0f, .volume = 0.08f, .duty = 0.25f,
          .filter_start = 0.5f, .filter_end = 0.3f } } },
    /* A bead popping: a sine chirping UP an octave, plus a tick of noise. */
    [SFX_POP] = { .layer_count = 2, .layers = {
        { .wave = WAVE_SINE, .freq_start = 740, .freq_end = 1480, .duration = 0.11f,
          .attack = 0.001f, .decay_power = 1.4f, .volume = 0.34f,
          .filter_start = 1.0f, .filter_end = 1.0f },
        { .wave = WAVE_NOISE, .freq_start = 6000, .freq_end = 2500, .duration = 0.05f,
          .attack = 0.001f, .decay_power = 2.0f, .volume = 0.12f,
          .filter_start = 0.7f, .filter_end = 0.4f } } },
    /* The screens' back and pause sounds (0.58). On purpose: back and the
     * pause opening are MENU_SELECT's two-note rise, as the screens played
     * before they had sounds of their own; the pause closing is the same
     * rise, quieter and duller. A game's sound set gives each its own. */
    [SFX_MENU_BACK] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.14f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.16f, .duty = 0.5f,
          .filter_start = 0.45f, .filter_end = 0.45f, .steps = 2, .step_ratio = 1.5f } } },
    [SFX_PAUSE_OPEN] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.14f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.16f, .duty = 0.5f,
          .filter_start = 0.45f, .filter_end = 0.45f, .steps = 2, .step_ratio = 1.5f } } },
    [SFX_PAUSE_CLOSE] = { .layer_count = 1, .layers = {
        { .wave = WAVE_SQUARE, .freq_start = 660, .freq_end = 660, .duration = 0.14f,
          .attack = 0.002f, .decay_power = 0.8f, .volume = 0.09f, .duty = 0.5f,
          .filter_start = 0.3f, .filter_end = 0.3f, .steps = 2, .step_ratio = 1.5f } } },
    /* The game's own designs (game/sfx.def). '__VA_ARGS__' is everything
     * after the name: the whole initialiser, commas and all. */
/* NOLINTNEXTLINE(bugprone-macro-parentheses): the design is a whole initialiser, which can't be bracketed */
#define GAME_SFX(id, name, ...) [SFX_##id] = __VA_ARGS__,
#define GAME_SFX_IMPORTANT(id)
#define GAME_SFX_REDESIGN(id, ...)
#include "game/sfx.def"
#undef GAME_SFX
#undef GAME_SFX_IMPORTANT
#undef GAME_SFX_REDESIGN
};

/* The engine sounds a game designs again (GAME_SFX_REDESIGN lines of its
 * game/sfx.def): which sound, and the design that replaces the one above.
 * A table of its own, not a second "[SFX_X] = ..." in SFX_DEFS: C lets a
 * later initialiser of the same element win, and compilers warn about it
 * (a doubled line is nearly always a mistake). The last entry belongs to
 * no sound: it ends the table, and gives it a size when the game has no
 * such line (an array of no elements is not C). */
typedef struct SfxRedesign {
    SfxId  id;
    SfxDef def;
} SfxRedesign;

static const SfxRedesign SFX_REDESIGNS[] = {
#define GAME_SFX(id, name, ...)
#define GAME_SFX_IMPORTANT(id)
/* NOLINTNEXTLINE(bugprone-macro-parentheses): the design is a whole initialiser, which can't be bracketed */
#define GAME_SFX_REDESIGN(id, ...) { SFX_##id, __VA_ARGS__ },
#include "game/sfx.def"
#undef GAME_SFX
#undef GAME_SFX_IMPORTANT
#undef GAME_SFX_REDESIGN
    { SFX_COUNT, { .layer_count = 0 } },
};

/* Only an engine sound can be designed again: a line naming one of the
 * game's own stops the build here (its GAME_SFX line is the place). */
#define GAME_SFX(id, name, ...)
#define GAME_SFX_IMPORTANT(id)
#define GAME_SFX_REDESIGN(id, ...) _Static_assert((int)SFX_##id < SFX_ENGINE_COUNT, "GAME_SFX_REDESIGN(" #id "): not one of the engine's sounds");
#include "game/sfx.def"
#undef GAME_SFX
#undef GAME_SFX_IMPORTANT
#undef GAME_SFX_REDESIGN

/* A tiny "xorshift" random number generator for the noise waveform. A fixed
 * starting value means every run generates exactly the same sounds. */
static Uint32 noise_next(Uint32 *state)
{
    Uint32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/* A design comes from a game's sfx.def as well as from the table above, so
 * its numbers are not trusted to make sense: the helpers below bring them
 * inside what the code can work with. A sound design in range is untouched
 * by them, sample for sample. */

/* The longest delay or duration a layer may have, seconds. More than any
 * sound effect needs; it keeps seconds x sample rate inside an int and the
 * buffer a sane size. */
#define SFX_MAX_SECONDS 60.0f

/* 'seconds' brought into 0 .. SFX_MAX_SECONDS. Written so that a NaN (which
 * fails every comparison) gives 0. */
static float sane_seconds(float seconds)
{
    if (!(seconds > 0.0f)) return 0.0f;
    return SDL_min(seconds, SFX_MAX_SECONDS);
}

/* How many of def->layers are used: layer_count, but never more than the
 * array holds. SDL_arraysize(def->layers) is the ARRAY's element count
 * (sizeof the array / sizeof one element): it works because 'layers' is an
 * array inside the struct, not a pointer. */
static int layers_used(const SfxDef *def)
{
    return SDL_clamp(def->layer_count, 0, (int)SDL_arraysize(def->layers));
}

/* Where layer 'L' starts and how long it sounds, in samples at 'sample_rate'.
 * Both are rounded down on their own, and the sound's length is worked out
 * from the same two numbers (sfx_length), so the last layer always fits.
 * Never negative: a negative start would write BEFORE the buffer. */
static int layer_start(const Layer *L, int sample_rate)  { return (int)(sane_seconds(L->delay) * (float)sample_rate); }
static int layer_samples(const Layer *L, int sample_rate) { return (int)(sane_seconds(L->duration) * (float)sample_rate); }

/* The layer's pitch in Hz at 't' (0..1 through the layer): stepped into
 * notes, or an exponential slide from freq_start to freq_end. A slide
 * needs both ends above 0 (the ratio end / start: a start of 0 would divide
 * by zero, a negative ratio has no power): without that the layer holds
 * one pitch, freq_start if it is above 0, else freq_end. Never negative,
 * never NaN or infinite (either would make every later sample NaN). */
static float layer_freq(const Layer *L, float t)
{
    float freq;
    if (L->steps > 1) {
        const int step = (int)(t * (float)L->steps);
        freq = L->freq_start * SDL_powf(L->step_ratio, (float)step);
    } else if (L->freq_start > 0.0f && L->freq_end > 0.0f) {
        freq = L->freq_start * SDL_powf(L->freq_end / L->freq_start, t);
    } else {
        freq = L->freq_start > 0.0f ? L->freq_start : L->freq_end;
    }
    /* '!(freq >= 0)' is true for a negative number AND for NaN. */
    if (!(freq >= 0.0f) || SDL_isinff(freq)) freq = 0.0f;
    return freq;
}

/* The volume envelope at 't' (0..1 through the layer) and 'tsec' (seconds
 * into it): a quick fade-in, then the decay curve. With 'restrike', each
 * note of the steps has an envelope of its own: 't' and 'tsec' are read
 * from the start of the note the layer is on. */
static float layer_envelope(const Layer *L, float t, float tsec)
{
    if (L->restrike && L->steps > 1) {
        const float note = t * (float)L->steps;      /* 2.4 = 40% into the third note */
        t    = note - SDL_floorf(note);
        tsec = t * L->duration / (float)L->steps;
    }
    float env = SDL_powf(1.0f - t, L->decay_power);
    if (L->attack > 0.0f && tsec < L->attack) {
        env *= tsec / L->attack;
    }
    return env;
}

/* Renders one layer and ADDS it into 'out' (which holds 'count' samples),
 * from its start (its delay) on. What does not fit in 'count' is left out;
 * the samples that do fit are the same whatever 'count' is. */
static void render_layer(const Layer *L, int sample_rate, float *out, int count)
{
    Uint32 rng   = 0x9E3779B9u;
    float  phase = 0.0f;        /* position in the current cycle, 0..1 */
    float  noise = 0.0f;        /* current held noise value */
    float  lp    = 0.0f;        /* low-pass filter memory (its last output) */
    const int start = layer_start(L, sample_rate);
    const int n     = layer_samples(L, sample_rate);
    if (start >= count) return;
    out   += start;             /* pointer arithmetic: 'out' now points at the layer's first sample */
    count -= start;
    const int end = SDL_min(n, count);

    for (int i = 0; i < end; i++) {
        float t = (float)i / (float)n;   /* 0..1 through the layer */

        /* Pitch: exponential slide, or stepped into notes. */
        const float freq = layer_freq(L, t);

        /* Advance the oscillator. 'phase' counts cycles; we only keep the
         * fractional part, so it always stays within 0..1. */
        float prev_phase = phase;
        phase += freq / (float)sample_rate;
        phase -= SDL_floorf(phase);

        float s = 0.0f;
        switch (L->wave) {
        case WAVE_SQUARE:   s = (phase < L->duty) ? 1.0f : -1.0f;           break;
        case WAVE_SAW:      s = 2.0f * phase - 1.0f;                        break;
        case WAVE_TRIANGLE: s = 1.0f - 4.0f * SDL_fabsf(phase - 0.5f);      break;
        case WAVE_SINE:     s = SDL_sinf(phase * 2.0f * SDL_PI_F);          break;
        case WAVE_NOISE:
            /* Pick a new random value once per cycle ("sample and hold"):
             * higher frequency = hissier, lower = rumblier. */
            if (phase < prev_phase) {
                noise = (float)(noise_next(&rng) & 0xFFFF) / 32767.5f - 1.0f;
            }
            s = noise;
            break;
        }

        /* One-pole low-pass filter: move only part of the way towards the
         * new sample each step, which smooths out the harsh high tones. */
        float k = L->filter_start + (L->filter_end - L->filter_start) * t;
        lp += k * (s - lp);

        out[i] += lp * layer_envelope(L, t, (float)i / (float)sample_rate) * L->volume;
    }
}

int sfx_design_length(const SfxDef *def, int sample_rate)
{
    /* The sound lasts until its last layer ends. */
    int count = 0;
    for (int l = 0; l < layers_used(def); l++) {
        const Layer *L = &def->layers[l];
        count = SDL_max(count, layer_start(L, sample_rate) + layer_samples(L, sample_rate));
    }
    return count;
}

int sfx_design_render(const SfxDef *def, int sample_rate, float *out, int capacity)
{
    const int count = SDL_min(sfx_design_length(def, sample_rate), capacity);
    if (count <= 0) {
        return 0;
    }
    /* Silence first, so the layers can simply be ADDED in. */
    SDL_memset(out, 0, (size_t)count * sizeof *out);
    for (int l = 0; l < layers_used(def); l++) {
        render_layer(&def->layers[l], sample_rate, out, count);
    }
    /* Make sure layers adding up can never go past full scale. */
    for (int i = 0; i < count; i++) {
        out[i] = SDL_clamp(out[i], -1.0f, 1.0f);
    }
    return count;
}

int sfx_length(SfxId id, int sample_rate)
{
    return sfx_design_length(sfx_design(id), sample_rate);
}

int sfx_render(SfxId id, int sample_rate, float *out, int capacity)
{
    return sfx_design_render(sfx_design(id), sample_rate, out, capacity);
}

bool sfx_generate(SfxId id, int sample_rate, float **out_samples, int *out_count)
{
    const int count = sfx_length(id, sample_rate);
    if (count <= 0) {
        return false;
    }
    /* SDL_malloc allocates room for 'count' floats; sfx_render fills every
     * one. This runs at start-up only, never during gameplay. */
    float *samples = SDL_malloc((size_t)count * sizeof *samples);
    if (samples == NULL) {
        return false;
    }
    sfx_render(id, sample_rate, samples, count);

    *out_samples = samples;   /* hand ownership to the caller */
    *out_count   = count;
    return true;
}

bool sfx_redesigned(SfxId id)
{
    for (size_t i = 0; SFX_REDESIGNS[i].id != SFX_COUNT; i++) {
        if (SFX_REDESIGNS[i].id == id) return true;
    }
    return false;
}

const SfxDef *sfx_design(SfxId id)
{
    if (id < 0 || id >= SFX_COUNT) id = (SfxId)0;
    /* The game's design of an engine sound first (the first line naming it). */
    for (size_t i = 0; SFX_REDESIGNS[i].id != SFX_COUNT; i++) {
        if (SFX_REDESIGNS[i].id == id) return &SFX_REDESIGNS[i].def;
    }
    return &SFX_DEFS[id];
}

const char *sfx_name(SfxId id)
{
    static const char *const NAMES[SFX_COUNT] = {
        [SFX_ENEMY_EXPLODE]  = "enemy_explode",
        [SFX_PLAYER_EXPLODE] = "player_explode",
        [SFX_WAVE_START]     = "wave_start",
        [SFX_WAVE_CLEAR]     = "wave_clear",
        [SFX_MENU_MOVE]      = "menu_move",
        [SFX_MENU_SELECT]    = "menu_select",
        [SFX_ACHIEVEMENT]    = "achievement",
        [SFX_BLAST]          = "blast",
        [SFX_BOSS_ALARM]     = "boss_alarm",
        [SFX_PICKUP_DROP]    = "pickup_drop",
        [SFX_POWERUP]        = "powerup",
        [SFX_POWER_DOWN]     = "power_down",
        [SFX_SPECIAL_USE]    = "special_use",
        [SFX_SMART_BOMB]     = "smart_bomb",
        [SFX_SHIELD_BREAK]   = "shield_break",
        [SFX_DENIED]         = "denied",
        [SFX_COMBO_UP]       = "combo_up",
        [SFX_EXTRA_LIFE]     = "extra_life",
        [SFX_MEDAL]          = "medal",
        [SFX_SHOT]           = "shot",
        [SFX_POP]            = "pop",
        [SFX_MENU_BACK]      = "menu_back",
        [SFX_PAUSE_OPEN]     = "pause_open",
        [SFX_PAUSE_CLOSE]    = "pause_close",
#define GAME_SFX(id, name, ...) [SFX_##id] = (name),
#define GAME_SFX_IMPORTANT(id)
#define GAME_SFX_REDESIGN(id, ...)
#include "game/sfx.def"
#undef GAME_SFX
#undef GAME_SFX_IMPORTANT
    };
    if (id < 0 || id >= SFX_COUNT) return "unknown";
    return NAMES[id] != NULL ? NAMES[id] : "unknown";
}

bool sfx_important(SfxId id)
{
    /* The game's own important sounds: each GAME_SFX_IMPORTANT line becomes one 'if' here. */
#define GAME_SFX(id, name, ...)
#define GAME_SFX_IMPORTANT(which) if (id == SFX_##which) return true;   /* 'id' is this function's argument; 'which' the list's sound */
#define GAME_SFX_REDESIGN(id, ...)
/* NOLINTNEXTLINE(readability-duplicate-include): on purpose, the same list read a third way */
#include "game/sfx.def"
#undef GAME_SFX
#undef GAME_SFX_IMPORTANT
    switch (id) {
    case SFX_SMART_BOMB: case SFX_PLAYER_EXPLODE: case SFX_EXTRA_LIFE: case SFX_ACHIEVEMENT:
        return true;
    default:
        return false;
    }
}
