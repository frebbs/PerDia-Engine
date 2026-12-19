/* =============================================================================
 * audio/mixer.h: THE MIXER CORE that a game's sound (audio/audio.h) and a
 * host's (audio/host_audio.h) are both built on
 *
 * The sound card asks for samples from a thread of its own; a MIXER adds up
 * everything that sounds into the buffer it hands over. This is the one
 * mixer of the engine. It knows nothing of a game's list of sounds or of
 * its tuning: a FRONT owns one and adds what is its own (a game: its sounds
 * by SfxId and the tuned numbers; a host: sounds by number and its settings).
 *
 * THE CHANNELS:
 *   SOUNDS        short mono samples, played FLAT (a volume and a pan) or
 *                 PLACED (gains the front works out from a listener, gliding
 *                 so a turn never clicks, a low-pass for walls and a send to
 *                 the room's reverb); MIXER_MAX_VOICES at once;
 *   LIVE SOURCES  callbacks the mixer PULLS mono samples from;
 *   MUSIC         tracks streamed from a file, read from samples in memory
 *                 or generated, with loop points, crossfades and pause
 *                 (audio/mixer_music.h);
 *   THE VOICE     narration, one spoken clip at a time (audio/narration.h).
 *
 * THE MIX, one chunk of at most AUDIO_MIX_FRAMES frames:
 *     rest  = (sounds + placed sounds and their room + live) x SOUNDS volume
 *           + music x MUSIC volume
 *     rest  x the DUCK (audio/duck.h), while the voice speaks and is heard
 *     out   = rest + voice x VOICE volume, then x MASTER and the soft clip
 *             (audio/audio_out.h).
 * Every step is plain arithmetic in a fixed order, so the same calls give
 * the same samples, whichever front makes them (the tests compare buffers).
 * The core's own sums use no sine or other function a C library may round
 * differently, except a flat sound's pan gains (audio/sound3d.h: a cosine
 * and a sine, worked out once when it starts); a music file at another rate
 * than the mixer's also passes through SDL's converter.
 *
 * THE THREADS, and what each may touch (the whole argument is in the notes
 * of audio/mixer.c):
 *   the AUDIO thread runs mixer_mix inside the stream's LOCK (SDL takes it
 *     round the callback); it reads everything below and moves the voices,
 *     the duck, the music decks and the meters on;
 *   the MAIN thread changes what the mix reads only while holding that lock
 *     (mixer_lock), a moment at a time, so the mix never sees half a change;
 *   the voice's DECODER and the music's DECODER are threads of their own;
 *     neither ever takes the stream's lock: each hands samples to the audio
 *     thread through atomics (audio/narration.h, audio/music_file.h).
 * A live source's or a generated track's callback runs ON THE AUDIO THREAD,
 * inside the lock: quick, no allocation, no file, no log, no lock the main
 * thread might hold while it calls a mixer function, and no mixer function.
 *
 * OFFLINE. mixer_open_offline gives a mixer with no device and no threads
 * but the voice's decoder: the caller pulls samples with mixer_mix (a test;
 * a tool that writes sound to a file), and a streamed track is decoded on
 * the caller's thread just before it is mixed, so a buffer never depends on
 * how fast another thread ran. A zeroed Mixer is OFF: every function is
 * safe and does nothing.
 *
 * Ownership: a front embeds ONE Mixer. It OWNS the SDL stream, the voice
 * channel and its thread, the music decoder, its thread and its rings. A
 * sound's samples are BORROWED from the front for as long as a voice plays
 * them; a live source's and a generated track's callback and 'ctx' are
 * BORROWED until removed or stopped and the next mixer_update. All functions
 * run on the main thread except mixer_mix. This file depends on no game: it
 * is in the library 'perdia'.
 *
 * Example (from audio/host_audio.c):
 *     if (!mixer_open(&a->mix)) return false;   // logged; off
 *     (void)mixer_play(&a->mix, s->samples, s->count, clamp01(volume), pan, false);
 *     mixer_set_volumes(&a->mix, master, sounds, voice, music);
 *     mixer_update(&a->mix);                     // once a frame
 *     mixer_close(&a->mix);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/audio_out.h"
#include "audio/duck.h"
#include "audio/mixer_music.h"
#include "audio/narration.h"
#include "audio/reverb.h"

/* The pools: fixed, so the mix never allocates. */
enum {
    MIXER_MAX_VOICES  = 24,     /* sounds playing at once */
    MIXER_SAME_START  = 3,      /* copies of one sound that may start together ... */
    MIXER_SAME_WINDOW = 2400,   /* ... within this many frames of each other (50 ms) */
    MIXER_MAX_LIVE    = 4,      /* live sources at once */
};

