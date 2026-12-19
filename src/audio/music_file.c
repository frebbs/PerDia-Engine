/* =============================================================================
 * audio/music_file.c: music files streamed through rings (see music_file.h)
 *
 * Three parts:
 *   THE SOURCE   a file's decoder (and its layer's): opened, read a chunk at
 *                a time, looped, converted to the mixer's rate. The
 *                worker's alone.
 *   THE RING     writing (the worker) and reading (the audio thread).
 *   THE POOL     the slots, the worker thread, and the main thread's calls.
 * ============================================================================= */

#include "audio/music_file.h"

#include <limits.h>             /* INT_MAX */
#include "audio/audio_out.h"    /* AUDIO_SAMPLE_RATE */

/* stb_vorbis's declarations only; its code is compiled in
 * audio/stb_vorbis_impl.c, with the same settings. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"   /* NOLINT(bugprone-suspicious-include): the header part of a single-file library */

/* A slot's life (music_file.h). */
enum { SLOT_FREE, SLOT_OPEN, SLOT_CLOSING };

enum {
    CHUNK      = 1024,                  /* source frames decoded at a time */
    RING_MASK  = MUSIC_FILE_RING - 1,   /* frame counter -> place in the ring */
    QUAD       = 4,                     /* floats a frame in a ring: track L R, layer L R */
    QUAD_BYTES = QUAD * (int)sizeof(float),
    WAKE_MS    = 5,                     /* how often a streaming worker looks at the rings (a ring lasts 341 ms) */
};
_Static_assert((MUSIC_FILE_RING & RING_MASK) == 0, "the ring's length is a power of two");

/* ---- The source (the worker's alone) ------------------------------------------------ */

struct MusicFileSource {
    void            *bytes, *layer_bytes;    /* OWNED: the compressed files; stb_vorbis reads from them */
    stb_vorbis      *v, *lv;                 /* OWNED: the decoders (lv NULL: no layer) */
    int              channels, layer_channels;
    int              pos, start, end;        /* source frames: the next to decode, the loop's two ends */
    bool             loop;
    bool             drained;                /* the converter was flushed at the end of the track */
    SDL_AudioStream *conv;                   /* OWNED: the file's rate -> the mixer's; NULL when they agree */
    float            quad[CHUNK * QUAD];     /* the chunk decoded, both files frame for frame */
    float            raw[CHUNK * 2];         /* one decoder's floats (1 or 2 channels) */
};

static void close_source(MusicFileSource *s)
{
    if (s == NULL) return;
    if (s->v != NULL) stb_vorbis_close(s->v);
    if (s->lv != NULL) stb_vorbis_close(s->lv);
    SDL_free(s->bytes);   /* after the decoders: they read from these */
    SDL_free(s->layer_bytes);
    SDL_DestroyAudioStream(s->conv);   /* safe on NULL */
    SDL_free(s);
}

/* Reads 'path' whole (compressed) into '*bytes' (OWNED by the caller) and
 * opens a decoder on it; NULL when it cannot. */
static stb_vorbis *open_vorbis(const char *path, void **bytes, stb_vorbis_info *info)
{
    size_t size = 0;
    *bytes = SDL_LoadFile(path, &size);
    if (*bytes == NULL || size > (size_t)INT_MAX) return NULL;
    int error = 0;
    stb_vorbis *v = stb_vorbis_open_memory(*bytes, (int)size, &error, NULL);
    if (v != NULL) *info = stb_vorbis_get_info(v);
    if (v != NULL && (info->channels < 1 || info->sample_rate == 0)) {
        stb_vorbis_close(v);
        v = NULL;
    }
    return v;
}

/* A file's length in frames, kept to what an int holds. */
static int length_of(stb_vorbis *v)
{
    const unsigned int n = stb_vorbis_stream_length_in_samples(v);
    return n > (unsigned int)INT_MAX ? INT_MAX : (int)n;
}

