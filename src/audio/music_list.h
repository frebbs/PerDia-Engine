/* =============================================================================
 * audio/music_list.h: which music tracks a game has, and their files
 *
 * A game names its loops in game/music.def, one GAME_MUSIC(ID, "stem") line
 * each; the menu's loop is the engine's. Track MUSIC_X is the file
 * assets/music/<stem>.ogg, with an optional CALM LAYER <stem>_calm.ogg (the
 * same loop without drums, played at the same frame: audio/audio.h). The
 * mixer streams a track as it plays (audio/music_file.h), so nothing is
 * loaded ahead and a game may have as many as its tuning has columns.
 *
 * Pattern: an X-macro list. Ownership: nothing to own; music_track_path
 * hands out pointers into a static table. Main thread only.
 *
 * Example (from audio/audio.c):
 *     const char *path = music_track_path((MusicId)track, false);   // "assets/music/game.ogg"
 *     const char *calm = music_track_path((MusicId)track, true);    // "assets/music/game_calm.ogg"
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* Every track. A MusicId is also its column in tune.music_gain. */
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

/* The file of track 'id' ("assets/music/game.ogg"), or of its calm layer
 * ("..._calm.ogg"); "" for a bad id. The string lives in a static table
 * (built on first use, main thread only): keep the pointer, never free it. */
const char *music_track_path(MusicId id, bool calm);
