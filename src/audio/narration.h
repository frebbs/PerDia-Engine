/* =============================================================================
 * audio/narration.h: the VOICE channel, one spoken clip at a time
 *
 * A program that explains itself aloud plays NARRATION: one Ogg Vorbis file
 * after another, never two at once. This is that channel, of the mixer
 * core (audio/mixer.h: a game's and a host's sound both have it). Starting a clip while one
 * speaks REPLACES it: the old one fades out in a hundredth of a second (a
 * sound cut off dead is heard as a click) while the new one starts. A fade
 * once begun always runs to its end: a stop and a play in the same frame,
 * two stops, or three clips started within the fade each leave the clips
 * before them fading (up to NARRATION_FADING at once). It can
 * be stopped, paused and resumed (with the same short fade), and asked
 * whether it is playing, how far in it is and how long the clip is.
 *
 * DECODING NEVER STALLS A FRAME. Reading a file and decoding 40 seconds of
 * Vorbis takes a tenth of a second or more, so narration_play does neither:
 * it only checks the file is there (one question to the file system) and
 * hands the path to a WORKER THREAD, as audio/music_file.h does for music.
 * The worker opens the file, learns its length, allocates the whole clip's
 * buffer (16-bit stereo at the mixer's rate: 40 s is 7.7 MB) and fills it a
 * chunk at a time; the mixer plays the part that is decoded already, so the
 * voice starts within a few milliseconds and the decoder, many times faster
 * than playback, stays ahead. A file of any sample rate, mono or stereo, is
 * converted to the mixer's format on the worker (an SDL_AudioStream used as
 * a converter: it needs no sound device).
 *
 * THREE THREADS touch a clip, and the rules that keep them apart:
 *   the MAIN thread makes a clip, decides what plays (play, stop, pause)
 *     and frees clips: every change to what the mixer plays is made while
 *     holding the MIXER'S LOCK (the SDL audio stream's, handed to
 *     narration_start), so the audio thread never sees half a change;
 *   the AUDIO thread (narration_mix, called by the mixer inside that lock)
 *     only reads samples and moves the play position on;
 *   the WORKER writes samples and then publishes how many are there
 *     through an ATOMIC counter (a number written and read whole, in order,
 *     by any thread without a lock): the audio thread reads the counter and
 *     never a sample past it.
 * A clip is freed by the main thread only when BOTH others are done with
 * it: the mixer no longer points at it (taken out under the lock) and the
 * worker has said it will not touch it again (an atomic flag). Until then
 * it waits in a list; narration_update frees what it can, once a frame.
 *
 * THE CLOCK BEHIND "PLAYING". A clip's end is noticed by the mix. If the
 * sound card stops asking for sound (the device was unplugged and there is
 * no other), the mix never runs and the clip would be "playing" for ever: a
 * program that waits for its narration to end would hang. So the questions
 * also look at the real clock: a clip cannot be playing for longer than its
 * own length plus NARRATION_STALL_MARGIN seconds after it was started, the
 * time it was paused not counted. Past that narration_playing is false, the
 * position and length are 0, and narration_update takes the clip away. (It
 * holds for a mix pulled by hand too: a caller that pulls sound slower
 * than it would play loses the clip the same way.)
 *
 * A MISSING FILE IS NOT AN ERROR: narration_play returns false, the channel
 * goes quiet (whatever spoke is stopped, with its fade) and nothing is
 * logged; a host ships its words as text first and the recordings follow. A
 * file that is there but is not Ogg Vorbis is logged once by the worker and
 * the clip ends at once.
 *
 * Ownership: the Narration is embedded by its mixer, which calls
 * narration_start after opening its stream and narration_shutdown after
 * closing it. It OWNS its thread, lock, condition and every clip. All
 * functions run on the main thread except narration_speaking and
 * narration_mix (the audio thread, or a test pulling the mix by hand). This
 * file depends on no game: it is in the library 'perdia'.
 *
 * Example (from audio/mixer.c and audio/host_audio.c):
 *     (void)narration_start(&m->voice, m->stream);   // after the stream is open (NULL: no audio thread)
 *     return narration_play(&a->mix.voice, path);    // false: no such file, stay silent
 *     narration_update(&m->voice);                   // once a frame: frees finished clips
 *     narration_mix(&m->voice, m->bus, frames, m->voice_volume);   // the audio thread, inside the stream's lock
 *     narration_shutdown(&m->voice);                 // after the stream is destroyed
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* The fades, in seconds: a clip replaced, stopped or paused falls silent in
 * NARRATION_FADE_OUT (and a resumed one comes back as fast); a clip
 * starting rises in NARRATION_FADE_IN. Short enough not to be heard as a
 * fade, long enough not to be heard as a click. */
#define NARRATION_FADE_OUT 0.012f
#define NARRATION_FADE_IN  0.004f

/* How many clips may be fading out at once (a fourth replacement within a
 * hundredth of a second cuts the quietest of them), and how long past its
 * own length a clip may still count as playing (THE CLOCK above). */
enum { NARRATION_FADING = 4 };
#define NARRATION_STALL_MARGIN 2.0f

/* The longest clip kept, in seconds (five minutes: 58 MB); a longer file
 * is cut there, with a log line. */
#define NARRATION_MAX_SECONDS 300

