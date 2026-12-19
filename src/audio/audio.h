/* =============================================================================
 * audio/audio.h: a GAME's sound, in front of the mixer core (audio/mixer.h)
 *
 * The mixing, the locking and the threads are the core's, the same a host's
 * sound uses (audio/host_audio.h). What is a game's own is here:
 *   ITS SOUNDS   by SfxId from the game's list (audio/sfx.h): generated at
 *                start-up into sound set 0 (the synthesiser), optionally
 *                loaded from WAV files into another set; played flat
 *                (audio_play) or at a world point (audio/audio3d.h);
 *   ITS MUSIC    by MusicId from the game's list (audio/music_list.h),
 *                streamed from assets/music/, crossfading from one track
 *                to the next, each with an optional CALM LAYER: the mix
 *                is calm + (full - calm) x intensity, and the game sets
 *                the intensity's target (audio_set_music_intensity);
 *   ITS TUNING   the tuned numbers the mixer needs (a track's gain, the
 *                intensity's glide, the pan's width) are read from 'tune'
 *                (core/tuning.h) on the MAIN thread and handed to the core
 *                under its lock (audio_take_tuning): the audio thread never
 *                reads 'tune', which a tuning reload rewrites.
 * The core's other channels (the voice, live sources) are the game's too,
 * through '&a->mix' (audio/mixer.h, audio/narration.h).
 *
 * If no audio device is available, audio_init returns false and the game
 * simply stays silent: every call does nothing on a mixer that is off.
 *
 * Who owns what: the App embeds ONE Audio (app->audio) for the whole run.
 * It owns the core and every sound set's samples (heap memory made at
 * start-up), all freed by audio_shutdown. Games never call this module
 * directly: their World emits events, and audio/sound_events.h turns those
 * into audio_play calls; the menus play theirs through app_ui_sound. Every
 * function here runs on the main thread.
 *
 * Example (from core/app.c):
 *     audio_init(&app->audio);                         // false: no device, silent
 *     event_bus_subscribe(&app->bus, sound_events_listener, &app->audio);
 *     audio_play(&app->audio, id, 1.0f, 0.0f);         // app_ui_sound
 *     audio_set_volumes(&app->audio, master, music);
 *     audio_update(&app->audio);                       // once a frame
 *     audio_shutdown(&app->audio);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/mixer.h"        /* the core; AUDIO_SAMPLE_RATE and the rest of audio/audio_out.h */
#include "audio/music_list.h"   /* MusicId */
#include "audio/sfx.h"
#include "audio/sound3d.h"      /* AudioListener */
#include "render3d/dvec3.h"     /* DVec3: Audio.origin */

/* The sound sets: [set][SfxId]. */
enum {
    AUDIO_MAX_SFX_SETS  = 4,    /* 0 = retro synth, 1.. = generated samples */
    AUDIO_SFX_SET_RETRO = 0,
};

/* The crossfade from one music track to the next, in seconds (tuned by
 * ear: long enough not to be heard as a cut, short enough to follow play). */
#define AUDIO_MUSIC_CROSSFADE 0.75f

/* A sound: mono samples, -1..1. */
typedef struct AudioSound {
    float *samples;   /* OWNED heap buffer (sfx_generate / wav_load), freed in audio_shutdown;
                         NULL = this set has no version of the sound */
    int    count;
} AudioSound;

/* Where a placed voice is (audio/audio3d.h): the MAIN thread's alone, one
 * for each of the core's voices (Audio.place[i] belongs to mix.voices[i]). */
typedef struct AudioPlace {
    Vec3  at;          /* the world point, metres */
    float volume;      /* its own loudness, 0..1, before distance and walls */
    float occlusion;   /* 0 open .. 1 behind a wall: the occluder's last answer */
} AudioPlace;

/* The game's answer to "is there a wall between the ears and this point?":
 * 0 open .. 1 fully blocked (audio/audio3d.h: audio_set_occluder). Called
 * on the MAIN thread only, never by the mixer; 'user' is the pointer given
 * with it (borrowed). */
typedef float (*AudioOccluder)(void *user, Vec3 ear, Vec3 at);

/* A game's sound. A fixed struct, large (keep it in static or heap memory:
 * the App's is); zeroed and filled by audio_init. */
