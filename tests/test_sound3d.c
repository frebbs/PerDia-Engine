/* =============================================================================
 * tests/test_sound3d.c: sound at a point in the world (audio/sound3d.h, the
 * sums; audio/audio3d.h, the mixer's placed voices; audio/reverb.h, the room)
 *
 * No sound device: the Audio's core is offline (audio/mixer.h: no audio
 * thread), which is all audio_play_at needs, and the test pulls the
 * voices' mix itself (mixer_mix_voices: no volume, no clip). It checks:
 *   THE FALL with distance: 1 within near, 0 at far, 1/d-like in between
 *     (the half-way value of the shifted 1/d), never rising, no jump at far.
 *   THE PAN LAW: left^2 + right^2 = 1 at every pan; the left/right side by
 *     the bearing in the engine's left-handed axes (facing north, east is
 *     right; turned round, east is left); a sound straight behind is
 *     centred, quieter and duller with the rear cue and the same as in
 *     front without it; a sound at the ears is centred at full volume.
 *   OCCLUSION's filter: the coefficient's ends, and the mixer's one-pole on
 *     a 1 kHz sine against the filter's response; a wall drops the level.
 *   A MOVING LISTENER: a sound east of the listener is in the right ear,
 *     and after the listener turns round in the left, gliding there without
 *     a jump.
 *   THE EVENT PATH: an event placed in the world starts a placed voice
 *     panned from the listener; one on the screen a flat voice as before.
 *   LOOPS, MOVES AND STOPS: a looping sound outlives its length, moves,
 *     and fades out when stopped; its handle then names nothing.
 *   ROOMS: the zones' weights (inside, on the wall, outside) and their
 *     cross-fade; the reverb's decay is its RT60, it adds nothing at a level
 *     of 0, its two ears differ, and it stays finite.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "test_common.h"
#include "audio/audio.h"
#include "audio/audio3d.h"
#include "audio/reverb.h"
#include "audio/sound3d.h"
#include "audio/sound_events.h"
#include "core/config.h"
#include "core/events.h"

static int near_enough(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance;
}

/* ---- The sums -------------------------------------------------------------- */

static void test_falloff(void)
{
    CHECK(sound3_falloff(0.0f, 2.0f, 60.0f) == 1.0f && sound3_falloff(2.0f, 2.0f, 60.0f) == 1.0f);
    CHECK(sound3_falloff(60.0f, 2.0f, 60.0f) == 0.0f && sound3_falloff(500.0f, 2.0f, 60.0f) == 0.0f);
    /* (near/d - near/far) / (1 - near/far) at d = 4, near 2, far 60: (0.5 - 1/30) / (1 - 1/30). */
    CHECK(near_enough(sound3_falloff(4.0f, 2.0f, 60.0f), (0.5f - 1.0f / 30.0f) / (1.0f - 1.0f / 30.0f), 1e-6f));
    float last = 1.0f;
    for (float d = 0.0f; d <= 70.0f; d += 0.25f) {
        const float g = sound3_falloff(d, 2.0f, 60.0f);
        CHECK(g <= last && g >= 0.0f);   /* never rises */
        last = g;
    }
    CHECK(sound3_falloff(59.999f, 2.0f, 60.0f) < 1e-4f);   /* no jump at far */
    /* Zero distances take the defaults; a far not beyond near is a hard edge. */
    CHECK(sound3_falloff(SOUND3_NEAR_DEFAULT, 0.0f, 0.0f) == 1.0f && sound3_falloff(SOUND3_FAR_DEFAULT, 0.0f, 0.0f) == 0.0f);
    CHECK(sound3_falloff(1.0f, 3.0f, 3.0f) == 1.0f && sound3_falloff(3.5f, 3.0f, 3.0f) == 0.0f);
}

/* The ears at the origin facing 'forward', head up, all distances default. */
static AudioListener ear_facing(Vec3 forward, float rear)
{
    return (AudioListener){ .pos = { 0, 0, 0 }, .forward = forward, .up = { 0, 1, 0 }, .rear = rear };
}

