/* =============================================================================
 * audio/mixer_voices.c: the mixer core's SOUNDS channel (see mixer.h):
 * starting a voice, and mixing the flat and the placed ones with their room
 *
 * A FLAT voice plays its samples at the gains it started with. A PLACED one
 * (a front works its targets out from a listener: audio/audio3d.h) glides
 * its gains, its reverb send and its low-pass to their targets a little
 * every sample, so a turn of the head never clicks; it may loop, and a stop
 * fades it out before its slot is freed.
 * ============================================================================= */

#include "audio/mixer.h"

#include "audio/sound3d.h"   /* sound3_pan_gains: the equal-power pan */

/* How fast a placed voice's gains, send and low-pass glide to their
 * targets: a step of 1 / (rate x 20 ms) of the gap a sample, a time
 * constant of about 20 ms (tuned: short enough to follow a quick turn,
 * long enough not to click). */
static const float GLIDE = 1.0f / ((float)AUDIO_SAMPLE_RATE * 0.02f);

/* A voice fading out after a stop is freed when every gain is under this (-80 dB). */
static const float SILENT = 1.0e-4f;

/* ---- The main thread ------------------------------------------------------------ */

MixerVoice *mixer_take_voice_locked(Mixer *m, const float *samples, int count, bool important)
{
    /* Copies of one waveform started together add up in phase (a clipped
     * roar) and push other sounds out of the pool: at most MIXER_SAME_START
     * of them may start within the first MIXER_SAME_WINDOW frames. */
    int same = 0;
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        const MixerVoice *voice = &m->voices[v];
        if (voice->active && voice->samples == samples && voice->pos < MIXER_SAME_WINDOW) same++;
    }
    if (same >= MIXER_SAME_START) return NULL;

    /* A free voice, or the one that STARTED earliest (by start number, not
     * by position: a long sound started later may be further in), an
     * ordinary sound before an important one. */
    MixerVoice *chosen = NULL, *oldest = NULL;
    for (int v = 0; v < MIXER_MAX_VOICES && chosen == NULL; v++) {
        MixerVoice *voice = &m->voices[v];
        if (!voice->active) {
            chosen = voice;
            continue;
        }
        const bool better = oldest == NULL || (oldest->important && !voice->important) ||
                            (oldest->important == voice->important && voice->started < oldest->started);
        if (better) oldest = voice;
    }
    if (chosen == NULL) chosen = oldest;
    SDL_memset(chosen, 0, sizeof *chosen);   /* every field zeroed: a flat voice's placed fields stay 0 */
    chosen->samples = samples;
    chosen->count = count;
    chosen->important = important;
    chosen->started = ++m->voice_counter;
    return chosen;
}

bool mixer_play(Mixer *m, const float *samples, int count, float volume, float pan, bool important)
{
    if (!m->on || samples == NULL || count <= 0) return false;
    float left, right;
    sound3_pan_gains(pan, &left, &right);   /* equal power: cos and sin of the pan's quarter turn */
    mixer_lock(m);
    MixerVoice *v = mixer_take_voice_locked(m, samples, count, important);
    if (v != NULL) {
        v->gain_l = left * volume;
        v->gain_r = right * volume;
        v->active = true;   /* last: the voice is whole */
    }
    mixer_unlock(m);
    return v != NULL;
}

void mixer_stop_samples(Mixer *m, const float *samples)
{
    mixer_lock(m);
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        if (m->voices[v].samples == samples) m->voices[v].active = false;
    }
    mixer_unlock(m);
}

void mixer_set_room(Mixer *m, AudioRoom room)
{
    mixer_lock(m);
    reverb_set(&m->reverb, room, AUDIO_SAMPLE_RATE);
    mixer_unlock(m);
}

/* ---- The audio thread ------------------------------------------------------------- */

/* One flat voice into 'n' frames of 'out'. */
static void mix_flat_voice(MixerVoice *v, float *out, int n)
{
    /* What it can give: the rest of the chunk, or of the sound. */
    const int count = SDL_min(n, v->count - v->pos);
    const float *src = v->samples + v->pos;   /* pointer arithmetic: skip 'pos' floats */
    for (int i = 0; i < count; i++) {
        out[i * 2 + 0] += src[i] * v->gain_l;
        out[i * 2 + 1] += src[i] * v->gain_r;
    }
    v->pos += count;
    if (v->pos >= v->count) v->active = false;   /* finished: the slot is free again */
}

/* One placed voice into 'n' frames of 'out' and its share into 'send'. Its
 * numbers are copied into locals for the loop (the compiler keeps them in
 * registers) and stored back at the end. */
static void mix_placed_voice(MixerVoice *v, float *out, float *send, int n)
{
    float gl = v->gain_l, gr = v->gain_r, sd = v->send, c = v->lowpass, y = v->filter_y;
    int pos = v->pos;
    for (int i = 0; i < n; i++) {
        if (pos >= v->count) {
            if (!v->loop) break;
            pos = 0;
        }
        gl += (v->target_l - gl) * GLIDE;
        gr += (v->target_r - gr) * GLIDE;
        sd += (v->target_send - sd) * GLIDE;
        c += (v->target_lowpass - c) * GLIDE;
        y += c * (v->samples[pos++] - y);   /* the one-pole low-pass: y follows x, slower as c falls */
        out[i * 2 + 0] += y * gl;
        out[i * 2 + 1] += y * gr;
        send[i] += y * sd;
    }
    v->gain_l = gl;
    v->gain_r = gr;
    v->send = sd;
    v->lowpass = c;
    v->filter_y = y;
    v->pos = pos;
    const bool ended = pos >= v->count && !v->loop;
    const bool faded = v->fading && gl < SILENT && gr < SILENT && sd < SILENT;
    if (ended || faded) v->active = false;   /* the slot is free again */
}

void mixer_mix_voices(Mixer *m, float *out, int frames)
{
    /* A chunk at a time: the send bus is one chunk long. */
    for (int done = 0; done < frames; done += AUDIO_MIX_FRAMES) {
        const int n = SDL_min(AUDIO_MIX_FRAMES, frames - done);
        float *dst = out + (size_t)done * AUDIO_CHANNELS;   /* pointer arithmetic: skip the frames done */
        for (int v = 0; v < MIXER_MAX_VOICES; v++) {
            MixerVoice *voice = &m->voices[v];
            if (voice->active && !voice->placed) mix_flat_voice(voice, dst, n);
        }
        SDL_memset(m->send_buffer, 0, (size_t)n * sizeof m->send_buffer[0]);
        for (int v = 0; v < MIXER_MAX_VOICES; v++) {
            MixerVoice *voice = &m->voices[v];
            if (voice->active && voice->placed) mix_placed_voice(voice, dst, m->send_buffer, n);
        }
        reverb_process(&m->reverb, m->send_buffer, dst, n);   /* the room: its tail rings on after the voices end */
    }
}
