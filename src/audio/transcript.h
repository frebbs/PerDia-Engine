/* =============================================================================
 * audio/transcript.h: a narrated clip's words with their times, and where in
 * them a phrase is said
 *
 * A clip the narrator reads (audio/narration_name.h: its name from its text)
 * may have a TRANSCRIPT beside it, written when the clip was baked (the
 * engine's tools/narration_bake.py writes it):
 *
 *     <folder>/<hash>.json
 *     { "seconds": 24.2, "text": "...", "speech": "...", "sentences": [...],
 *       "words": [ { "word": "Look", "start": 0.0, "end": 0.38 }, ... ] }
 *
 * 'words' are the words that were SPOKEN (the speech text: numbers spelt out,
 * "5.2" as "five point two"), each with the second of the clip at which it
 * starts. This module reads that list and finds a phrase in it, which is what
 * lets a program light a thing as the narrator names it (a CUE: wait for the
 * phrase, then act when the voice reaches its first word).
 *
 * Each word also keeps when it ENDS ("end": its start when the file does not
 * say) and whether it ENDS A SENTENCE (its written form ends in . ? or !,
 * a closing mark after it allowed: "ends.)"; "5.2" is no end): where the
 * narrator takes a breath between sentences (audio/voice_pace.h).
 *
 * WORDS ARE COMPARED PLAIN: letters and digits only, in lower case. An
 * apostrophe is dropped ("Kepler's" is "keplers"); every other character
 * ends a word, so "forty-one." is the two words "forty" and "one" (both at
 * the time of the whole), and a phrase may be written with or without its
 * punctuation and capitals. tools/narration_bake.py compares the same way
 * (cue_words there); tests/data/cue_vectors.txt holds both to the same
 * answers.
 *
 * THE READER is small and tolerant, for this one shape: it walks the JSON
 * object, takes "words" and "seconds" and steps over everything else. A file
 * that is missing, cut short, not JSON, or whose words carry no times or
 * times that run backwards gives NO transcript (false): the caller then has
 * no timed cues, which is never an error (words on the screen do not depend
 * on sound).
 *
 * Ownership: a Transcript is plain data of a fixed size (about 10 KB), the
 * caller's; nothing is kept between calls. transcript_load reads the file
 * into one block of SDL's and frees it before it returns.
 *
 * Example:
 *     static Transcript words;                        // 10 KB: not on a small stack
 *     if (transcript_load(&words, "assets/narration/0123456789abcdef.json")) {
 *         int length = 0;
 *         const int at = transcript_find(&words, "the second law", 0, &length);
 *         if (at >= 0 && narration_position(&voice) >= words.start[at]) ...   // the voice has reached it
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* How many words a transcript holds (a tour step speaks at most about 180:
 * 900 characters of speech), and a word's longest plain form with its end. */
enum { TRANSCRIPT_WORDS = 320, TRANSCRIPT_WORD = 20 };

/* The transcript's file beside a clip: "<16 hex digits>.json". */
#define TRANSCRIPT_EXT ".json"

/* A clip's words, their times, and which end a sentence. */
typedef struct Transcript {
    int   count;                                    /* the words */
    float seconds;                                  /* the clip's length (0: the file did not say) */
    char  word[TRANSCRIPT_WORDS][TRANSCRIPT_WORD];  /* each in its plain form (above); a longer one is cut */
    float start[TRANSCRIPT_WORDS];                  /* the second of the clip at which each starts; never falling */
    float end[TRANSCRIPT_WORDS];                    /* ... and ends (never before its start) */
    bool  stop[TRANSCRIPT_WORDS];                   /* it ends a sentence (above) */
} Transcript;

/* Reads the 'size' bytes of a transcript's JSON. False (and '*t' empty) when
 * it is not one: see THE READER above. More words than a Transcript holds is
 * also refused: half a transcript would time the later cues wrongly. */
bool transcript_parse(Transcript *t, const char *json, size_t size);

/* The same from the file 'path' (absolute, or relative to the executable's
 * folder, as the clips are). False when there is no such file. */
bool transcript_load(Transcript *t, const char *path);

/* A transcript made from a TEXT, with no clip: its words in their plain
 * form, word k starting at k times 'pace' seconds and ending as the next
 * starts, its sentences' ends marked as a clip's would be. For a test, and for
 * checking a phrase against a speech text. False when it has more words
 * than fit (the first TRANSCRIPT_WORDS are kept). */
bool transcript_from_text(Transcript *t, const char *text, float pace);

/* Where 'phrase' is said: the index of its first word at the first place, at
 * word 'from' or later, where all its words follow one another; -1 when it
 * is not said there (or has no word in it). '*length' (may be NULL) gets how
 * many words the phrase has. */
int transcript_find(const Transcript *t, const char *phrase, int from, int *length);