typedef struct Audio {
    Mixer         mix;                      /* the core: OWNED */
    /* SOUND SETS: [set][SfxId]. Set 0 is the synthesiser ("retro"), always
     * complete; another set's missing sound falls back to the synth's. A
     * 2D array is one block of memory: row 'set', column 'id'. */
    AudioSound    sound_sets[AUDIO_MAX_SFX_SETS][SFX_COUNT];
    int           sfx_set;                  /* the set audio_play uses (main thread) */
    /* Sound in the world (audio/audio3d.h), all the MAIN thread's: the mix
     * sees only the targets worked out from them. */
    AudioPlace    place[MIXER_MAX_VOICES];
    AudioListener listener;
    bool          has_listener;             /* false: placed sounds play centred, at full volume */
    AudioOccluder occluder;                 /* NULL: nothing blocks sound */
    void         *occluder_user;            /* BORROWED: handed back to the occluder */
    DVec3         origin;                   /* where the floats' zero is in the world (AudioScene.origin's last) */
    /* Music (main thread): which track plays, and where the intensity goes. */
    int           music_current;            /* a MusicId, -1 = none */
    float         music_target;             /* 0 calm .. 1 full */
    bool          music_missing[MUSIC_COUNT];   /* the track's file is not there: not looked for again */
} Audio;

/* Zeroes '*a', generates every sound into set 0 and opens the default
 * playback device. False if there's no audio (not fatal: everything is
 * freed again, the mixer is off and the other calls do nothing). A sound
 * whose design gives no samples (a game's sfx.def entry with no length) is
 * logged and stays silent. */
bool audio_init(Audio *a);

/* The same with no device: the sounds are made and the core is OFFLINE
 * (audio/mixer.h): a test pulls the samples with mixer_mix(&a->mix, ...). */
void audio_init_offline(Audio *a);

/* Closes the core FIRST (no thread reads a sound after that), then frees
 * every sound. Safe after a failed audio_init and on a zeroed Audio. */
void audio_shutdown(Audio *a);

/* Once a frame: the core's housekeeping (ended music decks, finished
 * voice clips). */
void audio_update(Audio *a);

/* Hands the tuned numbers the mixer needs from 'tune' to the core: the
 * playing track's gain (tune.music_gain's column) and the intensity's
 * glide (tune.music_intensity_rise / _fall; 0 seconds: at once).
 * audio_play_music, audio_set_music_intensity and audio_set_volumes do it
 * themselves, so a changed tuning file reaches the mixer with the next of
 * them (the intensity is set every tick of play). */
void audio_take_tuning(Audio *a);

/* Starts a sound from the current set (the synth's if that set lacks it).
 * 'volume' 0..1, 'pan' -1 (left) .. +1 (right), narrowed by
 * tune.audio_pan_width. The core refuses a fourth copy started together,
 * and with every voice busy replaces the oldest, an ordinary sound before
 * an important one (sfx_important). Nothing when off, for a bad 'id', or
 * for a sound that could not be made at start-up. */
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
 * Start-up only. Returns how many loaded (0 for a bad set). */
int audio_load_sfx_set(Audio *a, int set, const char *dir);

/* Chooses which sound set audio_play uses (0 = retro synth); an
 * out-of-range 'set' is ignored. Voices already playing keep their sound. */
void audio_set_sfx_set(Audio *a, int set);

/* Sets the master and music volumes (0..1 each, already scaled by the
 * caller); the core's sounds and voice volumes stay at 1. */
void audio_set_volumes(Audio *a, float master, float music);

/* Crossfades to track 'track' (a MusicId) over AUDIO_MUSIC_CROSSFADE from
 * its start (even if it is already playing: app_play_music checks first),
 * looping, with its calm layer when there is one; -1 fades the music out.
 * Nothing changes when off, for a bad id, or when the track's file is not
 * there (the one playing goes on): a missing file is looked for once, not
 * on every call (a game asks for its track every tick). */
void audio_play_music(Audio *a, int track);

/* Sets where the music's intensity should go (clamped to 0..1): 0 = calm
 * layer only, 1 = the full track. The mixer glides there; a track with no
 * calm layer always plays in full. The seconds for a full glide from calm
 * to full (rising) and back (falling) are tuned numbers,
 * tune.music_intensity_rise and tune.music_intensity_fall
 * (core/tuning_engine_list.h): danger arrives quickly, calm returns slowly. */
void audio_set_music_intensity(Audio *a, float target);
