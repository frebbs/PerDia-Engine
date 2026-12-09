/* =============================================================================
 * audio/narration.c: the voice channel: the decoder thread, the hand-over of
 * clips between three threads, and the mix (see narration.h)
 *
 * Three parts:
 *   THE WORKER    decode_clip and its helpers: a file into a clip's buffer;
 *   THE MAIN SIDE play, stop, pause, the questions, and freeing clips;
 *   THE AUDIO SIDE narration_mix: the clip that speaks and the one fading out.
 * ============================================================================= */

#include "audio/narration.h"

#include "audio/audio_out.h"   /* AUDIO_SAMPLE_RATE, AUDIO_CHANNELS: the format clips are decoded into */
#include "core/paths.h"        /* asset_path: a relative path is beside the executable */

/* stb_vorbis's declarations only; its code is compiled in
 * audio/stb_vorbis_impl.c. The same settings as there, so the two agree on
 * what is in the library. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"   /* NOLINT(bugprone-suspicious-include): the header part of a single-file library */

enum {
    PATH_MAX_BYTES = 1024,
    CHUNK_FRAMES   = 4096,   /* frames decoded between two looks at 'cancel': under a tenth of a second of sound */
    FRAME_BYTES    = (int)(AUDIO_CHANNELS * sizeof(Sint16)),
};

/* A clip's states, in SDL_AtomicInt 'state': written by the worker, read by all. */
enum {
    CLIP_OPENING,   /* the worker has not opened the file yet: no buffer */
    CLIP_READY,     /* 'frames', 'capacity' and 'seconds' are set for good; 'decoded' frames of it can be played */
    CLIP_FAILED,    /* not Ogg Vorbis, or no memory: it never plays */
};

/* One clip. Made by narration_play (main thread), filled by the worker,
 * read by the audio thread, freed by the main thread (free_clip) once
 * nobody else can reach it. The plain fields are written by the worker
 * BEFORE it sets 'state' to CLIP_READY and never after, so whoever has seen
 * CLIP_READY may read them without a lock. */
struct NarrationClip {
    char           path[PATH_MAX_BYTES];   /* the file, complete */
    SDL_AtomicInt  state;      /* a CLIP_ value */
    SDL_AtomicInt  decoded;    /* frames of 'frames' written so far: the audio thread plays below it only */
    SDL_AtomicInt  complete;   /* the worker has written its last frame: 'decoded' is final */
    SDL_AtomicInt  cancel;     /* main -> worker: stop decoding, nobody will hear the rest */
    SDL_AtomicInt  released;   /* the worker will never touch this clip again (or never took it) */
    Sint16        *frames;     /* OWNED: 'capacity' stereo frames at AUDIO_SAMPLE_RATE (SDL_malloc by the worker) */
    int            capacity;
    float          seconds;    /* the clip's length */
    NarrationClip *next;       /* the retired list's link (main thread only) */
};

/* ---- The worker ------------------------------------------------------------------ */

/* Moves what the converter has ready into the clip's buffer, then publishes
 * the new count: the samples first, the counter after, so the audio thread
 * never reads a frame that is not written yet. */
static void drain(NarrationClip *c, SDL_AudioStream *conv)
{
    int have = SDL_GetAtomicInt(&c->decoded);
    while (have < c->capacity) {
        const int got = SDL_GetAudioStreamData(conv, c->frames + (size_t)have * AUDIO_CHANNELS, (c->capacity - have) * FRAME_BYTES);
        if (got <= 0) break;   /* nothing more for now (or an error: the clip just ends here) */
        have += got / FRAME_BYTES;
    }
    SDL_SetAtomicInt(&c->decoded, have);
}

/* Reads the opened file's format, makes the clip's buffer and the converter
 * from the file's format to the mixer's ('*conv', OWNED by the caller
 * afterwards) and says how many channels to ask the decoder for. False
 * (logged) when the file has no length or there is no memory. */
