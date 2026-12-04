/* =============================================================================
 * audio/audio.c: sound generation at start-up and the mixing callback
 * ============================================================================= */

#include "audio/audio.h"

#include <string.h>   /* memset */
#include "audio/wav.h"
#include "core/paths.h"    /* asset_path: is a sound's file there at all? */
#include "core/tuning.h"   /* tune.*: the tuned numbers */

/* Generated samples are normalised loud (-18 dBFS RMS); this brings them
 * near the synth sounds' level, so the per-sound volumes (audio/sound_events.c,
 * or the game's own GAME_SOUND_FOR_EVENT) suit both sets. */
#define AUDIO_SAMPLE_GAIN 0.5f

/* The calm layer (no drums) is ~7 dB quieter than the full mix; lifting it a
 * little (+2.5 dB) keeps the calm moments from sounding like the music
 * dipped, while the drums arriving still feel like a build. */
#define AUDIO_CALM_GAIN 1.33f

/* ---------------------------------------------------------------------------
 * Audio thread
 * --------------------------------------------------------------------------- */

/* Adds every active voice into 'out' ('frames' stereo frames). Runs on the
 * audio thread, with the stream locked by SDL. */
void audio_mix(Audio *a, float *out, int frames)
{
    memset(out, 0, (size_t)frames * AUDIO_CHANNELS * sizeof *out);

    for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
        AudioVoice *voice = &a->voices[v];
        if (!voice->active) continue;

        const AudioSound *s = voice->sound;
        /* How many samples this voice can give: the rest of the buffer,
         * or what's left of the sound, whichever is smaller. */
        int n = SDL_min(frames, s->count - voice->pos);
        const float *src = s->samples + voice->pos;   /* pointer arithmetic: skip 'pos' floats */
        for (int i = 0; i < n; i++) {
            out[i * 2 + 0] += src[i] * voice->gain_l;
            out[i * 2 + 1] += src[i] * voice->gain_r;
        }
        voice->pos += n;
        if (voice->pos >= s->count) {
            voice->active = false;   /* finished: the slot is free again */
        }
    }

    /* Music: one looping stereo track. When it reaches the end, it wraps
     * back to frame 0 (the loop file is cut so that's seamless). */
    if (a->music_current >= 0) {
        const Music *m    = &a->music[a->music_current];
        const Music *calm = &a->music_calm[a->music_current];
        const bool   layered = (calm->frames != NULL);
        /* The loop length: the shorter of the two layers, so both wrap together. */
        const int    length  = layered ? SDL_min(m->frame_count, calm->frame_count) : m->frame_count;
        /* Each track has its own gain, so they all sound as loud. The gain and
         * the two glide steps are the mixer's own COPIES of tuned numbers
         * (audio_take_tuning): this thread never reads 'tune' itself, which
         * the main thread may be rewriting (the dev tuning reload). */
        const float  scale   = a->music_volume * a->music_gain / 32768.0f;   /* 16-bit -> -1..1, then volume */
        /* The intensity glides a little every FRAME (not every chunk), so even
         * a fast change is a smooth ramp. */
        const float  up   = a->music_step_up;
        const float  down = a->music_step_down;
        for (int i = 0; i < frames; i++) {
            if (a->music_pos >= length) a->music_pos = 0;
            float full_l = (float)m->frames[a->music_pos * 2 + 0];
            float full_r = (float)m->frames[a->music_pos * 2 + 1];
            if (layered) {
                float t = a->music_intensity;
                if (t < a->music_target)      t = SDL_min(t + up, a->music_target);
                else if (t > a->music_target) t = SDL_max(t - down, a->music_target);
                a->music_intensity = t;
                /* A LINEAR blend: the calm layer is part of the full track
                 * (everything but the drums), so the shared parts stay at
                 * the same level all the way through the fade. */
                float calm_l = (float)calm->frames[a->music_pos * 2 + 0] * AUDIO_CALM_GAIN;
                float calm_r = (float)calm->frames[a->music_pos * 2 + 1] * AUDIO_CALM_GAIN;
                full_l = calm_l + (full_l - calm_l) * t;
                full_r = calm_r + (full_r - calm_r) * t;
            }
            out[i * 2 + 0] += full_l * scale;
            out[i * 2 + 1] += full_r * scale;
            a->music_pos++;
        }
    }

    /* Master volume, then a gentle "soft clip" so many loud sounds at once
     * get squashed smoothly instead of crackling. */
    for (int i = 0; i < frames * AUDIO_CHANNELS; i++) {
        float x = SDL_clamp(out[i] * a->master_volume, -1.0f, 1.0f);
        out[i] = x * (1.5f - 0.5f * x * x);
    }
}

