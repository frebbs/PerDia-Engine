/* =============================================================================
 * tests/test_narration_text.c: a narrated clip's name, its timed words and its
 * pauses (audio/narration_name.h, audio/transcript.h, audio/voice_pace.h),
 * with no sound
 *
 * A program finds a narrated clip by a hash of the text on the screen, and the
 * tool that bakes the clips (tools/narration_bake.py) names them by the same
 * hash computed in Python; a cue's phrase is found among a clip's words by
 * both sides too. If either pair ever differed, clips would be baked under
 * names nobody asks for, or cues would light at the wrong word. So both are
 * held to two files of answers in tests/data: narration_hashes.txt and
 * cue_vectors.txt; this test holds the C side, the tool's 'vectors' command
 * (ctest: engine.narration_bake) the Python side.
 *
 *   1. THE NAME: narration_hash against the file (the first three lines are
 *      FNV-1a's published vectors; one line has bytes past ASCII, which a hash
 *      reading 'char' as signed would get wrong); a file name's shape.
 *   2. THE READER: a transcript of the real shape is read (escapes, keys in
 *      any order, brackets and the word "words" inside a sentence); every
 *      cut-short copy of it, and a list of damaged ones, give NO transcript;
 *      so do a missing file, a folder and a file that is not JSON.
 *   3. FINDING A PHRASE: case, punctuation, a hyphen, an apostrophe, a phrase
 *      said twice, one not said; held to cue_vectors.txt.
 *   4. THE PAUSES: one after each sentence but the last, in the silence after
 *      it at VOICE_BREAK_SHARE of the way; held for VOICE_SENTENCE_GAP real
 *      seconds, not counted down while something else holds the voice, not
 *      taken late; the real seconds a clip second is heard at.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "audio/narration_name.h"
#include "audio/transcript.h"
#include "audio/voice_pace.h"

#define HASHES PERDIA_TEST_DATA "/narration_hashes.txt"
#define CUES PERDIA_TEST_DATA "/cue_vectors.txt"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static Transcript g_words;   /* static: 10 KB */

/* ---- 1. The name ------------------------------------------------------------------------------- */

/* Every "<hash> <text>" line of the shared file. */
static void vectors(void)
{
    FILE *f = fopen(HASHES, "rb");
    CHECK(f != NULL, "cannot read %s", HASHES);
    if (f == NULL) return;
    char line[1024];
    int seen = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '#' || line[0] == '\0') continue;
        /* 16 digits, one space, then the text (which may be empty, or hold spaces). */
        CHECK(strlen(line) >= 17 && line[16] == ' ', "%s: a line is not '<16 hex digits> <text>': %s", HASHES, line);
        if (strlen(line) < 17) continue;
        const char *text = line + 17;
        char name[NARRATION_NAME];
        narration_file_name(text, name);
        CHECK(strncmp(name, line, 16) == 0, "hash of '%s': %.16s, the file says %.16s", text, name, line);
        CHECK(strcmp(name + 16, NARRATION_EXT) == 0 && strlen(name) == NARRATION_NAME - 1, "file name '%s' is not 16 digits and .ogg", name);
        seen++;
    }
    fclose(f);
    CHECK(seen >= 4, "only %d strings in %s", seen, HASHES);
    CHECK(narration_hash(NULL) == narration_hash(""), "a NULL text does not hash as an empty one");
    CHECK(narration_hash("a") != narration_hash("b"), "two texts, one hash");
}

/* ---- 2. The reader -------------------------------------------------------------------------------- */

/* The real shape, with what could trip a careless reader: a key that begins
 * like "words" before it, quotes, brackets and the very text "words": [ inside
 * strings, an escaped apostrophe, an entry's keys in another order. */
static const char GOOD[] =
    "{\n \"file\": \"x.ogg\",\n \"seconds\": 2.5,\n"
    " \"text\": \"A \\\"quoted\\\" [bracket] {brace} 5.2\",\n"
    " \"speech\": \"say \\\\ this\",\n \"words_timed_by_ear\": 3,\n"
    " \"sentences\": [ { \"text\": \"Look, \\\"words\\\": [ not these\", \"start\": 0.0, \"end\": 1.0 } ],\n"
    " \"words\": [ { \"word\": \"Look\", \"start\": 0.0, \"end\": 0.38 },\n"
    "            { \"end\": 0.9, \"start\": 0.5, \"word\": \"forty-one.\" },\n"
    "            {\"word\":\"Kepler\\u0027s\",\"start\":1.25e0,\"end\":2} ],\n"
    " \"extra\": null\n}\n";

