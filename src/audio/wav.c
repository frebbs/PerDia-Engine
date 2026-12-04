/* =============================================================================
 * audio/wav.c: WAV file -> mono float samples, using SDL's own WAV reader
 * ============================================================================= */

#include "audio/wav.h"

#include <SDL3/SDL.h>
#include "core/paths.h"

bool wav_load(const char *path, int sample_rate, float gain, float **out_samples, int *out_count)
{
    char full_path[1024];
    if (!asset_path(full_path, sizeof full_path, path)) {
        return false;
    }

    /* SDL_LoadWAV fills 'spec' with the file's format and gives us a buffer
     * of raw bytes in THAT format. We own the buffer (SDL_free). */
    SDL_AudioSpec spec;
    Uint8 *data = NULL;
    Uint32 data_len = 0;
    if (!SDL_LoadWAV(full_path, &spec, &data, &data_len)) {
        SDL_Log("Sound %s not loaded: %s", path, SDL_GetError());
        return false;
    }

    /* Convert whatever the file holds into what the mixer wants: one channel
     * of 32-bit floats at our sample rate. SDL allocates the result. */
    const SDL_AudioSpec want = { .format = SDL_AUDIO_F32, .channels = 1, .freq = sample_rate };
    Uint8 *converted = NULL;
    int converted_len = 0;
    bool ok = SDL_ConvertAudioSamples(&spec, data, (int)data_len, &want, &converted, &converted_len);
    SDL_free(data);   /* the original bytes aren't needed any more */
    if (!ok || converted_len <= 0) {
        SDL_Log("Sound %s could not be converted: %s", path, SDL_GetError());
        SDL_free(converted);
        return false;
    }

    /* The bytes ARE floats now, so we can look at them through a float
     * pointer. Byte count / bytes per float = number of samples. */
    float *samples = (float *)converted;
    int count = converted_len / (int)sizeof(float);
    for (int i = 0; i < count; i++) {
        samples[i] = SDL_clamp(samples[i] * gain, -1.0f, 1.0f);
    }

    *out_samples = samples;   /* ownership passes to the caller */
    *out_count   = count;
    return true;
}
