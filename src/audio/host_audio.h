/* =============================================================================
 * audio/host_audio.h: sound for a host: a narrating voice, sounds, live
 * sources, and a duck that lowers the rest while the voice speaks
 *
 * A HOST (core/host.h) is a program that is not an arcade game: a viewer, a
 * bench of experiments. The arcade App's mixer (audio/audio.h) plays a
 * game's lists of sounds and music and reads a game's tuning, so a host
 * cannot link it. This is the host's own mixer, built from the same parts
 * (the format and the last step of audio/audio_out.h, stb_vorbis, the WAV
 * loader), with what a program that EXPLAINS things needs:
 *
 *   THE VOICE    one Ogg Vorbis clip at a time, by path (audio/narration.h:
 *                decoded on a worker thread, replaced with a short fade,
 *                stopped, paused, asked how far in it is);
 *   SOUNDS       short mono samples the host hands over or loads from a
 *                .wav, played by number with a volume and a pan;
 *   LIVE SOURCES a callback the mixer PULLS mono samples from, for sound
 *                made as the program runs (a simulated string, a tone that
 *                follows a slider), each with its own gain;
 *   THE DUCK     while the voice speaks (and can be heard), the sounds and
 *                the live sources are lowered smoothly and come back after
 *                (audio/duck.h).
 *
 * THE MIX, one chunk: sounds and live sources are added up and multiplied
 * by the SOUNDS volume; the duck lowers that; the voice is added on top
 * times the VOICE volume; then the MASTER volume and the soft clip.
 *
 * THE AUDIO THREAD. The sound card asks for samples from a thread of its
 * own, and SDL calls the mix there, holding the stream's LOCK. Every
 * function below that changes what the mix reads takes that lock for a
 * moment, so the mix never sees half a change. A LIVE SOURCE'S CALLBACK
 * RUNS ON THAT THREAD, inside the lock:
 *   - it must be quick and must not wait: no allocation, no file, no log
 *     (a few hundred times a second it has about a millisecond);
 *   - THE DEADLOCK RULE: it must not take ANY lock (a mutex, a spinlock,
 *     another stream's lock) that the main thread may be holding while the
 *     main thread calls a host_audio_ function. The callback runs inside
 *     the stream's lock and every host_audio_ function takes that lock: the
 *     main thread would hold the host's lock and wait for the stream's,
 *     the audio thread would hold the stream's and wait for the host's, and
 *     both wait for ever. The safe pattern is no lock at all in the
 *     callback (the next rule); a host that must use one never calls a
 *     host_audio_ function while it holds it;
 *   - what it shares with the main thread (the string's state, a pitch) the
 *     host must make safe itself: numbers the main thread sets and the
 *     callback reads are best SDL_AtomicInt values (or a float written
 *     whole: a stale value for one chunk is harmless), and state only the
 *     callback writes (an oscillator's phase) needs nothing;
 *   - it must not call any host_audio_ function (they take the lock it is
 *     already inside);
 *   - a sample that is not a number (NaN, infinity: a simulation that blew
 *     up) is played as silence, never sent to the sound card;
 *   - after host_audio_live_remove (or host_audio_shutdown) returns, the
 *     callback is not running and never runs again: only then may the host
 *     free what its 'ctx' points at.
 *
 * NO DEVICE, AND UNATTENDED RUNS. host_audio_init returns false when there
 * is no sound device; the HostAudio is then OFF and every function is safe
 * and silent (host_audio_voice_play returns false, the questions answer
 * "nothing"). A zeroed HostAudio is off too, which is what a Host that did
 * not ask for audio holds. A test (or a tool that wants the samples) calls
 * host_audio_init_offline instead: everything works, nothing is heard, and
 * the caller pulls the mix itself with host_audio_mix.
 *
 * Ownership: the Host embeds ONE HostAudio (h->audio) and starts and stops
 * it (HostDesc.audio); a program with no Host may own one itself. It OWNS
 * the SDL stream, the voice channel and its thread, and a COPY of every
 * sound's samples, all released by host_audio_shutdown. A live source's
 * callback and 'ctx' are BORROWED until it is removed. All functions run on
 * the main thread except host_audio_mix. This file depends on no game: it
 * is in the library 'perdia'.
 *
 * Example (from labs/game/lab_host_audio.c):
 *     static HostAudio audio;
 *     if (host_audio_init(&audio)) {                       // a Host does this itself: HostDesc.audio
 *         tone = host_audio_live_add(&audio, tone_pull, &tone_state, 0.25f);
 *         chime = host_audio_sound_add(&audio, samples, count);
 *     }
 *     host_audio_set_volumes(&audio, master, voice, sounds);   // a host: host_settings_apply does it
 *     host_audio_voice_play(&audio, "data/lab_voice.ogg");     // false: no such file, stay silent
 *     host_audio_sound_play(&audio, chime, 1.0f, 0.0f);
 *     host_audio_update(&audio);                               // once a frame (host_run does it)
 *     host_audio_shutdown(&audio);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/audio_out.h"
#include "audio/duck.h"
#include "audio/narration.h"

enum {
    HOST_AUDIO_MAX_SOUNDS  = 32,   /* sounds a host may add */
    HOST_AUDIO_MAX_PLAYING = 16,   /* of them sounding at once: the oldest gives way to a new one */
    HOST_AUDIO_MAX_LIVE    = 4,    /* live sources at once */
};