static bool parses(const char *json)
{
    return transcript_parse(&g_words, json, strlen(json));
}

static void reader(void)
{
    CHECK(parses(GOOD), "a good transcript is refused");
    CHECK(g_words.count == 4 && strcmp(g_words.word[0], "look") == 0 && strcmp(g_words.word[1], "forty") == 0 &&
          strcmp(g_words.word[2], "one") == 0 && strcmp(g_words.word[3], "keplers") == 0,
          "the good transcript's words: %d: %s %s %s %s", g_words.count, g_words.word[0], g_words.word[1], g_words.word[2],
          g_words.word[3]);
    CHECK(g_words.start[0] == 0.0f && g_words.start[1] == 0.5f && g_words.start[2] == 0.5f && g_words.start[3] == 1.25f &&
          g_words.seconds == 2.5f, "the good transcript's times");
    /* Cut short anywhere: never a transcript (and never a read past the end: the copy has no zero after it). */
    const size_t whole = strlen(GOOD);
    for (size_t n = 0; n + 1 < whole; n++) {   /* (the last byte is a newline: without it the transcript is whole) */
        char *cut = SDL_malloc(n > 0 ? n : 1);
        if (cut == NULL) break;
        SDL_memcpy(cut, GOOD, n);
        const bool read = transcript_parse(&g_words, cut, n);
        SDL_free(cut);
        CHECK(!read && g_words.count == 0, "the transcript cut to %d bytes is taken for a whole one", (int)n);
    }
    CHECK(transcript_parse(&g_words, GOOD, whole - 1), "a transcript with no newline at its end is refused");
    static const char *const BAD[] = {
        "", "null", "[]", "{}", "not json at all", "{\"seconds\": 3}",
        "{\"words\":[]}",                                              /* no word in it */
        "{\"words\":{}}", "{\"words\":7}", "{\"words\":\"Look\"}",
        "{\"words\":[{\"word\":\"a\"}]}",                              /* a word with no time */
        "{\"words\":[{\"start\":0}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":\"0\"}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":-1}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":nan}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":1e99}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":2},{\"word\":\"b\",\"start\":1}]}",   /* time runs backwards */
        "{\"words\":[{\"word\":\"a\",\"start\":0},]}",
        "{\"words\":[{\"word\":\"a\",\"start\":0}]} x",                /* something after it */
        "{\"words\":[{\"word\":\"a\",\"start\":0}],\"words\":[{\"word\":\"b\",\"start\":0}]}",
        "{\"words\":[{\"word\":\"a\\qb\",\"start\":0}]}",              /* no such escape */
        "{\"words\":[{\"word\":\"a\\u00zz\",\"start\":0}]}",
        "{\"words\":[{\"word\":\"a\nb\",\"start\":0}]}",               /* a raw line end inside a string */
        "{\"words\":[{\"word\":\"...\",\"start\":0}]}",                /* punctuation only: no word */
        "{\"seconds\":-3,\"words\":[{\"word\":\"a\",\"start\":0}]}",
        "{\"words\":[{\"word\":\"a\",\"start\":0}],\"text\":\"never closed}",
        "{\"words\":[{\"word\":\"a\",\"start\":0}],\"more\":[1,2,{\"x\":[}",
    };
    for (size_t i = 0; i < SDL_arraysize(BAD); i++) CHECK(!parses(BAD[i]) && g_words.count == 0, "taken for a transcript: %s", BAD[i]);
    CHECK(parses("{\"words\":[{\"word\":\"a\",\"start\":0}]}") && g_words.count == 1 && g_words.seconds == 0.0f, "the smallest transcript is refused");
    CHECK(parses(" {\"more\":[1,[2,{\"x\":\"]\"}]],\"words\":[{\"word\":\"a\",\"start\":0,\"end\":null,\"p\":{\"q\":[]}}]}\n\n"),
          "values to step over spoil a transcript");
    const char nul[] = "{\"words\":[{\"word\":\"a\",\"start\":0}]}\0{";
    CHECK(!transcript_parse(&g_words, nul, sizeof nul - 1), "a zero byte and more after the transcript goes unnoticed");
    CHECK(!transcript_parse(&g_words, NULL, 0), "no text at all is a transcript");
    /* As many words as a Transcript holds, and one more. */
    static char many[TRANSCRIPT_WORDS * 32 + 64];
    for (int extra = 0; extra <= 1; extra++) {
        size_t n = (size_t)snprintf(many, sizeof many, "{\"words\":[");
        for (int k = 0; k < TRANSCRIPT_WORDS + extra; k++) {
            n += (size_t)snprintf(many + n, sizeof many - n, "%s{\"word\":\"w%d\",\"start\":%d}", k > 0 ? "," : "", k, k);
        }
        snprintf(many + n, sizeof many - n, "]}");
        CHECK(parses(many) == (extra == 0), "%d words: %s", TRANSCRIPT_WORDS + extra, extra == 0 ? "refused" : "taken, though they do not fit");
    }
    /* Files. */
    CHECK(!transcript_load(&g_words, PERDIA_TEST_DATA "/0000000000000000.json") && g_words.count == 0, "a missing file is read");
    CHECK(!transcript_load(&g_words, PERDIA_TEST_DATA), "a folder is read as a transcript");
    CHECK(!transcript_load(&g_words, CUES), "a text file that is no JSON is read as a transcript");
    CHECK(!transcript_load(&g_words, NULL) && !transcript_load(&g_words, ""), "no path is read");
}

