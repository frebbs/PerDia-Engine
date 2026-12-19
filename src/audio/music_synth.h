/* =============================================================================
 * audio/music_synth.h: a small LOOP OF NOTES made as it plays, a music
 * track with no file
 *
 * The engine ships no music files. A program (a lab, a test, a viewer that
 * wants a quiet bed under its narration) can still have a track: a
 * MusicSynth is a loop of STEPS, each up to MUSIC_SYNTH_NOTES notes struck
 * together, and music_synth_pull is the callback of a GENERATED track
 * (audio/mixer_music.h: MixerTrack.generate).
 *
 * THE SOUND of a step: each note a soft tone (its pitch, plus its octave at
 * 'bright' of its level), rising in 5 ms and dying away to nothing by the
 * step's end along (1 - t)^2, so a step neither clicks in nor out. The
 * first note of a step is centred, the second leans left, the third right.
 *
 * EXACT AND THE SAME EVERYWHERE. Every sample is worked out from the frame's
 * place in the loop alone (no running phase that drifts), in plain
 * arithmetic (a polynomial sine, pitches from a table of ratios): the loop
 * is sample-for-sample the same each time round, and the same on every
 * machine. The loop lasts exactly steps x step_frames frames.
 *
 * Threads: music_synth_pull runs on the AUDIO thread and only READS the
 * MusicSynth (the deck keeps the place: mixer_music.h), so one MusicSynth
 * may sound on two decks at once. Set it before it is played and leave it
 * while it plays.
 *
 * Ownership: a MusicSynth is a plain value the caller owns; it must outlive
 * the track (keep it static, as a TonePlayer is kept). This file depends on
 * no game: it is in the library 'perdia'.
 *
 * Example (from labs/game/lab_music.c):
 *     static const MusicSynth TRACK_A = {
 *         .steps = 8, .step_frames = MUSIC_SYNTH_EIGHTH(96), .level = 0.14f, .bright = 0.2f,
 *         .note = { { 57, 64 }, { 60 }, { 64 }, { 60 }, { 53, 60 }, { 57 }, { 60 }, { 64 } },
 *     };
 *     return (MixerTrack){ .generate = music_synth_pull, .ctx = (void *)synth, .gain = 1.0f };
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* Sint64 */
#include "audio/audio_out.h"

enum {
    MUSIC_SYNTH_STEPS = 16,   /* the longest loop, in steps */
    MUSIC_SYNTH_NOTES = 3,    /* notes struck together in a step */
};

/* Frames in an eighth note at 'bpm' beats a minute (a whole number of
 * frames for any tempo that divides 1 440 000). */
#define MUSIC_SYNTH_EIGHTH(bpm) (AUDIO_SAMPLE_RATE * 30 / (bpm))

/* One loop. */
typedef struct MusicSynth {
    int         steps;         /* steps in the loop, 1 .. MUSIC_SYNTH_STEPS */
    int         step_frames;   /* frames a step lasts (at least 1) */
    signed char note[MUSIC_SYNTH_STEPS][MUSIC_SYNTH_NOTES];   /* MIDI note numbers (69: A at 440 Hz); 0: none */
    float       level;         /* one note's size, a share of full scale */
    float       bright;        /* its octave's share, 0 .. 1 */
} MusicSynth;

/* Frames in one time round the loop (0 for a loop of no steps). */
int music_synth_loop_frames(const MusicSynth *s);

/* A generated track's callback (MixerMusicFn): ADDS the loop's frames 'at'
 * .. at + frames - 1 (wrapping round the loop) to 'stereo'. 'ctx' is the
 * MusicSynth, only read. */
void music_synth_pull(void *ctx, float *stereo, int frames, Sint64 at);