static bool open_clip(NarrationClip *c, stb_vorbis *v, SDL_AudioStream **conv, int *channels)
{
    const stb_vorbis_info info = stb_vorbis_get_info(v);
    const unsigned int total = stb_vorbis_stream_length_in_samples(v);   /* frames, at the file's rate */
    if (info.sample_rate == 0 || info.channels < 1 || total == 0) {
        SDL_Log("Narration %s: not a sound with a length", c->path);
        return false;
    }
    double seconds = (double)total / (double)info.sample_rate;
    if (seconds > (double)NARRATION_MAX_SECONDS) {
        SDL_Log("Narration %s: %.0f s long, cut at %d s", c->path, seconds, NARRATION_MAX_SECONDS);
        seconds = (double)NARRATION_MAX_SECONDS;
    }
    *channels = SDL_min(info.channels, 2);   /* more than stereo: its first two channels */
    const SDL_AudioSpec from = { .format = SDL_AUDIO_F32, .channels = *channels, .freq = (int)info.sample_rate };
    const SDL_AudioSpec to = { .format = SDL_AUDIO_S16, .channels = AUDIO_CHANNELS, .freq = AUDIO_SAMPLE_RATE };
    /* A tenth of a second to spare: a resampler may give a few frames more than the arithmetic says. */
    c->capacity = (int)(seconds * (double)AUDIO_SAMPLE_RATE) + AUDIO_SAMPLE_RATE / 10;
    c->frames = SDL_malloc((size_t)c->capacity * FRAME_BYTES);
    *conv = SDL_CreateAudioStream(&from, &to);
    if (c->frames == NULL || *conv == NULL) {
        SDL_Log("Narration %s: no memory or no converter: %s", c->path, SDL_GetError());
        return false;
    }
    c->seconds = (float)seconds;
    return true;
}

/* Decodes the whole of 'c' (its path) into its buffer, a chunk at a time,
 * stopping early when the main thread cancels it. Runs on the worker, and
 * touches nothing but the clip. */
static void decode_clip(NarrationClip *c)
{
    size_t size = 0;
    void *file = SDL_GetAtomicInt(&c->cancel) ? NULL : SDL_LoadFile(c->path, &size);   /* OWNED here: freed below */
    int error = 0, channels = 0;
    /* The decoder reads from 'file' as it goes: the bytes must live until stb_vorbis_close. */
    stb_vorbis *v = file != NULL ? stb_vorbis_open_memory(file, (int)size, &error, NULL) : NULL;
    SDL_AudioStream *conv = NULL;
    if (v == NULL) {
        if (!SDL_GetAtomicInt(&c->cancel)) SDL_Log("Narration %s: could not be read as Ogg Vorbis", c->path);
        SDL_SetAtomicInt(&c->state, CLIP_FAILED);
    } else if (!open_clip(c, v, &conv, &channels)) {
        SDL_SetAtomicInt(&c->state, CLIP_FAILED);
    } else {
        SDL_SetAtomicInt(&c->state, CLIP_READY);   /* from here the mixer may play what is decoded */
        float chunk[CHUNK_FRAMES * 2];             /* the decoder's floats, on this thread's stack (32 KB) */
        while (!SDL_GetAtomicInt(&c->cancel) && SDL_GetAtomicInt(&c->decoded) < c->capacity) {
            const int frames = stb_vorbis_get_samples_float_interleaved(v, channels, chunk, CHUNK_FRAMES * channels);
            if (frames <= 0) break;   /* the file's end */
            if (!SDL_PutAudioStreamData(conv, chunk, frames * channels * (int)sizeof(float))) break;
            drain(c, conv);
        }
        SDL_FlushAudioStream(conv);   /* the converter's last held-back frames */
        drain(c, conv);
    }
    SDL_SetAtomicInt(&c->complete, 1);
    SDL_DestroyAudioStream(conv);   /* safe on NULL */
    if (v != NULL) stb_vorbis_close(v);
    SDL_free(file);
}

