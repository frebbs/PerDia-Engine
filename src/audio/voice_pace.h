/* =============================================================================
 * audio/voice_pace.h: the narrator's breaths, a short silence after each
 * sentence
 *
 * Clips made by a speech model are spoken briskly: one sentence follows the
 * last with about 0.6 s between them (the median over a few hundred clips),
 * which is heard as rushed. Rather than bake every clip again, the program
 * HOLDS THE VOICE for VOICE_SENTENCE_GAP real seconds at the end of each
 * sentence, then lets it go on from the same sample (audio/narration.h's
 * pause: a short fade each way, the clip's place kept). Decided 2026-12-09.
 *
 * WHERE: the clip's timed transcript (audio/transcript.h) says where each
 * word ends and which words end a sentence. A pause is taken inside the
 * clip's own silence between such a word and the next:
 *     at = end + VOICE_BREAK_SHARE x (next word's start - end)
 * past the middle, because a speech recogniser's word ENDS come early
 * (measured: the voice runs on 0.06 to 0.19 s past them) while its STARTS
 * are on time; so the word is not clipped, nor the next one begun. No
 * pause after the last word: the clip simply ends. A clip with no
 * transcript has no pauses.
 *
 * TIMES: whatever a program times by a clip (cues, subtitle pages) is best
 * timed in the CLIP'S seconds and read from the voice's place in the clip,
 * which stands still while the voice is held. So the pauses shift them all
 * by exactly the silence inserted, with nothing to recompute: a cue still
 * lights on its word. In REAL seconds, a clip second 'at' is heard
 * voice_pace_told(at) seconds after the clip began (pauses before it added);
 * what is still to come of the pauses is voice_pace_left.
 *
 * The plan is the pure part (testable with no sound); the program's tick
 * asks voice_pace_tick each frame whether to hold the voice, and holds it.
 *
 * Ownership: plain data of a fixed size, the caller's.
 *
 * Example:
 *     voice_pace_plan(&pace, &words);                 // when the clip starts (NULL: no transcript, no pauses)
 *     const bool hold = voice_pace_tick(&pace, narration_playing(&voice), narration_position(&voice), dt, paused);
 *     narration_pause(&voice, hold || paused);       // each frame
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "audio/transcript.h"

/* The silence added after each sentence, real seconds. TUNED for the ear (a
 * reader's breath between sentences); no measured number. One constant. */
#define VOICE_SENTENCE_GAP 0.5f
/* Where in the silence after a sentence the pause is taken: this share of
 * the way from its last word's end to the next word's start. TUNED (above). */
#define VOICE_BREAK_SHARE 0.6f
/* A pause the voice ran past by more than this (it was not watched: the
 * program was elsewhere) is not taken late, in the middle of the next words. */
#define VOICE_BREAK_LATE 0.25f

/* The most pauses a clip can have: a transcript's words (one in five is
 * plenty: a sentence of fewer than five words is rare; more are dropped). */
enum { VOICE_BREAKS = TRANSCRIPT_WORDS / 5 };

/* A clip's pauses, and how far through them the voice is. */
typedef struct VoicePace {
    int   count;               /* the pauses planned in the clip */
    float at[VOICE_BREAKS];    /* the clip second at which each is taken, rising */
    int   next;                /* the first not taken yet (or passed) */
    float rest;                /* real seconds left of the pause being taken (0: none) */
} VoicePace;

/* Plans the pauses of the clip whose transcript is 't' (NULL: none), from
 * its start. */
void voice_pace_plan(VoicePace *p, const Transcript *t);

/* One frame: the clip is 'playing' (a clip there, even held) and the voice
 * is 'at' seconds into it; 'dt' real seconds since the last frame; 'held':
 * something else holds the voice (the person's PAUSE, a menu), so a pause
 * being taken does not count down. True: hold the voice now for a
 * sentence's pause. Not playing: no pause, nothing counted. */
bool voice_pace_tick(VoicePace *p, bool playing, float at, float dt, bool held);

/* The real seconds of pause still to come: the one being taken, and every
 * one not reached yet. */
float voice_pace_left(const VoicePace *p);

/* The real seconds from the clip's start at which its second 'at' is heard
 * (VOICE_SENTENCE_GAP for each pause planned before it). */
float voice_pace_told(const VoicePace *p, float at);
