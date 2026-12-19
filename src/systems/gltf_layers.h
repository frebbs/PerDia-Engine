/* =============================================================================
 * systems/gltf_layers.h: poses laid over poses, masks, and a clip's travel
 *
 * WHAT IT IS. The pieces systems/gltf_anim.h builds a figure's pose from,
 * pure functions on the GltfPose of systems/gltf_pose.h (each joint's
 * translation, rotation and scale relative to its parent):
 *   - a MASK says how much of a layer each joint takes: a float a joint,
 *     0 (none) to 1 (all), as many as the model's joints. Made from joint
 *     NAMES in the file: gltf_mask_branch sets a joint and every joint below
 *     it (the upper body is the branch from the spine; an arm the branch
 *     from its shoulder), so a figure's mask survives a re-export that
 *     renumbers its joints. A value between 0 and 1 feathers a seam (the
 *     spine at half, the chest above it at all).
 *   - an OVERRIDE layer (gltf_pose_layer) moves each joint of the base
 *     towards the layer's by weight x mask: translations and scales
 *     straight, rotations the shorter way round. At 1 the joint is the
 *     layer's; at 0 the base's. The upper body aims while the legs walk.
 *   - an ADDITIVE layer (gltf_pose_add) adds what the layer does RELATIVE to
 *     a reference pose (usually its own clip's first key) on top of the
 *     base: a breath, a flinch, a lean, whatever the base is doing. Each
 *     joint's
 *         translation += w (layer - reference)
 *         rotation     = base x slerp(none, reference^-1 x layer, w)
 *         scale       *= 1 + w (layer / reference - 1)
 *     so a layer equal to its reference adds nothing, and on a base equal to
 *     the reference at w = 1 the result is the layer itself.
 *   - MORPH WEIGHTS go through both as numbers do, but only those the
 *     layer's pose SETS (GltfPose.weights_set: a clip moved them): an
 *     override moves the base's weight towards the layer's by the layer's
 *     weight, an additive adds w (layer - reference). Decided 2026-12-19:
 *     a MASK does not reach the weights (a mask weighs joints; a face's
 *     weights belong to no joint), so a layer that should not touch the
 *     face plays clips that move no weight.
 *   - a clip's TRAVEL (gltf_clip_travel): how far a joint's translation
 *     moves between two times of a clip, counting whole loops: the root
 *     motion systems/gltf_anim.h hands a game each tick.
 *
 * PURE AND DETERMINISTIC: no state, nothing allocated; the same numbers give
 * the same bytes, so a game's World may evaluate them each fixed tick and a
 * replay repeats. Depends on systems/gltf_pose.h alone.
 *
 * OWNERSHIP: the caller's poses and masks (values; a mask is the caller's
 * array of at least the model's joint count of floats); the model is only
 * read.
 *
 * Example (from systems/gltf_anim.c: one layer of a figure laid over the poses below it):
 *     sample(m, rig, l, l->phase, &w->a, &w->b);
 *     if (l->additive) {
 *         sample(m, rig, l, 0.0f, &w->ref, &w->b);   // its reference: its own first key
 *         gltf_pose_add(out, &w->a, &w->ref, mask, l->weight);
 *     } else {
 *         gltf_pose_layer(out, &w->a, mask, l->weight);
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "systems/gltf_pose.h"

/* Every one of the model's joints in 'mask' (room for at least
 * m->joint_count floats) set to 'weight'. */
void gltf_mask_fill(float *mask, const GltfModel *m, float weight);

/* Joint 'joint' of 'm' and every joint below it in 'mask' set to 'weight'
 * (the others untouched). False (nothing set) for a joint not in the model. */
bool gltf_mask_branch(float *mask, const GltfModel *m, int joint, float weight);

/* An OVERRIDE layer: each joint j of 'base' moved towards the same joint of
 * 'layer' by weight x mask[j] (clamped 0..1; 'mask' NULL: 1 for every
 * joint), and each morph weight the layer sets by 'weight' (clamped 0..1;
 * then set in the base too). Joints and weights past either pose's count
 * are left alone. */
void gltf_pose_layer(GltfPose *base, const GltfPose *layer, const float *mask, float weight);

/* An ADDITIVE layer: what 'layer' does relative to 'reference', added to
 * 'base' by weight x mask[j] (clamped 0..1; the header's formulas; 'mask'
 * NULL: every joint at 1), and each morph weight the layer sets: + weight
 * (layer - reference). A reference scale of 0 adds no scale. */
void gltf_pose_add(GltfPose *base, const GltfPose *layer, const GltfPose *reference, const float *mask, float weight);

/* Joint 'joint''s translation in clip 'clip' of 'm' at 'time' (clamped to
 * the clip, as a clip's channels are sampled) into 'out'. A clip that does
 * not move it gives its rest translation. False (out: 0, 0, 0) for a joint
 * or a clip not in the model. */
bool gltf_clip_translation(const GltfModel *m, int clip, int joint, float time, float out[3]);

/* How far joint 'joint''s translation moves in clip 'clip' from time 'from'
 * to time 'to' (each 0 to the clip's duration), with 'loops' whole turns
 * of the clip passed between them (1: 'to' is in the next turn; -1: it went
 * back past the start): T(to) - T(from) + loops (T(end) - T(start)). The
 * sum of the travels of a run of ticks is the travel from its first time
 * to its last, exactly as far as floats add: a clip played whole once
 * travels T(end) - T(start). Zero for a joint or clip not in the model. */
Vec3 gltf_clip_travel(const GltfModel *m, int clip, int joint, float from, float to, int loops);
