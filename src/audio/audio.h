/* =============================================================================
 * audio/audio.h: a small software mixer on top of an SDL audio stream
 *
 * The sound card asks for audio continuously, from its OWN THREAD (a second
 * line of execution running at the same time as the game loop). SDL calls
 * our callback whenever it needs more samples; the callback MIXES (adds up)
 * every sound that's currently playing into a buffer and hands it over.
 *
 * Because two threads touch the same AudioVoice array (the game starts sounds,
 * the audio thread advances them), every change from the game side happens
 * while holding the stream's LOCK. A lock (mutex) lets only one thread in at
 * a time, so the audio thread never sees a half-written AudioVoice.
 * The same goes for the TUNED numbers the mixer needs (a track's gain, the
 * intensity's glide): the audio thread never reads 'tune' (core/tuning.h),
 * which the main thread rewrites when the tuning file is reloaded. The
 * main thread copies them into the Audio under the lock (audio_take_tuning).
 *
 * If no audio device is available, audio_init returns false and the game
 * simply stays silent: audio_play does nothing on a NULL stream.
 *
 * Who owns what: the App embeds ONE Audio (app->audio) for the whole run.
 * It owns the SDL stream and every sample buffer in it (heap memory made
 * at start-up, or handed over by the music loader), all freed by
 * audio_shutdown. Games never call this module directly: their World emits
 * events, and audio/sound_events.h turns those into audio_play calls; the
 * menus play theirs through app_ui_sound. Every function here runs on the
 * main thread except audio_mix, which the audio thread runs.
 *
 * Example (from core/app.c):
 *     if (audio_init(&app->audio))
 *         music_stream_start(&app->music_stream, &app->audio);
 *     event_bus_subscribe(&app->bus, sound_events_listener, &app->audio);
 *     audio_play(&app->audio, id, 1.0f, 0.0f);         // app_ui_sound
 *     audio_set_volumes(&app->audio, master, music);
 *     music_stream_stop(&app->music_stream);           // the loader first...
 *     audio_shutdown(&app->audio);                     // ...then the mixer
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/sfx.h"
#include "audio/music.h"

/* The mixer's fixed sizes and format: every buffer in Audio is sized from
 * these at compile time, so mixing never allocates. */
enum {
    AUDIO_SAMPLE_RATE = 48000,
    AUDIO_CHANNELS    = 2,      /* stereo: samples are stored L, R, L, R... */
    AUDIO_MAX_VOICES  = 24,     /* sounds that can play at once */
    AUDIO_SAME_START  = 3,      /* M14: copies of one sound that may start together...   */
    AUDIO_SAME_WINDOW = 2400,   /* ...within this many samples of each other (50 ms)      */
    AUDIO_MIX_FRAMES  = 1024,   /* frames mixed per chunk (1 frame = L + R) */
    AUDIO_MAX_MUSIC   = 12,     /* music slots: one per track (audio/music_stream.h has the list); only a few are loaded at once */
    AUDIO_MAX_SFX_SETS = 4,     /* sound sets: 0 = retro synth, 1.. = generated samples */
    AUDIO_SFX_SET_RETRO = 0,
};

/* A sound: mono samples, -1..1. */
typedef struct AudioSound {
    float *samples;   /* OWNED heap buffer (sfx_generate / wav_load), freed in audio_shutdown;
                         NULL = this set has no version of the sound */
    int    count;
} AudioSound;

/* One playing sound. */
typedef struct AudioVoice {
    const AudioSound *sound;   /* BORROWED: points into Audio.sound_sets[][] */
    int          pos;     /* next sample to play */
    Uint64       started; /* when it started (Audio.voice_counter): smaller = older */
    float        gain_l, gain_r;  /* volume x the pan's left / right share */
    bool         active;          /* false = a free slot */
    bool         important;   /* M14: not stolen for an ordinary sound (sfx_important) */
} AudioVoice;

/* The whole mixer: the device's stream, every sound set, the voices
 * playing, and the music slots. A fixed struct (no heap of its own apart
 * from the sample buffers it owns); zeroed and filled by audio_init. */
