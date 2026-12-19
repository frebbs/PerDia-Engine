/* =============================================================================
 * audio/host_audio.c: a host's sound, in front of the mixer core (see
 * host_audio.h)
 *
 * The core (audio/mixer.h) does the mixing, the locking and the threads.
 * What is the host's own: the copies of its sounds (played by number),
 * whether narration is on, and starting the core with the engine's defaults.
 * ============================================================================= */

#include "audio/host_audio.h"

#include "audio/wav.h"

static float clamp01(float v)
{
    return SDL_clamp(v, 0.0f, 1.0f);
}

/* ---- Start and stop ---------------------------------------------------------------- */

bool host_audio_init(HostAudio *a)
{
    SDL_memset(a, 0, sizeof *a);
    if (!mixer_open(&a->mix)) return false;   /* logged; off */
    a->narration = true;
    return true;
}

void host_audio_init_offline(HostAudio *a)
{
    SDL_memset(a, 0, sizeof *a);
    mixer_open_offline(&a->mix);
    a->narration = true;
}

void host_audio_shutdown(HostAudio *a)
{
    /* The core first: once it is closed no voice reads a sound's samples. */
    mixer_close(&a->mix);
    for (int i = 0; i < HOST_AUDIO_MAX_SOUNDS; i++) SDL_free(a->sounds[i].samples);   /* SDL_free(NULL) does nothing */
    SDL_memset(a, 0, sizeof *a);   /* off: every call is a no-op from here */
}

bool host_audio_on(const HostAudio *a)
{
    return mixer_on(&a->mix);
}

void host_audio_update(HostAudio *a)
{
    mixer_update(&a->mix);
}

/* ---- Volumes and the duck ---------------------------------------------------------- */

void host_audio_set_volumes(HostAudio *a, float master, float voice, float sounds, float music)
{
    mixer_set_volumes(&a->mix, master, sounds, voice, music);
}

void host_audio_set_narration(HostAudio *a, bool on)
{
    if (!host_audio_on(a) || a->narration == on) return;
    a->narration = on;   /* only this thread reads it */
    if (!on) narration_stop(&a->mix.voice);
}

void host_audio_set_duck(HostAudio *a, float depth, float attack, float hold, float release)
{
    mixer_set_duck(&a->mix, depth, attack, hold, release);
}

float host_audio_duck_gain(HostAudio *a)
{
    return mixer_duck_gain(&a->mix);
}

/* ---- The voice ------------------------------------------------------------------------ */

bool host_audio_voice_play(HostAudio *a, const char *path)
{
    if (!host_audio_on(a)) return false;
    if (!a->narration) {
        narration_stop(&a->mix.voice);
        return false;
    }
    return narration_play(&a->mix.voice, path);
}

void host_audio_voice_stop(HostAudio *a)
{
    if (host_audio_on(a)) narration_stop(&a->mix.voice);
}

void host_audio_voice_pause(HostAudio *a, bool paused)
{
    if (host_audio_on(a)) narration_pause(&a->mix.voice, paused);
}

bool host_audio_voice_playing(HostAudio *a)
{
    return host_audio_on(a) && narration_playing(&a->mix.voice);
}

bool host_audio_voice_paused(HostAudio *a)
{
    return host_audio_on(a) && narration_paused(&a->mix.voice);
}

float host_audio_voice_position(HostAudio *a)
{
    return host_audio_on(a) ? narration_position(&a->mix.voice) : 0.0f;
}

float host_audio_voice_length(HostAudio *a)
{
    return host_audio_on(a) ? narration_length(&a->mix.voice) : 0.0f;
}

/* ---- Sounds ------------------------------------------------------------------------------ */

/* Takes '*samples' (a heap buffer that becomes this front's) as the next
 * sound; returns its number. The core reads only samples a voice plays,
 * and none plays these yet, so no lock is needed. */
static int adopt_sound(HostAudio *a, float *samples, int count)
{
    const int id = a->sound_count++;
    a->sounds[id] = (HostAudioSound){ .samples = samples, .count = count };
    return id;
}

int host_audio_sound_add(HostAudio *a, const float *samples, int count)
{
    if (!host_audio_on(a) || samples == NULL || count <= 0 || a->sound_count >= HOST_AUDIO_MAX_SOUNDS) return -1;
    /* 'sizeof *copy' is one float's size: the buffer holds 'count' of them. */
    float *copy = SDL_malloc((size_t)count * sizeof *copy);
    if (copy == NULL) return -1;
    /* Copied one by one: a sample that is not a number (NaN, infinity) is
     * made silent, as a live source's is, so it never reaches the device. */
    for (int i = 0; i < count; i++) copy[i] = SDL_isnanf(samples[i]) || SDL_isinff(samples[i]) ? 0.0f : samples[i];
    return adopt_sound(a, copy, count);
}

int host_audio_sound_load(HostAudio *a, const char *path)
{
    if (!host_audio_on(a) || path == NULL || a->sound_count >= HOST_AUDIO_MAX_SOUNDS) return -1;
    float *samples = NULL;
    int count = 0;
    if (!wav_load(path, AUDIO_SAMPLE_RATE, 1.0f, &samples, &count) || count <= 0) {   /* wav_load logged why */
        SDL_free(samples);
        return -1;
    }
    return adopt_sound(a, samples, count);
}

void host_audio_sound_play(HostAudio *a, int sound, float volume, float pan)
{
    if (!host_audio_on(a) || sound < 0 || sound >= a->sound_count) return;
    const HostAudioSound *s = &a->sounds[sound];
    (void)mixer_play(&a->mix, s->samples, s->count, clamp01(volume), pan, false);
}

/* ---- Live sources --------------------------------------------------------------------------- */

int host_audio_live_add(HostAudio *a, MixerLiveFn pull, void *ctx, float gain)
{
    return mixer_live_add(&a->mix, pull, ctx, gain);
}

void host_audio_live_set_gain(HostAudio *a, int source, float gain)
{
    mixer_live_set_gain(&a->mix, source, gain);
}

void host_audio_live_remove(HostAudio *a, int source)
{
    mixer_live_remove(&a->mix, source);
}

/* ---- Music ------------------------------------------------------------------------------------ */

bool host_audio_music_play(HostAudio *a, const MixerTrack *track, float fade)
{
    return mixer_music_play(&a->mix, track, fade);
}

void host_audio_music_stop(HostAudio *a, float fade)
{
    mixer_music_stop(&a->mix, fade);
}

void host_audio_music_pause(HostAudio *a, bool paused)
{
    mixer_music_pause(&a->mix, paused);
}

bool host_audio_music_playing(HostAudio *a)
{
    return mixer_music_playing(&a->mix);
}

bool host_audio_music_paused(HostAudio *a)
{
    return mixer_music_paused(&a->mix);
}

/* ---- The mix ------------------------------------------------------------------------------------ */

void host_audio_mix(HostAudio *a, float *out, int frames)
{
    mixer_mix(&a->mix, out, frames);
}
