/* =============================================================================
 * audio/mixer.c: the mixer core (see mixer.h): opening and closing, the
 * volumes, live sources, and THE MIX
 *
 * THE THREADS, in full. Four threads may run at once; each line says what
 * it touches and why that is safe.
 *   AUDIO thread (SDL's): mixer_mix, called by SDL's callback with the
 *     stream's lock held for the whole call. Reads and writes every field
 *     of the Mixer except 'stream', 'on', 'subsystem', the narration's
 *     worker-side fields and the decoder pool's mutex-guarded slot states.
 *     It takes NO other lock (a live source's or a generated track's
 *     callback must not either: mixer.h), and allocates nothing.
 *   MAIN thread: every mixer_, mixer_music_ and narration_ call. Each one
 *     that changes what the mix reads holds the stream's lock round the
 *     change (mixer_lock), so the audio thread sees a change whole or not
 *     at all. While holding it the main thread takes no other lock, except
 *     narration_'s own calls (narration.h: its mutex, never wanted by the
 *     audio thread). The decoder pool's mutex is taken only OUTSIDE the
 *     stream's lock (mixer_music_play claims a slot before locking and
 *     lets one go after unlocking), so no two locks are ever held in two
 *     orders: no deadlock.
 *   MUSIC DECODER (music_file.c): touches only its own decoders and the
 *     rings' write side; publishes frames through atomics with release
 *     order, reads the audio thread's 'read' counter with acquire; takes
 *     only the pool's mutex, never the stream's. A ring is never written
 *     while it is free (only the worker frees a slot), and a deck lets go
 *     of a slot under the stream's lock before the slot is let go, so the
 *     audio thread never reads a ring that is being reused.
 *   VOICE DECODER (narration.c): its own, the same pattern (narration.h).
 * Closing: the stream is destroyed FIRST (SDL then never calls the
 * callback again, and waits for one that is running), then the music
 * decoder is joined and its rings freed, then the voice's.
 * OFFLINE there is no audio thread and no music decoder thread: the caller
 * of mixer_mix is the only thread that mixes, and it pumps the decoder
 * itself before each chunk; only the voice's decoder runs beside it.
 * ============================================================================= */

#include "audio/mixer.h"

/* ---- The lock ------------------------------------------------------------------ */

void mixer_lock(Mixer *m)
{
    if (m->stream != NULL) SDL_LockAudioStream(m->stream);
}

void mixer_unlock(Mixer *m)
{
    if (m->stream != NULL) SDL_UnlockAudioStream(m->stream);
}

static float clamp01(float v)
{
    return SDL_clamp(v, 0.0f, 1.0f);
}

/* ---- The audio thread ------------------------------------------------------------- */

/* The largest magnitude among 'count' samples. */
static float peak(const float *x, int count)
{
    float p = 0.0f;
    for (int i = 0; i < count; i++) {
        const float a = SDL_fabsf(x[i]);
        if (a > p) p = a;
    }
    return p;
}

/* Pulls 'frames' samples from every live source and adds them, times the
 * source's gain, to both channels of 'out'. */
static void mix_live(Mixer *m, float *out, int frames)
{
    for (int k = 0; k < MIXER_MAX_LIVE; k++) {
        const MixerLive *l = &m->live[k];
        if (l->pull == NULL) continue;
        SDL_memset(m->live_buffer, 0, (size_t)frames * sizeof m->live_buffer[0]);   /* a callback that writes nothing: silence */
        l->pull(l->ctx, m->live_buffer, frames);
        for (int i = 0; i < frames; i++) {
            float x = m->live_buffer[i] * l->gain;
            /* A simulation that blows up hands over NaN or infinity. A NaN
             * passes every comparison of the clamp in audio_out_finish and
             * reaches the sound card (a bang, or silence for good), so such
             * a sample is made silent before it is added to anything. */
            if (SDL_isnanf(x) || SDL_isinff(x)) x = 0.0f;
            out[i * 2 + 0] += x;
            out[i * 2 + 1] += x;
        }
    }
}