/* A live source's callback: fill 'mono' (the mixer's 'frames' floats, all 0
 * when handed over; 'frames' at most AUDIO_MIX_FRAMES) with the next
 * samples, -1..1, at AUDIO_SAMPLE_RATE. On the AUDIO thread (above). */
typedef void (*MixerLiveFn)(void *ctx, float *mono, int frames);

/* One sound playing. A voice is FLAT (gains fixed when it starts) or PLACED
 * (the front writes targets under the lock and the mix glides to them). */
typedef struct MixerVoice {
    const float *samples;          /* BORROWED from the front: mono, 'count' of them */
    int          count;
    int          pos;              /* the next sample to play */
    Uint64       started;          /* a count of sounds started: the smallest is the oldest */
    float        gain_l, gain_r;   /* volume x pan (placed: now, gliding) */
    bool         active;           /* false: a free slot */
    bool         important;        /* given up only when every busy voice is important */
    bool         placed;           /* the fields below are used */
    bool         loop;             /* placed: starts again at its end until stopped */
    bool         fading;           /* placed: gliding to silence, then freed by the mix */
    float        target_l, target_r;        /* placed: where the gains glide to */
    float        send, target_send;         /* placed: into the room's reverb, now and where to */
    float        lowpass, target_lowpass;   /* placed: the one-pole's coefficient (1 open) */
    float        filter_y;                  /* placed: the one-pole's last output (audio thread) */
} MixerVoice;

/* One live source. */
typedef struct MixerLive {
    MixerLiveFn pull;   /* BORROWED with 'ctx' until removed; NULL: a free slot */
    void       *ctx;
    float       gain;
} MixerLive;

/* The loudest sample of each channel in the last chunk mixed, after its
 * volume (a meter for a readout; 'out' after the master and the clip). */
typedef struct MixerMeter {
    float sounds, music, voice, out;
} MixerMeter;

/* The mixer. A fixed struct, large (the room's reverb alone is 65 KB): keep
 * it in static or heap memory, not on a stack. Zeroed it is OFF. */