/* SDL calls this from the audio thread when the stream needs more data.
 * 'additional_amount' is how many BYTES it wants right now. 'SDLCALL' makes
 * sure the function uses the calling convention SDL expects. */
static void SDLCALL audio_callback(void *userdata, SDL_AudioStream *stream,
                                   int additional_amount, int total_amount)
{
    (void)total_amount;   /* unused; the cast to void silences the warning */

    /* 'userdata' is the Audio pointer we gave SDL when opening the stream.
     * SDL stores it as 'void *' and hands it back; we cast it back. */
    Audio *a = userdata;

    const int frame_bytes = (int)(AUDIO_CHANNELS * sizeof(float));
    int frames_needed = additional_amount / frame_bytes;
    while (frames_needed > 0) {
        int frames = SDL_min(frames_needed, AUDIO_MIX_FRAMES);
        audio_mix(a, a->mix_buffer, frames);
        SDL_PutAudioStreamData(stream, a->mix_buffer, frames * frame_bytes);
        frames_needed -= frames;
    }
}

/* ---------------------------------------------------------------------------
 * Game thread
 * --------------------------------------------------------------------------- */

/* One frame's step of the intensity glide for a glide of 'seconds': a whole
 * glide (0 to 1) takes rate x seconds frames. 0 seconds (the list allows
 * it) means "at once": a step of 1, not a division by zero. */
static float glide_step(float seconds)
{
    return seconds > 0.0f ? 1.0f / ((float)AUDIO_SAMPLE_RATE * seconds) : 1.0f;
}

/* Copies the tuned numbers the mixer needs into '*a'. The caller holds the
 * stream lock (or there is no stream, so no audio thread). */
static void take_tuning_locked(Audio *a)
{
    const int columns = (int)SDL_arraysize(tune.music_gain);   /* a track past the last column uses the last */
    a->music_gain      = a->music_current >= 0 ? tune.music_gain[SDL_min(a->music_current, columns - 1)] : 1.0f;
    a->music_step_up   = glide_step(tune.music_intensity_rise);
    a->music_step_down = glide_step(tune.music_intensity_fall);
}

void audio_take_tuning(Audio *a)
{
    if (a->stream != NULL) SDL_LockAudioStream(a->stream);
    take_tuning_locked(a);
    if (a->stream != NULL) SDL_UnlockAudioStream(a->stream);
}

