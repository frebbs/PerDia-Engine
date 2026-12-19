/* =============================================================================
 * audio/tone_note.c: a note of pure tones, played live (tone_note.h)
 * ============================================================================= */
#include "audio/tone_note.h"

static const float RISE_SECONDS = 0.002f;   /* a strike's rise: no click */
static const float LEVEL_SECONDS = 0.010f;  /* silence to sound and back */
static const float TOP_HZ = 20000.0f;       /* a tone above this is left out (and below the mixer's Nyquist, 24 kHz) */

void tone_player_tick(TonePlayer *s, HostAudio *audio, const ToneNote *note, int run)
{
    if (!s->added) {
        if (note == NULL || audio == NULL) return;   /* no source until something is to be heard */
        s->source = host_audio_live_add(audio, tone_player_pull, s, 1.0f);
        if (s->source < 0) return;   /* no sound on this host (off, offline with no room): stay silent */
        s->audio = audio;
        s->added = true;
    }
    /* THE HAND-OVER: odd while writing, even (one more) when whole. */
    SDL_AddAtomicInt(&s->seq, 1);
    SDL_MemoryBarrierRelease();
    if (note != NULL) {
        s->shared = *note;
        if (s->shared.count < 0) s->shared.count = 0;
        if (s->shared.count > TONE_NOTE_MAX) s->shared.count = TONE_NOTE_MAX;
    }
    s->shared_on = note != NULL;
    s->shared_run = run;
    SDL_MemoryBarrierRelease();
    SDL_AddAtomicInt(&s->seq, 1);
}

/* The note handed over, if a whole one can be read now (else the copy stays as it was). */
static void take_note(TonePlayer *s)
{
    const int before = SDL_GetAtomicInt(&s->seq);
    if (before & 1) return;   /* being written: next chunk */
    SDL_MemoryBarrierAcquire();
    const ToneNote copy = s->shared;
    const bool on = s->shared_on;
    const int run = s->shared_run;
    SDL_MemoryBarrierAcquire();
    if (SDL_GetAtomicInt(&s->seq) != before) return;   /* written meanwhile: next chunk */
    s->note_on = on;
    if (!on) return;
    s->note = copy;
    if (!s->struck || s->note.strike != s->strike || run != s->run) {   /* a new note: every tone from the top of its swing */
        s->struck = true;
        s->strike = s->note.strike;
        s->run = run;
        s->t = 0.0;
        s->level = 1.0f;   /* (the strike's own rise is its onset) */
        for (int i = 0; i < TONE_NOTE_MAX; i++) {
            s->phase[i] = 0.0;
            s->size[i] = i < s->note.count ? s->note.tone[i].amp : 0.0f;
            s->hz[i] = i < s->note.count ? s->note.tone[i].hz : 0.0f;
        }
    }
}

void tone_player_pull(void *ctx, float *mono, int frames)
{
    TonePlayer *s = ctx;
    take_note(s);
    if (frames <= 0) return;
    const float target = s->note_on ? 1.0f : 0.0f;
    if (s->level <= 0.0f && target <= 0.0f) return;   /* silent, and staying so: the mixer's zeros stand */
    const double rate = (double)AUDIO_SAMPLE_RATE, chunk = frames / rate;
    const float level_step = 1.0f / (LEVEL_SECONDS * (float)AUDIO_SAMPLE_RATE);
    /* Each tone's size and frequency at the chunk's end, from its numbers now; the samples ramp to them from the
     * last end (a frequency from a tone left out, or none yet, starts where it is). */
    float from[TONE_NOTE_MAX], to[TONE_NOTE_MAX];
    double step[TONE_NOTE_MAX], step_from[TONE_NOTE_MAX];
    int tones = 0;
    for (int i = 0; i < s->note.count; i++) {
        const TonePartial *tone = &s->note.tone[i];
        const bool ok = tone->hz > 0.0f && tone->hz < TOP_HZ && tone->amp == tone->amp && tone->fade == tone->fade;
        from[i] = s->size[i];
        to[i] = ok ? tone->amp * SDL_expf(-SDL_max(tone->fade, 0.0f) * (float)(s->t + chunk)) : 0.0f;
        if (!(to[i] == to[i])) to[i] = 0.0f;
        step[i] = ok ? (double)tone->hz / rate : 0.0;
        step_from[i] = s->hz[i] > 0.0f && s->hz[i] < TOP_HZ ? (double)s->hz[i] / rate : step[i];
        tones = i + 1;
    }
    for (int k = 0; k < frames; k++) {
        const float share = (float)(k + 1) / (float)frames;
        double sum = 0.0;
        for (int i = 0; i < tones; i++) {
            if (step[i] <= 0.0) continue;
            const float a = from[i] + (to[i] - from[i]) * share;
            sum += a * SDL_cos(2.0 * SDL_PI_D * s->phase[i]);
            s->phase[i] += step_from[i] + (step[i] - step_from[i]) * (double)share;
            if (s->phase[i] >= 1.0) s->phase[i] -= 1.0;
        }
        const double since = s->t + k / rate;
        const float rise = since < RISE_SECONDS ? (float)(since / RISE_SECONDS) : 1.0f;
        s->level = target > s->level ? SDL_min(s->level + level_step, target) : SDL_max(s->level - level_step, target);
        mono[k] += (float)sum * rise * s->level;
    }
    for (int i = 0; i < TONE_NOTE_MAX; i++) {
        s->size[i] = i < tones ? to[i] : 0.0f;
        s->hz[i] = i < tones && step[i] > 0.0 ? s->note.tone[i].hz : 0.0f;
    }
    s->t += chunk;
}