/* One chunk of at most AUDIO_MIX_FRAMES frames: THE MIX of mixer.h. */
static void mix_chunk(Mixer *m, float *out, int frames)
{
    const int count = frames * AUDIO_CHANNELS;
    SDL_memset(out, 0, (size_t)count * sizeof *out);
    mixer_mix_voices(m, out, frames);
    mix_live(m, out, frames);
    for (int i = 0; i < count; i++) out[i] *= m->sounds_volume;
    m->meter.sounds = peak(out, count);
    /* The music on its own bus first (for its meter), then into the rest. */
    SDL_memset(m->bus, 0, (size_t)count * sizeof m->bus[0]);
    mixer_music_mix(&m->music, m->bus, frames, m->music_volume);
    m->meter.music = peak(m->bus, count);
    for (int i = 0; i < count; i++) out[i] += m->bus[i];
    /* Everything so far is "the rest": the duck lowers it while the voice
     * speaks AND can be heard (a voice turned down to nothing, or a master
     * at nothing, must not hush the rest for words nobody hears). The
     * voice goes on top, never ducked. */
    const bool audible = m->voice_volume > 0.0f && m->master > 0.0f;
    audio_duck_apply(&m->duck, audible && narration_speaking(&m->voice), out, frames);
    SDL_memset(m->bus, 0, (size_t)count * sizeof m->bus[0]);
    narration_mix(&m->voice, m->bus, frames, m->voice_volume);
    m->meter.voice = peak(m->bus, count);
    for (int i = 0; i < count; i++) out[i] += m->bus[i];
    audio_out_finish(out, count, m->master);
    m->meter.out = peak(out, count);
}

void mixer_mix(Mixer *m, float *out, int frames)
{
    if (!m->on) {
        SDL_memset(out, 0, (size_t)frames * AUDIO_CHANNELS * sizeof *out);   /* off: silence */
        return;
    }
    while (frames > 0) {
        const int n = SDL_min(frames, AUDIO_MIX_FRAMES);   /* the buses hold one chunk */
        if (m->stream == NULL) music_files_pump(&m->music.files);   /* offline: decode here, before the chunk */
        mix_chunk(m, out, n);
        out += (size_t)n * AUDIO_CHANNELS;
        frames -= n;
    }
}

/* SDL calls this from the audio thread, with the stream locked, when the
 * device wants 'additional_amount' more BYTES. 'userdata' is the Mixer
 * handed to SDL_OpenAudioDeviceStream. */
static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    (void)total_amount;
    Mixer *m = userdata;
    const int frame_bytes = (int)(AUDIO_CHANNELS * sizeof(float));
    int frames_needed = additional_amount / frame_bytes;
    while (frames_needed > 0) {
        const int frames = SDL_min(frames_needed, AUDIO_MIX_FRAMES);
        mix_chunk(m, m->device_buffer, frames);
        SDL_PutAudioStreamData(stream, m->device_buffer, frames * frame_bytes);
        frames_needed -= frames;
    }
}

/* ---- Opening and closing ------------------------------------------------------------ */

/* What both opens share: zeroed, the volumes at 1, the engine's duck, a dry room. */
static void set_defaults(Mixer *m)
{
    SDL_memset(m, 0, sizeof *m);
    m->master = m->sounds_volume = m->voice_volume = m->music_volume = 1.0f;
    audio_duck_default(&m->duck, AUDIO_SAMPLE_RATE);
    reverb_clear(&m->reverb);
}

bool mixer_open(Mixer *m)
{
    set_defaults(m);
    /* SDL counts who started a subsystem: starting it again when the
     * program already has (an App, or a second mixer) is harmless, and
     * each start is ended once. */
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_Log("Audio: none (the program stays silent): %s", SDL_GetError());
        return false;
    }
    m->subsystem = true;
    const SDL_AudioSpec spec = { .format = SDL_AUDIO_F32, .channels = AUDIO_CHANNELS, .freq = AUDIO_SAMPLE_RATE };
    /* SDL converts our format to whatever the hardware uses. The device starts PAUSED. */
    m->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, m);
    if (m->stream == NULL) {
        SDL_Log("Audio: no device (the program stays silent): %s", SDL_GetError());
        mixer_close(m);
        return false;
    }
    m->on = true;
    (void)mixer_music_start(&m->music, true);     /* no decoder: file tracks refuse, the rest plays (logged) */
    (void)narration_start(&m->voice, m->stream);  /* no thread: the voice stays silent (logged) */
    SDL_ResumeAudioStreamDevice(m->stream);       /* the callback may run from here on */
    return true;
}

