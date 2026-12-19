/* =============================================================================
 * audio/sound3d.c: the sums of sound at a point in the world (see sound3d.h)
 * ============================================================================= */

#include "audio/sound3d.h"

#include <SDL3/SDL_stdinc.h>   /* SDL_cosf, SDL_sinf, SDL_powf, SDL_clamp */

/* Tuned by ear, not derived: how much a wall takes off the level (at a full
 * occlusion, x 0.4: about -8 dB, on top of the low-pass's dulling), and the
 * rear cue at a full 'rear' for a sound straight behind (x 0.7, about -3 dB,
 * and as dull as a 35 % occlusion, a cut-off near 4 kHz: the head's shadow
 * on the sound, which plain stereo does not have). */
static const float OCCLUSION_DROP = 0.6f;
static const float REAR_DROP      = 0.3f;
static const float REAR_DULL      = 0.35f;

/* Nearer than this (metres), a sound is at the ears: no direction. */
static const float AT_THE_EARS = 0.01f;

float sound3_falloff(float distance, float near, float far)
{
    if (near <= 0.0f) near = SOUND3_NEAR_DEFAULT;
    if (far <= 0.0f) far = SOUND3_FAR_DEFAULT;
    if (distance <= near) return 1.0f;
    if (far <= near || distance >= far) return 0.0f;
    /* near/d runs from 1 (at near) down to near/far (at far): take off the
     * far end's value and stretch what is left back to 0..1. */
    const float at_far = near / far;
    return (near / distance - at_far) / (1.0f - at_far);
}

void sound3_pan_gains(float pan, float *left, float *right)
{
    /* The pan as an angle from 0 (left) to a quarter turn (right): cos^2 +
     * sin^2 = 1 at every angle, so the power stays the same. */
    const float angle = (SDL_clamp(pan, -1.0f, 1.0f) + 1.0f) * (SDL_PI_F * 0.25f);
    *left  = SDL_cosf(angle);
    *right = SDL_sinf(angle);
}

float sound3_lowpass_coef(float occlusion)
{
    const float o = SDL_clamp(occlusion, 0.0f, 1.0f);
    return o <= 0.0f ? 1.0f : SDL_powf(SOUND3_SHUT_COEF, o);
}

float sound3_lowpass_response(float coef, float hz, float rate)
{
    /* y[n] = y[n-1] + c (x[n] - y[n-1]) has the transfer function
     * H(z) = c / (1 - (1 - c) z^-1). On a sine of angle w a sample,
     * |H|^2 = c^2 / (1 - 2 (1 - c) cos w + (1 - c)^2). */
    const float w = 2.0f * SDL_PI_F * hz / rate;
    const float k = 1.0f - coef;
    const float den = 1.0f - 2.0f * k * SDL_cosf(w) + k * k;
    return den > 0.0f ? coef / SDL_sqrtf(den) : 1.0f;
}

Sound3Mix sound3_mix(const AudioListener *ear, Vec3 at, float volume, float occlusion, float width)
{
    Sound3Mix m = { 0 };
    const Vec3 to = vec3_sub(at, ear->pos);
    const float distance = vec3_length(to);
    m.distance_gain = sound3_falloff(distance, ear->near, ear->far);
    float occ = SDL_clamp(occlusion, 0.0f, 1.0f);
    if (distance > AT_THE_EARS) {
        /* The listener's frame, straightened: forward first, then right =
         * cross(up, forward) (x east, y up, z north is a left-handed set). */
        const Vec3 fwd = vec3_normalise(ear->forward, vec3(0.0f, 0.0f, 1.0f));
        const Vec3 right = vec3_normalise(vec3_cross(ear->up, fwd), vec3(1.0f, 0.0f, 0.0f));
        const Vec3 dir = vec3_scale(to, 1.0f / distance);
        m.pan = SDL_clamp(vec3_dot(dir, right), -1.0f, 1.0f);
        m.behind = SDL_max(0.0f, -vec3_dot(dir, fwd));
    }
    const float rear = SDL_clamp(ear->rear, 0.0f, 1.0f) * m.behind;
    occ = SDL_max(occ, REAR_DULL * rear);   /* the head's shadow dulls as a thin wall would */
    float gain = volume * m.distance_gain;
    gain *= 1.0f - REAR_DROP * rear;
    gain *= 1.0f - OCCLUSION_DROP * SDL_clamp(occlusion, 0.0f, 1.0f);
    float l, r;
    sound3_pan_gains(m.pan * SDL_clamp(width, 0.0f, 1.0f), &l, &r);
    m.left = gain * l;
    m.right = gain * r;
    m.lowpass = sound3_lowpass_coef(occ);
    /* The reverb hears a far sound more than the dry path does (the square
     * root of the distance's share): far things sound further off, "in
     * the room", not only quieter. */
    m.send = volume * SDL_sqrtf(m.distance_gain);
    return m;
}

/* How deep 'p' is inside the box (metres to its nearest wall; negative
 * outside, by the axis it is furthest out on). */
static float depth_in(const AudioRoomZone *z, Vec3 p)
{
    float d = SDL_min(p.x - z->lo.x, z->hi.x - p.x);
    d = SDL_min(d, SDL_min(p.y - z->lo.y, z->hi.y - p.y));
    return SDL_min(d, SDL_min(p.z - z->lo.z, z->hi.z - p.z));
}

AudioRoom sound3_room_at(const AudioRoomZone *zones, int count, Vec3 pos, float fade, AudioRoom outside)
{
    float total = 0.0f;
    AudioRoom sum = { 0 };
    for (int i = 0; i < count; i++) {
        const float depth = depth_in(&zones[i], pos);
        const float w = fade > 0.0f ? SDL_clamp(0.5f + depth / (2.0f * fade), 0.0f, 1.0f) : (depth >= 0.0f ? 1.0f : 0.0f);
        sum.wet += w * zones[i].room.wet;
        sum.decay += w * zones[i].room.decay;
        sum.damp += w * zones[i].room.damp;
        total += w;
    }
    /* Whatever weight the zones leave is the outside's. */
    const float rest = SDL_max(0.0f, 1.0f - total);
    sum.wet += rest * outside.wet;
    sum.decay += rest * outside.decay;
    sum.damp += rest * outside.damp;
    total += rest;   /* at least 1: never a division by 0 */
    return (AudioRoom){ sum.wet / total, sum.decay / total, sum.damp / total };
}