bool audio_init(Audio *a)
{
    memset(a, 0, sizeof *a);
    a->master_volume = 0.6f;
    a->music_volume  = 0.3f;    /* background level; loops are normalised to a -3 dBFS peak */
    a->music_current = -1;
    a->music_intensity = 1.0f;   /* no calm layer playing: full, as before M10 */
    a->music_target    = 1.0f;
    take_tuning_locked(a);       /* no stream yet, so no audio thread: nothing to lock */

    /* 1. Generate every sound (heap memory, start-up only). One that cannot
     *    be made (a design of no length in the game's sfx.def, or no memory)
     *    is left out with a log line: its samples stay NULL and audio_play
     *    skips it. Every other sound, and the music, still play. */
    for (int i = 0; i < SFX_COUNT; i++) {
        AudioSound *s = &a->sound_sets[AUDIO_SFX_SET_RETRO][i];
        if (!sfx_generate((SfxId)i, AUDIO_SAMPLE_RATE, &s->samples, &s->count)) {
            SDL_Log("Sound %d (%s) could not be made (a design with no length?): it stays silent", i, sfx_name((SfxId)i));
            s->samples = NULL;
            s->count   = 0;
        }
    }

    /* 2. Open the default output device with our format. SDL converts to
     *    whatever the hardware really uses. The device starts PAUSED. */
    SDL_AudioSpec spec = {
        .format   = SDL_AUDIO_F32,
        .channels = AUDIO_CHANNELS,
        .freq     = AUDIO_SAMPLE_RATE,
    };
    a->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, a);
    if (a->stream == NULL) {
        SDL_Log("No audio (game continues silently): %s", SDL_GetError());
        audio_shutdown(a);
        return false;
    }
    SDL_ResumeAudioStreamDevice(a->stream);
    return true;
}

void audio_shutdown(Audio *a)
{
    /* Close the stream FIRST: that stops the audio thread calling us, so
     * it can't be reading a sound while we free it below. */
    if (a->stream != NULL) {
        SDL_DestroyAudioStream(a->stream);
        a->stream = NULL;
    }
    for (int i = 0; i < AUDIO_MAX_MUSIC; i++) {
        music_free(&a->music[i]);
        music_free(&a->music_calm[i]);
    }
    a->music_current = -1;
    for (int set = 0; set < AUDIO_MAX_SFX_SETS; set++) {
        for (int i = 0; i < SFX_COUNT; i++) {
            AudioSound *s = &a->sound_sets[set][i];
            SDL_free(s->samples);   /* SDL_free(NULL) is allowed and does nothing */
            s->samples = NULL;
            s->count   = 0;
        }
    }
}

const AudioSound *audio_sound(const Audio *a, SfxId id)
{
    if (id < 0 || id >= SFX_COUNT) return NULL;
    /* The current set's version of the sound, or the synth one if this
     * set doesn't have it. */
    const AudioSound *sound = &a->sound_sets[a->sfx_set][id];
    if (sound->samples == NULL) {
        sound = &a->sound_sets[AUDIO_SFX_SET_RETRO][id];
    }
    return (sound->samples != NULL && sound->count > 0) ? sound : NULL;
}

void audio_play(Audio *a, SfxId id, float volume, float pan)
{
    if (a->stream == NULL || id < 0 || id >= SFX_COUNT) {
        return;
    }

    /* Equal-power panning: as the sound moves right, the left gain follows
     * a cosine and the right a sine, so it sounds equally loud everywhere.
     * Pan is scaled by tune.audio_pan_width (below 1 in the shipped tuning),
     * so nothing is ever completely in one ear. */
    float p     = SDL_clamp(pan, -1.0f, 1.0f) * tune.audio_pan_width;
    float angle = (p + 1.0f) * (SDL_PI_F * 0.25f);   /* 0 .. pi/2 */
    float gain_l = SDL_cosf(angle) * volume;
    float gain_r = SDL_sinf(angle) * volume;

    const AudioSound *sound = audio_sound(a, id);
    if (sound == NULL) {
        return;   /* a sound that could not be made at start-up (audio_init logged it) */
    }

    /* Lock: from here until the unlock, the audio thread can't run the
     * callback, so it can never see an AudioVoice we're half-way through writing. */
    SDL_LockAudioStream(a->stream);
    take_tuning_locked(a);   /* a few numbers: so a tuning reload reaches the mixer with the next sound */

    /* M14 review: a smart bomb starts dozens of identical explosions in one
     * tick. Copies of one waveform started together add up in phase (a
     * clipped roar) and pushed the bomb's own boom out of the mixer. So at
     * most AUDIO_SAME_START copies of a sound may start together (within
     * the first AUDIO_SAME_WINDOW samples); more would only be louder. */
    int same = 0;
    for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
        const AudioVoice *voice = &a->voices[v];
        if (voice->active && voice->sound == sound && voice->pos < AUDIO_SAME_WINDOW) same++;
    }
    if (same >= AUDIO_SAME_START) {
        SDL_UnlockAudioStream(a->stream);
        return;
    }

    /* Find a free voice, remembering the one that STARTED earliest in case
     * all are busy ("voice stealing"). Comparing start numbers, not play
     * positions: a long sound started later can be further along than a
     * short one started earlier. IMPORTANT sounds (sfx_important) are only
     * stolen when every busy voice is important. */
    AudioVoice *chosen = NULL;
    AudioVoice *oldest = NULL;
    for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
        AudioVoice *voice = &a->voices[v];
        if (!voice->active) {
            chosen = voice;
            break;
        }
        bool better = oldest == NULL || (oldest->important && !voice->important) ||
                      (oldest->important == voice->important && voice->started < oldest->started);
        if (better) oldest = voice;
    }
    if (chosen == NULL) {
        chosen = oldest;
    }
    chosen->important = sfx_important(id);
    chosen->sound  = sound;
    chosen->pos    = 0;
    chosen->started = ++a->voice_counter;
    chosen->gain_l = gain_l;
    chosen->gain_r = gain_r;
    chosen->active = true;

    SDL_UnlockAudioStream(a->stream);
}

