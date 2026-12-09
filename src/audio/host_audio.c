/* =============================================================================
 * audio/host_audio.c: a host's mixer (see host_audio.h)
 *
 * Three parts:
 *   THE AUDIO THREAD   the mix and SDL's callback;
 *   START AND STOP     the device, the voice's thread, the sounds' memory;
 *   THE MAIN THREAD    volumes, the voice, sounds and live sources: each
 *                      change inside the stream's lock.
 * ============================================================================= */

#include "audio/host_audio.h"

#include "audio/wav.h"

/* The lock every change the mix could see is made under. Offline (no
 * stream) there is no audio thread: the caller of host_audio_mix is the
 * only one, and there is nothing to lock. */
static void lock(HostAudio *a)
{
    if (a->stream != NULL) SDL_LockAudioStream(a->stream);
}

static void unlock(HostAudio *a)
{
    if (a->stream != NULL) SDL_UnlockAudioStream(a->stream);
}

static float clamp01(float v)
{
    return SDL_clamp(v, 0.0f, 1.0f);
}

/* ---- The audio thread ---------------------------------------------------------------- */

/* Adds every sounding sound into 'out' ('frames' stereo frames). */
static void mix_sounds(HostAudio *a, float *out, int frames)
{
    for (int v = 0; v < HOST_AUDIO_MAX_PLAYING; v++) {
        HostAudioPlaying *p = &a->playing[v];
        if (!p->active) continue;
        const HostAudioSound *s = &a->sounds[p->sound];
        const int n = SDL_min(frames, s->count - p->pos);   /* the rest of the chunk, or of the sound */
        const float *src = s->samples + p->pos;             /* pointer arithmetic: skip 'pos' floats */
        for (int i = 0; i < n; i++) {
            out[i * 2 + 0] += src[i] * p->gain_l;
            out[i * 2 + 1] += src[i] * p->gain_r;
        }
        p->pos += n;
        if (p->pos >= s->count) p->active = false;   /* finished: the slot is free again */
    }
}

/* Pulls 'frames' samples from every live source and adds them, times the
 * source's gain, to both channels of 'out'. */
static void mix_live(HostAudio *a, float *out, int frames)
{
    for (int k = 0; k < HOST_AUDIO_MAX_LIVE; k++) {
        const HostAudioLive *l = &a->live[k];
        if (l->pull == NULL) continue;
        SDL_memset(a->live_buffer, 0, (size_t)frames * sizeof a->live_buffer[0]);   /* a callback that writes nothing: silence */
        l->pull(l->ctx, a->live_buffer, frames);
        for (int i = 0; i < frames; i++) {
            float x = a->live_buffer[i] * l->gain;
            /* A simulation that blows up hands over NaN or infinity. Neither
             * survives as "loud": a NaN passes every comparison of the clamp
             * in audio_out_finish untouched and reaches the sound card, where
             * it is a bang or a driver's silence for good. Such a sample is
             * made silent here, before it is added to anything. */
            if (SDL_isnanf(x) || SDL_isinff(x)) x = 0.0f;
            out[i * 2 + 0] += x;
            out[i * 2 + 1] += x;
        }
    }
}

/* One chunk of at most AUDIO_MIX_FRAMES frames: THE MIX of host_audio.h. */
static void mix_chunk(HostAudio *a, float *out, int frames)
{
    SDL_memset(out, 0, (size_t)frames * AUDIO_CHANNELS * sizeof *out);
    mix_sounds(a, out, frames);
    mix_live(a, out, frames);
    for (int i = 0; i < frames * AUDIO_CHANNELS; i++) out[i] *= a->sounds_volume;
    /* Everything in 'out' so far is "the rest": the duck lowers it while
     * the voice speaks AND can be heard (a voice turned down to nothing, or
     * a master at nothing, must not hush the rest for words nobody hears).
     * The voice is added after, so it is never ducked. */
    const bool audible = a->voice_volume > 0.0f && a->master > 0.0f;
    audio_duck_apply(&a->duck, audible && narration_speaking(&a->voice), out, frames);
    narration_mix(&a->voice, out, frames, a->voice_volume);
    audio_out_finish(out, frames * AUDIO_CHANNELS, a->master);
}

void host_audio_mix(HostAudio *a, float *out, int frames)
{
    while (frames > 0) {
        const int n = SDL_min(frames, AUDIO_MIX_FRAMES);   /* the live buffer holds one chunk */
        mix_chunk(a, out, n);
        out += (size_t)n * AUDIO_CHANNELS;
        frames -= n;
    }
}