/* The worker thread: sleeps until there is a job, decodes it, says it has
 * let go of the clip, and sleeps again. 'userdata' is the Narration. */
static int SDLCALL worker_main(void *userdata)
{
    Narration *n = userdata;
    SDL_LockMutex(n->mutex);
    for (;;) {
        /* SDL_WaitCondition unlocks the mutex while it sleeps and locks it
         * again before returning; the loop checks again because a wake-up
         * may come with nothing to do. */
        while (!n->quit && n->job == NULL) SDL_WaitCondition(n->wake, n->mutex);
        if (n->quit) break;
        NarrationClip *clip = n->job;
        n->job = NULL;
        SDL_UnlockMutex(n->mutex);   /* decode without the lock: the main thread must never wait for a decode */
        decode_clip(clip);
        SDL_SetAtomicInt(&clip->released, 1);   /* the last touch: the main thread may free it now */
        SDL_LockMutex(n->mutex);
    }
    SDL_UnlockMutex(n->mutex);
    return 0;
}

/* ---- The main side ---------------------------------------------------------------- */

/* The mixer's lock, round every change the audio thread could see. With no
 * stream there is no audio thread and nothing to lock. */
static void mix_lock(const Narration *n)
{
    if (n->lock != NULL) SDL_LockAudioStream(n->lock);
}

static void mix_unlock(const Narration *n)
{
    if (n->lock != NULL) SDL_UnlockAudioStream(n->lock);
}

/* Frees a clip nobody else can reach. */
static void free_clip(NarrationClip *c)
{
    SDL_free(c->frames);
    SDL_free(c);
}

/* A clip the mixer no longer points at: its decode is cancelled and it
 * waits in the list until the worker has let go of it. NULL: nothing. */
static void retire(Narration *n, NarrationClip *c)
{
    if (c == NULL) return;
    SDL_SetAtomicInt(&c->cancel, 1);
    c->next = n->retired;
    n->retired = c;
}

/* The clip that speaks joins the ones fading out, and nothing speaks. The
 * caller holds the mixer's lock. Returns a clip for the caller to retire
 * after unlocking, or NULL. When NOTHING speaks, nothing changes: the fades
 * in progress run on (a stop straight after a stop, or a play straight
 * after one, must not cut them: a cut is a click). A clip that was never
 * heard (not mixed yet, or held silent by a pause) has nothing to fade and
 * is returned at once. Only when every fading slot is busy is one cut: the
 * quietest. */
static NarrationClip *hand_over(Narration *n)
{
    NarrationPlay leaving = n->now;
    leaving.gain *= n->pause_gain;
    n->now = (NarrationPlay){ 0 };
    n->paused = false;
    n->pause_gain = 1.0f;
    if (leaving.clip == NULL) return NULL;
    SDL_SetAtomicInt(&leaving.clip->cancel, 1);   /* what is decoded is enough for the fade */
    if (leaving.gain <= 0.0f) return leaving.clip;
    NarrationPlay *slot = &n->out[0];
    for (int i = 0; i < NARRATION_FADING; i++) {
        NarrationPlay *p = &n->out[i];
        if (p->clip == NULL || p->done) {   /* free, or faded out already */
            slot = p;
            break;
        }
        if (p->gain < slot->gain) slot = p;
    }
    NarrationClip *gone = slot->clip;
    *slot = leaving;
    return gone;
}

/* Has the clip that speaks been "playing" for longer than it can (THE
 * CLOCK of narration.h)? Main thread, inside the mixer's lock. */
static bool stalled(const Narration *n)
{
    NarrationClip *c = n->now.clip;
    if (c == NULL || SDL_GetAtomicInt(&c->state) != CLIP_READY) return false;
    const Uint64 now = SDL_GetTicksNS();
    /* Unsigned differences: right even if a count wrapped round. */
    const Uint64 held = n->paused_ns + (n->paused ? now - n->pause_began_ns : 0);
    const Sint64 spoken = (Sint64)(now - n->started_ns - held);
    return (double)spoken / 1e9 > (double)c->seconds + (double)NARRATION_STALL_MARGIN;
}

