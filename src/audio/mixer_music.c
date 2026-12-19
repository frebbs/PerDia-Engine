/* =============================================================================
 * audio/mixer_music.c: the music channel's decks (see mixer_music.h)
 *
 * Two parts:
 *   THE MAIN THREAD   play, stop, pause, the gain and the layer mix: each
 *                     change made inside the mixer's lock; ended decks are
 *                     freed outside it (their decoder slots let go after).
 *   THE AUDIO THREAD  a chunk: the pause's ramp and the layer mix's, frame
 *                     by frame, then each deck's samples times its fade.
 * ============================================================================= */

#include "audio/mixer_music.h"

#include "audio/mixer.h"
#include "core/paths.h"   /* asset_path_any: absolute as it is, else beside the executable */

/* What a deck plays (MixerDeck.kind). */
enum { DECK_FREE, DECK_SAMPLES, DECK_FILE, DECK_GENERATED };

/* ---- Shared arithmetic ----------------------------------------------------------- */

/* Frames of a fade of 'seconds', never under MIXER_MUSIC_MIN_FADE's. */
static int fade_frames(float seconds)
{
    const float s = seconds > MIXER_MUSIC_MIN_FADE ? seconds : MIXER_MUSIC_MIN_FADE;
    return (int)(s * (float)AUDIO_SAMPLE_RATE + 0.5f);
}

/* A deck's POWER now: p_from .. p_to along s(u) = u^2 (3 - 2u), u = how far
 * through the fade in frames. s(0) = 0, s(1) = 1, and s(u) + s(1 - u) = 1:
 * a deck rising and one falling over the same frames add up to 1. */
static float deck_power(const MixerDeck *d)
{
    if (d->fade_pos >= d->fade_len) return d->p_to;
    const float u = (float)d->fade_pos / (float)d->fade_len;
    return d->p_from + (d->p_to - d->p_from) * (u * u * (3.0f - 2.0f * u));
}

/* A deck is in use (not free and not finished). */
static bool live_deck(const MixerDeck *d)
{
    return d->kind != DECK_FREE && !d->done;
}

/* One frame's step of the layer mix for a whole glide in 'seconds' (0: at once). */
static float glide_step(float seconds)
{
    return seconds > 0.0f ? 1.0f / ((float)AUDIO_SAMPLE_RATE * seconds) : 1.0f;
}

/* ---- The main thread ------------------------------------------------------------- */

/* Starts '*d' fading from where it is to silence over 'len' frames; a deck
 * already fading out that would be silent sooner keeps its own fade. */
static void fade_out(MixerDeck *d, int len)
{
    if (d->outgoing && d->fade_len - d->fade_pos <= len) return;
    d->p_from = deck_power(d);
    d->p_to = 0.0f;
    d->fade_pos = 0;
    d->fade_len = len;
    d->outgoing = true;
}

/* A deck for a new track (lock held): a free one, else one the mix has
 * finished with, else the quietest, whose decoder slot goes in '*cut'. */
static MixerDeck *take_deck_locked(MixerMusic *mm, MusicFile **cut)
{
    MixerDeck *best = NULL;
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        MixerDeck *d = &mm->deck[i];
        if (d->kind == DECK_FREE) return d;
        if (best == NULL || (d->done && !best->done) || (d->done == best->done && deck_power(d) < deck_power(best))) best = d;
    }
    *cut = best->file;
    return best;
}

/* Fills the deck '*d' for 'track' (lock held): fading in from silence. */
static void load_deck(MixerDeck *d, const MixerTrack *t, MusicFile *file, int len)
{
    SDL_memset(d, 0, sizeof *d);
    d->kind = file != NULL ? DECK_FILE : (t->generate != NULL ? DECK_GENERATED : DECK_SAMPLES);
    d->file = file;
    d->samples = t->samples;
    d->layer_samples = t->layer_samples;
    d->frames = t->frames;
    d->loop = t->loop;
    d->loop_end = (t->loop_end > 0 && t->loop_end < t->frames) ? t->loop_end : t->frames;
    d->loop_start = (t->loop_start > 0 && t->loop_start < d->loop_end) ? t->loop_start : 0;
    d->generate = t->generate;
    d->ctx = t->ctx;
    d->layered = d->kind == DECK_SAMPLES && t->layer_samples != NULL;   /* a file's: known when it opens */
    d->gain = t->gain;
    d->layer_gain = t->layer_gain;
    d->p_to = 1.0f;
    d->fade_len = len;
}

