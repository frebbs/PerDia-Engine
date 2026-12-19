/* =============================================================================
 * tests/test_sfx.c: the synthesiser (audio/sfx.h, audio/sfx_internal.h)
 *
 * Built once per game, like every engine test, so it sees that game's own
 * sounds (game/sfx.def) as well as the engine's. It checks:
 *   - every sound that uses neither 'delay' nor 'restrike' renders, sample
 *     for sample, as the synthesiser did before those two fields existed:
 *     reference_render below is a frozen copy of that synthesiser, so the
 *     check holds on any machine (a recorded checksum would depend on the
 *     maths library's sinf and powf);
 *   - sfx_generate, sfx_render and a buffer that is too short agree;
 *   - a delayed layer is silent until its delay, then the same layer moved
 *     along; a restruck layer has an envelope peak on every note;
 *   - every sound has a name of its own (the names are a sound set's file
 *     names), the screens' back and pause sounds among them;
 *   - a sound set (a game's GAME_SFX_SET) holding one WAV gives that sound
 *     and leaves the synth's for every other.
 * No audio device, no window: the sound set's WAV is written beside the
 * test program and removed again.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "test_common.h"
#include "audio/audio.h"      /* the game's front, on an offline core: no device */
#include "audio/host_audio.h" /* a host's front, to compare with the game's */
#include "audio/music_synth.h"
#include "audio/sfx.h"
#include "audio/sfx_internal.h"
#include "core/tuning.h"      /* tune.music_gain: what the mixer takes a copy of */
#include "core/paths.h"       /* asset_path: where the sound set's folder goes */

enum {
    RATE = 48000,            /* the mixer's rate (audio/audio.h) */
    TEST_RATE = 8000,        /* the made-up designs below: a lower rate, fewer samples */
    MAX_SAMPLES = 4 * RATE,  /* room for the longest sound, 4 seconds */
};

/* The buffers are static (in the program's data, not on the stack): at
 * 192,000 floats each they are too big for a function's frame. */
static float g_got[MAX_SAMPLES];
static float g_want[MAX_SAMPLES];

/* ---- The synthesiser as it was before 'delay' and 'restrike' ---------------
 * Frozen on purpose: do not change it when the synthesiser changes. A sound
 * that uses neither field must still render exactly like this. */
