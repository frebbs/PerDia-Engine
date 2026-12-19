/* =============================================================================
 * game/lab_narration.c: the NARRATION lab: a text, its timed words, a cue and
 * the narrator's breaths
 *
 * What it shows: the three small parts a program that reads its words aloud
 * agrees on, with no sound at all:
 *   audio/transcript.h  the words of a clip with the second each is said. A
 *     real clip has its transcript written when it is baked; here the text
 *     gives one (transcript_from_text, a word every 0.3 s), which also marks
 *     the words that END A SENTENCE. transcript_find says where a CUE phrase
 *     is said: the amber words are the cue, and the lab counts the moment the
 *     voice reaches its first word (a program would light a thing then);
 *   audio/voice_pace.h  after each sentence the voice is HELD for half a
 *     second (BREATH on the screen), then goes on from the same word. The
 *     clip's clock stands still while it is held, so the cue and every
 *     other time still fall on their words;
 *   audio/narration_name.h  the clip that reads this text is named by a hash
 *     of its exact words: the file name at the bottom.
 * The word being said is lit; the ones said are bright and the ones to come
 * dim. FIRE plays the clip again. The bot presses it once, when the first
 * play is over.
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns, nothing
 * from outside the LabTick in start or update. The Transcript (about 11 KB)
 * and the VoicePace are plain data, so they live in the state; the draw only
 * reads them.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "audio/narration_name.h"
#include "audio/transcript.h"
#include "audio/voice_pace.h"
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"

typedef struct LabNarration {
    Transcript words;     /* the text's timed words */
    VoicePace  pace;      /* the breaths planned in them */
    float      at;        /* the clip's clock: the second of the clip the voice is at (stands still in a breath) */
    bool       playing;   /* the clip is being "said" */
    bool       holding;   /* in a breath now */
    int        cue_at;    /* the cue phrase's first word (-1: not found) */
    int        cue_len;   /* ... and how many words it has */
    bool       cue_fired; /* the voice reached the cue's first word in this play */
    int        plays;     /* plays begun */
    int        breaths;   /* breaths begun (all plays) */
    int        cues;      /* times the voice reached the cue (all plays) */
} LabNarration;

/* Starts the lab: the clip's words timed, its breaths planned, playing from its start. */
static void lab_narration_start(LabNarration *s, Uint64 seed);

/* One tick: the clock runs (and stands still in a breath), the cue is noticed; FIRE plays again. */
static void lab_narration_update(LabNarration *s, const LabTick *t);

/* The words, the one said lit, the cue, the breath and the clip's file name. */
static void lab_narration_draw(const LabNarration *s, Renderer *r, float alpha, float time);

/* Presses FIRE once, eight seconds in: the first play is over by then. */
static void lab_narration_bot(const LabNarration *s, Input *in, Uint64 tick);

/* The text read aloud (its exact bytes name the clip), the phrase to cue on, and the lab's numbers. */
static const char *const TEXT = "The ball falls because the Earth pulls it. The pull is the same on every ball. Heavy or light, they land together.";
static const char *const CUE  = "the earth pulls";
static const float PACE       = 0.3f;      /* seconds a word (transcript_from_text) */
static const float WORD_SIZE  = 44.0f;
static const float LEFT       = 200.0f;
static const float RIGHT      = 1720.0f;
static const float TOP        = 320.0f;
static const float LINE_STEP  = 90.0f;
static const float SPACE      = 18.0f;     /* between words, screen units */
static const char *const FOLDER = "assets/narration/";

/* Colours: art direction, so they stay in code. */
static const Color SAID   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color NOW    = { 1.0f, 1.0f, 1.0f, 1.0f };
static const Color LATER  = { 0.25f, 0.32f, 0.42f, 1.0f };
static const Color CUE_COLOUR = { 1.0f, 0.75f, 0.2f, 1.0f };
static const Color BREATH = { 1.0f, 0.5f, 0.3f, 1.0f };
static const Color DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The rules ---------------------------------------------------------------------- */

/* Begins a play: the clock at 0, the breaths planned again, the cue not yet reached. */
static void begin_play(LabNarration *s)
{
    voice_pace_plan(&s->pace, &s->words);
    s->at = 0.0f;
    s->playing = true;
    s->holding = false;
    s->cue_fired = false;
    s->plays++;
}

static void lab_narration_start(LabNarration *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    (void)transcript_from_text(&s->words, TEXT, PACE);
    s->cue_at = transcript_find(&s->words, CUE, 0, &s->cue_len);
    begin_play(s);
}

static void lab_narration_update(LabNarration *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) begin_play(s);
    const float last = s->words.count > 0 ? s->words.end[s->words.count - 1] : 0.0f;
    const bool was_holding = s->holding;
    s->holding = voice_pace_tick(&s->pace, s->playing, s->at, t->dt, false);
    if (s->holding && !was_holding) s->breaths++;
    if (s->playing && !s->holding) s->at += t->dt;     /* the clip's clock stands still in a breath */
    if (s->playing && s->at >= last) s->playing = false;
    if (s->cue_at >= 0 && !s->cue_fired && s->at >= s->words.start[s->cue_at]) {
        s->cue_fired = true;
        s->cues++;
        lab_emit(t, EVT_LAB_PING, s->cues, (float)GAME_WIDTH * 0.5f);   /* where a program lights the thing named */
    }
}

/* ---- The draw side ------------------------------------------------------------------ */

