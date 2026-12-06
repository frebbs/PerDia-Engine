/* =============================================================================
 * render3d/skin3d_gait.h: walking, running, standing and sitting, made from numbers
 *
 * PROCEDURAL ANIMATION for the figures of render3d/skin3d_figure.h: no
 * recorded clips. A GAIT (Skin3Gait) holds a figure's usual walking and
 * running speeds and how far one CYCLE carries it at each (two steps of a
 * person; the four footfalls of an animal). A MOTION (Skin3Motion) is where
 * the figure is in its cycle now (the phase, 0 .. 1), how fast it goes, how
 * far it has sat down, and a clock for breathing and looking about. The pose
 * functions turn the two into a Skin3Pose: every joint's angle a sum of
 * sines of the phase, so the pose is a pure function of its numbers.
 *
 * BLENDING. Standing still, walking and running are mixed by speed (a
 * figure slowing down walks less and less until it stands; past its walking
 * speed it moves into a run), and sitting is mixed over all of them by
 * 'sit' (0 .. 1: a figure sits down over the time the game moves it from 0
 * to 1). For a person, sitting is on a seat at knee height (where it stood:
 * the game puts the seat behind it); for a dog or a cat it is sitting on the
 * haunches, for a horse or a deer lowering the head to graze. The mix is of
 * angles, joint by joint, so any two motions blend smoothly
 * (skin3_pose_blend blends two finished poses the same way).
 *
 * THE PHASE moves with the distance covered (skin3_gait_advance: the speed
 * over the cycle's length), so the feet keep about the pace of the ground
 * going by. Feet are not pinned to the ground (no foot planting): on flat
 * ground at the gait's own speeds they slide little.
 *
 * AGE: an old person stoops and walks slower and shorter (the gait's
 * 'stoop'); a child's cycle is shorter with its legs.
 *
 * All values; nothing allocates; the same numbers give the same pose.
 *
 * Example (from labs/game/lab_people.c):
 *     const Skin3Gait gait = skin3_human_gait(&shape);
 *     p->phase = skin3_gait_advance(&gait, p->phase, p->speed, t->dt);   // each tick
 *     const Skin3Motion motion = { .speed = p->speed, .phase = p->phase, .sit = p->sit, .time = time };
 *     Skin3Pose pose;
 *     skin3_human_pose(&skel, &gait, &motion, &pose);                       // each frame
 * ============================================================================= */
#pragma once

#include "render3d/skin3d_figure.h"

/* A figure's way of moving (a value): skin3_human_gait or skin3_beast_gait. */
typedef struct Skin3Gait {
    float walk_speed, run_speed;   /* metres a second of its usual walk and run */
    float walk_cycle, run_cycle;   /* metres one cycle covers at each */
    float stoop;                   /* radians the upper body leans forward (age) */
    float swing;                   /* how far the limbs swing: 1 usual */
    int   species;                 /* -1 a person, else the Skin3Species */
} Skin3Gait;

/* Where a figure is in its motion (a value, written by the game). */
typedef struct Skin3Motion {
    float speed;   /* metres a second over the ground (0: standing) */
    float phase;   /* 0 .. 1: where in the cycle (skin3_gait_advance) */
    float sit;     /* 0 standing .. 1 sitting (grazing: a horse or a deer) */
    float time;    /* seconds: breathing and looking about while still */
    float look;    /* radians the head turns to its left (+) or right (-) */
} Skin3Motion;

/* A person's gait from its shape (speeds and cycles by height and age). */
Skin3Gait skin3_human_gait(const Skin3Body *body);
/* An animal's (a walk, and a trot for its run). */
Skin3Gait skin3_beast_gait(const Skin3Beast *beast);

/* The phase after 'dt' seconds at 'speed' (m/s): 'phase' moved on by the
 * distance over the cycle's length at that speed, kept in 0 .. 1. */
float skin3_gait_advance(const Skin3Gait *gait, float phase, float speed, float dt);
/* How much of a walk (out 'walk') and of a run (out 'run') there is in
 * moving at 'speed': both 0 standing; walk 1 at the walking speed; run 1
 * from near the running speed (walk then 0). */
void skin3_gait_mix(const Skin3Gait *gait, float speed, float *walk, float *run);

/* A person's pose for 'motion' ('skel' from skin3_human_build: the lengths
 * of its legs set how far they swing). */
void skin3_human_pose(const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion, Skin3Pose *out);
/* An animal's pose for 'motion' ('skel' from skin3_beast_build). */
void skin3_beast_pose(const Skin3Skeleton *skel, const Skin3Gait *gait, const Skin3Motion *motion, Skin3Pose *out);