static void test_pan_law(void)
{
    for (float p = -1.0f; p <= 1.0f; p += 0.125f) {
        float l, r;
        sound3_pan_gains(p, &l, &r);
        CHECK(near_enough(l * l + r * r, 1.0f, 1e-5f));   /* constant power */
    }
    float l, r;
    sound3_pan_gains(-1.0f, &l, &r);
    CHECK(near_enough(l, 1.0f, 1e-6f) && near_enough(r, 0.0f, 1e-6f));
    sound3_pan_gains(5.0f, &l, &r);   /* clamped */
    CHECK(near_enough(r, 1.0f, 1e-6f));

    /* Facing north (+z): east (+x) is right, west is left. */
    const AudioListener north = ear_facing(vec3(0, 0, 1), 0.0f);
    Sound3Mix m = sound3_mix(&north, vec3(1.5f, 0, 0), 1.0f, 0.0f, 1.0f);
    CHECK(m.pan > 0.99f && m.right > 0.99f && m.left < 0.01f);
    m = sound3_mix(&north, vec3(-1.5f, 0, 0), 1.0f, 0.0f, 1.0f);
    CHECK(m.pan < -0.99f && m.left > 0.99f);
    /* Facing south, east is on the left. */
    const AudioListener south = ear_facing(vec3(0, 0, -1), 0.0f);
    m = sound3_mix(&south, vec3(1.5f, 0, 0), 1.0f, 0.0f, 1.0f);
    CHECK(m.pan < -0.99f && m.left > m.right);
    /* The width narrows the pan, keeping the power. */
    m = sound3_mix(&north, vec3(1.5f, 0, 0), 1.0f, 0.0f, 0.6f);
    CHECK(m.right > m.left && m.left > 0.1f && near_enough(m.left * m.left + m.right * m.right, 1.0f, 1e-5f));

    /* Straight behind: centred. Without the rear cue the same as in front. */
    const Sound3Mix front = sound3_mix(&north, vec3(0, 0, 1.5f), 1.0f, 0.0f, 1.0f);
    const Sound3Mix back = sound3_mix(&north, vec3(0, 0, -1.5f), 1.0f, 0.0f, 1.0f);
    CHECK(near_enough(back.pan, 0.0f, 1e-6f) && near_enough(back.left, back.right, 1e-6f) && back.behind > 0.99f);
    CHECK(near_enough(front.left, back.left, 1e-6f) && back.lowpass == 1.0f && front.behind == 0.0f);
    /* With it: quieter and duller behind, the front untouched. */
    const AudioListener north_rear = ear_facing(vec3(0, 0, 1), 1.0f);
    const Sound3Mix back_cue = sound3_mix(&north_rear, vec3(0, 0, -1.5f), 1.0f, 0.0f, 1.0f);
    const Sound3Mix front_cue = sound3_mix(&north_rear, vec3(0, 0, 1.5f), 1.0f, 0.0f, 1.0f);
    CHECK(back_cue.left < back.left && back_cue.lowpass < 1.0f && near_enough(front_cue.left, front.left, 1e-6f));

    /* At the ears (a shot from the eye): centred, full volume, open. */
    m = sound3_mix(&north_rear, vec3(0, 0, 0), 0.8f, 0.0f, 1.0f);
    CHECK(near_enough(m.left, m.right, 1e-6f) && near_enough(m.left * m.left + m.right * m.right, 0.64f, 1e-5f) && m.lowpass == 1.0f);
    /* Far off: quieter; the send falls slower than the dry sound. */
    m = sound3_mix(&north, vec3(0, 0, 20.0f), 1.0f, 0.0f, 1.0f);
    CHECK(m.distance_gain < 0.1f && m.send > m.distance_gain && near_enough(m.send, SDL_sqrtf(m.distance_gain), 1e-6f));
}