/* A file track's slot in the decoder, its paths resolved; NULL (and false)
 * when the file is not there or no slot is free. */
static bool open_file(Mixer *m, const MixerTrack *t, MusicFile **file)
{
    char full[MUSIC_FILE_PATH], layer[MUSIC_FILE_PATH];
    if (!asset_path_any(full, sizeof full, t->path) || !SDL_GetPathInfo(full, NULL)) return false;
    const bool has_layer = t->layer_path != NULL && asset_path_any(layer, sizeof layer, t->layer_path) && SDL_GetPathInfo(layer, NULL);
    mixer_music_reap(m);   /* the slots of decks that ended, free first */
    *file = music_files_open(&m->music.files, full, has_layer ? layer : NULL, t->loop_start, t->loop_end, t->loop);
    if (*file == NULL) SDL_Log("Music %s: the decoder has no free slot", t->path);
    return *file != NULL;
}

bool mixer_music_play(Mixer *m, const MixerTrack *t, float fade)
{
    if (!m->on || t == NULL) return false;
    const int sources = (t->path != NULL) + (t->samples != NULL && t->frames > 0) + (t->generate != NULL);
    if (sources != 1) return false;
    MusicFile *file = NULL, *cut = NULL;
    if (t->path != NULL && !open_file(m, t, &file)) return false;
    MixerMusic *mm = &m->music;
    const int len = fade_frames(fade);
    mixer_lock(m);
    MixerDeck *d = take_deck_locked(mm, &cut);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        if (&mm->deck[i] != d && live_deck(&mm->deck[i])) fade_out(&mm->deck[i], len);
    }
    load_deck(d, t, file, len);
    mm->incoming = file != NULL ? (int)(d - mm->deck) : -1;   /* pointer difference: the deck's index */
    mm->paused = false;
    mixer_unlock(m);
    music_files_close(&mm->files, cut);   /* NULL: nothing */
    return true;
}

void mixer_music_reap(Mixer *m)
{
    if (!m->on) return;
    MusicFile *let_go[MIXER_MUSIC_DECKS];
    int n = 0;
    mixer_lock(m);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        MixerDeck *d = &m->music.deck[i];
        if (d->kind == DECK_FREE || !d->done) continue;
        if (d->file != NULL) let_go[n++] = d->file;
        SDL_memset(d, 0, sizeof *d);   /* DECK_FREE */
    }
    mixer_unlock(m);
    /* Outside the lock: no deck points at these any more, so the audio
     * thread cannot be reading them; the worker closes them. */
    for (int i = 0; i < n; i++) music_files_close(&m->music.files, let_go[i]);
}

void mixer_music_stop(Mixer *m, float fade)
{
    if (!m->on) return;
    const int len = fade_frames(fade);
    mixer_lock(m);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        if (live_deck(&m->music.deck[i])) fade_out(&m->music.deck[i], len);
    }
    m->music.incoming = -1;   /* nothing to wait for */
    mixer_unlock(m);
}

void mixer_music_pause(Mixer *m, bool paused)
{
    if (!m->on) return;
    mixer_lock(m);
    m->music.paused = paused;
    mixer_unlock(m);
}

bool mixer_music_playing(Mixer *m)
{
    if (!m->on) return false;
    bool playing = false;
    mixer_lock(m);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        if (live_deck(&m->music.deck[i]) && !m->music.deck[i].outgoing) playing = true;
    }
    mixer_unlock(m);
    return playing;
}

