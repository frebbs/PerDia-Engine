/* =============================================================================
 * audio/voice_pace.c: the narrator's breaths after each sentence
 * (voice_pace.h)
 * ============================================================================= */
#include <SDL3/SDL.h>
#include "audio/voice_pace.h"

void voice_pace_plan(VoicePace *p, const Transcript *t)
{
    SDL_zerop(p);
    if (t == NULL) return;
    /* After every word that ends a sentence but the last: a little past its end, within the silence after it. */
    for (int k = 0; k + 1 < t->count && p->count < VOICE_BREAKS; k++) {
        if (!t->stop[k]) continue;
        const float silence = SDL_max(t->start[k + 1] - t->end[k], 0.0f);
        const float at = t->end[k] + VOICE_BREAK_SHARE * silence;
        if (p->count > 0 && at <= p->at[p->count - 1]) continue;   /* (one plain word split in two: one pause) */
        p->at[p->count++] = at;
    }
}

bool voice_pace_tick(VoicePace *p, bool playing, float at, float dt, bool held)
{
    if (!playing) {
        p->rest = 0.0f;
        return false;
    }
    if (p->rest > 0.0f) {   /* a pause being taken: it counts down only while nothing else holds the voice */
        if (!held) p->rest -= dt;
        if (p->rest > 0.0f) return true;
        p->rest = 0.0f;
        return false;
    }
    bool reached = false;
    while (p->next < p->count && at >= p->at[p->next]) {   /* (several only if the voice ran on unwatched) */
        reached = at - p->at[p->next] <= VOICE_BREAK_LATE;
        p->next++;
    }
    if (!reached) return false;
    p->rest = VOICE_SENTENCE_GAP;
    return true;
}

float voice_pace_left(const VoicePace *p)
{
    return p->rest + (float)(p->count - p->next) * VOICE_SENTENCE_GAP;
}

float voice_pace_told(const VoicePace *p, float at)
{
    int before = 0;
    while (before < p->count && p->at[before] < at) before++;
    return at + (float)before * VOICE_SENTENCE_GAP;
}
