/* =============================================================================
 * audio/audio.c: a game's sound in front of the mixer core (see audio.h):
 * its sounds by SfxId, its music by MusicId, its tuned numbers
 * ============================================================================= */

#include "audio/audio.h"

#include "audio/wav.h"
#include "core/paths.h"    /* asset_path: is a sound's file there at all? */
#include "core/tuning.h"   /* tune.*: the tuned numbers (main thread only) */

/* Generated samples are normalised loud (-18 dBFS RMS); this brings them
 * near the synth sounds' level, so the per-sound volumes (audio/sound_events.c,
 * or the game's own GAME_SOUND_FOR_EVENT) suit both sets. */
#define AUDIO_SAMPLE_GAIN 0.5f

/* The calm layer (no drums) is ~7 dB quieter than the full mix; lifting it a
 * little (+2.5 dB) keeps the calm moments from sounding like the music
 * dipped, while the drums arriving still feel like a build. */
#define AUDIO_CALM_GAIN 1.33f

/* ---- The music list -------------------------------------------------------------- */

/* The files' names without folder or ending, IN MusicId ORDER. */
static const char *const STEMS[MUSIC_COUNT] = {
    "menu",
#define GAME_MUSIC(id, stem) (stem),
#include "game/music.def"
#undef GAME_MUSIC
};

const char *music_track_path(MusicId id, bool calm)
{
    /* Two fixed tables of paths, built once: a returned pointer must stay
     * valid, so it can't point at a local array. Main thread only. */
    static char paths[2][MUSIC_COUNT][64];
    if (id < 0 || id >= MUSIC_COUNT) return "";
    char *path = paths[calm ? 1 : 0][id];
    if (path[0] == '\0') SDL_snprintf(path, sizeof paths[0][0], "assets/music/%s%s.ogg", STEMS[id], calm ? "_calm" : "");
    return path;
}

/* ---- Start and stop ----------------------------------------------------------------- */

/* Generates every sound into set 0 (heap memory, start-up only). One that
 * cannot be made (a design of no length in the game's sfx.def, or no
 * memory) is left out with a log line: its samples stay NULL and
 * audio_play skips it. */
static void make_sounds(Audio *a)
{
    SDL_memset(a, 0, sizeof *a);
    a->music_current = -1;
    a->music_target = 1.0f;   /* no calm layer playing: full */
    for (int i = 0; i < SFX_COUNT; i++) {
        AudioSound *s = &a->sound_sets[AUDIO_SFX_SET_RETRO][i];
        if (!sfx_generate((SfxId)i, AUDIO_SAMPLE_RATE, &s->samples, &s->count)) {
            SDL_Log("Sound %d (%s) could not be made (a design with no length?): it stays silent", i, sfx_name((SfxId)i));
            s->samples = NULL;
            s->count = 0;
        }
    }
}

bool audio_init(Audio *a)
{
    make_sounds(a);
    if (!mixer_open(&a->mix)) {
        SDL_Log("No audio (game continues silently)");
        audio_shutdown(a);
        return false;
    }
    audio_take_tuning(a);
    return true;
}

void audio_init_offline(Audio *a)
{
    make_sounds(a);
    mixer_open_offline(&a->mix);
    audio_take_tuning(a);
}

void audio_shutdown(Audio *a)
{
    /* The core FIRST: once it is closed no thread can be reading a sound
     * while it is freed below. */
    mixer_close(&a->mix);
    for (int set = 0; set < AUDIO_MAX_SFX_SETS; set++) {
        for (int i = 0; i < SFX_COUNT; i++) {
            AudioSound *s = &a->sound_sets[set][i];
            SDL_free(s->samples);   /* SDL_free(NULL) is allowed and does nothing */
            s->samples = NULL;
            s->count = 0;
        }
    }
    a->music_current = -1;
}

void audio_update(Audio *a)
{
    mixer_update(&a->mix);
}

/* ---- Tuning and volumes ----------------------------------------------------------------- */

/* The playing track's column of tune.music_gain (a track past the last
 * column uses the last); 1 with no track. */
static float track_gain(int track)
{
    const int columns = (int)SDL_arraysize(tune.music_gain);
    return track >= 0 ? tune.music_gain[SDL_min(track, columns - 1)] : 1.0f;
}

void audio_take_tuning(Audio *a)
{
    if (a->music_current >= 0) mixer_music_set_gain(&a->mix, track_gain(a->music_current));
    mixer_music_set_layer(&a->mix, a->music_target, tune.music_intensity_rise, tune.music_intensity_fall);
}