static void test_occlusion_sums(void)
{
    CHECK(sound3_lowpass_coef(0.0f) == 1.0f && sound3_lowpass_coef(-1.0f) == 1.0f);
    CHECK(near_enough(sound3_lowpass_coef(1.0f), SOUND3_SHUT_COEF, 1e-6f) && near_enough(sound3_lowpass_coef(9.0f), SOUND3_SHUT_COEF, 1e-6f));
    for (float o = 0.0f; o < 1.0f; o += 0.1f) CHECK(sound3_lowpass_coef(o + 0.1f) < sound3_lowpass_coef(o));
    /* The response: all of a slow sine, a 700 Hz cut-off at -3 dB, less above. */
    CHECK(near_enough(sound3_lowpass_response(SOUND3_SHUT_COEF, 1.0f, 48000.0f), 1.0f, 1e-3f));
    CHECK(near_enough(sound3_lowpass_response(SOUND3_SHUT_COEF, 700.0f, 48000.0f), 0.7071f, 0.03f));
    CHECK(sound3_lowpass_response(SOUND3_SHUT_COEF, 5000.0f, 48000.0f) < 0.2f);
    CHECK(sound3_lowpass_response(1.0f, 5000.0f, 48000.0f) == 1.0f);
    /* A wall drops the level as well. */
    const AudioListener north = ear_facing(vec3(0, 0, 1), 0.0f);
    const Sound3Mix open = sound3_mix(&north, vec3(0, 0, 1), 1.0f, 0.0f, 1.0f);
    const Sound3Mix shut = sound3_mix(&north, vec3(0, 0, 1), 1.0f, 1.0f, 1.0f);
    CHECK(shut.left < 0.5f * open.left && near_enough(shut.lowpass, SOUND3_SHUT_COEF, 1e-6f));
}

static void test_rooms(void)
{
    const AudioRoomZone zones[1] = { { { 0, 0, 0 }, { 10, 4, 10 }, { .wet = 0.4f, .decay = 2.0f, .damp = 0.2f } } };
    const AudioRoom outside = { .wet = 0.0f, .decay = 0.5f, .damp = 0.5f };
    AudioRoom r = sound3_room_at(zones, 1, vec3(5, 2, 5), 1.0f, outside);
    CHECK(near_enough(r.wet, 0.4f, 1e-6f) && near_enough(r.decay, 2.0f, 1e-6f));
    r = sound3_room_at(zones, 1, vec3(10, 2, 5), 1.0f, outside);   /* on the wall: half each */
    CHECK(near_enough(r.wet, 0.2f, 1e-6f) && near_enough(r.decay, 1.25f, 1e-6f));
    r = sound3_room_at(zones, 1, vec3(12, 2, 5), 1.0f, outside);
    CHECK(near_enough(r.wet, 0.0f, 1e-6f) && near_enough(r.damp, 0.5f, 1e-6f));
    /* Walking out: the wetness falls with no step bigger than the walk's share. */
    float last = 0.4f;
    for (float x = 8.0f; x <= 12.0f; x += 0.1f) {
        r = sound3_room_at(zones, 1, vec3(x, 2, 5), 1.0f, outside);
        CHECK(r.wet <= last + 1e-6f && last - r.wet < 0.025f);
        last = r.wet;
    }
    r = sound3_room_at(zones, 1, vec3(10.01f, 2, 5), 0.0f, outside);   /* a hard edge */
    CHECK(r.wet == 0.0f);
    r = sound3_room_at(NULL, 0, vec3(0, 0, 0), 1.0f, outside);
    CHECK(r.decay == 0.5f);
}

/* ---- The reverb ------------------------------------------------------------------ */

