/* =============================================================================
 * audio/music_file.h: MUSIC FILES STREAMED, decoded a little ahead of where
 * they play
 *
 * A music track is minutes long: decoded whole it is tens of megabytes and
 * seconds of work. So a file track is decoded as it plays: a WORKER thread
 * keeps a RING (a circular buffer of MUSIC_FILE_RING frames, a third of a
 * second) filled ahead of the mixer, which takes frames from the other end.
 * The compressed file is read into memory when the track starts (an Ogg
 * file is a tenth of the size of its samples); only the ring's worth of
 * samples exists at a time.
 *
 * THE FORMAT: Ogg Vorbis (stb_vorbis, the decoder the engine already has),
 * any sample rate, mono or stereo. A file at another rate than the mixer's
 * goes through a converter (an SDL_AudioStream) that is never flushed at a
 * loop, so the loop is as seamless converted as in the file. No other
 * format is read.
 *
 * Each frame in a ring is FOUR floats: the track's left and right, then
 * its LAYER's (0 without one), decoded frame for frame together.
 *
 * THE RING between two threads, without a lock: two counters of frames,
 * 'written' (only the worker adds to it) and 'read' (only the audio thread
 * adds to it). The worker writes frames into the free part, then publishes
 * the new 'written' (an atomic store with RELEASE order: every write before
 * it is seen by whoever reads the counter with ACQUIRE order); the audio
 * thread reads 'written' (acquire), copies frames up to it, then publishes
 * 'read' (release), which tells the worker that space is free. Neither ever
 * waits for the other. The counters are unsigned and only ever grow:
 * 'written - read' is right even after they wrap past 2^32.
 *
 * A SLOT's life (MusicFile.state, changed under the pool's mutex):
 *   FREE -> OPEN     the main thread claims it (music_files_open) and resets
 *                    its counters: nothing else touches a free slot;
 *   OPEN             the worker opens the file, then keeps the ring full;
 *   OPEN -> CLOSING  the main thread lets go (music_files_close), AFTER the
 *                    mixer's deck no longer points at it (taken out under
 *                    the stream's lock: the audio thread is not reading);
 *   CLOSING -> FREE  the worker closes the decoder and frees the file.
 * Only the worker ever sets FREE, so a slot is never claimed while the
 * worker still works on it. The worker never takes the stream's lock and
 * the audio thread never takes the pool's mutex: no wait between them.
 *
 * Ownership: the mixer's music channel embeds one MusicFiles; it OWNS the
 * thread, the mutex, the rings and every open decoder. The main thread
 * calls start, open, close and stop; the worker (or, with no thread, the
 * caller of music_files_pump) does the decoding; the audio thread calls the
 * read side only. This file depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/mixer_music.c):
 *     *file = music_files_open(&m->music.files, full, has_layer ? layer : NULL, t->loop_start, t->loop_end, t->loop);
 *     return music_file_read(d->file, mm->source, frames);          // the audio thread
 *     for (int i = 0; i < n; i++) music_files_close(&m->music.files, let_go[i]);   // after the decks let go
 * ============================================================================= */
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <SDL3/SDL.h>

enum {
    MUSIC_FILE_RING  = 16384,   /* frames in a ring: a power of two (the index is masked), 0.34 s */
    MUSIC_FILE_SLOTS = 4,       /* files open at once: a deck each and one being let go */
    MUSIC_FILE_PATH  = 512,     /* the longest path kept */
};

/* A file's decoder: defined in music_file.c (only the worker looks inside). */
typedef struct MusicFileSource MusicFileSource;

/* What a slot's ring holds now (MusicFile.status). */
enum {
    MUSIC_FILE_STARTING,   /* not open yet */
    MUSIC_FILE_STREAMING,  /* open, frames coming */
    MUSIC_FILE_ENDED,      /* every frame written: what is in the ring is the last */
    MUSIC_FILE_FAILED,     /* could not be opened or read: no frames will come */
};

/* One slot. */
typedef struct MusicFile {
    int              state;     /* FREE, OPEN, CLOSING (music_file.c), under the pool's mutex */
    char             path[MUSIC_FILE_PATH], layer[MUSIC_FILE_PATH];   /* under the mutex; layer "" for none */
    int              loop_start, loop_end;
    bool             loop;
    MusicFileSource *src;       /* OWNED, the worker's alone; NULL: not open */
    float           *ring;      /* OWNED by the pool: MUSIC_FILE_RING x 4 floats */
    atomic_uint      written;   /* frames ever written (the worker's) */
    atomic_uint      read;      /* frames ever read (the audio thread's) */
    atomic_int       status;    /* MUSIC_FILE_*, written by the worker (release), read with acquire */
    atomic_int       layered;   /* the file has a layer: set before its first frame is published */
} MusicFile;

/* The pool. Zeroed it is not started; every function is then safe. */
typedef struct MusicFiles {
    SDL_Thread    *thread;      /* OWNED: the worker; NULL: none (pumped by hand) */
    SDL_Mutex     *mutex;       /* OWNED: guards each slot's 'state' and what it is to open */
    SDL_Condition *wake;        /* OWNED: the worker sleeps on it */
    bool           quit;        /* under the mutex: the worker is to stop */
    bool           pending;     /* under the mutex: work was asked for since the worker's last pass began */
    bool           started;
    MusicFile      file[MUSIC_FILE_SLOTS];
} MusicFiles;

/* Allocates the rings (MUSIC_FILE_SLOTS x 256 KB) and, when
 * 'thread', starts the worker. False (logged) when there is no memory: the
 * pool stays not started and every open fails. */
bool music_files_start(MusicFiles *p, bool thread);

/* Stops and joins the worker, closes every decoder and frees the rings.
 * Call after no deck reads a ring any more (the mixer's stream is
 * destroyed). Safe on a zeroed pool. */
void music_files_stop(MusicFiles *p);

/* Claims a free slot for 'path' (and 'layer', NULL or "" for none; both
 * copied, already resolved to full paths), with its loop in the file's own
 * frames ('loop_end' 0: the end). NULL when not started or no slot is free.
 * The worker opens the file on its next pass. Main thread. */
MusicFile *music_files_open(MusicFiles *p, const char *path, const char *layer, int loop_start, int loop_end, bool loop);

/* Lets the slot go: the worker closes it. The caller no longer reads it. */
void music_files_close(MusicFiles *p, MusicFile *f);

/* One pass of the worker's work: opens what was asked for, fills every
 * ring, closes what was let go. The worker loops on it; with no thread the
 * mixer calls it on its caller's thread before each chunk. True while a
 * ring is streaming (it will need more). */
bool music_files_pump(MusicFiles *p);

/* THE AUDIO THREAD's side. music_file_read copies up to 'frames' frames
 * (4 floats each) into 'quad' and returns how many there were.
 * music_file_has_sound: frames are there, or none ever will be (ended,
 * failed): what a crossfade waits for. music_file_finished: none are left
 * and none will come. */
int  music_file_read(MusicFile *f, float *quad, int frames);
bool music_file_has_sound(MusicFile *f);
bool music_file_finished(MusicFile *f);
bool music_file_layered(MusicFile *f);
