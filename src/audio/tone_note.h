/* =============================================================================
 * audio/tone_note.h: a NOTE of a few pure tones, played live through a
 * host's mixer
 *
 * WHAT. A world that can be heard (a plucked string, a struck bar, a rising
 * chirp) hands over a NOTE every tick: a few pure tones (TonePartial), each
 * a frequency, a size when struck and a fade, and a count that rises when a
 * new note starts. A TonePlayer plays it through ONE LIVE SOURCE of the
 * host's mixer (audio/host_audio.h), made the first time a note sounds and
 * kept for the program's life.
 *
 *   - a TONE is amp cos(2 pi hz t) e^(-fade t), t the REAL seconds since the
 *     note was struck: all the tones start together, at the top of their
 *     swing (as a released string's do);
 *   - 'strike' is a count the world raises when a new note starts (a string
 *     let go): every tone then starts again at t = 0 (as it does when the
 *     world is started again: the 'run' tone_player_tick is given). While it
 *     is the same, a change to a tone's numbers is taken smoothly from where
 *     the note is (a world may lower 'amp' as its own friction drains it);
 *   - 'amp' is a share of full scale: the tones together should stay under
 *     about 0.7. 'fade' 0: no fading of its own;
 *   - no note (NULL): silence, faded out in a few milliseconds.
 *
 * HOW. The mixer pulls samples on the AUDIO THREAD, so the two threads
 * share nothing but the note's numbers, handed over without a lock (the
 * host's rule: no lock in a live source's callback):
 *   - the main thread writes the note into 'shared' between two raises of
 *     a SEQUENCE number (odd while it writes);
 *   - the audio thread, at the start of each chunk, copies 'shared' and
 *     keeps the copy only if the sequence was even and the same before and
 *     after (else it plays on with the copy it had: one chunk late, which
 *     is harmless);
 *   - everything else the audio thread keeps for itself: the time since
 *     the strike, each tone's phase and size, the on/off level.
 * THE SOUND of a chunk: each tone amp cos(2 pi hz t) e^(-fade t); its size
 * ramped across the chunk from where the last one ended (a world that lowers
 * 'amp' is heard to fade, not to step); a strike starts every tone at the
 * top of its swing with a 2 ms rise (no click); silence comes over 10 ms,
 * and sound again (the same note) too. A tone's FREQUENCY changed while the
 * note is the same is glided across the chunk too, its phase carried on (no
 * click): a world that sets 'hz' anew every tick is heard as a smooth sweep
 * (a chirp rising in pitch).
 *
 * Ownership: a TonePlayer starts zeroed (no source yet) and must outlive the
 * host's audio (keep it in static or long-lived state), so the source's
 * 'ctx' stays good until host_audio_shutdown takes the source out. It owns
 * nothing to free.
 *
 * Example:
 *     static TonePlayer player;                                   // zeroed
 *     ToneNote note = { .strike = plucks, .count = 1 };
 *     note.tone[0] = (TonePartial){ .hz = 440.0f, .amp = 0.3f, .fade = 0.8f };
 *     tone_player_tick(&player, &host->audio, &note, restarts);   // each tick; NULL: silence
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/host_audio.h"

/* The most tones a note holds. */
enum { TONE_NOTE_MAX = 32 };

/* One pure tone of a note. */
typedef struct TonePartial {
    float hz;            /* the tone's frequency, Hz (above 20 kHz or not a number: left out) */
    float amp;           /* its size when struck, a share of full scale (negative: it starts at the bottom of its swing) */
    float fade;          /* how fast it dies: its size falls as e^(-fade t), 1/s of real time */
} TonePartial;

/* A note: the tones that sound together, and which strike it is. */
typedef struct ToneNote {
    unsigned    strike;  /* raised by the world when a new note starts */
    int         count;   /* tones used, 0 .. TONE_NOTE_MAX */
    TonePartial tone[TONE_NOTE_MAX];
} ToneNote;

/* The player: the hand-over between the two threads and the audio thread's own numbers (HOW, above). */
typedef struct TonePlayer {
    HostAudio    *audio;        /* BORROWED: the mixer the source was added to */
    int           source;       /* its live source's number ... */
    bool          added;        /* ... once added (false: no source yet; a zeroed TonePlayer) */
    /* THE HAND-OVER (above): written by the main thread, copied by the audio thread. */
    SDL_AtomicInt seq;          /* odd while 'shared' is being written */
    ToneNote      shared;
    bool          shared_on;    /* 'shared' is to be played (false: silence) */
    int           shared_run;   /* the world's run it belongs to */
    /* THE AUDIO THREAD'S OWN (the test calls tone_player_pull itself, with no audio thread). */
    ToneNote      note;         /* the last whole copy */
    bool          note_on;
    bool          struck;       /* a note has been struck */
    unsigned      strike;       /* ... which one, in which run */
    int           run;
    double        t;            /* real seconds since it was struck */
    double        phase[TONE_NOTE_MAX];   /* each tone's phase, in turns (0 .. 1) */
    float         size[TONE_NOTE_MAX];    /* each tone's size where the last chunk ended */
    float         hz[TONE_NOTE_MAX];      /* ... and its frequency there (a change is glided across the next chunk) */
    float         level;        /* the whole note's gain, 0 .. 1, ramped on and off */
} TonePlayer;

/* Once a tick, on the main thread: what the world sounds like now ('note';
 * NULL: silence). 'run' counts the world's starts (the caller's): a new
 * run is a new note whatever its strike, since a world started again counts
 * its strikes from zero. The first note makes the live source in 'audio'
 * (nothing when the host has no sound: a test, no device). */
void tone_player_tick(TonePlayer *s, HostAudio *audio, const ToneNote *note, int run);

/* The live source's callback (audio/mixer.h, MixerLiveFn): 'frames' mono
 * samples ADDED into 'mono' (the mixer zeroes it first; a caller pulling by
 * hand zeroes it too). On the audio thread; public for the test, which calls
 * it with no audio thread running. */
void tone_player_pull(void *ctx, float *mono, int frames);