static Uint32 reference_noise(Uint32 *state)
{
    Uint32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void reference_layer(const Layer *L, int sample_rate, float *out, int count)
{
    Uint32 rng = 0x9E3779B9u;
    float phase = 0.0f, noise = 0.0f, lp = 0.0f;
    int n = (int)(L->duration * (float)sample_rate);
    if (n > count) n = count;
    for (int i = 0; i < n; i++) {
        float t = (float)i / (float)n;
        float freq = L->freq_start * SDL_powf(L->freq_end / L->freq_start, t);
        if (L->steps > 1) {
            int step = (int)(t * (float)L->steps);
            freq = L->freq_start * SDL_powf(L->step_ratio, (float)step);
        }
        float prev_phase = phase;
        phase += freq / (float)sample_rate;
        phase -= SDL_floorf(phase);
        float s = 0.0f;
        switch (L->wave) {
        case WAVE_SQUARE:   s = (phase < L->duty) ? 1.0f : -1.0f;      break;
        case WAVE_SAW:      s = 2.0f * phase - 1.0f;                   break;
        case WAVE_TRIANGLE: s = 1.0f - 4.0f * SDL_fabsf(phase - 0.5f); break;
        case WAVE_SINE:     s = SDL_sinf(phase * 2.0f * SDL_PI_F);     break;
        case WAVE_NOISE:
            if (phase < prev_phase) noise = (float)(reference_noise(&rng) & 0xFFFF) / 32767.5f - 1.0f;
            s = noise;
            break;
        }
        float k = L->filter_start + (L->filter_end - L->filter_start) * t;
        lp += k * (s - lp);
        float tsec = (float)i / (float)sample_rate;
        float env = SDL_powf(1.0f - t, L->decay_power);
        if (L->attack > 0.0f && tsec < L->attack) env *= tsec / L->attack;
        out[i] += lp * env * L->volume;
    }
}

/* Renders 'def' the old way into 'out'; returns the sample count. */
static int reference_render(const SfxDef *def, int sample_rate, float *out, int capacity)
{
    float longest = 0.0f;
    for (int l = 0; l < def->layer_count; l++) longest = SDL_max(longest, def->layers[l].duration);
    const int count = SDL_min((int)(longest * (float)sample_rate), capacity);
    SDL_memset(out, 0, (size_t)count * sizeof *out);
    for (int l = 0; l < def->layer_count; l++) reference_layer(&def->layers[l], sample_rate, out, count);
    for (int i = 0; i < count; i++) out[i] = SDL_clamp(out[i], -1.0f, 1.0f);
    return count;
}

/* True if 'def' uses either new field (a game's own sound may). */
static bool uses_new_fields(const SfxDef *def)
{
    for (int l = 0; l < def->layer_count; l++) {
        if (def->layers[l].delay != 0.0f || def->layers[l].restrike) return true;
    }
    return false;
}

/* Same samples, bit for bit (same_bytes compares the bytes of the floats). */
static bool same_samples(const float *a, const float *b, int count)
{
    return same_bytes(a, b, (size_t)count * sizeof *a);
}

/* ---- Every sound ------------------------------------------------------------ */

/* Each sound without the new fields renders exactly as before they existed. */
static void test_unchanged_sounds(void)
{
    int compared = 0;
    for (int id = 0; id < SFX_COUNT; id++) {
        const SfxDef *def = sfx_design((SfxId)id);
        if (uses_new_fields(def)) continue;
        const int want = reference_render(def, RATE, g_want, MAX_SAMPLES);
        const int got = sfx_render((SfxId)id, RATE, g_got, MAX_SAMPLES);
        CHECK(got == want && got == sfx_length((SfxId)id, RATE));
        if (got != want || !same_samples(g_got, g_want, got)) {
            fprintf(stderr, "  sound %s renders differently from the reference\n", sfx_name((SfxId)id));
            g_failures++;
        }
        compared++;
    }
    CHECK(compared >= SFX_POP + 1);   /* at least every engine sound */
}

/* sfx_generate (the mixer's way) gives the samples sfx_render does, and a
 * buffer too short for a sound gets the sound's first samples. */
static void test_generate_render_agree(void)
{
    for (int id = 0; id < SFX_COUNT; id++) {
        float *samples = NULL;   /* OWNED once generated: freed below */
        int count = 0;
        REQUIRE(sfx_generate((SfxId)id, RATE, &samples, &count));
        REQUIRE(count <= MAX_SAMPLES);
        CHECK(sfx_render((SfxId)id, RATE, g_got, MAX_SAMPLES) == count);
        CHECK(same_samples(samples, g_got, count));
        const int half = count / 2;
        CHECK(sfx_render((SfxId)id, RATE, g_want, half) == half);
        CHECK(same_samples(samples, g_want, half));
        SDL_free(samples);
    }
    CHECK(sfx_render((SfxId)0, RATE, g_got, 0) == 0);
}

/* ---- The new fields, on designs written here --------------------------------- */

/* A plain tone: one sine layer at a fixed pitch. */
static SfxDef tone(float duration, float decay_power)
{
    SfxDef d;
    SDL_zero(d);   /* every field 0 (and the padding: the tests compare bytes) */
    d.layer_count = 1;
    d.layers[0].wave = WAVE_SINE;
    d.layers[0].freq_start = d.layers[0].freq_end = 440.0f;
    d.layers[0].duration = duration;
    d.layers[0].attack = 0.003f;
    d.layers[0].decay_power = decay_power;
    d.layers[0].volume = 0.5f;
    d.layers[0].filter_start = d.layers[0].filter_end = 1.0f;
    return d;
}

/* A delayed layer: silence until its delay, then exactly the undelayed
 * layer, moved along; the sound is longer by the delay. */
static void test_delay(void)
{
    const SfxDef plain = tone(0.2f, 1.5f);
    SfxDef late = plain;
    late.layers[0].delay = 0.25f;
    const int start = (int)(0.25f * (float)TEST_RATE);
    const int n = sfx_design_render(&plain, TEST_RATE, g_want, MAX_SAMPLES);
    const int m = sfx_design_render(&late, TEST_RATE, g_got, MAX_SAMPLES);
    CHECK(n == sfx_design_length(&plain, TEST_RATE));
    CHECK(m == n + start);
    bool silent = true;
    for (int i = 0; i < start; i++) silent = silent && g_got[i] == 0.0f;
    CHECK(silent);
    CHECK(same_samples(g_got + start, g_want, n));

    /* Two layers, the second delayed past the first's end: a gap of silence between. */
    SfxDef two = plain;
    two.layer_count = 2;
    two.layers[1] = plain.layers[0];
    two.layers[1].delay = 0.3f;
    const int len = sfx_design_render(&two, TEST_RATE, g_got, MAX_SAMPLES);
    CHECK(len == (int)(0.3f * (float)TEST_RATE) + n);
    float gap = 0.0f, second = 0.0f;
    for (int i = n; i < (int)(0.3f * (float)TEST_RATE); i++) gap = SDL_max(gap, SDL_fabsf(g_got[i]));
    for (int i = (int)(0.3f * (float)TEST_RATE); i < len; i++) second = SDL_max(second, SDL_fabsf(g_got[i]));
    CHECK(gap == 0.0f && second > 0.3f);
}

/* How many times the loudness jumps up: the samples cut into blocks of
 * 5 ms, a strike is a block at least twice as loud as the one before and
 * louder than a quarter of the loudest. */
static int count_strikes(const float *s, int count, int sample_rate)
{
    const int block = sample_rate / 200;
    float loudest = 0.0f;
    for (int i = 0; i < count; i++) loudest = SDL_max(loudest, SDL_fabsf(s[i]));
    int strikes = 0;
    float prev = 0.0f;
    for (int b = 0; b + block <= count; b += block) {
        float peak = 0.0f;
        for (int i = b; i < b + block; i++) peak = SDL_max(peak, SDL_fabsf(s[i]));
        if (peak > 2.0f * prev && peak > 0.25f * loudest) strikes++;
        prev = peak;
    }
    return strikes;
}

/* A restruck layer of three notes is struck three times, each note as loud
 * as the first at its start; without restrike, one strike and a fade. */
static void test_restrike(void)
{
    SfxDef held = tone(0.9f, 2.5f);
    held.layers[0].steps = 3;
    held.layers[0].step_ratio = 0.8f;
    SfxDef struck = held;
    struck.layers[0].restrike = true;
    const int n = sfx_design_render(&held, TEST_RATE, g_want, MAX_SAMPLES);
    CHECK(sfx_design_render(&struck, TEST_RATE, g_got, MAX_SAMPLES) == n);
    CHECK(count_strikes(g_want, n, TEST_RATE) == 1);
    CHECK(count_strikes(g_got, n, TEST_RATE) == 3);

    /* The third note's first 10 ms is about as loud as the first note's. */
    const int note = n / 3, w = TEST_RATE / 100;
    float first = 0.0f, third = 0.0f, third_held = 0.0f;
    for (int i = 0; i < w; i++) {
        first = SDL_max(first, SDL_fabsf(g_got[i]));
        third = SDL_max(third, SDL_fabsf(g_got[2 * note + i]));
        third_held = SDL_max(third_held, SDL_fabsf(g_want[2 * note + i]));
    }
    CHECK(third > 0.8f * first && third_held < 0.2f * first);

    /* Restrike means nothing without steps: the same samples. */
    SfxDef one = tone(0.3f, 1.0f);
    SfxDef one_struck = one;
    one_struck.layers[0].restrike = true;
    const int k = sfx_design_render(&one, TEST_RATE, g_want, MAX_SAMPLES);
    CHECK(sfx_design_render(&one_struck, TEST_RATE, g_got, MAX_SAMPLES) == k);
    CHECK(same_samples(g_got, g_want, k));
}

/* An id out of range reads as the first design; a sound lasts as its longest layer. */
static void test_design_lookup(void)
{
    CHECK(sfx_design(SFX_COUNT) == sfx_design((SfxId)0));
    /* A game designs an engine sound again with a GAME_SFX_REDESIGN line
     * (the labs do: labs/tests/test_labs_interface.c): never one of its own,
     * never an id out of range, and SFX_ENGINE_COUNT is where its own begin. */
    CHECK(SFX_ENGINE_COUNT == (int)SFX_PAUSE_CLOSE + 1 && SFX_ENGINE_COUNT <= (int)SFX_COUNT);
    for (int id = SFX_ENGINE_COUNT; id <= SFX_COUNT; id++) CHECK(!sfx_redesigned((SfxId)id));
    CHECK(!sfx_redesigned((SfxId)-1));
    CHECK(sfx_design(SFX_SHOT)->layer_count == 2);
    CHECK(sfx_length(SFX_SHOT, RATE) == (int)(0.09f * (float)RATE));
}

/* True if every one of the 'count' samples is a finite number in -1..1. */
static bool all_sane(const float *s, int count)
{
    for (int i = 0; i < count; i++) {
        if (!(s[i] >= -1.0f && s[i] <= 1.0f)) return false;   /* false for NaN too: it fails every comparison */
    }
    return true;
}

/* A design is a game's data and is not trusted: a layer count past the
 * array, a pitch of 0 or below, a negative delay or a duration that is not
 * a number must give a sound (or none), never a read or write outside a
 * buffer, a NaN sample or a length out of all bounds. (The Debug build's
 * ASan and UBSan stop the test on the first two.) */
static void test_untrusted_design(void)
{
    /* layer_count 3 reads as 2 (the array's size); below 0 as none. */
    SfxDef two = tone(0.2f, 1.5f);
    two.layer_count = 2;
    two.layers[1] = two.layers[0];
    two.layers[1].freq_start = two.layers[1].freq_end = 660.0f;
    SfxDef three = two;
    three.layer_count = 3;
    const int n = sfx_design_render(&two, TEST_RATE, g_want, MAX_SAMPLES);
    CHECK(sfx_design_length(&three, TEST_RATE) == n);
    CHECK(sfx_design_render(&three, TEST_RATE, g_got, MAX_SAMPLES) == n && same_samples(g_got, g_want, n));
    three.layer_count = -4;
    CHECK(sfx_design_length(&three, TEST_RATE) == 0 && sfx_design_render(&three, TEST_RATE, g_got, MAX_SAMPLES) == 0);

    /* A slide from 0 Hz (a division by zero), to a negative pitch (no such
     * power), and steps from 0: every sample is still a number in -1..1,
     * and a pitch that is in range still sounds. */
    static const float PITCH[][2] = { { 0.0f, 440.0f }, { 440.0f, 0.0f }, { 440.0f, -200.0f }, { -5.0f, -5.0f }, { 0.0f, 0.0f } };
    for (size_t i = 0; i < SDL_arraysize(PITCH); i++) {
        SfxDef odd = tone(0.1f, 1.0f);
        odd.layers[0].freq_start = PITCH[i][0];
        odd.layers[0].freq_end = PITCH[i][1];
        const int len = sfx_design_render(&odd, TEST_RATE, g_got, MAX_SAMPLES);
        CHECK(len == (int)(0.1f * (float)TEST_RATE) && all_sane(g_got, len));
        float peak = 0.0f;
        for (int k = 0; k < len; k++) peak = SDL_max(peak, SDL_fabsf(g_got[k]));
        CHECK((peak > 0.1f) == (PITCH[i][0] > 0.0f || PITCH[i][1] > 0.0f));   /* one pitch held: still a tone */
        odd.layers[0].steps = 3;
        odd.layers[0].step_ratio = -1.5f;
        CHECK(all_sane(g_got, sfx_design_render(&odd, TEST_RATE, g_got, MAX_SAMPLES)));
    }

    /* A negative delay starts at once (it must not write before the
     * buffer); a duration that is negative or not a number is no sound; a
     * huge one is cut to a length an int holds. */
    const SfxDef plain = tone(0.2f, 1.5f);
    SfxDef early = plain;
    early.layers[0].delay = -0.5f;
    const int m = sfx_design_render(&plain, TEST_RATE, g_want, MAX_SAMPLES);
    CHECK(sfx_design_render(&early, TEST_RATE, g_got + 8, MAX_SAMPLES - 8) == m && same_samples(g_got + 8, g_want, m));
    SfxDef none = plain;
    none.layers[0].duration = -1.0f;
    CHECK(sfx_design_length(&none, TEST_RATE) == 0);
    none.layers[0].duration = SDL_sqrtf(-1.0f);   /* NaN */
    CHECK(sfx_design_length(&none, TEST_RATE) == 0);
    none.layers[0].duration = 1.0e30f;
    const int longest = sfx_design_length(&none, TEST_RATE);
    CHECK(longest > 0 && longest <= 60 * TEST_RATE);
    CHECK(sfx_design_render(&none, TEST_RATE, g_got, MAX_SAMPLES) == MAX_SAMPLES);   /* what fits */
}

/* The game's front hands the core its tuned numbers (audio_take_tuning):
 * the playing track's gain (its column of tune.music_gain) and the
 * intensity's glide. Changing 'tune' afterwards changes nothing the mixer
 * reads until the next take: the audio thread never looks at 'tune', which
 * the main thread may be rewriting. The core is offline (no device), and a
 * track of samples stands in for a file (the engine ships none). */
static void test_mixer_takes_tuning(void)
{
    static Audio a;                     /* static: an Audio is large */
    static float track[64 * 2];         /* 64 stereo frames, all at a quarter of full scale */
    enum { FRAMES = 32 };
    static float out[FRAMES * AUDIO_CHANNELS], skip[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];
    for (size_t i = 0; i < SDL_arraysize(track); i++) track[i] = 0.25f;
    const Tuning before = tune;         /* a struct copy: put back at the end, the other tests share 'tune' */
    audio_init_offline(&a);
    audio_set_volumes(&a, 1.0f, 1.0f);

    tune.music_gain[0] = 1.0f;
    tune.music_intensity_rise = 0.0f;    /* 0 seconds: "at once", not a division by zero */
    tune.music_intensity_fall = 2.0f;
    const MixerTrack t = { .samples = track, .frames = 64, .loop = true, .gain = 1.0f };
    CHECK(mixer_music_play(&a.mix, &t, 0.0f));   /* the shortest fade in */
    a.music_current = 0;                         /* as audio_play_music leaves it: track 0's column */
    audio_take_tuning(&a);
    CHECK(a.mix.music.layer_up == 1.0f);
    CHECK(SDL_fabsf(a.mix.music.layer_down - 1.0f / (2.0f * (float)AUDIO_SAMPLE_RATE)) < 1.0e-9f);
    mixer_mix(&a.mix, skip, AUDIO_MIX_FRAMES);   /* past the fade in */
    mixer_mix(&a.mix, out, FRAMES);
    const float x = 0.25f, clipped = x * (1.5f - 0.5f * x * x);   /* the mixer's soft clip of 0.25 */
    CHECK(SDL_fabsf(out[0] - clipped) < 1.0e-6f && SDL_fabsf(out[FRAMES * 2 - 1] - clipped) < 1.0e-6f);

    tune.music_gain[0] = 2.0f;           /* the tuning file was reloaded ... */
    mixer_mix(&a.mix, out, FRAMES);
    CHECK(SDL_fabsf(out[0] - clipped) < 1.0e-6f);   /* ... the mixer still has its copy */
    audio_take_tuning(&a);
    mixer_mix(&a.mix, out, FRAMES);
    const float y = 0.5f, louder = y * (1.5f - 0.5f * y * y);
    CHECK(a.mix.music.deck[0].gain == 2.0f && SDL_fabsf(out[0] - louder) < 1.0e-6f);
    CHECK(a.mix.music.deck[0].pos == (AUDIO_MIX_FRAMES + 3 * FRAMES) % 64);   /* the loop wrapped */

    /* A track whose file is not there (no game here ships music): nothing
     * changes, and it is remembered, not looked for on every call. */
    audio_play_music(&a, MUSIC_MENU);
    CHECK(a.music_missing[MUSIC_MENU] && a.music_current == 0 && mixer_music_playing(&a.mix));
    audio_play_music(&a, MUSIC_MENU);
    CHECK(a.music_current == 0);

    /* No track: the music fades out, and then nothing plays. */
    audio_play_music(&a, -1);
    CHECK(a.music_current == -1);
    for (int i = 0; i < AUDIO_SAMPLE_RATE / AUDIO_MIX_FRAMES + 1; i++) mixer_mix(&a.mix, skip, AUDIO_MIX_FRAMES);
    mixer_mix(&a.mix, out, FRAMES);
    CHECK(out[0] == 0.0f && !mixer_music_playing(&a.mix));   /* no music, no voices: silence */
    audio_shutdown(&a);
    tune = before;
}

/* The same calls through a game's front and a host's give the same samples:
 * both stand on the mixer core. A sound at pan 0 (so the game's pan width
 * does not matter), a generated music track fading in, the same volumes. */
static void test_fronts_agree(void)
{
    static Audio game;
    static HostAudio host;
    static const MusicSynth synth = { .steps = 2, .step_frames = 3000, .level = 0.2f, .note = { { 57, 64 }, { 60 } } };
    enum { FRAMES = 4 * AUDIO_MIX_FRAMES + 100 };
    static float from_game[FRAMES * AUDIO_CHANNELS], from_host[FRAMES * AUDIO_CHANNELS];
    audio_init_offline(&game);
    host_audio_init_offline(&host);
    const AudioSound *s = audio_sound(&game, SFX_MENU_SELECT);
    CHECK(s != NULL);
    if (s == NULL) return;
    const int sound = host_audio_sound_add(&host, s->samples, s->count);   /* the host's copy of the same samples */
    audio_set_volumes(&game, 0.7f, 0.4f);
    host_audio_set_volumes(&host, 0.7f, 1.0f, 1.0f, 0.4f);
    const MixerTrack track = { .generate = music_synth_pull, .ctx = (void *)&synth, .gain = 1.0f };   /* only read: the cast drops const */
    CHECK(mixer_music_play(&game.mix, &track, 0.03f) && host_audio_music_play(&host, &track, 0.03f));
    audio_play(&game, SFX_MENU_SELECT, 0.8f, 0.0f);
    host_audio_sound_play(&host, sound, 0.8f, 0.0f);
    mixer_mix(&game.mix, from_game, FRAMES);
    host_audio_mix(&host, from_host, FRAMES);
    CHECK(SDL_memcmp(from_game, from_host, sizeof from_game) == 0);
    float peak = 0.0f;
    for (int i = 0; i < FRAMES * AUDIO_CHANNELS; i++) peak = SDL_max(peak, SDL_fabsf(from_game[i]));
    CHECK(peak > 0.05f);
    audio_shutdown(&game);
    host_audio_shutdown(&host);
}

/* ---- Names and sound sets --------------------------------------------------- */

/* Every sound has a name, and no two share one: a sound set's files are
 * found by these names. The screens' own three are there by name. */
static void test_names(void)
{
    for (int i = 0; i < SFX_COUNT; i++) {
        const char *name = sfx_name((SfxId)i);
        CHECK(SDL_strcmp(name, "unknown") != 0 && name[0] != '\0');
        for (int j = 0; j < i; j++) {
            if (SDL_strcmp(name, sfx_name((SfxId)j)) == 0) {
                fprintf(stderr, "  sounds %d and %d are both named %s\n", j, i, name);
                g_failures++;
            }
        }
    }
    CHECK(SDL_strcmp(sfx_name(SFX_MENU_BACK), "menu_back") == 0);
    CHECK(SDL_strcmp(sfx_name(SFX_PAUSE_OPEN), "pause_open") == 0);
    CHECK(SDL_strcmp(sfx_name(SFX_PAUSE_CLOSE), "pause_close") == 0);
    CHECK(SDL_strcmp(sfx_name(SFX_COUNT), "unknown") == 0);
}

/* Writes a mono 16-bit WAV of 'count' samples of a square wave at 'path'. */
static bool write_test_wav(const char *path, int count)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");   /* OWNED: closed below */
    if (io == NULL) return false;
    const Uint32 data_bytes = (Uint32)count * 2u;    /* 2 bytes a sample */
    bool ok = SDL_WriteIO(io, "RIFF", 4) == 4 && SDL_WriteU32LE(io, 36u + data_bytes) &&
              SDL_WriteIO(io, "WAVEfmt ", 8) == 8 && SDL_WriteU32LE(io, 16u) &&
              SDL_WriteU16LE(io, 1u) && SDL_WriteU16LE(io, 1u) &&                    /* PCM, one channel */
              SDL_WriteU32LE(io, (Uint32)RATE) && SDL_WriteU32LE(io, (Uint32)RATE * 2u) &&
              SDL_WriteU16LE(io, 2u) && SDL_WriteU16LE(io, 16u) &&                   /* block, bits */
              SDL_WriteIO(io, "data", 4) == 4 && SDL_WriteU32LE(io, data_bytes);
    for (int i = 0; ok && i < count; i++) {
        ok = SDL_WriteS16LE(io, (Sint16)(((i / 40) % 2 == 0) ? 12000 : -12000));
    }
    return SDL_CloseIO(io) && ok;
}