/* SDL calls this from the audio thread, with the stream locked, when the
 * device wants 'additional_amount' more BYTES. 'userdata' is the HostAudio
 * handed to SDL_OpenAudioDeviceStream. */
static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    (void)total_amount;
    HostAudio *a = userdata;
    const int frame_bytes = (int)(AUDIO_CHANNELS * sizeof(float));
    int frames_needed = additional_amount / frame_bytes;
    while (frames_needed > 0) {
        const int frames = SDL_min(frames_needed, AUDIO_MIX_FRAMES);
        mix_chunk(a, a->mix_buffer, frames);
        SDL_PutAudioStreamData(stream, a->mix_buffer, frames * frame_bytes);
        frames_needed -= frames;
    }
}

/* ---- Start and stop --------------------------------------------------------------------- */

/* What both inits share: zeroed, the volumes at 1, narration on, the engine's duck. */
static void set_defaults(HostAudio *a)
{
    SDL_memset(a, 0, sizeof *a);
    a->master = a->voice_volume = a->sounds_volume = 1.0f;
    a->narration = true;
    audio_duck_default(&a->duck, AUDIO_SAMPLE_RATE);
}

bool host_audio_init(HostAudio *a)
{
    set_defaults(a);
    /* SDL counts who started a subsystem: starting it again when the
     * program already has (an App beside this mixer) is harmless, and each
     * start is ended once. */
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_Log("Host audio: none (the program stays silent): %s", SDL_GetError());
        return false;
    }
    a->subsystem = true;
    const SDL_AudioSpec spec = { .format = SDL_AUDIO_F32, .channels = AUDIO_CHANNELS, .freq = AUDIO_SAMPLE_RATE };
    /* SDL converts our format to whatever the hardware uses. The device starts PAUSED. */
    a->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, a);
    if (a->stream == NULL) {
        SDL_Log("Host audio: no device (the program stays silent): %s", SDL_GetError());
        host_audio_shutdown(a);
        return false;
    }
    a->on = true;
    (void)narration_start(&a->voice, a->stream);   /* no thread: sounds still play, the voice stays silent (logged) */
    SDL_ResumeAudioStreamDevice(a->stream);
    return true;
}

void host_audio_init_offline(HostAudio *a)
{
    set_defaults(a);
    a->on = true;
    (void)narration_start(&a->voice, NULL);
}