/* ---- 3. Finding a phrase ------------------------------------------------------------------------- */

static void finding(void)
{
    FILE *f = fopen(CUES, "rb");
    CHECK(f != NULL, "cannot read %s", CUES);
    if (f == NULL) return;
    char line[512];
    int seen = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '#' || line[0] == '\0') continue;
        int want = 0, from = 0;
        char *phrase = strstr(line, " | "), *text = phrase != NULL ? strstr(phrase + 3, " | ") : NULL;
        CHECK(text != NULL && sscanf(line, "%d %d", &want, &from) == 2, "%s: not '<index> <from> | <phrase> | <text>': %s", CUES, line);
        if (text == NULL) continue;
        *text = '\0';
        phrase += 3;
        text += 3;
        CHECK(transcript_from_text(&g_words, text, 0.5f), "'%s' does not fit a transcript", text);
        const int got = transcript_find(&g_words, phrase, from, NULL);
        CHECK(got == want, "'%s' from word %d of '%s': found at %d, the file says %d", phrase, from, text, got, want);
        seen++;
    }
    fclose(f);
    CHECK(seen >= 12, "only %d lines in %s", seen, CUES);
    /* What the file does not say: the phrase's length, a text's made-up times, the limits. */
    CHECK(transcript_from_text(&g_words, "So P squared is P times P.", 0.5f) && g_words.count == 7 && g_words.start[2] == 1.0f &&
          g_words.seconds == 3.5f, "a text's words and their made-up times");
    int length = -1;
    CHECK(transcript_find(&g_words, "P  squared,", 0, &length) == 1 && length == 2, "a phrase's length in words");
    CHECK(transcript_find(&g_words, NULL, 0, &length) == -1 && length == 0 && transcript_find(&g_words, "", 0, NULL) == -1, "no phrase is found somewhere");
    CHECK(transcript_find(&g_words, "so", -5, NULL) == 0 && transcript_find(&g_words, "so", 99, NULL) == -1, "a search from outside the words");
    CHECK(transcript_from_text(&g_words, "a b c d e f g h i j k l m n o p q", 1.0f), "17 words do not fit");
    CHECK(transcript_find(&g_words, "a b c d e f g h i j k l m n o p", 0, NULL) == 0, "a phrase of 16 words is not found");
    CHECK(transcript_find(&g_words, "a b c d e f g h i j k l m n o p q", 0, NULL) == -1, "a phrase of 17 words is taken (16 is the most)");
    CHECK(transcript_from_text(&g_words, NULL, 1.0f) && g_words.count == 0, "no text has words");
}

/* ---- 4. The pauses ------------------------------------------------------------------------------ */