/* The log lines a call writes, counted (SDL_SetLogOutputFunction), and the
 * last one kept, so a test can see what a loader says and how often. */
typedef struct LogCount {
    int  lines;
    char last[512];
} LogCount;

static void count_log(void *user, int category, SDL_LogPriority priority, const char *message)
{
    (void)category; (void)priority;
    LogCount *c = user;   /* the test's LogCount, borrowed for the call */
    c->lines++;
    SDL_snprintf(c->last, sizeof c->last, "%s", message);
}

/* A sound set with one file: that sound comes from the set, every other
 * from the synth (set 0). Built on a hand-made Audio with no device, as
 * audio_init would fill set 0, then loaded and chosen as the App does for
 * a game's GAME_SFX_SET. */
static void test_sound_set(void)
{
    enum { WAV_SAMPLES = 2400 };   /* 50 ms at the mixer's rate */
    char folder[1024], path[1024];
    REQUIRE(asset_path(folder, sizeof folder, "assets/sfx/test_sfx_set"));
    REQUIRE(SDL_CreateDirectory(folder));   /* and the missing folders above it */
    SDL_snprintf(path, sizeof path, "%s/%s.wav", folder, sfx_name(SFX_MENU_MOVE));
    REQUIRE(write_test_wav(path, WAV_SAMPLES));

    static Audio a;   /* static: an Audio is tens of KB; zeroed here so the test can run again */
    SDL_zero(a);
    for (int id = 0; id < SFX_COUNT; id++) {
        AudioSound *s = &a.sound_sets[AUDIO_SFX_SET_RETRO][id];
        REQUIRE(sfx_generate((SfxId)id, AUDIO_SAMPLE_RATE, &s->samples, &s->count));   /* OWNED by 'a' */
    }
    CHECK(audio_sound(&a, SFX_MENU_MOVE) == &a.sound_sets[AUDIO_SFX_SET_RETRO][SFX_MENU_MOVE]);

    /* One line for the whole set: the sounds with no file are not listed
     * (a missing file is no error: the synth's plays). */
    SDL_LogOutputFunction was_fn = NULL;
    void *was_user = NULL;
    SDL_GetLogOutputFunction(&was_fn, &was_user);
    LogCount said = { 0 };
    SDL_SetLogOutputFunction(count_log, &said);
    CHECK(audio_load_sfx_set(&a, 1, "test_sfx_set") == 1);   /* the one file */
    CHECK(said.lines == 1 && SDL_strstr(said.last, "1 of") != NULL);
    SDL_SetLogOutputFunction(was_fn, was_user);
    audio_set_sfx_set(&a, 1);
    const AudioSound *move = audio_sound(&a, SFX_MENU_MOVE);
    CHECK(move == &a.sound_sets[1][SFX_MENU_MOVE] && move->count == WAV_SAMPLES);
    for (int id = 0; id < SFX_COUNT; id++) {
        if (id == SFX_MENU_MOVE) continue;
        CHECK(audio_sound(&a, (SfxId)id) == &a.sound_sets[AUDIO_SFX_SET_RETRO][id]);
    }
    CHECK(audio_sound(&a, SFX_COUNT) == NULL);

    /* Loading the set again frees the old copy first (ASan would see a leak). */
    CHECK(audio_load_sfx_set(&a, 1, "test_sfx_set") == 1);
    CHECK(audio_load_sfx_set(&a, AUDIO_SFX_SET_RETRO, "test_sfx_set") == 0);   /* the synth's set is never replaced */

    /* A file that is there but is no sound IS logged, and counted as failed;
     * the sound it would have replaced stays the synth's. */
    char broken[1024];
    SDL_snprintf(broken, sizeof broken, "%s/%s.wav", folder, sfx_name(SFX_MENU_SELECT));
    SDL_IOStream *io = SDL_IOFromFile(broken, "wb");   /* OWNED: closed at once */
    REQUIRE(io != NULL);
    CHECK(SDL_WriteIO(io, "not a wav", 9) == 9);
    CHECK(SDL_CloseIO(io));
    said = (LogCount){ 0 };
    SDL_SetLogOutputFunction(count_log, &said);
    CHECK(audio_load_sfx_set(&a, 1, "test_sfx_set") == 1);
    CHECK(said.lines == 2 && SDL_strstr(said.last, "1 failed") != NULL);   /* the file's own line, then the set's */
    SDL_SetLogOutputFunction(was_fn, was_user);
    CHECK(audio_sound(&a, SFX_MENU_SELECT) == &a.sound_sets[AUDIO_SFX_SET_RETRO][SFX_MENU_SELECT]);
    audio_shutdown(&a);   /* frees every set's samples (no stream to close) */

    SDL_RemovePath(broken);
    SDL_RemovePath(path);
    SDL_RemovePath(folder);
}

int main(void)
{
    test_unchanged_sounds();
    test_generate_render_agree();
    test_delay();
    test_restrike();
    test_design_lookup();
    test_untrusted_design();
    test_mixer_takes_tuning();
    test_fronts_agree();
    test_names();
    test_sound_set();
    return test_finish();
}