/* A live source's callback. Fill 'mono' (an array of 'frames' floats, the
 * mixer's, all 0 when handed over) with the next 'frames' samples, -1..1,
 * at AUDIO_SAMPLE_RATE samples a second; 'frames' is at most
 * AUDIO_MIX_FRAMES. It RUNS ON THE AUDIO THREAD: see the rules above. */
typedef void (*HostAudioLiveFn)(void *ctx, float *mono, int frames);

/* A sound: mono samples, -1..1, at AUDIO_SAMPLE_RATE. */
typedef struct HostAudioSound {
    float *samples;   /* OWNED heap copy, freed by host_audio_shutdown */
    int    count;
} HostAudioSound;

/* One sound sounding. */
typedef struct HostAudioPlaying {
    int    sound;            /* which of HostAudio.sounds */
    int    pos;              /* the next sample to play */
    float  gain_l, gain_r;   /* the volume times the pan's left / right share */
    Uint64 started;          /* a count of sounds started: the smallest is the oldest */
    bool   active;           /* false: a free slot */
} HostAudioPlaying;

/* One live source. */
typedef struct HostAudioLive {
    HostAudioLiveFn pull;   /* BORROWED, with 'ctx', until removed; NULL: a free slot */
    void           *ctx;
    float           gain;
} HostAudioLive;

/* The whole mixer. A fixed struct; zeroed it is OFF (safe, silent). Read
 * its state through the functions: the audio thread writes parts of it. */