/* Opens the slot's file (and layer) for streaming; NULL (logged) when it cannot. */
static MusicFileSource *open_source(const MusicFile *f)
{
    MusicFileSource *s = SDL_calloc(1, sizeof *s);   /* zeroed: every pointer NULL, close_source safe at once */
    if (s == NULL) return NULL;
    stb_vorbis_info info, layer_info;
    s->v = open_vorbis(f->path, &s->bytes, &info);
    if (s->v == NULL) {
        SDL_Log("Music %s could not be read as Ogg Vorbis", f->path);
        close_source(s);
        return NULL;
    }
    s->channels = SDL_min(info.channels, 2);   /* more than stereo: its first two channels */
    int length = length_of(s->v);
    if (f->layer[0] != '\0') {
        s->lv = open_vorbis(f->layer, &s->layer_bytes, &layer_info);
        if (s->lv != NULL && layer_info.sample_rate != info.sample_rate) {
            SDL_Log("Music %s: its layer is at another rate, and is not used", f->path);
            stb_vorbis_close(s->lv);
            s->lv = NULL;
        }
        if (s->lv != NULL) {
            s->layer_channels = SDL_min(layer_info.channels, 2);
            length = SDL_min(length, length_of(s->lv));   /* the shorter of the two: both loop together */
        }
    }
    s->end = (f->loop_end > 0 && f->loop_end < length) ? f->loop_end : length;
    s->start = (f->loop_start > 0 && f->loop_start < s->end) ? f->loop_start : 0;
    s->loop = f->loop;
    if ((int)info.sample_rate != AUDIO_SAMPLE_RATE) {
        const SDL_AudioSpec from = { .format = SDL_AUDIO_F32, .channels = QUAD, .freq = (int)info.sample_rate };
        const SDL_AudioSpec to = { .format = SDL_AUDIO_F32, .channels = QUAD, .freq = AUDIO_SAMPLE_RATE };
        s->conv = SDL_CreateAudioStream(&from, &to);
        if (s->conv == NULL) {
            SDL_Log("Music %s: no converter from %u Hz: %s", f->path, info.sample_rate, SDL_GetError());
            close_source(s);
            return NULL;
        }
    }
    return s;
}

/* Decodes 'frames' frames from 'v' ('channels' of them) into the quad
 * chunk at 'offset' (0: the track's pair, 2: the layer's); mono becomes
 * both sides. Returns how many it got. */
static int read_into(MusicFileSource *s, stb_vorbis *v, int channels, int frames, int offset)
{
    const int got = stb_vorbis_get_samples_float_interleaved(v, channels, s->raw, frames * channels);
    for (int i = 0; i < got; i++) {
        s->quad[i * QUAD + offset + 0] = s->raw[i * channels];
        s->quad[i * QUAD + offset + 1] = s->raw[i * channels + channels - 1];   /* mono: the same sample */
    }
    return got;
}

/* Puts both decoders at source frame 'frame'. */
static bool seek_to(MusicFileSource *s, int frame)
{
    const bool ok = stb_vorbis_seek(s->v, (unsigned int)frame) != 0;
    const bool layer_ok = s->lv == NULL || stb_vorbis_seek(s->lv, (unsigned int)frame) != 0;
    s->pos = frame;
    return ok && layer_ok;
}

/* The next source frames into s->quad: at most 'most'. At the loop's end
 * the decoders go back to its start, so the frames run on without a gap.
 * 0: the end of a track that does not loop (or a file that cannot go on). */
static int decode(MusicFileSource *s, int most)
{
    for (int tries = 0; tries < 2; tries++) {
        if (s->pos >= s->end) {
            if (!s->loop || s->end <= s->start || !seek_to(s, s->start)) return 0;
        }
        const int want = SDL_min(most, s->end - s->pos);
        const int got = read_into(s, s->v, s->channels, want, 0);
        if (got > 0) {
            const int layer_got = s->lv != NULL ? read_into(s, s->lv, s->layer_channels, got, 2) : 0;
            for (int i = layer_got; i < got; i++) s->quad[i * QUAD + 2] = s->quad[i * QUAD + 3] = 0.0f;
            s->pos += got;
            return got;
        }
        s->end = s->pos;   /* the file ends before it said it would: its end is here */
    }
    return 0;
}

/* ---- The ring ---------------------------------------------------------------------- */

/* Frames the worker may write now. 'written' is its own (relaxed is
 * enough); 'read' is the audio thread's: acquire, so the frames it has
 * read are really done with before they are written over. */
static int ring_space(MusicFile *f)
{
    const unsigned int w = atomic_load_explicit(&f->written, memory_order_relaxed);
    const unsigned int r = atomic_load_explicit(&f->read, memory_order_acquire);
    return MUSIC_FILE_RING - (int)(w - r);   /* unsigned difference: right across a wrap */
}

/* Copies 'frames' frames between a ring and a flat buffer, from frame
 * counter 'at', in at most two pieces (the ring's end, then its start).
 * 'to_ring': which way. */
static void ring_copy(float *ring, float *flat, unsigned int at, int frames, bool to_ring)
{
    const int first = SDL_min(frames, MUSIC_FILE_RING - (int)(at & RING_MASK));
    float *place = ring + (size_t)(at & RING_MASK) * QUAD;
    SDL_memcpy(to_ring ? place : flat, to_ring ? flat : place, (size_t)first * QUAD_BYTES);
    if (first < frames) {
        float *rest = flat + (size_t)first * QUAD;
        SDL_memcpy(to_ring ? ring : rest, to_ring ? rest : ring, (size_t)(frames - first) * QUAD_BYTES);
    }
}

/* Writes 'frames' frames, then publishes them (release: the samples are
 * in the ring before the audio thread can see the new count). */