static void test_reverb(void)
{
    static Reverb rv;   /* static: about 65 KB */
    enum { FRAMES = 48000 * 2 };
    static float in[FRAMES], out[FRAMES * 2];
    const float decay = 1.0f;
    reverb_clear(&rv);
    reverb_set(&rv, (AudioRoom){ .wet = 1.0f, .decay = decay, .damp = 0.0f }, 48000);
    rv.wet = 1.0f;   /* no glide in this test */
    SDL_memset(in, 0, sizeof in);
    SDL_memset(out, 0, sizeof out);
    in[0] = 1.0f;
    reverb_process(&rv, in, out, FRAMES);
    /* The energy in a 50 ms window at 0.2 s and at 0.2 s + RT60: 60 dB apart
     * (a ratio of 10^-6 in energy), within a few dB (the tail is not smooth). */
    double e0 = 0.0, e1 = 0.0, el = 0.0, er = 0.0, diff = 0.0;
    for (int i = 9600; i < 9600 + 2400; i++) e0 += (double)out[i * 2] * out[i * 2] + (double)out[i * 2 + 1] * out[i * 2 + 1];
    const int later = 9600 + (int)(decay * 48000.0f);
    for (int i = later; i < later + 2400; i++) e1 += (double)out[i * 2] * out[i * 2] + (double)out[i * 2 + 1] * out[i * 2 + 1];
    const double db = 10.0 * SDL_log10(e1 / e0);
    CHECK(db < -54.0 && db > -66.0);
    for (int i = 0; i < 9600; i++) {
        el += (double)out[i * 2] * out[i * 2];
        er += (double)out[i * 2 + 1] * out[i * 2 + 1];
        diff += SDL_fabs((double)out[i * 2] - out[i * 2 + 1]);
    }
    CHECK(el > 0.0 && er > 0.0 && diff > 0.01);   /* both ears, not the same echoes */

    /* At a level of 0 it adds nothing (the lines still run). */
    reverb_clear(&rv);
    reverb_set(&rv, (AudioRoom){ .wet = 0.0f, .decay = 3.0f }, 48000);
    SDL_memset(out, 0, sizeof out);
    reverb_process(&rv, in, out, 4800);
    bool silent = true;
    for (int i = 0; i < 4800 * 2; i++) silent = silent && out[i] == 0.0f;
    CHECK(silent);

    /* The longest room on loud noise stays finite and bounded. */
    reverb_clear(&rv);
    reverb_set(&rv, (AudioRoom){ .wet = 1.0f, .decay = 50.0f, .damp = 0.0f }, 48000);
    Uint32 seed = 12345u;
    for (int i = 0; i < FRAMES; i++) {
        seed = seed * 1664525u + 1013904223u;
        in[i] = (float)(seed >> 8) / (float)(1u << 24) * 2.0f - 1.0f;
    }
    SDL_memset(out, 0, sizeof out);
    reverb_process(&rv, in, out, FRAMES);
    float peak = 0.0f;
    for (int i = 0; i < FRAMES * 2; i++) peak = SDL_max(peak, SDL_fabsf(out[i]));
    CHECK(peak > 0.1f && peak < 20.0f);
}

/* ---- The mixer ------------------------------------------------------------------- */

static Audio g_audio;   /* static: an Audio is large, and starts zeroed */
enum { SOUND_LEN = 48000 };
static float g_tone[SOUND_LEN];   /* a 1 kHz sine, 0.25 tall: one second */
static float g_out[AUDIO_MIX_FRAMES * AUDIO_CHANNELS];

/* A fresh Audio whose core is offline (no device) and the tone as SFX_SHOT
 * (borrowed: the test never calls audio_shutdown, which would free it). */
static void fresh_audio(void)
{
    mixer_close(&g_audio.mix);   /* the last test's (safe on a zeroed one) */
    SDL_memset(&g_audio, 0, sizeof g_audio);
    mixer_open_offline(&g_audio.mix);
    g_audio.music_current = -1;
    g_audio.sound_sets[AUDIO_SFX_SET_RETRO][SFX_SHOT] = (AudioSound){ g_tone, SOUND_LEN };
}

/* The RMS of each ear over 'frames' of a placed-only mix (no soft clip). */
static void placed_rms(int frames, float *left, float *right)
{
    double l = 0.0, r = 0.0;
    int done = 0;
    while (done < frames) {
        const int n = SDL_min(frames - done, AUDIO_MIX_FRAMES);
        SDL_memset(g_out, 0, sizeof g_out);
        mixer_mix_voices(&g_audio.mix, g_out, n);   /* the voices alone: no volume, no clip */
        for (int i = 0; i < n; i++) {
            l += (double)g_out[i * 2] * g_out[i * 2];
            r += (double)g_out[i * 2 + 1] * g_out[i * 2 + 1];
        }
        done += n;
    }
    *left = (float)SDL_sqrt(l / frames);
    *right = (float)SDL_sqrt(r / frames);
}

static float g_wall = 0.0f;   /* what the test's occluder answers */

static float test_occluder(void *user, Vec3 ear, Vec3 at)
{
    (void)ear;
    (void)at;
    return *(const float *)user;
}