/* 'path' complete: as it is when absolute, else beside the executable. */
static bool full_path(char *out, size_t size, const char *path)
{
    const bool absolute = path[0] == '/' || path[0] == '\\' || (path[0] != '\0' && path[1] == ':');
    if (!absolute) return asset_path(out, size, path);
    return SDL_strlcpy(out, path, size) < size;
}

/* The clip that speaks, if it can still be heard from: not ended, not
 * failed. The caller holds the mixer's lock (or is the audio thread). The
 * main thread's questions use speaking_clip below, which also asks the clock. */
static NarrationClip *live_clip(const Narration *n)
{
    NarrationClip *c = n->now.clip;
    if (c == NULL || n->now.done || SDL_GetAtomicInt(&c->state) == CLIP_FAILED) return NULL;
    return c;
}

/* The same for the main thread's questions: and not past the time the
 * clock allows it. Inside the mixer's lock. */
static NarrationClip *speaking_clip(const Narration *n)
{
    return stalled(n) ? NULL : live_clip(n);
}

bool narration_start(Narration *n, SDL_AudioStream *lock)
{
    SDL_memset(n, 0, sizeof *n);
    n->lock = lock;
    n->pause_gain = 1.0f;
    n->mutex = SDL_CreateMutex();
    n->wake = SDL_CreateCondition();
    if (n->mutex != NULL && n->wake != NULL) n->thread = SDL_CreateThread(worker_main, "perdia narration", n);
    if (n->thread == NULL) {
        SDL_Log("Narration: no decoder thread (the voice stays silent): %s", SDL_GetError());
        narration_shutdown(n);
        return false;
    }
    return true;
}

void narration_shutdown(Narration *n)
{
    retire(n, n->now.clip);   /* (the audio thread has stopped: no lock is needed) */
    for (int i = 0; i < NARRATION_FADING; i++) retire(n, n->out[i].clip);
    if (n->thread != NULL) {
        SDL_LockMutex(n->mutex);
        n->quit = true;
        n->job = NULL;   /* a job not taken is in the retired list too: freed below */
        SDL_SignalCondition(n->wake);
        SDL_UnlockMutex(n->mutex);
        SDL_WaitThread(n->thread, NULL);   /* a decode in progress sees 'cancel' within a chunk */
    }
    SDL_DestroyCondition(n->wake);   /* both safe on NULL */
    SDL_DestroyMutex(n->mutex);
    while (n->retired != NULL) {     /* the worker is gone: every clip is ours alone */
        NarrationClip *next = n->retired->next;
        free_clip(n->retired);
        n->retired = next;
    }
    SDL_memset(n, 0, sizeof *n);
}

bool narration_play(Narration *n, const char *path)
{
    char full[PATH_MAX_BYTES];
    SDL_PathInfo info;
    const bool there = n->thread != NULL && path != NULL && full_path(full, sizeof full, path) &&
                       SDL_GetPathInfo(full, &info) && info.type == SDL_PATHTYPE_FILE;
    /* SDL_calloc: zeroed, so every atomic starts at 0 (CLIP_OPENING, nothing decoded). */
    NarrationClip *clip = there ? SDL_calloc(1, sizeof *clip) : NULL;
    if (clip == NULL) {
        narration_stop(n);   /* no recording of these words: the ones before must not go on */
        return false;
    }
    SDL_strlcpy(clip->path, full, sizeof clip->path);
    mix_lock(n);
    NarrationClip *gone = hand_over(n);
    n->now.clip = clip;
    mix_unlock(n);
    retire(n, gone);
    n->started_ns = SDL_GetTicksNS();
    n->paused_ns = 0;
    SDL_LockMutex(n->mutex);
    /* A job the worker has not taken (the pointer is still here) will never
     * be decoded: nobody but this thread knows it, so it is let go of here. */
    if (n->job != NULL) SDL_SetAtomicInt(&n->job->released, 1);
    n->job = clip;
    SDL_SignalCondition(n->wake);
    SDL_UnlockMutex(n->mutex);
    return true;
}