/* The word being said: the last that has started (-1 before the first). */
static int word_now(const LabNarration *s)
{
    int now = -1;
    for (int i = 0; i < s->words.count && s->words.start[i] <= s->at; i++) now = i;
    return now;
}

/* Word 'i' as shown: its plain form in capitals, a full stop after one that ends a sentence. */
static void shown(const LabNarration *s, int i, char *out, size_t size)
{
    size_t n = 0;
    for (const char *c = s->words.word[i]; *c != '\0' && n + 2 < size; c++) out[n++] = (char)SDL_toupper((unsigned char)*c);
    if (s->words.stop[i] && n + 2 < size) out[n++] = '.';
    out[n] = '\0';
}

static Color word_colour(const LabNarration *s, int i, int now)
{
    const bool in_cue = s->cue_at >= 0 && i >= s->cue_at && i < s->cue_at + s->cue_len;
    if (i == now && s->playing) return in_cue ? CUE_COLOUR : NOW;
    if (in_cue) return i <= now ? CUE_COLOUR : (Color){ CUE_COLOUR.r * 0.5f, CUE_COLOUR.g * 0.5f, CUE_COLOUR.b * 0.5f, 1.0f };
    return i <= now ? SAID : LATER;
}

/* The words in lines, left to right, wrapped where the next would pass RIGHT. */
static void draw_words(const LabNarration *s, Renderer *r)
{
    const int now = word_now(s);
    float x = LEFT, y = TOP;
    for (int i = 0; i < s->words.count; i++) {
        char text[TRANSCRIPT_WORD + 2];
        shown(s, i, text, sizeof text);
        const float w = font_text_width(text, WORD_SIZE);
        if (x + w > RIGHT) {
            x = LEFT;
            y += LINE_STEP;
        }
        if (i == now && s->playing) renderer_rect(r, vec2(x + w * 0.5f, y + WORD_SIZE + 6.0f), w, 4.0f, word_colour(s, i, now));
        font_draw_text(r, text, vec2(x, y), WORD_SIZE, FONT_ALIGN_LEFT, word_colour(s, i, now));
        x += w + SPACE;
    }
}

static void lab_narration_draw(const LabNarration *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* the clip's clock is in the state: nothing moves between two ticks */
    (void)time;
    draw_words(s, r);
    const float mid = (float)GAME_WIDTH * 0.5f;
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    snprintf(line, sizeof line, "CLIP %.1f S OF %.1f   HEARD AT %.1f S   BREATHS PLANNED %d   CUE REACHED %d TIMES",
             (double)s->at, (double)s->words.end[s->words.count - 1], (double)voice_pace_told(&s->pace, s->at), s->pace.count, s->cues);
    font_draw_text(r, line, vec2(mid, 150.0f), 24.0f, FONT_ALIGN_CENTER, DIM);
    if (s->holding) font_draw_text(r, "BREATH", vec2(mid, 620.0f), 64.0f, FONT_ALIGN_CENTER, BREATH);
    else if (!s->playing) font_draw_text(r, "THE CLIP IS OVER. FIRE: PLAY AGAIN", vec2(mid, 620.0f), 32.0f, FONT_ALIGN_CENTER, DIM);
    char name[NARRATION_NAME];
    narration_file_name(TEXT, name);
    snprintf(line, sizeof line, "THE CLIP FOR THIS TEXT: %s%s", FOLDER, name);
    font_draw_text(r, line, vec2(mid, 900.0f), 24.0f, FONT_ALIGN_CENTER, DIM);
    font_draw_text(r, "AMBER: THE CUE PHRASE   ORANGE: THE VOICE HELD AFTER A SENTENCE", vec2(mid, 940.0f), 24.0f, FONT_ALIGN_CENTER, DIM);
}

static void lab_narration_bot(const LabNarration *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = tick >= 480 && tick < 483;
}

/* NARRATION: the cue phrase is found where the text says it (its words in order, case and
 * punctuation set aside); the plan has two breaths, one after each of the first two sentences, none after the last;
 * the bot's replay and the breaths were counted; and the clip's name is the hash's 16 digits and .ogg. */
static void lab_narration_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("narration"), 1, LAB_TEST_TICKS);
    const LabNarration *s = LAB_AS(LabNarration, &run.state);
    CHECK(s->cue_at == 4 && s->cue_len == 3 && SDL_strcmp(s->words.word[s->cue_at], "the") == 0);
    CHECK(transcript_find(&s->words, "the pull is the same", 0, NULL) == 8 && transcript_find(&s->words, "no such words", 0, NULL) == -1);
    CHECK(s->pace.count == 2 && s->pace.at[0] < s->pace.at[1] && s->pace.at[1] < s->words.end[s->words.count - 1]);
    CHECK(s->plays == 2 && s->breaths == 2 && s->cues == 2);
    CHECK(voice_pace_told(&s->pace, s->words.end[s->words.count - 1]) > s->words.end[s->words.count - 1] + 0.9f * VOICE_SENTENCE_GAP);
    char name[NARRATION_NAME];
    narration_file_name(TEXT, name);
    CHECK(SDL_strlen(name) == 20 && SDL_strcmp(name + 16, NARRATION_EXT) == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(narration, LabNarration, "NARRATION", "A TEXT'S TIMED WORDS, A CUE, THE NARRATOR'S BREATHS AND THE CLIP'S NAME. FIRE: AGAIN", "sound", lab_narration_check);