static void test_moving_listener(void)
{
    fresh_audio();
    AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    audio_set_listener(&g_audio, &ear);
    const AudioHandle h = audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(1.5f, 0, 0), .volume = 1.0f });
    CHECK(h.started != 0 && audio_playing(&g_audio, h));
    float l, r;
    placed_rms(4800, &l, &r);
    CHECK(r > 0.1f && l < 0.5f * r);    /* east, facing north: the right ear (narrowed by tune.audio_pan_width) */
    /* Turned round: the same sound moves to the left ear, gliding. */
    ear.forward = vec3(0, 0, -1);
    const MixerVoice *v = &g_audio.mix.voices[h.voice];
    const float before_l = v->gain_l;
    audio_set_listener(&g_audio, &ear);
    CHECK(v->gain_l == before_l && v->target_l > v->target_r);   /* the target moved, not the gain */
    SDL_memset(g_out, 0, sizeof g_out);
    mixer_mix_voices(&g_audio.mix, g_out, 2);
    CHECK(SDL_fabsf(v->gain_l - before_l) < 0.01f);   /* no jump: a glide */
    placed_rms(9600, &l, &r);   /* 0.2 s: the glide is done */
    placed_rms(4800, &l, &r);
    CHECK(l > 0.1f && r < 0.5f * l);
}

static void test_occlusion_mix(void)
{
    /* The mixer's one-pole on the 1 kHz tone against the filter's response. */
    fresh_audio();
    const AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    audio_set_listener(&g_audio, &ear);
    audio_set_occluder(&g_audio, test_occluder, &g_wall);
    g_wall = 0.0f;
    (void)audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(0, 0, 1), .volume = 1.0f });
    float open_l, open_r;
    placed_rms(9600, &open_l, &open_r);
    fresh_audio();
    audio_set_listener(&g_audio, &ear);
    audio_set_occluder(&g_audio, test_occluder, &g_wall);
    g_wall = 1.0f;
    const AudioHandle h = audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(0, 0, 1), .volume = 1.0f });
    CHECK(near_enough(g_audio.place[h.voice].occlusion, 1.0f, 1e-6f));
    float shut_l, shut_r;
    placed_rms(9600, &shut_l, &shut_r);
    const float expected = sound3_lowpass_response(SOUND3_SHUT_COEF, 1000.0f, (float)AUDIO_SAMPLE_RATE) * 0.4f;   /* x the wall's level drop */
    CHECK(near_enough(shut_l / open_l, expected, 0.02f));
    /* The wall goes (a door opens): the next listener update glides it open. */
    g_wall = 0.0f;
    audio_set_listener(&g_audio, &ear);
    CHECK(g_audio.mix.voices[h.voice].target_lowpass == 1.0f && g_audio.mix.voices[h.voice].lowpass < 0.2f);
    placed_rms(9600, &shut_l, &shut_r);
    placed_rms(4800, &shut_l, &shut_r);
    CHECK(near_enough(shut_l / open_l, 1.0f, 0.02f));
    audio_set_occluder(&g_audio, NULL, NULL);
}

static void test_event_path(void)
{
    fresh_audio();
    const AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    audio_set_listener(&g_audio, &ear);
    GameEvent e = { .type = EVT_SHOT_FIRED, .place = EVENT_PLACE_WORLD, .at = vec3(-3.0f, 0, 0) };
    SfxId id;
    float volume, pan;
    if (!sound_for_event(&e, &id, &volume, &pan)) return;   /* a game that silences its shot */
    g_audio.sound_sets[AUDIO_SFX_SET_RETRO][id] = (AudioSound){ g_tone, SOUND_LEN };
    sound_events_listener(&g_audio, &e);
    const MixerVoice *v = &g_audio.mix.voices[0];
    CHECK(v->active && v->placed && v->gain_l > v->gain_r);   /* west, facing north: left */
    e.place = EVENT_PLACE_SCREEN;
    e.screen_x = (float)GAME_WIDTH;   /* the right edge of the screen */
    sound_events_listener(&g_audio, &e);
    const MixerVoice *flat = &g_audio.mix.voices[1];
    CHECK(flat->active && !flat->placed && flat->gain_r > flat->gain_l);
    /* No listener: a world event plays centred. */
    audio_clear_listener(&g_audio);
    CHECK(near_enough(v->target_l, v->target_r, 1e-6f));
}