static bool near(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

static void pauses(void)
{
    /* Three sentences, a second of silence after the first and half a second after the second. */
    static const char CLIP[] = "{\"seconds\": 6, \"words\": ["
                               "{\"word\": \"One\", \"start\": 0.0, \"end\": 0.5}, {\"word\": \"two.\", \"start\": 0.5, \"end\": 1.0},"
                               "{\"word\": \"Three\", \"start\": 2.0, \"end\": 2.5}, {\"word\": \"5.2?\", \"start\": 2.5, \"end\": 3.0},"
                               "{\"word\": \"Six!\", \"start\": 3.5, \"end\": 4.0} ]}";
    CHECK(transcript_parse(&g_words, CLIP, strlen(CLIP)) && g_words.count == 6, "the clip's words: %d", g_words.count);
    CHECK(!g_words.stop[0] && g_words.stop[1] && !g_words.stop[2] && !g_words.stop[3] && g_words.stop[4] && g_words.stop[5],
          "the sentences' ends are not two., 2?, six! (\"5.2?\" is the words 5 and 2)");
    VoicePace p;
    voice_pace_plan(&p, &g_words);
    CHECK(p.count == 2, "%d pauses, not 2 (none after the last word)", p.count);
    CHECK(near(p.at[0], 1.0f + VOICE_BREAK_SHARE * 1.0f) && near(p.at[1], 3.0f + VOICE_BREAK_SHARE * 0.5f), "the pauses at %.3f, %.3f",
          (double)p.at[0], (double)p.at[1]);
    CHECK(near(voice_pace_left(&p), 2.0f * VOICE_SENTENCE_GAP), "%.3f s of pause to come, not two gaps", (double)voice_pace_left(&p));
    CHECK(near(voice_pace_told(&p, 1.0f), 1.0f) && near(voice_pace_told(&p, 2.5f), 2.5f + VOICE_SENTENCE_GAP) &&
          near(voice_pace_told(&p, 5.0f), 5.0f + 2.0f * VOICE_SENTENCE_GAP), "the real seconds a clip second is heard at");
    /* The voice reaches the first pause: held for the gap, in real seconds, not while something else holds it. */
    const float dt = 0.05f;
    CHECK(!voice_pace_tick(&p, true, 1.0f, dt, false), "a pause before its place");
    CHECK(voice_pace_tick(&p, true, p.at[0] + 0.01f, dt, false), "no pause at its place");
    int held = 1;
    for (int k = 0; k < 40; k++) (void)voice_pace_tick(&p, true, p.at[0] + 0.01f, dt, true);   /* two seconds held: not counted */
    CHECK(voice_pace_tick(&p, true, p.at[0] + 0.01f, dt, true), "a pause ran out while something else held the voice");
    while (voice_pace_tick(&p, true, p.at[0] + 0.01f, dt, false) && held < 100) held++;
    CHECK(fabsf((float)held * dt - VOICE_SENTENCE_GAP) <= dt + 1e-4f, "the pause held %.3f s, not %.3f", (double)((float)held * dt),
          (double)VOICE_SENTENCE_GAP);
    CHECK(near(voice_pace_left(&p), VOICE_SENTENCE_GAP), "after the first pause %.3f s left", (double)voice_pace_left(&p));
    /* The second passed while nobody watched: not taken late, in the middle of the next words. */
    CHECK(!voice_pace_tick(&p, true, p.at[1] + VOICE_BREAK_LATE + 0.1f, dt, false), "a pause taken late");
    CHECK(near(voice_pace_left(&p), 0.0f), "a pause passed by is still to come");
    /* Not playing: nothing; no transcript: no pauses. */
    voice_pace_plan(&p, &g_words);
    CHECK(voice_pace_tick(&p, true, p.at[0], dt, false) && !voice_pace_tick(&p, false, p.at[0], dt, false) && p.rest == 0.0f,
          "a pause outlives its clip");
    voice_pace_plan(&p, NULL);
    CHECK(p.count == 0 && !voice_pace_tick(&p, true, 100.0f, dt, false) && near(voice_pace_told(&p, 3.0f), 3.0f), "a clip with no transcript pauses");
}

int main(void)
{
    vectors();
    reader();
    finding();
    pauses();
    if (g_failed == 0) printf("narration_text: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