bool audio_load_music(Audio *a, int slot, const char *path)
{
    /* No device: don't spend memory on music nobody can hear. */
    if (a->stream == NULL || slot < 0 || slot >= AUDIO_MAX_MUSIC) {
        return false;
    }
    /* Never replace a track the audio thread might be playing right now. */
    if (slot == a->music_current) {
        return false;
    }
    music_free(&a->music[slot]);
    return music_load(&a->music[slot], path);
}

bool audio_load_music_calm(Audio *a, int slot, const char *path)
{
    if (a->stream == NULL || slot < 0 || slot >= AUDIO_MAX_MUSIC || slot == a->music_current) {
        return false;   /* no device, bad slot, or the audio thread may be reading it */
    }
    music_free(&a->music_calm[slot]);
    return music_load(&a->music_calm[slot], path);
}

bool audio_music_loaded(const Audio *a, int slot)
{
    return slot >= 0 && slot < AUDIO_MAX_MUSIC && a->music[slot].frames != NULL;
}

void audio_adopt_music(Audio *a, int slot, Music *full, Music *calm)
{
    /* music_current is only ever WRITTEN by this (the main) thread, so
     * reading it here needs no lock; the audio thread only reads the slot
     * it names, and we never touch that one. */
    if (a->stream == NULL || slot < 0 || slot >= AUDIO_MAX_MUSIC || slot == a->music_current) {
        music_free(full);
        music_free(calm);
        return;
    }
    Music old_full = a->music[slot], old_calm = a->music_calm[slot];
    SDL_LockAudioStream(a->stream);
    a->music[slot]      = *full;   /* struct copies: the pointers change hands */
    a->music_calm[slot] = *calm;
    SDL_UnlockAudioStream(a->stream);
    music_free(&old_full);         /* (normally empty) */
    music_free(&old_calm);
    SDL_memset(full, 0, sizeof *full);   /* the caller no longer owns them */
    SDL_memset(calm, 0, sizeof *calm);
}

void audio_drop_music(Audio *a, int slot)
{
    if (slot < 0 || slot >= AUDIO_MAX_MUSIC || slot == a->music_current) return;
    Music old_full = a->music[slot], old_calm = a->music_calm[slot];
    if (a->stream != NULL) SDL_LockAudioStream(a->stream);
    SDL_memset(&a->music[slot], 0, sizeof a->music[slot]);
    SDL_memset(&a->music_calm[slot], 0, sizeof a->music_calm[slot]);
    if (a->stream != NULL) SDL_UnlockAudioStream(a->stream);
    music_free(&old_full);
    music_free(&old_calm);
}

