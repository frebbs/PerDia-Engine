/* =============================================================================
 * audio/audio3d.c: sounds at world points, the listener, the room
 * (see audio3d.h). The main thread's side only: the targets it works out
 * are written into the core's voices, which the core's mix glides to
 * (audio/mixer_voices.c).
 * ============================================================================= */

#include "audio/audio3d.h"

#include "core/tuning.h"     /* tune.audio_pan_width: read on the main thread only */

/* The core's lock round a change the audio thread may see. */
static void lock(Audio *a)
{
    mixer_lock(&a->mix);
}

static void unlock(Audio *a)
{
    mixer_unlock(&a->mix);
}

/* ---- Main thread ------------------------------------------------------------ */

/* The sums for one sound, the occluder asked if there is a listener. */
static Sound3Mix place(const Audio *a, Vec3 at, float volume, float *occlusion)
{
    *occlusion = 0.0f;
    if (!a->has_listener) {
        /* No listener: centred at its volume, as a flat sound with pan 0. */
        Sound3Mix m = { .lowpass = 1.0f, .send = volume, .distance_gain = 1.0f };
        sound3_pan_gains(0.0f, &m.left, &m.right);
        m.left *= volume;
        m.right *= volume;
        return m;
    }
    if (a->occluder != NULL) *occlusion = SDL_clamp(a->occluder(a->occluder_user, a->listener.pos, at), 0.0f, 1.0f);
    return sound3_mix(&a->listener, at, volume, *occlusion, tune.audio_pan_width);
}

Sound3Mix audio_mix_at(const Audio *a, Vec3 at, float volume)
{
    float occlusion;
    return place(a, at, volume, &occlusion);
}

/* Writes a voice's targets (lock held). 'jump': the voice is new, so it
 * starts at them instead of gliding from nothing. */
static void set_targets(MixerVoice *v, const Sound3Mix *m, bool jump)
{
    v->target_l = m->left;
    v->target_r = m->right;
    v->target_send = m->send;
    v->target_lowpass = m->lowpass;
    if (jump) {
        v->gain_l = m->left;
        v->gain_r = m->right;
        v->send = m->send;
        v->lowpass = m->lowpass;
    }
}

/* The voice 'h' names, if it still plays that sound (lock held). */
static MixerVoice *voice_of(Audio *a, AudioHandle h)
{
    if (h.started == 0 || h.voice < 0 || h.voice >= MIXER_MAX_VOICES) return NULL;
    MixerVoice *v = &a->mix.voices[h.voice];
    return (v->active && v->placed && !v->fading && v->started == h.started) ? v : NULL;
}

/* Works out every placed voice's targets again. Three steps, so the
 * occluder (a trace, maybe slow) never runs under the lock: copy what the
 * sums need, do the sums, write the answers to the voices that are still
 * the same sounds. */
static void replace_all(Audio *a)
{
    Uint64 started[MIXER_MAX_VOICES];
    lock(a);
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        const MixerVoice *voice = &a->mix.voices[v];
        const bool live = voice->active && voice->placed && !voice->fading;
        started[v] = live ? voice->started : 0;
    }
    unlock(a);
    Sound3Mix mix[MIXER_MAX_VOICES];
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        if (started[v] != 0) mix[v] = place(a, a->place[v].at, a->place[v].volume, &a->place[v].occlusion);
    }
    lock(a);
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        if (started[v] == 0) continue;
        MixerVoice *voice = voice_of(a, (AudioHandle){ v, started[v] });
        if (voice != NULL) set_targets(voice, &mix[v], false);
    }
    unlock(a);
}

void audio_set_listener(Audio *a, const AudioListener *ear)
{
    a->listener = *ear;   /* a struct copy: the caller's may go */
    a->has_listener = true;
    replace_all(a);
}

void audio_clear_listener(Audio *a)
{
    a->has_listener = false;
    replace_all(a);
}

void audio_set_occluder(Audio *a, AudioOccluder fn, void *user)
{
    a->occluder = fn;
    a->occluder_user = user;
}

void audio_set_room(Audio *a, AudioRoom room)
{
    mixer_set_room(&a->mix, room);
}

/* The floats' zero moved to 'origin' (a floating origin's rebase): every placed sound's float place is moved the
 * other way, so it stays at the same world point. A voice not playing is moved too: harmless, its place is written
 * afresh when it next plays. Before the listener is set: the gains are then worked out from the moved places. */
static void follow_origin(Audio *a, DVec3 origin)
{
    if (origin.x == a->origin.x && origin.y == a->origin.y && origin.z == a->origin.z) return;
    const Vec3 by = vec3((float)(origin.x - a->origin.x), (float)(origin.y - a->origin.y), (float)(origin.z - a->origin.z));
    for (int v = 0; v < MIXER_MAX_VOICES; v++) a->place[v].at = vec3_sub(a->place[v].at, by);
    a->origin = origin;
}

void audio_set_scene(Audio *a, const AudioScene *scene)
{
    follow_origin(a, scene->origin);
    audio_set_occluder(a, scene->occluder, scene->user);
    audio_set_listener(a, &scene->listener);
    audio_set_room(a, sound3_room_at(scene->zones, scene->zones != NULL ? scene->zone_count : 0, scene->listener.pos,
                                     scene->zone_fade, scene->outside));
}

AudioHandle audio_play_at(Audio *a, SfxId id, const AudioSpot *spot)
{
    const AudioHandle none = { -1, 0 };
    if (!mixer_on(&a->mix) || id < 0 || id >= SFX_COUNT) return none;
    const AudioSound *sound = audio_sound(a, id);
    if (sound == NULL) return none;   /* a sound that could not be made at start-up */
    const float volume = SDL_max(0.0f, spot->volume);
    float occlusion;
    const Sound3Mix m = place(a, spot->at, volume, &occlusion);   /* before the lock: it may trace */

    lock(a);
    MixerVoice *v = mixer_take_voice_locked(&a->mix, sound->samples, sound->count, sfx_important(id));
    if (v == NULL) {
        unlock(a);
        return none;
    }
    v->placed = true;
    v->loop = spot->loop;
    set_targets(v, &m, true);
    v->active = true;   /* last: the voice is whole */
    const AudioHandle h = { (int)(v - a->mix.voices), v->started };   /* pointer difference: the slot's index */
    unlock(a);
    a->place[h.voice] = (AudioPlace){ .at = spot->at, .volume = volume, .occlusion = occlusion };   /* the main thread's own */
    return h;
}

void audio_move(Audio *a, AudioHandle h, Vec3 at)
{
    lock(a);
    const bool playing = voice_of(a, h) != NULL;
    unlock(a);
    if (!playing) return;
    AudioPlace *p = &a->place[h.voice];
    p->at = at;
    const Sound3Mix m = place(a, at, p->volume, &p->occlusion);
    lock(a);
    MixerVoice *v = voice_of(a, h);   /* it may have ended meanwhile */
    if (v != NULL) set_targets(v, &m, false);
    unlock(a);
}

void audio_stop(Audio *a, AudioHandle h)
{
    lock(a);
    MixerVoice *v = voice_of(a, h);
    if (v != NULL) {
        v->fading = true;
        v->loop = false;
        v->target_l = v->target_r = v->target_send = 0.0f;
    }
    unlock(a);
}

bool audio_playing(Audio *a, AudioHandle h)
{
    lock(a);
    const bool playing = voice_of(a, h) != NULL;
    unlock(a);
    return playing;
}