static void test_loop_move_stop(void)
{
    fresh_audio();
    AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    audio_set_listener(&g_audio, &ear);
    const AudioHandle h = audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(0, 0, 3), .volume = 1.0f, .loop = true });
    float l, r;
    for (int i = 0; i < 60; i++) placed_rms(AUDIO_MIX_FRAMES, &l, &r);   /* about 1.3 s: past the sound's 1 s */
    CHECK(audio_playing(&g_audio, h) && l > 0.05f);
    audio_move(&g_audio, h, vec3(5.0f, 0, 0));
    CHECK(g_audio.mix.voices[h.voice].target_r > g_audio.mix.voices[h.voice].target_l);
    audio_stop(&g_audio, h);
    CHECK(!audio_playing(&g_audio, h));
    for (int i = 0; i < 24; i++) placed_rms(AUDIO_MIX_FRAMES, &l, &r);   /* half a second */
    CHECK(!g_audio.mix.voices[h.voice].active);
    audio_move(&g_audio, h, vec3(0, 0, 0));   /* a stale handle: nothing */
    audio_stop(&g_audio, h);
    /* A one-shot ends by itself and frees its voice. */
    const AudioHandle once = audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(0, 0, 3), .volume = 1.0f });
    for (int i = 0; i < 48; i++) placed_rms(AUDIO_MIX_FRAMES, &l, &r);
    CHECK(!audio_playing(&g_audio, once) && !g_audio.mix.voices[once.voice].active);
}

/* The room through the mixer: a placed sound in a wet room is heard after
 * it ends; a flat sound never goes to the reverb. */
static void test_room_mix(void)
{
    fresh_audio();
    const AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    const AudioRoomZone zone = { { -5, -1, -5 }, { 5, 5, 5 }, { .wet = 0.5f, .decay = 1.5f } };
    const AudioScene scene = { .listener = ear, .zones = &zone, .zone_count = 1, .zone_fade = 1.0f };
    audio_set_scene(&g_audio, &scene);
    CHECK(near_enough(g_audio.mix.reverb.wet_target, 0.5f, 1e-6f));
    g_audio.sound_sets[AUDIO_SFX_SET_RETRO][SFX_SHOT].count = 4800;   /* a tenth of a second */
    (void)audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(0, 0, 2), .volume = 1.0f });
    float l, r;
    placed_rms(4800, &l, &r);
    placed_rms(4800, &l, &r);   /* after the sound: the tail */
    CHECK(l > 0.001f && r > 0.001f);
}

/* A floating origin's rebase (AudioScene.origin): a sound still playing is moved with the floats, so it stays at
 * the same world point and is heard the same; a scene whose origin does not change moves nothing. */
static void test_origin_follow(void)
{
    fresh_audio();
    const AudioListener ear = ear_facing(vec3(0, 0, 1), 0.0f);
    AudioScene scene = { .listener = ear, .origin = dvec3(10000000.0, 0.0, -5000.0) };
    audio_set_scene(&g_audio, &scene);
    const AudioHandle h = audio_play_at(&g_audio, SFX_SHOT, &(AudioSpot){ .at = vec3(3.0f, 0, 2.0f), .volume = 1.0f, .loop = true });
    const float l0 = g_audio.mix.voices[h.voice].target_l, r0 = g_audio.mix.voices[h.voice].target_r;
    audio_set_scene(&g_audio, &scene);   /* the same origin: nothing moves */
    CHECK(g_audio.place[h.voice].at.x == 3.0f && g_audio.place[h.voice].at.z == 2.0f);
    /* The origin moves 512 m east and 40 m south; the ears, in the new floats, are where they were in the world. */
    scene.origin = dvec3(10000512.0, 0.0, -5040.0);
    scene.listener.pos = vec3(-512.0f, 0.0f, 40.0f);
    audio_set_scene(&g_audio, &scene);
    CHECK(g_audio.place[h.voice].at.x == -509.0f && g_audio.place[h.voice].at.z == 42.0f);
    CHECK(near_enough(g_audio.mix.voices[h.voice].target_l, l0, 1e-6f) && near_enough(g_audio.mix.voices[h.voice].target_r, r0, 1e-6f));
    audio_stop(&g_audio, h);
}

int main(void)
{
    if (!SDL_Init(0)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    for (int i = 0; i < SOUND_LEN; i++) g_tone[i] = 0.25f * SDL_sinf(2.0f * SDL_PI_F * 1000.0f * (float)i / 48000.0f);
    test_falloff();
    test_pan_law();
    test_occlusion_sums();
    test_rooms();
    test_reverb();
    test_moving_listener();
    test_occlusion_mix();
    test_event_path();
    test_loop_move_stop();
    test_room_mix();
    test_origin_follow();
    mixer_close(&g_audio.mix);
    SDL_Quit();
    return test_finish();
}