typedef struct Audio {
    SDL_AudioStream *stream;              /* OWNED; NULL when audio is unavailable */
    /* SOUND SETS: [set][SfxId]. Set 0 is the synthesiser ("retro"), always
     * complete. Other sets hold generated samples loaded from WAV files; a
     * sound missing from a set falls back to the synth version. A 2D array
     * is one block of memory: row 'set', column 'id'. */
    AudioSound       sound_sets[AUDIO_MAX_SFX_SETS][SFX_COUNT];
    int              sfx_set;             /* the set audio_play uses */
    AudioVoice       voices[AUDIO_MAX_VOICES];
    Uint64           voice_counter;   /* counts sounds started, to know which voice is oldest */
    float            master_volume;

    /* Music: tracks loaded with audio_load_music, one of them looping.
     * The audio thread reads music_current/music_pos, so they're only
     * changed while holding the stream lock. */
    Music            music[AUDIO_MAX_MUSIC];   /* OWNED sample buffers */
    /* M10 adaptive music: each track may have a CALM layer, the same loop
     * without drums (tools/make_stems.py), played at the same position. The
     * mix is calm x (1 - intensity) + full x intensity. The game sets the
     * TARGET; the audio thread glides 'music_intensity' towards it, so a
     * change never clicks or jumps. */
    Music            music_calm[AUDIO_MAX_MUSIC];   /* OWNED; empty = no calm layer (always full) */
    float            music_intensity;          /* 0 calm .. 1 full, what's playing now (audio thread) */
    float            music_target;             /* where it's heading (set by the game, under the lock) */
    int              music_current;            /* index into music[], -1 = none */
    int              music_pos;                /* next frame to play */
    float            music_volume;
    /* The mixer's COPIES of tuned numbers, written under the lock by
     * audio_take_tuning and read by the audio thread. */
    float            music_gain;               /* the current track's column of tune.music_gain (1 with no track) */
    float            music_step_up;            /* the intensity's rise in one frame: 1 / (rate x tune.music_intensity_rise) */
    float            music_step_down;          /* its fall in one frame, from tune.music_intensity_fall */
    /* Scratch space for the audio thread. It lives in the struct, so the
     * callback never needs malloc (which can be slow and is best avoided
     * on the audio thread). */
    float            mix_buffer[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
} Audio;

/* The mixer itself: fills 'out' (an array of at least frames * AUDIO_CHANNELS
 * floats, owned by the caller) with 'frames' stereo frames of every playing
 * voice and the music, then applies the master volume and a soft clip. It
 * advances the voices and the music, freeing voices that end. The audio
 * thread calls it (with the stream locked); it's public so it can be run on
 * a hand-built Audio with no device (a test: zero the Audio, fill what the
 * test needs, call audio_take_tuning). It reads nothing but '*a': never
 * 'tune'. */
void audio_mix(Audio *a, float *out, int frames);

/* Zeroes '*a', sets the default volumes, generates every sound into set 0
 * (the synth) and opens the default playback device. Returns false if
 * there's no audio (not fatal: everything is freed again, and the other
 * calls do nothing). A sound whose design gives no samples (a game's
 * sfx.def entry with no length) is logged and stays silent; the rest of
 * the audio works. Call after SDL_Init(SDL_INIT_AUDIO). */
bool audio_init(Audio *a);

/* Copies the tuned numbers the mixer needs from 'tune' into '*a', under
 * the stream lock (no lock without a stream): the current track's gain
 * (tune.music_gain) and the intensity's glide (tune.music_intensity_rise /
 * _fall; 0 seconds: at once). audio_init, audio_play, audio_play_music,
 * audio_set_music_intensity and audio_set_volumes all do this themselves,
 * so a changed tuning file reaches the mixer with the next of them (the
 * intensity is set every tick of play); call it directly to have it at
 * once, or on a hand-built Audio before audio_mix. */
void audio_take_tuning(Audio *a);

/* Closes the stream FIRST (so the audio thread stops), then frees every
 * sound and music buffer. Safe after a failed audio_init. Call after
 * music_stream_stop. */
void audio_shutdown(Audio *a);

/* Starts a sound from the current set (the synth's if that set lacks it).
 * 'volume' 0..1, 'pan' -1 (left) .. +1 (right), narrowed by
 * tune.audio_pan_width. Does nothing if AUDIO_SAME_START copies of it began
 * in the last AUDIO_SAME_WINDOW samples. If all voices are busy, the one
 * that STARTED earliest is replaced, an ordinary sound before an important
 * one (sfx_important). Nothing without a device, for a bad 'id', or for a
 * sound that could not be made at start-up. */
void audio_play(Audio *a, SfxId id, float volume, float pan);

/* The samples audio_play would start for 'id': the current set's version,
 * or the synth's if that set has no file for it. NULL for a bad 'id' or a
 * sound that could not be made. BORROWED: the Audio keeps owning them. */
const AudioSound *audio_sound(const Audio *a, SfxId id);

/* Loads assets/sfx/<dir>/<name>.wav (name: sfx_name) for every SfxId into
 * sound set 'set' (1..AUDIO_MAX_SFX_SETS-1), freeing what the set held
 * before (and stopping voices playing it). A sound with no file stays
 * empty in the set, so audio_play uses the synth's: on purpose not an
 * error, and not logged; a file that is there but fails to load is logged
 * (by wav_load). Then ONE line says how many sounds the set gave. 'dir' is only read.
 * Start-up only. Returns how many loaded (0 for a bad set). The App calls
 * it only when audio_init found a device (a game's GAME_SFX_SET, in
 * core/app.c); it also fills a hand-built Audio with no device (a test). */
int audio_load_sfx_set(Audio *a, int set, const char *dir);

/* Chooses which sound set audio_play uses (0 = retro synth); an
 * out-of-range 'set' is ignored. Voices already playing keep their sound. */
void audio_set_sfx_set(Audio *a, int set);

/* Loads an .ogg into music slot 'slot' (0..AUDIO_MAX_MUSIC-1). Start-up
 * only (it allocates and decodes on the calling thread; the other tracks
 * come through audio/music_stream.h). Frees what the slot held first.
 * False if there's no device, the slot is bad or the one playing, or the
 * file is missing or invalid. 'path' is only read. */
bool audio_load_music(Audio *a, int slot, const char *path);

/* The on-demand loader's side (audio/music_stream.h), all on the main
 * thread. audio_music_loaded: slot 'slot' holds a track. audio_adopt_music:
 * the mixer TAKES OWNERSHIP of the two decoded buffers (the calm one may be
 * empty) and '*full' / '*calm' are emptied; if that slot is the one playing
 * it refuses and frees them instead. audio_drop_music: frees a slot's
 * track; does nothing to the one playing. */
bool audio_music_loaded(const Audio *a, int slot);
void audio_adopt_music(Audio *a, int slot, Music *full, Music *calm);
void audio_drop_music(Audio *a, int slot);

/* Sets the master and music volumes (0..1 each, already scaled by the
 * caller). Takes the stream lock, because the audio thread reads them. */
void audio_set_volumes(Audio *a, float master, float music);

/* Starts looping the music in 'slot' from the beginning (even if it is
 * already playing: app_play_music checks first); -1 stops music. Does
 * nothing without a device or if the slot has no music loaded. */
void audio_play_music(Audio *a, int slot);

/* Loads the calm layer for music slot 'slot' (start-up only). It must be
 * the same length as the full track (frames past the shorter one are cut);
 * returns false if there's no device, the slot is bad or playing, or the
 * file is missing, invalid or a different rate. */
bool audio_load_music_calm(Audio *a, int slot, const char *path);

/* Sets where the music's intensity should go (clamped to 0..1): 0 = calm
 * layer only, 1 = the full track. The mixer glides there; a track with no
 * calm layer always plays in full. The seconds for a full glide from calm
 * to full (rising) and back (falling) are tuned numbers,
 * tune.music_intensity_rise and tune.music_intensity_fall
 * (core/tuning_engine_list.h): danger arrives quickly, calm returns slowly.
 * Takes the stream lock (and refreshes the mixer's copy of those numbers). */
void audio_set_music_intensity(Audio *a, float target);