void narration_stop(Narration *n)
{
    if (n->thread == NULL) return;   /* not started: nothing to stop, and nothing is written */
    mix_lock(n);
    NarrationClip *gone = hand_over(n);
    mix_unlock(n);
    retire(n, gone);
}

void narration_pause(Narration *n, bool paused)
{
    if (n->thread == NULL) return;
    mix_lock(n);
    if (speaking_clip(n) != NULL && paused != n->paused) {
        const Uint64 now = SDL_GetTicksNS();   /* the clock does not count paused time */
        if (paused) n->pause_began_ns = now;
        else n->paused_ns += now - n->pause_began_ns;
        n->paused = paused;
    }
    mix_unlock(n);
}

bool narration_playing(Narration *n)
{
    if (n->thread == NULL) return false;
    mix_lock(n);
    const bool playing = speaking_clip(n) != NULL;
    mix_unlock(n);
    return playing;
}

bool narration_paused(Narration *n)
{
    if (n->thread == NULL) return false;
    mix_lock(n);
    const bool paused = n->paused && speaking_clip(n) != NULL;
    mix_unlock(n);
    return paused;
}

float narration_position(Narration *n)
{
    if (n->thread == NULL) return 0.0f;
    mix_lock(n);
    const float seconds = speaking_clip(n) != NULL ? (float)n->now.pos / (float)AUDIO_SAMPLE_RATE : 0.0f;
    mix_unlock(n);
    return seconds;
}

float narration_length(Narration *n)
{
    if (n->thread == NULL) return 0.0f;
    mix_lock(n);
    const NarrationClip *c = speaking_clip(n);
    /* 'seconds' is the worker's until it has set CLIP_READY: not read before. */
    const float seconds = c != NULL && SDL_GetAtomicInt(&n->now.clip->state) == CLIP_READY ? c->seconds : 0.0f;
    mix_unlock(n);
    return seconds;
}

bool narration_decoded(Narration *n)
{
    if (n->thread == NULL) return true;
    mix_lock(n);
    NarrationClip *c = n->now.clip;
    mix_unlock(n);
    /* Safe after the unlock: only this thread frees clips. */
    return c == NULL || SDL_GetAtomicInt(&c->complete) != 0;
}

void narration_update(Narration *n)
{
    if (n->thread == NULL) return;
    NarrationClip *gone[NARRATION_FADING + 2] = { NULL };   /* what this call takes from the mixer */
    mix_lock(n);
    if (n->now.clip != NULL && (n->now.done || SDL_GetAtomicInt(&n->now.clip->state) == CLIP_FAILED)) {
        gone[0] = n->now.clip;
        n->now = (NarrationPlay){ 0 };
        n->paused = false;
        n->pause_gain = 1.0f;
    } else if (stalled(n)) {
        /* Past the time the clock allows: stopped like any other (should the
         * mix be running after all, it fades). */
        gone[0] = hand_over(n);
    }
    for (int i = 0; i < NARRATION_FADING; i++) {
        if (n->out[i].clip == NULL || !n->out[i].done) continue;
        gone[i + 1] = n->out[i].clip;
        n->out[i] = (NarrationPlay){ 0 };
    }
    mix_unlock(n);
    for (int i = 0; i < NARRATION_FADING + 2; i++) retire(n, gone[i]);
    /* Free what the worker has let go of. 'link' points at the pointer that
     * leads to the clip looked at (the list's head, then each 'next'), so a
     * clip is unlinked by writing through it: no special case for the first. */
    NarrationClip **link = &n->retired;
    while (*link != NULL) {
        NarrationClip *c = *link;
        if (SDL_GetAtomicInt(&c->released)) {
            *link = c->next;
            free_clip(c);
        } else {
            link = &c->next;
        }
    }
}