typedef struct HostAudio {
    SDL_AudioStream *stream;      /* OWNED; NULL: no device (off, or offline) */
    bool             on;          /* started: by host_audio_init with a device, or by host_audio_init_offline */
    bool             subsystem;   /* this HostAudio started SDL's audio and will end it */
    bool             narration;   /* the voice may speak (host_audio_set_narration) */
    float            master, voice_volume, sounds_volume;   /* 0..1 each, as host_audio_set_volumes left them */
    AudioDuck        duck;        /* the envelope and where it is (audio thread) */
    Narration        voice;       /* the voice channel and its decoder thread */
    HostAudioSound   sounds[HOST_AUDIO_MAX_SOUNDS];
    int              sound_count;
    HostAudioPlaying playing[HOST_AUDIO_MAX_PLAYING];
    Uint64           play_counter;
    HostAudioLive    live[HOST_AUDIO_MAX_LIVE];
    /* Scratch for the audio thread, in the struct so the mix never allocates. */
    float            mix_buffer[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    float            live_buffer[AUDIO_MIX_FRAMES];
} HostAudio;

/* ---- Starting and stopping -------------------------------------------------------- */

/* Zeroes '*a', starts SDL's audio and opens the default playback device.
 * True: sound. False (one log line; not an error): no device, '*a' is off
 * and every other function does nothing. The volumes start at 1, narration
 * on, the engine's duck. A Host calls it for a HostDesc that asks for audio. */
bool host_audio_init(HostAudio *a);

/* The same with NO device and no audio thread: '*a' is on, nothing is
 * heard, and the caller pulls samples with host_audio_mix when it wants
 * them (a test; a tool that writes the sound to a file). */
void host_audio_init_offline(HostAudio *a);

/* Closes the stream FIRST (the audio thread stops: no callback runs after
 * this returns), then stops the voice's decoder and frees every sound.
 * '*a' is off again. Safe on a zeroed HostAudio and after a failed init. */
void host_audio_shutdown(HostAudio *a);

/* Is it started (a device, or offline)? */
bool host_audio_on(const HostAudio *a);

/* Once a frame: the voice channel's housekeeping (narration_update). host_run
 * calls it for the Host's own; nothing when off. */
void host_audio_update(HostAudio *a);

/* ---- Volumes and the duck ---------------------------------------------------------- */

/* The three volumes, each a gain 0..1 (clamped) the mix multiplies by:
 * 'master' everything, 'voice' the narration, 'sounds' the sounds and the
 * live sources. A host's saved settings set them through
 * host_settings_apply (core/host_settings.h). */
void host_audio_set_volumes(HostAudio *a, float master, float voice, float sounds);

/* Narration on or off (a person's setting). Off: what speaks is stopped,
 * and host_audio_voice_play returns false, as for a missing file, so the
 * host shows its words only. */
void host_audio_set_narration(HostAudio *a, bool on);

/* The duck's envelope (audio/duck.h: audio_duck_set's numbers; the engine's
 * are AUDIO_DUCK_DEPTH and the rest). Depth 1: no ducking. It may be changed
 * at any moment: the level glides from where it is to the new shape, and a
 * hold being waited out goes on (audio_duck_reshape). The duck listens only
 * to a voice that can be HEARD: with the voice's or the master volume at 0
 * the rest is not lowered. */
void host_audio_set_duck(HostAudio *a, float depth, float attack, float hold, float release);

/* What the sounds and live sources are multiplied by right now: 1, or
 * towards the duck's depth while the voice speaks (a meter may show it). */
float host_audio_duck_gain(HostAudio *a);

/* ---- The voice ----------------------------------------------------------------------- */

/* Speaks the Ogg Vorbis file 'path' (only read; absolute, or relative to
 * the executable's folder), replacing what speaks, which fades out in a
 * hundredth of a second. Mono or stereo, any sample rate. Returns at once:
 * a worker thread reads and decodes the file. False, and the voice silent,
 * when there is no such file, narration is off, or the audio is off. */
bool host_audio_voice_play(HostAudio *a, const char *path);

/* Stops the voice (a short fade). */
void host_audio_voice_stop(HostAudio *a);

/* Holds the voice where it is, or lets it go on. While it is held the duck
 * lets the other sounds come back. */
void host_audio_voice_pause(HostAudio *a, bool paused);

/* Is a clip there that has not ended (speaking or paused)? / Is it paused?
 * "Playing" cannot outlast the clip: should the sound card stop asking for
 * sound (a device unplugged), the real clock ends it NARRATION_STALL_MARGIN
 * seconds after the clip's own length, paused time not counted, so a host
 * that waits for the narration to end never waits for ever
 * (audio/narration.h, THE CLOCK). */
bool host_audio_voice_playing(HostAudio *a);
bool host_audio_voice_paused(HostAudio *a);

/* How far into the clip the voice is, and how long the clip is, in
 * seconds. Both 0 with no clip; the length is 0 for the first few
 * milliseconds of a clip, until the worker has opened the file. */
float host_audio_voice_position(HostAudio *a);
float host_audio_voice_length(HostAudio *a);

/* ---- Sounds --------------------------------------------------------------------------- */

/* Adds a sound: a COPY of 'count' mono samples (-1..1, at AUDIO_SAMPLE_RATE;
 * 'samples' is only read and stays the caller's; a sample that is not a
 * number is copied as silence). Returns its number for
 * host_audio_sound_play, or -1 (off, no room, no memory, nothing to copy). */
int host_audio_sound_add(HostAudio *a, const float *samples, int count);

/* Adds a sound from a .wav file ('path' relative to the executable's
 * folder: audio/wav.h; any format, mixed down to mono at the mixer's
 * rate). -1 as above, or when the file cannot be loaded (logged). It reads
 * the file on the calling thread: at start-up, not in a frame. */
int host_audio_sound_load(HostAudio *a, const char *path);

/* Plays sound 'sound' (a number an add returned; anything else: nothing)
 * at 'volume' 0..1 and 'pan' -1 (left) .. +1 (right), equal power. When
 * HOST_AUDIO_MAX_PLAYING are sounding, the one that started earliest
 * gives way. */
void host_audio_sound_play(HostAudio *a, int sound, float volume, float pan);

/* ---- Live sources ---------------------------------------------------------------------- */

/* Registers 'pull' as a live source with 'gain' (0 or more): from now on
 * the mix calls it, ON THE AUDIO THREAD, for every chunk (the rules are at
 * the top of this file). 'ctx' is handed back to it, BORROWED until the
 * source is removed. Returns the source's number, or -1 (off, no free
 * slot, 'pull' NULL). */
int host_audio_live_add(HostAudio *a, HostAudioLiveFn pull, void *ctx, float gain);

/* The source's gain (a jump in gain may click: the callback's own samples
 * should carry any fade). A number that names no source: nothing. */
void host_audio_live_set_gain(HostAudio *a, int source, float gain);

/* Takes the source out. When this returns its callback is not running and
 * will not run again. */
void host_audio_live_remove(HostAudio *a, int source);

/* ---- The mix ----------------------------------------------------------------------------- */

/* Fills 'out' (an array of at least frames x AUDIO_CHANNELS floats, the
 * caller's) with 'frames' stereo frames of THE MIX above and moves
 * everything on. The audio thread calls it (with the stream locked); it is
 * public for an offline HostAudio, where the caller is the only thread
 * that mixes. Any number of frames (it works in chunks of AUDIO_MIX_FRAMES). */
void host_audio_mix(HostAudio *a, float *out, int frames);
