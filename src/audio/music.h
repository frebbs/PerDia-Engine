/* =============================================================================
 * audio/music.h: music tracks decoded from Ogg Vorbis files
 *
 * A music track is decoded WHOLE into memory when it is loaded (the menu's
 * loop at start-up, the others by the loader thread of audio/music_stream.h
 * when they are wanted): 16-bit stereo samples, L R L R ... (a "frame" is
 * one L + R pair). 30 s at 48 kHz is 30 * 48000 * 2 channels * 2 bytes =
 * about 5.5 MiB, so whole-track decoding is simple and cheap enough. The
 * mixer (audio.c) then plays it in a loop.
 *
 * 16-bit integers instead of floats halve the memory. The mixer converts
 * each sample to a float (-1..1) as it plays: sample / 32768.
 *
 * Ownership: whoever calls music_load() OWNS the sample buffer and must
 * call music_free(). The Audio module owns its tracks and frees them only
 * after the audio thread has stopped. music_load touches nothing shared,
 * so the loader thread may call it.
 *
 * Example (from audio/music_stream.c, the loader thread):
 *     Music full = { 0 }, calm = { 0 };
 *     const bool ok = music_load(&full, full_path);
 *     if (ok) music_load(&calm, calm_path);   // no calm layer: plays in full
 *     // ...handed to the mixer (audio_adopt_music), or else:
 *     music_free(&full);
 *     music_free(&calm);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* One decoded track. An empty Music (frames NULL, frame_count 0, as
 * '{ 0 }' makes) means "none". Copying the struct copies the POINTER, not
 * the samples: after a copy, exactly one of the two may be freed. */
typedef struct Music {
    Sint16 *frames;        /* OWNED: frame_count * 2 samples (interleaved stereo) */
    int     frame_count;
} Music;

/* Loads and decodes an .ogg file, 'path' relative to the executable's
 * folder. It must be 48 kHz; mono files are turned into stereo. On failure
 * it logs, leaves 'out' empty and returns false (the game plays silently).
 * '*out' is overwritten first, NOT freed. On purpose: 'out' may be a
 * Music that was never set ("Music m;" on the stack), whose pointer is
 * garbage and must not be freed. To load into a Music that may hold a
 * track, use music_reload (or music_free it first). On success the caller
 * owns the buffer. 'path' is only read. */
bool music_load(Music *out, const char *path);

/* Loads 'path' into '*m', which must be empty or hold a track (a Music
 * set by '{ 0 }', music_load or music_free; never an unset one): frees the
 * track it held first, then music_load. Returns what music_load returns;
 * on failure '*m' is empty. (engine 0.29) */
bool music_reload(Music *m, const char *path);

/* Frees the samples (SDL_free) and empties '*m'. Safe on an empty Music. */
void music_free(Music *m);