static void ring_put(MusicFile *f, float *quad, int frames)
{
    const unsigned int w = atomic_load_explicit(&f->written, memory_order_relaxed);
    ring_copy(f->ring, quad, w, frames, true);
    atomic_store_explicit(&f->written, w + (unsigned int)frames, memory_order_release);
}

int music_file_read(MusicFile *f, float *quad, int frames)
{
    const unsigned int r = atomic_load_explicit(&f->read, memory_order_relaxed);   /* our own */
    const unsigned int w = atomic_load_explicit(&f->written, memory_order_acquire);
    const int n = SDL_min(frames, (int)(w - r));
    if (n <= 0) return 0;
    ring_copy(f->ring, quad, r, n, false);
    atomic_store_explicit(&f->read, r + (unsigned int)n, memory_order_release);   /* the space is the worker's again */
    return n;
}

bool music_file_has_sound(MusicFile *f)
{
    const int status = atomic_load_explicit(&f->status, memory_order_acquire);   /* first: then 'written' is final if ended */
    const unsigned int w = atomic_load_explicit(&f->written, memory_order_acquire);
    return status >= MUSIC_FILE_ENDED || w != atomic_load_explicit(&f->read, memory_order_relaxed);
}

bool music_file_finished(MusicFile *f)
{
    const int status = atomic_load_explicit(&f->status, memory_order_acquire);
    const unsigned int w = atomic_load_explicit(&f->written, memory_order_acquire);
    return status >= MUSIC_FILE_ENDED && w == atomic_load_explicit(&f->read, memory_order_relaxed);
}

bool music_file_layered(MusicFile *f)
{
    return atomic_load_explicit(&f->layered, memory_order_acquire) != 0;
}

/* Fills the free part of the slot's ring. Through the converter: the
 * source goes in a chunk at a time, the mixer's frames come out; at the
 * track's end (no loop) the converter is flushed once for its last frames. */
static void fill(MusicFile *f)
{
    MusicFileSource *s = f->src;
    int space = ring_space(f);
    while (space > 0) {
        if (s->conv == NULL) {
            const int got = decode(s, space);
            if (got == 0) break;
            ring_put(f, s->quad, got);
            space -= got;
            continue;
        }
        const int ready = SDL_GetAudioStreamAvailable(s->conv) / QUAD_BYTES;
        if (ready > 0) {
            const int want = SDL_min(SDL_min(space, ready), CHUNK);
            const int got = SDL_GetAudioStreamData(s->conv, s->quad, want * QUAD_BYTES) / QUAD_BYTES;
            if (got <= 0) break;
            ring_put(f, s->quad, got);
            space -= got;
            continue;
        }
        if (s->drained) break;
        const int got = decode(s, CHUNK);
        if (got > 0) {
            if (!SDL_PutAudioStreamData(s->conv, s->quad, got * QUAD_BYTES)) break;
        } else {
            SDL_FlushAudioStream(s->conv);   /* the end: the frames it held back for the resampler */
            s->drained = true;
        }
    }
    /* The end: nothing more will come (the converter's last frames are in the ring). */
    const bool converted_out = s->conv == NULL || (s->drained && SDL_GetAudioStreamAvailable(s->conv) == 0);
    if (space > 0 && converted_out) atomic_store_explicit(&f->status, MUSIC_FILE_ENDED, memory_order_release);
}

/* ---- The pool ---------------------------------------------------------------------- */

/* One slot's turn in a pass of the worker. True while it streams. */
static bool pump_slot(MusicFiles *p, MusicFile *f)
{
    SDL_LockMutex(p->mutex);
    const int state = f->state;   /* the path and the loop were written before OPEN, under this mutex: safe to read after */
    SDL_UnlockMutex(p->mutex);
    if (state == SLOT_CLOSING) {
        close_source(f->src);
        f->src = NULL;
        SDL_LockMutex(p->mutex);
        f->state = SLOT_FREE;   /* only here: the slot may be claimed again */
        SDL_UnlockMutex(p->mutex);
        return false;
    }
    if (state != SLOT_OPEN) return false;
    int status = atomic_load_explicit(&f->status, memory_order_relaxed);   /* only this thread writes it */
    if (f->src == NULL && status == MUSIC_FILE_STARTING) {
        f->src = open_source(f);
        status = f->src != NULL ? MUSIC_FILE_STREAMING : MUSIC_FILE_FAILED;
        atomic_store_explicit(&f->layered, f->src != NULL && f->src->lv != NULL, memory_order_release);
        atomic_store_explicit(&f->status, status, memory_order_release);
    }
    if (status != MUSIC_FILE_STREAMING) return false;
    fill(f);
    return atomic_load_explicit(&f->status, memory_order_relaxed) == MUSIC_FILE_STREAMING;
}