void mixer_open_offline(Mixer *m)
{
    set_defaults(m);
    m->on = true;
    (void)mixer_music_start(&m->music, false);
    (void)narration_start(&m->voice, NULL);
}

void mixer_close(Mixer *m)
{
    /* The stream FIRST: once it is destroyed the audio thread calls nothing
     * of ours, so nobody can be reading what is freed below. */
    if (m->stream != NULL) SDL_DestroyAudioStream(m->stream);
    m->stream = NULL;
    mixer_music_end(&m->music);
    narration_shutdown(&m->voice);
    const bool subsystem = m->subsystem;
    SDL_memset(m, 0, sizeof *m);   /* off: every call is a no-op from here */
    if (subsystem) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool mixer_on(const Mixer *m)
{
    return m->on;
}

void mixer_update(Mixer *m)
{
    if (!m->on) return;
    narration_update(&m->voice);
    mixer_music_reap(m);
}

/* ---- Volumes, the duck, the meters -------------------------------------------------- */

void mixer_set_volumes(Mixer *m, float master, float sounds, float voice, float music)
{
    if (!m->on) return;
    mixer_lock(m);
    m->master = clamp01(master);
    m->sounds_volume = clamp01(sounds);
    m->voice_volume = clamp01(voice);
    m->music_volume = clamp01(music);
    mixer_unlock(m);
}

void mixer_set_duck(Mixer *m, float depth, float attack, float hold, float release)
{
    if (!m->on) return;
    mixer_lock(m);
    /* A new shape, not a new start: the level stays where it is and glides
     * to the new depth, and a hold being waited out goes on (audio/duck.h). */
    audio_duck_reshape(&m->duck, depth, attack, hold, release, AUDIO_SAMPLE_RATE);
    mixer_unlock(m);
}

float mixer_duck_gain(Mixer *m)
{
    if (!m->on) return 1.0f;
    mixer_lock(m);
    const float gain = m->duck.gain;
    mixer_unlock(m);
    return gain;
}

MixerMeter mixer_meter(Mixer *m)
{
    if (!m->on) return (MixerMeter){ 0 };
    mixer_lock(m);
    const MixerMeter meter = m->meter;   /* a struct copy, whole: taken under the lock */
    mixer_unlock(m);
    return meter;
}

/* ---- Live sources ---------------------------------------------------------------------- */

int mixer_live_add(Mixer *m, MixerLiveFn pull, void *ctx, float gain)
{
    if (!m->on || pull == NULL) return -1;
    int slot = -1;
    mixer_lock(m);   /* the mix walks the slots: a source appears whole or not at all */
    for (int i = 0; i < MIXER_MAX_LIVE && slot < 0; i++) {
        if (m->live[i].pull == NULL) slot = i;
    }
    if (slot >= 0) m->live[slot] = (MixerLive){ .pull = pull, .ctx = ctx, .gain = SDL_max(gain, 0.0f) };
    mixer_unlock(m);
    return slot;
}

void mixer_live_set_gain(Mixer *m, int source, float gain)
{
    if (!m->on || source < 0 || source >= MIXER_MAX_LIVE) return;
    mixer_lock(m);
    if (m->live[source].pull != NULL) m->live[source].gain = SDL_max(gain, 0.0f);
    mixer_unlock(m);
}

void mixer_live_remove(Mixer *m, int source)
{
    if (!m->on || source < 0 || source >= MIXER_MAX_LIVE) return;
    /* The audio thread holds this lock for the whole of a mix, callbacks
     * included: once we have it no callback is running, and the cleared
     * slot is never called again. */
    mixer_lock(m);
    m->live[source] = (MixerLive){ 0 };
    mixer_unlock(m);
}