/* One clip being decoded or played: defined in narration.c (only it looks inside). */
typedef struct NarrationClip NarrationClip;

/* A clip as the mixer plays it. Changed only under the mixer's lock. */
typedef struct NarrationPlay {
    NarrationClip *clip;   /* OWNED by the Narration (freed by narration_update, never by the audio thread); NULL: none */
    int            pos;    /* the next frame to play */
    float          gain;   /* the fade: rises to 1 after the start, falls to 0 when replaced or stopped */
    bool           done;   /* set by the audio thread: ended (or faded out); the main thread then takes the clip away */
} NarrationPlay;

/* The channel. Zeroed (or after narration_shutdown) it is "not started":
 * every function is then safe and does nothing. */
typedef struct Narration {
    SDL_AudioStream *lock;        /* BORROWED: the mixer's stream, whose lock guards 'now', 'out' and the pause; NULL: no audio thread */
    SDL_Thread      *thread;      /* OWNED: the decoder, joined by narration_shutdown; NULL: not started */
    SDL_Mutex       *mutex;       /* OWNED: guards 'quit' and 'job' between the main thread and the worker */
    SDL_Condition   *wake;        /* OWNED: the worker sleeps on it until there is a job */
    bool             quit;        /* main -> worker: stop (under mutex) */
    NarrationClip   *job;         /* main -> worker: the clip to decode next, or NULL (under mutex) */
    NarrationPlay    now;         /* the clip that speaks (under the mixer's lock) */
    NarrationPlay    out[NARRATION_FADING];   /* the ones before it, fading out (under the mixer's lock) */
    bool             paused;      /* the voice is held where it is (under the mixer's lock) */
    float            pause_gain;  /* the pause's own fade, 0 held .. 1 speaking (audio thread) */
    NarrationClip   *retired;     /* clips nobody plays any more, waiting for the worker to let go (main thread only) */
    /* THE CLOCK (main thread only), in SDL_GetTicksNS nanoseconds: */
    Uint64           started_ns;      /* when the clip that speaks was started */
    Uint64           paused_ns;       /* how long it has been paused since, pauses that ended */
    Uint64           pause_began_ns;  /* when the pause it is in began (while 'paused') */
} Narration;

/* Zeroes '*n' and starts the decoder thread. 'lock' is the mixer's stream
 * (BORROWED until narration_shutdown; its lock is taken round every change
 * the audio thread could see), or NULL when no audio thread runs (a test
 * that calls narration_mix itself). False (logged) if the thread could not
 * be made: the channel then stays not started (zeroed), and every function
 * below is a plain no-op on it, touching nothing. */
bool narration_start(Narration *n, SDL_AudioStream *lock);

/* Stops the decoder (a decode in progress is cancelled within a chunk),
 * frees every clip and zeroes '*n'. Call it AFTER the mixer's stream is
 * destroyed, so the audio thread cannot be reading a clip. Safe on a zeroed
 * Narration. */
void narration_shutdown(Narration *n);

/* Plays the Ogg Vorbis file 'path' (only read; absolute, or relative to
 * the executable's folder: core/paths.h) from its start, replacing what
 * speaks (which fades out). True when the file is there and the decoder
 * has it; false, with the channel stopped, when there is no such file, the
 * channel is not started, or there is no memory. Never waits for the disk
 * or the decoder. */
bool narration_play(Narration *n, const char *path);

/* Stops the voice (it fades out). Nothing when none speaks. */
void narration_stop(Narration *n);

/* Holds the voice where it is ('paused' true) or lets it go on (false),
 * with the short fade both ways. Kept only while a clip is there: a new
 * clip always starts speaking. */
void narration_pause(Narration *n, bool paused);

/* Is there a clip that has not ended? (A paused clip counts: it will go
 * on.) False once it has played to its end, was stopped, could not be
 * decoded, or has been "playing" longer than its length and the margin
 * allow (THE CLOCK above: the sound card stopped asking). */
bool narration_playing(Narration *n);

/* Is the voice held by narration_pause? */
bool narration_paused(Narration *n);

/* How far into the clip the voice is, in seconds (0 with no clip). */
float narration_position(Narration *n);

/* How long the clip is, in seconds: 0 with no clip, and for the first few
 * milliseconds after narration_play, until the worker has opened the file. */
float narration_length(Narration *n);

/* Is the whole clip decoded (or is there none)? The mixer never needs to
 * ask (it plays what is there); a test waits on it so its numbers do not
 * depend on the decoder's speed. */
bool narration_decoded(Narration *n);

/* Once a frame: takes ended clips away from the mixer and frees every clip
 * both other threads have let go of. Cheap when there is nothing to do. */
void narration_update(Narration *n);

/* THE AUDIO THREAD's (the mixer calls them inside its lock; a test with no
 * audio thread calls them directly). narration_speaking: is the voice
 * sounding or about to (a clip not ended and not paused)? What a duck
 * (audio/duck.h) listens to. narration_mix ADDS 'frames' stereo frames of
 * the voice, times 'volume', to 'out' (frames x 2 floats, the caller's) and
 * moves the clip on; while the decoder is behind it adds silence and waits. */
bool narration_speaking(const Narration *n);
void narration_mix(Narration *n, float *out, int frames, float volume);