void audio_set_volumes(Audio *a, float master, float music)
{
    mixer_set_volumes(&a->mix, master, 1.0f, 1.0f, music);
    audio_take_tuning(a);
}

/* ---- Sounds -------------------------------------------------------------------------------- */

const AudioSound *audio_sound(const Audio *a, SfxId id)
{
    if (id < 0 || id >= SFX_COUNT) return NULL;
    /* The current set's version of the sound, or the synth one if this
     * set doesn't have it. */
    const AudioSound *sound = &a->sound_sets[a->sfx_set][id];
    if (sound->samples == NULL) sound = &a->sound_sets[AUDIO_SFX_SET_RETRO][id];
    return (sound->samples != NULL && sound->count > 0) ? sound : NULL;
}

void audio_play(Audio *a, SfxId id, float volume, float pan)
{
    const AudioSound *sound = audio_sound(a, id);
    if (!mixer_on(&a->mix) || sound == NULL) return;   /* off, a bad id, or a sound that could not be made */
    /* The pan is narrowed by tune.audio_pan_width (below 1 in the shipped
     * tuning), so nothing is ever completely in one ear. */
    const float p = SDL_clamp(pan, -1.0f, 1.0f) * tune.audio_pan_width;
    (void)mixer_play(&a->mix, sound->samples, sound->count, volume, p, sfx_important(id));
}

int audio_load_sfx_set(Audio *a, int set, const char *dir)
{
    if (set <= AUDIO_SFX_SET_RETRO || set >= AUDIO_MAX_SFX_SETS) return 0;
    int loaded = 0, failed = 0;
    for (int i = 0; i < SFX_COUNT; i++) {
        char path[256];
        SDL_snprintf(path, sizeof path, "assets/sfx/%s/%s.wav", dir, sfx_name((SfxId)i));
        AudioSound *s = &a->sound_sets[set][i];
        /* Loading a set again: the old version freed first, after the
         * voices still playing it are stopped (under the core's lock). */
        if (s->samples != NULL) {
            mixer_stop_samples(&a->mix, s->samples);
            SDL_free(s->samples);
            s->samples = NULL;
            s->count = 0;
        }
        /* A sound with no file is no error (the synth's plays: by design),
         * so it is not looked for and not logged; only a file that is there
         * and fails to load is (wav_load says why). */
        char full_path[1024];
        if (!asset_path(full_path, sizeof full_path, path) || !SDL_GetPathInfo(full_path, NULL)) continue;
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
    /* Only the main thread reads sfx_set (in audio_play): no lock. Voices
     * already playing keep their old sound. */
    if (set >= 0 && set < AUDIO_MAX_SFX_SETS) a->sfx_set = set;
}

/* ---- Music ----------------------------------------------------------------------------------- */

void audio_play_music(Audio *a, int track)
{
    if (!mixer_on(&a->mix) || track >= MUSIC_COUNT) return;
    if (track < 0) {
        mixer_music_stop(&a->mix, AUDIO_MUSIC_CROSSFADE);
        a->music_current = -1;
        return;
    }
    /* A file that is not there is remembered, so the next call (the next
     * tick) asks the file system nothing. Only "not there" is: a refusal for
     * another reason (no free decoder slot, a moment after quick switches)
     * is tried again. */
    char full_path[1024];
    if (a->music_missing[track]) return;
    if (!asset_path(full_path, sizeof full_path, music_track_path((MusicId)track, false)) || !SDL_GetPathInfo(full_path, NULL)) {
        a->music_missing[track] = true;
        return;
    }
    const MixerTrack t = {
        .path = music_track_path((MusicId)track, false),
        .layer_path = music_track_path((MusicId)track, true),   /* not there: no layer, the track plays in full */
        .loop = true,                                           /* the whole file: loop files are cut to join */
        .gain = track_gain(track),
        .layer_gain = AUDIO_CALM_GAIN,
    };
    if (!mixer_music_play(&a->mix, &t, AUDIO_MUSIC_CROSSFADE)) return;   /* no file: the one playing goes on */
    a->music_current = track;
    audio_take_tuning(a);
}

void audio_set_music_intensity(Audio *a, float target)
{
    a->music_target = SDL_clamp(target, 0.0f, 1.0f);
    mixer_music_set_layer(&a->mix, a->music_target, tune.music_intensity_rise, tune.music_intensity_fall);
}
