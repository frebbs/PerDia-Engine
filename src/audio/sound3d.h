/* =============================================================================
 * audio/sound3d.h: the sums of sound at a point in the world (pure functions)
 *
 * A sound played at a world point is heard by a LISTENER (the player's ears:
 * where they are, which way they face, which way is up). Three numbers make
 * it sound placed:
 *
 *   distance  -> how loud: full within the listener's 'near', silent at 'far'
 *   bearing   -> which ear: a constant-power pan from the left-right angle,
 *                and a little quieter and duller when it is behind
 *   a wall    -> muffled: a one-pole low-pass and a drop in level, by an
 *                'occlusion' of 0 (open) .. 1 (fully behind a wall)
 *
 * and a ROOM (a reverb's settings) comes from the box-shaped zones the
 * listener stands in, cross-faded at their edges.
 *
 * Pattern: pure functions of their arguments, no state, no SDL audio, no
 * allocation, so the mixer (audio/audio3d.c), the tests and a lab's readout
 * all call the same sums. Axes are the engine's: x east, y up, z north, a
 * LEFT-handed set, so a listener's right is cross(up, forward) (as a
 * Basis3's: render3d/orient3d.h). Distances are metres.
 *
 * Ownership: nothing is owned. Every pointer argument is only read during
 * the call, except the out-pointers, which are written.
 *
 * Example (from tests/test_sound3d.c):
 *     const AudioListener ear = { .pos = { 0, 0, 0 }, .forward = { 0, 0, 1 }, .up = { 0, 1, 0 } };
 *     Sound3Mix m = sound3_mix(&ear, vec3(5, 0, 0), 1.0f, 0.0f, 1.0f);   // a sound 5 m to the east
 *     CHECK(m.right > m.left);                                            // ...is heard on the right
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"   /* Vec3 (core) */

/* The defaults of a listener's distances, used when its 'near' or 'far'
 * is 0 or less (a zeroed listener). Metres: a voice across a room at full
 * level, silence beyond a large courtyard. */
#define SOUND3_NEAR_DEFAULT 2.0f
#define SOUND3_FAR_DEFAULT  60.0f

/* The ears, set once a frame from the camera. 'forward' and 'up' need not
 * be exactly length 1 or at right angles: the sums straighten them (a
 * forward of no length faces north). Plain data. */
typedef struct AudioListener {
    Vec3  pos;       /* where the ears are, metres */
    Vec3  forward;   /* the way the face points */
    Vec3  up;        /* the top of the head */
    float near;      /* within this, full volume (metres; 0: SOUND3_NEAR_DEFAULT) */
    float far;       /* at and beyond this, silence (metres; 0: SOUND3_FAR_DEFAULT) */
    float rear;      /* 0..1: how much quieter and duller a sound straight behind is (0: none, the
                        front and back sound the same, as plain stereo does; 1: the full cue) */
} AudioListener;

/* A reverb's settings (the room's sound). The zero value is a dry room:
 * no reverb at all. */
typedef struct AudioRoom {
    float wet;     /* the reverb's level beside the dry sound, 0..1 (0: none) */
    float decay;   /* seconds for the reverb to fall by 60 dB (RT60), 0.1..10 */
    float damp;    /* 0..1: how fast the high notes die (0 bright stone, 1 soft and muffled) */
} AudioRoom;

/* A zone of a level: a box in the world with the room it sounds like. */
typedef struct AudioRoomZone {
    Vec3      lo, hi;   /* the box's corners (lo below and south-west of hi), metres */
    AudioRoom room;
} AudioRoomZone;

/* What one placed sound gets, worked out from the listener and its point. */
typedef struct Sound3Mix {
    float left, right;   /* the two ears' gains: volume x distance x pan x rear x occlusion */
    float lowpass;       /* the one-pole low-pass's coefficient, 0..1 (1: open, no filtering) */
    float send;          /* how much goes to the room's reverb */
    float distance_gain; /* the distance's share alone, 0..1 (for a readout) */
    float pan;           /* the bearing as a pan, -1 left .. +1 right (for a readout) */
    float behind;        /* 0 ahead or beside .. 1 straight behind */
} Sound3Mix;

/* The fall with distance: 1 within 'near', 0 at and beyond 'far', and in
 * between near/d with its value at 'far' taken off and the rest stretched
 * back to 1:
 *     g(d) = (near/d - near/far) / (1 - near/far)
 * so it falls as 1/d does (6 dB each time the distance doubles, as sound
 * in the open does), reaches silence at 'far' without a jump, and has no
 * tuned number of its own. A 'far' not beyond 'near' gives 1 within 'near'
 * and 0 outside. */
float sound3_falloff(float distance, float near, float far);

/* A constant-power pan: 'pan' -1 (left) .. +1 (right) gives the two gains
 * as cos and sin of an angle from 0 to a quarter turn, so left^2 + right^2
 * is 1 wherever the sound is (it never seems louder in the middle). A pan
 * outside -1..1 is clamped. */
void sound3_pan_gains(float pan, float *left, float *right);

/* The one-pole low-pass's coefficient for an occlusion of 0..1 (clamped):
 * 1 at 0 (the filter passes everything) falling to SOUND3_SHUT_COEF at 1
 * (a cut-off near 700 Hz at 48 kHz), as SOUND3_SHUT_COEF^occlusion, which
 * moves the cut-off about evenly in octaves. The filter is
 *     y += coef x (x - y)        once a sample. */
float sound3_lowpass_coef(float occlusion);

/* How much of a sine of 'hz' a one-pole low-pass of 'coef' lets through at
 * 'rate' samples a second (0..1): the filter's response, for the tests and
 * a readout. */
float sound3_lowpass_response(float coef, float hz, float rate);

/* Everything one sound at 'at' gets from 'ear' (only read): 'volume' its
 * own loudness (0..1), 'occlusion' 0 open .. 1 behind a wall, 'width' how
 * far the pan may go to one side (0 centre .. 1 fully; the engine's
 * tune.audio_pan_width). A sound at the ears (nearer than 1 cm) is centred
 * at its full volume: a shot fired from the eye. */
Sound3Mix sound3_mix(const AudioListener *ear, Vec3 at, float volume, float occlusion, float width);

/* The room at 'pos' among 'count' zones (only read; may be NULL when count
 * is 0): each zone counts fully from 'fade' metres inside its box, half on
 * its walls, and nothing from 'fade' metres outside, and 'outside' fills
 * the rest of the weight, so walking from one zone into the next cross-fades
 * the reverb over 2 x fade metres instead of switching it. Where zones
 * overlap their rooms are averaged by weight. A 'fade' of 0 or less is a hard
 * edge (inside or not). */
AudioRoom sound3_room_at(const AudioRoomZone *zones, int count, Vec3 pos, float fade, AudioRoom outside);

/* The low-pass coefficient at a full occlusion (see sound3_lowpass_coef):
 * 1 - exp(-2 pi 700 / 48000), a cut-off of 700 Hz. */
#define SOUND3_SHUT_COEF 0.0876f
