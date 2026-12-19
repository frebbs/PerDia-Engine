/* =============================================================================
 * audio/audio3d.h: sounds at points in the world, a listener, walls, rooms
 *
 * A first-person game hears its world through a LISTENER: the camera's
 * place and facing, set once a tick. A sound played at a world point is
 * then faded by its distance, panned by its bearing, muffled when a wall is
 * between (the game's OCCLUDER answers that), and sent to the ROOM's reverb
 * (the zones the listener stands in). The sums are audio/sound3d.h's.
 *
 * The listener moves, the sounds stay: a sound keeps its world point for as
 * long as it plays (a one-shot too: an explosion beside the player stays
 * where it happened when the player turns), and every audio_set_listener
 * works its gains out again. The mixer glides each voice to its new gains
 * over about 20 ms, so a turn never clicks. A looping sound plays until
 * audio_stop and may be moved (audio_move: a machine that walks).
 *
 * Threads: every function here runs on the MAIN thread. The occluder (a
 * trace through the game's level) is asked outside the stream's lock, so a
 * slow trace never holds up the audio thread; only the finished targets are
 * written under it, once for all the voices.
 *
 * A game does not call these itself: it names a GAME_AUDIO_SCENE hook
 * (game/game_info.h) and the engine asks it once a tick, before the tick's
 * events play (core/app_hooks.c); an event placed at a world point
 * (EVENT_PLACE_WORLD) is then played with audio_play_at.
 *
 * Ownership: the Audio is the caller's (the App's). A scene's zones are
 * BORROWED for the call of audio_set_scene only; the occluder's user
 * pointer is kept and handed back to the occluder until the next
 * audio_set_scene or audio_set_occluder, so it must outlive that.
 *
 * Example (from core/app_hooks.c and audio/sound_events.c):
 *     AudioScene scene = { 0 };
 *     if (GAME_AUDIO_SCENE(&app->world, &scene)) audio_set_scene(&app->audio, &scene);
 *     audio_play_at(audio, id, &(AudioSpot){ .at = e->at, .volume = volume });
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "audio/audio.h"

/* A sound to start at a world point. */
typedef struct AudioSpot {
    Vec3  at;       /* the world point, metres */
    float volume;   /* its own loudness, 0..1, before distance and walls */
    bool  loop;     /* play again from the start at its end, until audio_stop */
} AudioSpot;

/* Names one placed sound that was started, to move or stop it later. It
 * stays safe after the sound ends or its voice is taken for another: the
 * calls below then do nothing. 'started' 0 is "none". */
typedef struct AudioHandle {
    int    voice;     /* the slot in the core's voices (Audio.mix.voices) */
    Uint64 started;   /* the sound's start number: the slot is still this sound while they match */
} AudioHandle;

/* What a game hears from, handed over once a tick (GAME_AUDIO_SCENE). */
typedef struct AudioScene {
    AudioListener        listener;    /* the ears: the camera */
    AudioOccluder        occluder;    /* is a wall between? NULL: nothing blocks sound */
    void                *user;        /* BORROWED: handed back to the occluder; must outlive the next audio_set_scene */
    const AudioRoomZone *zones;       /* BORROWED for the call: the level's reverb zones (may be NULL) */
    int                  zone_count;
    float                zone_fade;   /* metres either side of a zone's walls over which rooms cross-fade */
    AudioRoom            outside;     /* the room where no zone is (zero: dry) */
    DVec3                origin;      /* where the floats' (0, 0, 0) is in the world, for a game whose floats are
                                       * measured from a moving origin (physics/block3d_origin.h): when it moves,
                                       * every sound still playing is moved with it, so it is heard from the same
                                       * world point. Zero: never moves */
} AudioScene;

/* Sets the listener and works out every placed sound's gains again (a
 * sound that has not moved is still re-traced: the listener has). 'ear'
 * is copied. Until the first call, placed sounds play centred at their
 * volume. */
void audio_set_listener(Audio *a, const AudioListener *ear);

/* Forgets the listener: placed sounds play centred at their volume again. */
void audio_clear_listener(Audio *a);

/* Sets the occluder ('fn' NULL: nothing blocks sound) and its 'user'
 * pointer (borrowed, kept). Asked for each placed sound when it starts,
 * moves, and at each audio_set_listener. */
void audio_set_occluder(Audio *a, AudioOccluder fn, void *user);

/* Sets the room the reverb glides to (under the lock). */
void audio_set_room(Audio *a, AudioRoom room);

/* The three above from one scene: the occluder first, then the listener
 * (so its sums use the new occluder), then the room at the listener's
 * place among the scene's zones (sound3_room_at). 'scene' is only read. */
void audio_set_scene(Audio *a, const AudioScene *scene);

/* Starts sound 'id' at a world point. Refused (a handle of "none") without
 * a device, for a bad id or a sound that could not be made, and when the
 * mixer starts no more copies of it now (MIXER_SAME_START); a full mixer
 * steals a voice as audio_play does. 'spot' is only read. */
AudioHandle audio_play_at(Audio *a, SfxId id, const AudioSpot *spot);

/* Moves a placed sound to 'at' (its gains are worked out again). Nothing
 * if 'h' no longer names a playing sound. */
void audio_move(Audio *a, AudioHandle h, Vec3 at);

/* Stops a placed sound: it fades out over a few tens of milliseconds (no
 * click) and its voice is freed. Nothing if 'h' names no playing sound. */
void audio_stop(Audio *a, AudioHandle h);

/* True while 'h' names a sound that is playing (and not fading out). */
bool audio_playing(Audio *a, AudioHandle h);

/* What a sound at 'at' of 'volume' would get now from this Audio's
 * listener and occluder (the sums audio_play_at uses), for a readout or a
 * test. With no listener: centred, at its volume, open. */
Sound3Mix audio_mix_at(const Audio *a, Vec3 at, float volume);