bool mixer_music_paused(Mixer *m)
{
    if (!m->on) return false;
    mixer_lock(m);
    const bool paused = m->music.paused;
    mixer_unlock(m);
    return paused;
}

void mixer_music_set_gain(Mixer *m, float gain)
{
    if (!m->on) return;
    mixer_lock(m);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        if (live_deck(&m->music.deck[i]) && !m->music.deck[i].outgoing) m->music.deck[i].gain = gain;
    }
    mixer_unlock(m);
}

void mixer_music_set_layer(Mixer *m, float target, float rise, float fall)
{
    if (!m->on) return;
    mixer_lock(m);
    m->music.layer_target = SDL_clamp(target, 0.0f, 1.0f);
    m->music.layer_up = glide_step(rise);
    m->music.layer_down = glide_step(fall);
    mixer_unlock(m);
}

void mixer_music_levels(Mixer *m, float *level)
{
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) level[i] = 0.0f;
    if (!m->on) return;
    mixer_lock(m);
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) level[i] = m->music.level[i];
    mixer_unlock(m);
}

bool mixer_music_start(MixerMusic *mm, bool thread)
{
    SDL_memset(mm, 0, sizeof *mm);
    mm->incoming = -1;
    mm->pause_gain = 1.0f;
    mm->layer = mm->layer_target = 1.0f;   /* the track alone until a front asks for its layer */
    mm->layer_up = mm->layer_down = 1.0f;
    return music_files_start(&mm->files, thread);
}

void mixer_music_end(MixerMusic *mm)
{
    music_files_stop(&mm->files);
    SDL_memset(mm, 0, sizeof *mm);
}

/* ---- The audio thread ---------------------------------------------------------------- */

/* The pause's gain at each frame of the chunk, into mm->pause_ramp. Returns
 * how many frames the decks move on: all of them, unless the pause reaches
 * silence in the chunk (the frame where it does still counts, played at 0,
 * so on resuming the next frame follows: nothing is skipped). */
static int ramp_pause(MixerMusic *mm, int frames)
{
    const float step = 1.0f / ((float)AUDIO_SAMPLE_RATE * MIXER_MUSIC_PAUSE_FADE);
    float g = mm->pause_gain;
    int run = frames;
    for (int i = 0; i < frames; i++) {
        if (mm->paused && g <= 0.0f) {
            run = i;
            break;
        }
        g = mm->paused ? SDL_max(g - step, 0.0f) : SDL_min(g + step, 1.0f);
        mm->pause_ramp[i] = g;
    }
    mm->pause_gain = g;
    return run;
}

/* The layer mix at each of 'frames' frames, gliding to its target. */
static void ramp_layer(MixerMusic *mm, int frames)
{
    float t = mm->layer;
    for (int i = 0; i < frames; i++) {
        if (t < mm->layer_target) t = SDL_min(t + mm->layer_up, mm->layer_target);
        else if (t > mm->layer_target) t = SDL_max(t - mm->layer_down, mm->layer_target);
        mm->layer_ramp[i] = t;
    }
    mm->layer = t;
}

/* Up to 'frames' frames of a SAMPLES deck into 'quad' (4 floats a frame),
 * looping at its loop's end. Returns how many: fewer only at the end of a
 * track that does not loop. */
static int fetch_samples(MixerDeck *d, float *quad, int frames)
{
    int i = 0;
    for (; i < frames; i++) {
        if (d->pos >= d->loop_end) {
            if (!d->loop) break;
            d->pos = d->loop_start;   /* the loop: the next frame is its start, exactly */
        }
        const float *s = d->samples + (size_t)d->pos * 2;
        quad[i * 4 + 0] = s[0];
        quad[i * 4 + 1] = s[1];
        const float *l = d->layered ? d->layer_samples + (size_t)d->pos * 2 : NULL;
        quad[i * 4 + 2] = l != NULL ? l[0] : 0.0f;
        quad[i * 4 + 3] = l != NULL ? l[1] : 0.0f;
        d->pos++;
    }
    return i;
}