void host_audio_shutdown(HostAudio *a)
{
    /* The stream FIRST: once it is destroyed the audio thread calls nothing
     * of ours, so nobody can be reading what is freed below. */
    if (a->stream != NULL) SDL_DestroyAudioStream(a->stream);
    a->stream = NULL;
    narration_shutdown(&a->voice);
    for (int i = 0; i < HOST_AUDIO_MAX_SOUNDS; i++) SDL_free(a->sounds[i].samples);   /* SDL_free(NULL) does nothing */
    const bool subsystem = a->subsystem;
    SDL_memset(a, 0, sizeof *a);   /* off: every call is a no-op from here */
    if (subsystem) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool host_audio_on(const HostAudio *a)
{
    return a->on;
}

void host_audio_update(HostAudio *a)
{
    if (a->on) narration_update(&a->voice);
}

/* ---- The main thread: volumes and the duck ------------------------------------------------ */

void host_audio_set_volumes(HostAudio *a, float master, float voice, float sounds)
{
    if (!a->on) return;
    lock(a);
    a->master = clamp01(master);
    a->voice_volume = clamp01(voice);
    a->sounds_volume = clamp01(sounds);
    unlock(a);
}

void host_audio_set_narration(HostAudio *a, bool on)
{
    if (!a->on || a->narration == on) return;
    a->narration = on;   /* only this thread reads it */
    if (!on) narration_stop(&a->voice);
}

void host_audio_set_duck(HostAudio *a, float depth, float attack, float hold, float release)
{
    if (!a->on) return;
    lock(a);
    /* A new shape, not a new start: the level stays where it is and glides
     * to the new depth, and a hold being waited out goes on (audio/duck.h). */
    audio_duck_reshape(&a->duck, depth, attack, hold, release, AUDIO_SAMPLE_RATE);
    unlock(a);
}

float host_audio_duck_gain(HostAudio *a)
{
    if (!a->on) return 1.0f;
    lock(a);
    const float gain = a->duck.gain;
    unlock(a);
    return gain;
}

/* ---- The main thread: the voice ------------------------------------------------------------- */

bool host_audio_voice_play(HostAudio *a, const char *path)
{
    if (!a->on) return false;
    if (!a->narration) {
        narration_stop(&a->voice);
        return false;
    }
    return narration_play(&a->voice, path);
}

void host_audio_voice_stop(HostAudio *a)
{
    if (a->on) narration_stop(&a->voice);
}

void host_audio_voice_pause(HostAudio *a, bool paused)
{
    if (a->on) narration_pause(&a->voice, paused);
}

bool host_audio_voice_playing(HostAudio *a)
{
    return a->on && narration_playing(&a->voice);
}

bool host_audio_voice_paused(HostAudio *a)
{
    return a->on && narration_paused(&a->voice);
}

float host_audio_voice_position(HostAudio *a)
{
    return a->on ? narration_position(&a->voice) : 0.0f;
}

float host_audio_voice_length(HostAudio *a)
{
    return a->on ? narration_length(&a->voice) : 0.0f;
}

/* ---- The main thread: sounds ------------------------------------------------------------------ */

/* Takes '*samples' (a heap buffer that becomes the mixer's) as the next
 * sound; returns its number. The audio thread reads only sounds a playing
 * slot names, and none names this one yet, so no lock is needed. */
static int adopt_sound(HostAudio *a, float *samples, int count)
{
    const int id = a->sound_count++;
    a->sounds[id] = (HostAudioSound){ .samples = samples, .count = count };
    return id;
}

int host_audio_sound_add(HostAudio *a, const float *samples, int count)
{
    if (!a->on || samples == NULL || count <= 0 || a->sound_count >= HOST_AUDIO_MAX_SOUNDS) return -1;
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
    if (!a->on || path == NULL || a->sound_count >= HOST_AUDIO_MAX_SOUNDS) return -1;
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
    if (!a->on || sound < 0 || sound >= a->sound_count) return;
    /* Equal-power panning: the left gain follows a cosine and the right a
     * sine as the sound moves right, so it is as loud everywhere. */
    const float angle = (SDL_clamp(pan, -1.0f, 1.0f) + 1.0f) * (SDL_PI_F * 0.25f);   /* 0 .. pi/2 */
    const float v = clamp01(volume);
    lock(a);
    /* A free slot, or else the one that STARTED earliest (compared by start
     * number, not by position: a long sound started later may be further in). */
    HostAudioPlaying *chosen = &a->playing[0];
    for (int i = 0; i < HOST_AUDIO_MAX_PLAYING; i++) {
        HostAudioPlaying *p = &a->playing[i];
        if (!p->active) {
            chosen = p;
            break;
        }
        if (p->started < chosen->started) chosen = p;
    }
    *chosen = (HostAudioPlaying){ .sound = sound, .pos = 0, .gain_l = SDL_cosf(angle) * v, .gain_r = SDL_sinf(angle) * v,
                                  .started = ++a->play_counter, .active = true };
    unlock(a);
}

/* ---- The main thread: live sources -------------------------------------------------------------- */

int host_audio_live_add(HostAudio *a, HostAudioLiveFn pull, void *ctx, float gain)
{
    if (!a->on || pull == NULL) return -1;
    int slot = -1;
    lock(a);   /* the mix walks the slots: a source appears whole or not at all */
    for (int i = 0; i < HOST_AUDIO_MAX_LIVE && slot < 0; i++) {
        if (a->live[i].pull == NULL) slot = i;
    }
    if (slot >= 0) a->live[slot] = (HostAudioLive){ .pull = pull, .ctx = ctx, .gain = SDL_max(gain, 0.0f) };
    unlock(a);
    return slot;
}

void host_audio_live_set_gain(HostAudio *a, int source, float gain)
{
    if (!a->on || source < 0 || source >= HOST_AUDIO_MAX_LIVE) return;
    lock(a);
    if (a->live[source].pull != NULL) a->live[source].gain = SDL_max(gain, 0.0f);
    unlock(a);
}

void host_audio_live_remove(HostAudio *a, int source)
{
    if (!a->on || source < 0 || source >= HOST_AUDIO_MAX_LIVE) return;
    /* The audio thread holds this lock for the whole of a mix, callbacks
     * included: once we have it no callback is running, and the cleared
     * slot is never called again. */
    lock(a);
    a->live[source] = (HostAudioLive){ 0 };
    unlock(a);
}