bool music_files_pump(MusicFiles *p)
{
    if (!p->started) return false;
    bool streaming = false;
    for (int i = 0; i < MUSIC_FILE_SLOTS; i++) streaming = pump_slot(p, &p->file[i]) || streaming;
    return streaming;
}

/* The worker: a pass whenever it is woken, and every WAKE_MS while a ring
 * streams (the audio thread never wakes it: signalling may take a lock).
 * 'pending' (set with every wake) keeps a wake that came during a pass
 * from being lost: the worker then makes another pass instead of sleeping. */
static int SDLCALL worker_main(void *data)
{
    MusicFiles *p = data;   /* the pointer given to SDL_CreateThread */
    SDL_LockMutex(p->mutex);
    while (!p->quit) {
        p->pending = false;
        SDL_UnlockMutex(p->mutex);
        const bool streaming = music_files_pump(p);
        SDL_LockMutex(p->mutex);
        if (p->quit || p->pending) continue;
        if (streaming) {
            (void)SDL_WaitConditionTimeout(p->wake, p->mutex, WAKE_MS);
        } else {
            SDL_WaitCondition(p->wake, p->mutex);   /* gives the mutex up while asleep, has it again on waking */
        }
    }
    SDL_UnlockMutex(p->mutex);
    return 0;
}

bool music_files_start(MusicFiles *p, bool thread)
{
    SDL_memset(p, 0, sizeof *p);
    p->mutex = SDL_CreateMutex();
    p->wake = SDL_CreateCondition();
    bool ok = p->mutex != NULL && p->wake != NULL;
    for (int i = 0; i < MUSIC_FILE_SLOTS && ok; i++) {
        p->file[i].ring = SDL_malloc((size_t)MUSIC_FILE_RING * QUAD_BYTES);
        ok = p->file[i].ring != NULL;
    }
    p->started = ok;
    if (ok && thread) {
        p->thread = SDL_CreateThread(worker_main, "music", p);
        ok = p->thread != NULL;
    }
    if (!ok) {
        SDL_Log("Music streaming unavailable (no music will play): %s", SDL_GetError());
        music_files_stop(p);
    }
    return ok;
}

void music_files_stop(MusicFiles *p)
{
    if (p->thread != NULL) {
        SDL_LockMutex(p->mutex);
        p->quit = true;
        SDL_SignalCondition(p->wake);
        SDL_UnlockMutex(p->mutex);
        SDL_WaitThread(p->thread, NULL);   /* a pass in progress finishes first */
    }
    for (int i = 0; i < MUSIC_FILE_SLOTS; i++) {
        close_source(p->file[i].src);
        SDL_free(p->file[i].ring);   /* SDL_free(NULL) does nothing */
    }
    if (p->wake != NULL) SDL_DestroyCondition(p->wake);
    if (p->mutex != NULL) SDL_DestroyMutex(p->mutex);
    SDL_memset(p, 0, sizeof *p);
}

MusicFile *music_files_open(MusicFiles *p, const char *path, const char *layer, int loop_start, int loop_end, bool loop)
{
    if (!p->started || path == NULL || SDL_strlen(path) >= MUSIC_FILE_PATH) return NULL;
    if (layer != NULL && SDL_strlen(layer) >= MUSIC_FILE_PATH) layer = NULL;
    MusicFile *f = NULL;
    SDL_LockMutex(p->mutex);
    for (int i = 0; i < MUSIC_FILE_SLOTS && f == NULL; i++) {
        if (p->file[i].state == SLOT_FREE) f = &p->file[i];
    }
    if (f != NULL) {
        SDL_strlcpy(f->path, path, sizeof f->path);
        SDL_strlcpy(f->layer, layer != NULL ? layer : "", sizeof f->layer);
        f->loop_start = loop_start;
        f->loop_end = loop_end;
        f->loop = loop;
        /* A free slot is nobody's: the worker let go of it, no deck reads it. */
        atomic_store_explicit(&f->written, 0u, memory_order_relaxed);
        atomic_store_explicit(&f->read, 0u, memory_order_relaxed);
        atomic_store_explicit(&f->status, MUSIC_FILE_STARTING, memory_order_relaxed);
        atomic_store_explicit(&f->layered, 0, memory_order_relaxed);
        f->state = SLOT_OPEN;
        p->pending = true;
        SDL_SignalCondition(p->wake);
    }
    SDL_UnlockMutex(p->mutex);
    return f;
}

void music_files_close(MusicFiles *p, MusicFile *f)
{
    if (!p->started || f == NULL) return;
    SDL_LockMutex(p->mutex);
    if (f->state == SLOT_OPEN) f->state = SLOT_CLOSING;
    p->pending = true;
    SDL_SignalCondition(p->wake);
    SDL_UnlockMutex(p->mutex);
}