/* A GENERATED deck's frames: pulled into the stereo start of 'quad', then
 * spread out to 4 floats a frame from the end backwards (so nothing is
 * overwritten before it is moved). A sample that is not a number is silence. */
static int fetch_generated(MixerDeck *d, float *quad, int frames)
{
    SDL_memset(quad, 0, (size_t)frames * 2 * sizeof *quad);
    d->generate(d->ctx, quad, frames, d->played);
    d->played += frames;
    for (int i = frames - 1; i >= 0; i--) {
        const float l = quad[i * 2 + 0], r = quad[i * 2 + 1];
        quad[i * 4 + 0] = SDL_isnanf(l) || SDL_isinff(l) ? 0.0f : l;
        quad[i * 4 + 1] = SDL_isnanf(r) || SDL_isinff(r) ? 0.0f : r;
        quad[i * 4 + 2] = quad[i * 4 + 3] = 0.0f;
    }
    return frames;
}

/* The deck's frames of this chunk into mm->source; how many there are.
 * 'waiting': this is the file the fades wait for, and it has nothing yet. */
static int fetch(MixerMusic *mm, MixerDeck *d, int frames, bool waiting)
{
    switch (d->kind) {
    case DECK_SAMPLES:   return fetch_samples(d, mm->source, frames);
    case DECK_GENERATED: return fetch_generated(d, mm->source, frames);
    case DECK_FILE:
        if (waiting) return 0;
        d->layered = music_file_layered(d->file);
        return music_file_read(d->file, mm->source, frames);
    default:             return 0;
    }
}

/* ADDS one deck's 'run' frames to 'out', each times its fade's gain, the
 * pause's, the track's and the volume; a layered one blended by the layer
 * mix. Frames the source did not have (a file behind) are silence. */
static void mix_deck(MixerMusic *mm, MixerDeck *d, float *out, int run, bool clock, float volume)
{
    const bool waiting = !clock && (int)(d - mm->deck) == mm->incoming;   /* pointer difference: its index */
    const int got = fetch(mm, d, run, waiting);
    for (int i = 0; i < run; i++) {
        const float g = SDL_sqrtf(deck_power(d)) * d->gain * mm->pause_ramp[i] * volume;
        if (clock && d->fade_pos < d->fade_len) d->fade_pos++;
        if (i >= got) continue;
        const float *q = &mm->source[i * 4];
        float l = q[0], r = q[1];
        if (d->layered) {
            const float t = mm->layer_ramp[i];
            const float ll = q[2] * d->layer_gain, lr = q[3] * d->layer_gain;
            l = ll + (l - ll) * t;   /* a LINEAR blend: the layer is part of the track, the parts they share stay level */
            r = lr + (r - lr) * t;
        }
        out[i * 2 + 0] += l * g;
        out[i * 2 + 1] += r * g;
    }
    const bool faded = d->outgoing && d->fade_pos >= d->fade_len;
    const bool ended = (d->kind == DECK_SAMPLES && !d->loop && d->pos >= d->loop_end) ||
                       (d->kind == DECK_FILE && music_file_finished(d->file));
    if (faded || ended) d->done = true;   /* the main thread frees it */
}

void mixer_music_mix(MixerMusic *mm, float *out, int frames, float volume)
{
    const int run = ramp_pause(mm, frames);
    ramp_layer(mm, run);
    /* THE CLOCK: a file coming in holds every fade until its first frames
     * are there (or it has failed), decided for the whole chunk. */
    if (mm->incoming >= 0) {
        MixerDeck *in = &mm->deck[mm->incoming];
        if (!live_deck(in) || in->kind != DECK_FILE || music_file_has_sound(in->file)) mm->incoming = -1;
    }
    const bool clock = mm->incoming < 0;
    for (int i = 0; i < MIXER_MUSIC_DECKS; i++) {
        MixerDeck *d = &mm->deck[i];
        if (live_deck(d) && run > 0) mix_deck(mm, d, out, run, clock, volume);
        mm->level[i] = live_deck(d) ? SDL_sqrtf(deck_power(d)) : 0.0f;
    }
}