/* ---- The audio side ---------------------------------------------------------------- */

/* One frame's step of a fade that takes 'seconds'. */
static float fade_step(float seconds)
{
    return 1.0f / ((float)AUDIO_SAMPLE_RATE * seconds);
}

bool narration_speaking(const Narration *n)
{
    return !n->paused && live_clip(n) != NULL;
}

/* The clip fading out: falls to silence in NARRATION_FADE_OUT, then done. */
static void mix_fading(NarrationPlay *p, float *out, int frames, float scale)
{
    if (p->clip == NULL || p->done) return;
    if (SDL_GetAtomicInt(&p->clip->state) != CLIP_READY) {   /* replaced before it was opened: never heard */
        p->done = true;
        return;
    }
    const int decoded = SDL_GetAtomicInt(&p->clip->decoded);
    const Sint16 *src = p->clip->frames;
    const float step = fade_step(NARRATION_FADE_OUT);
    for (int i = 0; i < frames; i++) {
        p->gain -= step;
        if (p->gain <= 0.0f || p->pos >= decoded) {
            p->done = true;
            return;
        }
        out[i * 2 + 0] += (float)src[p->pos * 2 + 0] * p->gain * scale;
        out[i * 2 + 1] += (float)src[p->pos * 2 + 1] * p->gain * scale;
        p->pos++;
    }
}

/* The clip that speaks: what is decoded of it, through its start's fade,
 * the pause's fade and a fade over its last frames. */
static void mix_speaking(Narration *n, float *out, int frames, float scale)
{
    NarrationPlay *p = &n->now;
    NarrationClip *c = live_clip(n);
    if (c == NULL) {
        if (p->clip != NULL) p->done = true;   /* failed: the main thread takes it away */
        return;
    }
    if (SDL_GetAtomicInt(&c->state) != CLIP_READY) return;   /* not opened yet: a few milliseconds of silence */
    /* 'complete' is read BEFORE 'decoded': the worker writes them the other
     * way round, so a 'complete' seen here means 'decoded' is the last count. */
    const bool complete = SDL_GetAtomicInt(&c->complete) != 0;
    const int decoded = SDL_GetAtomicInt(&c->decoded);
    const float step_out = fade_step(NARRATION_FADE_OUT), step_in = fade_step(NARRATION_FADE_IN);
    for (int i = 0; i < frames; i++) {
        if (n->paused) {
            n->pause_gain -= step_out;
            if (n->pause_gain <= 0.0f) {
                n->pause_gain = 0.0f;
                return;   /* held: the position stays */
            }
        } else if (n->pause_gain < 1.0f) {
            n->pause_gain = SDL_min(n->pause_gain + step_out, 1.0f);
        }
        if (p->pos >= decoded) {
            if (complete) p->done = true;   /* the clip's end */
            return;                         /* (or the decoder is behind: silence, and wait for it) */
        }
        if (p->gain < 1.0f) p->gain = SDL_min(p->gain + step_in, 1.0f);
        /* The last frames fall to silence, so a clip cut off mid-sound does not click. */
        const float tail = complete ? SDL_min((float)(decoded - p->pos) * step_out, 1.0f) : 1.0f;
        const float g = p->gain * n->pause_gain * tail * scale;
        out[i * 2 + 0] += (float)c->frames[p->pos * 2 + 0] * g;
        out[i * 2 + 1] += (float)c->frames[p->pos * 2 + 1] * g;
        p->pos++;
    }
}

void narration_mix(Narration *n, float *out, int frames, float volume)
{
    const float scale = volume / 32768.0f;   /* 16-bit -> -1..1, then the volume */
    for (int i = 0; i < NARRATION_FADING; i++) mix_fading(&n->out[i], out, frames, scale);
    mix_speaking(n, out, frames, scale);
}
