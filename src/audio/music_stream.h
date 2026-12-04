/* =============================================================================
 * audio/music_stream.h: which music tracks exist, and loading them ON DEMAND
 *
 * A game has a handful of loops (the sample: the menu's and one for play),
 * each with an optional CALM layer (audio.h). A track is decoded whole into
 * memory (music.h): about 5.8 MB for 30 s, twice that with its calm layer,
 * so a game with eleven tracks would hold some 127 MB and take seconds to
 * decode at start-up. Instead only the menu's loop is loaded at start-up,
 * and a WORKER THREAD decodes the others when they are wanted. Tracks no
 * longer wanted are freed.
 *
 * THREADS: the worker only ever touches its own two Music buffers and the
 * few fields below marked "under lock". Handing a finished track to the
 * mixer (audio_adopt_music) and freeing one (audio_drop_music) happen on
 * the MAIN thread, inside the audio stream's lock, and never to the track
 * that is playing, so the audio thread can't be reading a buffer as it
 * changes.
 *
 * Ownership: the App embeds one MusicStream and owns its thread, mutex and
 * condition; music_stream_stop releases them and must run BEFORE
 * audio_shutdown.
 *
 * Pattern: the App (core/app.c) owns it and drives it; a game only names
 * its tracks in game/music.def and says which it wants (the App asks the
 * World each frame). All four functions run on the main thread.
 *
 * Example (from core/app.c):
 *     music_stream_start(&app->music_stream, &app->audio);     // after audio_init
 *     MusicId tracks[5];                                        // once a frame:
 *     music_stream_update(&app->music_stream, &app->audio, tracks,
 *                         app_music_wanted(&app->world, tracks));
 *     music_stream_stop(&app->music_stream);                   // before audio_shutdown
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "audio/audio.h"

/* Every track. A MusicId is also its SLOT in the mixer (Audio.music[id])
 * and its column in tune.music_gain. */
typedef enum MusicId {
    MUSIC_MENU,                 /* title and menus: assets/music/menu.ogg */
    /* The game's tracks (game/music.def): each GAME_MUSIC(ID, "stem") line
     * is MUSIC_ID here, read from assets/music/<stem>.ogg (and its calm
     * layer <stem>_calm.ogg). A game with no list has one: MUSIC_GAME. */
#define GAME_MUSIC(id, stem) MUSIC_##id,
#include "game/music.def"
#undef GAME_MUSIC
    MUSIC_COUNT,
} MusicId;

/* tune.music_gain has one column per track, MUSIC_GAIN_COLUMNS of them: a
 * game with more tracks than that needs the list (core/tuning_engine_list.h) widened. */
enum { MUSIC_GAIN_COLUMNS = 16 };
/* A compile-time check: the build stops with this message if a game lists too many tracks. */
_Static_assert((int)MUSIC_COUNT <= (int)MUSIC_GAIN_COLUMNS, "more music tracks than tune.music_gain has columns");

/* The loader's state: the worker thread, its lock, and the one job and one
 * result passed between the threads. Embedded by value in the App; zeroed
 * by music_stream_start. */
typedef struct MusicStream {
    SDL_Thread    *thread;      /* OWNED: joined in music_stream_stop; NULL = not running (no sound device) */
    SDL_Mutex     *lock;        /* OWNED */
    SDL_Condition *wake;        /* OWNED: the worker sleeps on it until there is a job */
    bool           quit;        /* main -> worker: stop (under lock) */
    int            job;         /* main -> worker: the MusicId to decode, or -1 (under lock) */
    bool           busy;        /* the worker is decoding right now (under lock) */
    int            done;        /* worker -> main: the MusicId decoded, or -1 (under lock) */
    bool           done_ok;     /*   ...false: the file is missing or broken */
    Music          done_full;   /*   ...its samples: OWNED here until the main thread takes them */
    Music          done_calm;   /*   ...and its calm layer's (empty if it has none) */
    bool           failed[MUSIC_COUNT];   /* tracks that couldn't be loaded: not asked for again (main thread only) */
} MusicStream;

/* The file of track 'id' ("assets/music/game.ogg"), or of its calm layer
 * ("..._calm.ogg"); "" for a bad id. The string lives in a static table
 * (built on first use, main thread only): keep the pointer, never free it. */
const char *music_track_path(MusicId id, bool calm);

/* Zeroes '*s', loads the menu's loop (and its calm layer) into 'a' now and
 * starts the worker. Without a sound device it only zeroes '*s' (the game
 * is silent then); if the thread can't start, only the menu's loop plays.
 * Keeps no pointer to 'a': update and stop are handed it again. */
void music_stream_start(MusicStream *s, Audio *a);

/* Once a frame, on the main thread. 'want' lists the tracks needed now or
 * soon, most urgent first; the menu's is always kept. Hands a finished
 * decode to the mixer, frees tracks no longer wanted (never the one
 * playing) and gives the worker the next missing one. 'want' is an array
 * of 'count' ids, only read; a track that failed to load is not asked for
 * again. Does nothing if the worker isn't running. */
void music_stream_update(MusicStream *s, Audio *a, const MusicId *want, int count);

/* Stops the worker (and waits for it: a decode in progress finishes first),
 * frees a result nobody collected, and destroys the lock and condition.
 * Safe on a zeroed MusicStream, or one started without a device. */
void music_stream_stop(MusicStream *s);