typedef struct Mixer {
    SDL_AudioStream *stream;      /* OWNED; NULL: no device (off, or offline) */
    bool             on;          /* opened, with a device or offline */
    bool             subsystem;   /* this Mixer started SDL's audio and will end it */
    float            master, sounds_volume, voice_volume, music_volume;   /* 0..1 each */
    AudioDuck        duck;        /* the voice's duck of the rest (audio thread steps it) */
    Narration        voice;       /* the voice channel and its decoder */
    MixerVoice       voices[MIXER_MAX_VOICES];
    Uint64           voice_counter;
    Reverb           reverb;      /* the room, on the placed voices' send */
    MixerLive        live[MIXER_MAX_LIVE];
    MixerMusic       music;       /* the decks and the streaming decoder */
    MixerMeter       meter;       /* written by the mix, read under the lock */
    /* Scratch for the audio thread, in the struct so the mix never allocates. */
    float            device_buffer[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    float            bus[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    float            send_buffer[AUDIO_MIX_FRAMES];
    float            live_buffer[AUDIO_MIX_FRAMES];
} Mixer;

/* ---- Opening and closing -------------------------------------------------------- */

/* Zeroes '*m', starts SDL's audio, opens the default playback device and
 * the threads. True: sound. False (one log line; not an error): no device,
 * '*m' is off. The volumes start at 1, the engine's duck, a dry room. */
bool mixer_open(Mixer *m);

/* The same with no device and no audio thread (OFFLINE above). */
void mixer_open_offline(Mixer *m);

/* Closes the stream FIRST (no callback runs after that), then stops the
 * music's decoder and the voice's, and frees what they own. '*m' is off
 * (zeroed) again. Safe on a zeroed Mixer. */
void mixer_close(Mixer *m);

/* Is it open (a device, or offline)? */
bool mixer_on(const Mixer *m);

/* Once a frame: frees the voice's finished clips and the music decks that
 * have ended or faded out. Nothing when off. */
void mixer_update(Mixer *m);

/* The stream's lock, round a change the mix could see; nothing without a
 * stream (offline, or off: no other thread mixes). Never held for long. */
void mixer_lock(Mixer *m);
void mixer_unlock(Mixer *m);

/* ---- Volumes, the duck, the meters ----------------------------------------------- */

/* The four volumes, each a gain clamped to 0..1 (THE MIX above). */
void mixer_set_volumes(Mixer *m, float master, float sounds, float voice, float music);

/* The duck's envelope (audio/duck.h: audio_duck_reshape's numbers): the
 * level glides from where it is to the new shape. */
void mixer_set_duck(Mixer *m, float depth, float attack, float hold, float release);

/* What the rest is multiplied by now: 1, or towards the duck's depth while
 * the voice speaks. 1 when off. */
float mixer_duck_gain(Mixer *m);

/* The meters of the last chunk mixed (all 0 when off). */
MixerMeter mixer_meter(Mixer *m);

/* ---- Sounds --------------------------------------------------------------------- */

/* A voice for 'count' samples at 'samples', zeroed but for its sound, its
 * start number and 'important': a free one, else the oldest ordinary one,
 * else the oldest. NULL (nothing changed) when MIXER_SAME_START copies of
 * the same samples began within MIXER_SAME_WINDOW frames (copies started
 * together add up in phase: only louder, and they push others out). The
 * caller holds the lock (mixer_lock), fills the rest and sets 'active' last. */
MixerVoice *mixer_take_voice_locked(Mixer *m, const float *samples, int count, bool important);

/* Plays 'count' mono samples (BORROWED until the voice ends) flat at
 * 'volume' and 'pan' -1 (left) .. +1 (right), equal power. False when off,
 * for no samples, or refused (mixer_take_voice_locked). */
bool mixer_play(Mixer *m, const float *samples, int count, float volume, float pan, bool important);

/* Stops every voice playing 'samples' (before the front frees them). */
void mixer_stop_samples(Mixer *m, const float *samples);

/* Sets the room the reverb glides to (audio/reverb.h). */
void mixer_set_room(Mixer *m, AudioRoom room);

/* THE AUDIO THREAD's part for the sounds, public for a test: ADDS every
 * voice (flat and placed, the placed ones' send through the room) to 'out'
 * ('frames' stereo frames, any number), with no volume and no clip, and
 * moves them on, freeing those that end. */
void mixer_mix_voices(Mixer *m, float *out, int frames);

/* ---- Live sources ---------------------------------------------------------------- */

/* Registers 'pull' with 'ctx' (BORROWED until removed) and 'gain' (0 or
 * more): the mix calls it for every chunk, on the audio thread. A sample
 * that is not a number is played as silence. The source's number, or -1
 * (off, no free slot, 'pull' NULL). */
int mixer_live_add(Mixer *m, MixerLiveFn pull, void *ctx, float gain);

/* The source's gain; nothing for a number that names no source. */
void mixer_live_set_gain(Mixer *m, int source, float gain);

/* Takes the source out: when this returns its callback is not running and
 * never runs again. */
void mixer_live_remove(Mixer *m, int source);

/* ---- The mix ---------------------------------------------------------------------- */

/* Fills 'out' (frames x AUDIO_CHANNELS floats, the caller's) with 'frames'
 * stereo frames of THE MIX and moves everything on. The audio thread calls
 * it inside the lock; offline the caller does (and a streamed track is
 * decoded first, on the caller's thread). Any number of frames. Allocates
 * nothing, except offline the moment a streamed file is opened. */
void mixer_mix(Mixer *m, float *out, int frames);
