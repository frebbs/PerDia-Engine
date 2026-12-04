/* =============================================================================
 * audio/wav.h: loading a .wav sound effect into mono float samples
 *
 * Generated sound effects are stored as WAV files. SDL reads WAV itself
 * (SDL_LoadWAV) and can convert any sample format, channel count and rate
 * into the one our mixer uses (SDL_ConvertAudioSamples), so no extra
 * library is needed.
 *
 * One function: it reads a file and allocates its result, and keeps
 * nothing. Its caller is audio_load_sfx_set (audio/audio.c), which keeps
 * each buffer as an AudioSound in an optional sound set.
 *
 * Example (from audio/audio.c):
 *     SDL_snprintf(path, sizeof path, "assets/sfx/%s/%s.wav", dir, sfx_name((SfxId)i));
 *     AudioSound *s = &a->sound_sets[set][i];
 *     if (wav_load(path, AUDIO_SAMPLE_RATE, AUDIO_SAMPLE_GAIN, &s->samples, &s->count))
 *         loaded++;   // s->samples is the Audio's now, freed in audio_shutdown
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* Loads 'path' (relative to the executable's folder) as mono 32-bit float
 * samples at 'sample_rate', multiplied by 'gain' and clipped to -1..1
 * (stereo is mixed down by SDL). Same ownership contract as
 * sfx_generate(): on success '*out_samples' is a NEW heap buffer the CALLER
 * owns (SDL_free). On failure it logs and returns false, setting nothing. */
bool wav_load(const char *path, int sample_rate, float gain, float **out_samples, int *out_count);