void audio_set_music_intensity(Audio *a, float target)
{
    target = SDL_clamp(target, 0.0f, 1.0f);
    if (a->stream == NULL) {
        a->music_target = target;
        return;
    }
    SDL_LockAudioStream(a->stream);   /* the audio thread reads it */
    a->music_target = target;
    take_tuning_locked(a);            /* called every tick of play: the mixer's tuned numbers stay fresh */
    SDL_UnlockAudioStream(a->stream);
}

void audio_play_music(Audio *a, int slot)
{
    if (a->stream == NULL) {
        return;
    }
    if (slot >= AUDIO_MAX_MUSIC || (slot >= 0 && a->music[slot].frames == NULL)) {
        return;   /* nothing loaded there */
    }
    SDL_LockAudioStream(a->stream);   /* the audio thread reads these two */
    a->music_current = (slot < 0) ? -1 : slot;
    a->music_pos     = 0;
    take_tuning_locked(a);            /* AFTER music_current: the gain is this track's column */
    SDL_UnlockAudioStream(a->stream);
}

int audio_load_sfx_set(Audio *a, int set, const char *dir)
{
    if (set <= AUDIO_SFX_SET_RETRO || set >= AUDIO_MAX_SFX_SETS) {
        return 0;
    }
    int loaded = 0, failed = 0;
    for (int i = 0; i < SFX_COUNT; i++) {
        char path[256];
        SDL_snprintf(path, sizeof path, "assets/sfx/%s/%s.wav", dir, sfx_name((SfxId)i));
        AudioSound *s = &a->sound_sets[set][i];
        /* Loading a set again: free the old version first (M14 review: it
         * leaked), after stopping any voice still playing it. The lock keeps
         * the audio thread out while the samples change (without a device
         * there is no audio thread, and nothing to lock). */
        if (s->samples != NULL) {
            if (a->stream != NULL) SDL_LockAudioStream(a->stream);
            for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
                if (a->voices[v].sound == s) a->voices[v].active = false;
            }
            SDL_free(s->samples);
            s->samples = NULL;
            s->count   = 0;
            if (a->stream != NULL) SDL_UnlockAudioStream(a->stream);
        }
        /* A sound with no file is no error (the synth's plays: by design),
         * so it is not looked for and not logged; only a file that is there
         * and fails to load is (wav_load says why). */
        char full_path[1024];
        if (!asset_path(full_path, sizeof full_path, path) || !SDL_GetPathInfo(full_path, NULL)) {
            continue;
        }
        if (wav_load(path, AUDIO_SAMPLE_RATE, AUDIO_SAMPLE_GAIN, &s->samples, &s->count)) {
            loaded++;
        } else {
            failed++;
        }
    }
    /* One line for the whole set, however many sounds it leaves to the synth. */
    if (failed > 0) {
        SDL_Log("Sound set %d (%s): %d of %d sounds from files, %d failed to load; the rest are the synth's", set, dir, loaded,
                SFX_COUNT, failed);
    } else {
        SDL_Log("Sound set %d (%s): %d of %d sounds from files; the rest are the synth's", set, dir, loaded, SFX_COUNT);
    }
    return loaded;
}

void audio_set_sfx_set(Audio *a, int set)
{
    /* Only the game thread reads sfx_set (in audio_play), so no lock is
     * needed. Voices already playing keep their old sound. */
    if (set >= 0 && set < AUDIO_MAX_SFX_SETS) {
        a->sfx_set = set;
    }
}

void audio_set_volumes(Audio *a, float master, float music)
{
    if (a->stream == NULL) {
        a->master_volume = master;   /* no audio thread: nothing to lock */
        a->music_volume  = music;
        return;
    }
    SDL_LockAudioStream(a->stream);
    a->master_volume = master;
    a->music_volume  = music;
    take_tuning_locked(a);
    SDL_UnlockAudioStream(a->stream);
}
