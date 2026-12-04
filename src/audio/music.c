/* =============================================================================
 * audio/music.c: Ogg Vorbis decoding with stb_vorbis
 * ============================================================================= */

#include "audio/music.h"

#include <stdlib.h>   /* free: stb_vorbis allocates its result with malloc */
#include <string.h>   /* memset */
#include "audio/audio.h"   /* AUDIO_SAMPLE_RATE */
#include "core/paths.h"

/* stb_vorbis's declarations only; its code is compiled in
 * audio/stb_vorbis_impl.c (M15). The same settings as there, so the two
 * agree on what's in the library. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"   /* NOLINT(bugprone-suspicious-include): the header part of a single-file library */

bool music_load(Music *out, const char *path)
{
    memset(out, 0, sizeof *out);

    char full_path[1024];
    if (!asset_path(full_path, sizeof full_path, path)) {
        return false;
    }

    size_t file_size = 0;
    void *file_data = SDL_LoadFile(full_path, &file_size);   /* we own it: SDL_free */
    if (file_data == NULL) {
        SDL_Log("Music %s not loaded: %s", path, SDL_GetError());
        return false;
    }

    /* Decode the whole file. stb_vorbis fills in the channel count and
     * sample rate and returns the number of frames, with 'samples' pointing
     * at a buffer it malloc'ed (interleaved, 'channels' samples per frame).
     * A negative or zero result means the file isn't valid Ogg Vorbis. */
    int channels = 0, rate = 0;
    short *samples = NULL;
    int frames = stb_vorbis_decode_memory(file_data, (int)file_size, &channels, &rate, &samples);
    SDL_free(file_data);
    if (frames <= 0 || samples == NULL) {
        SDL_Log("Music %s could not be decoded", path);
        free(samples);   /* free(NULL) is fine */
        return false;
    }
    if (rate != AUDIO_SAMPLE_RATE || channels < 1 || channels > 2) {
        SDL_Log("Music %s: need %d Hz mono/stereo, got %d Hz x %d", path,
                AUDIO_SAMPLE_RATE, rate, channels);
        free(samples);
        return false;
    }

    /* Copy into our own SDL_malloc'ed stereo buffer, so all of OUR memory
     * goes through one allocator, and mono becomes L = R. */
    out->frames = SDL_malloc((size_t)frames * 2 * sizeof *out->frames);
    if (out->frames == NULL) {
        free(samples);
        return false;
    }
    for (int i = 0; i < frames; i++) {
        out->frames[i * 2 + 0] = samples[i * channels + 0];
        out->frames[i * 2 + 1] = samples[i * channels + (channels - 1)];   /* mono: same sample */
    }
    out->frame_count = frames;
    free(samples);

    SDL_Log("Loaded %s (%.1f s)", path, (double)frames / (double)AUDIO_SAMPLE_RATE);
    return true;
}

bool music_reload(Music *m, const char *path)
{
    music_free(m);   /* the track it held (if any) first: nothing leaks */
    return music_load(m, path);
}

void music_free(Music *m)
{
    SDL_free(m->frames);
    memset(m, 0, sizeof *m);
}
