/* =============================================================================
 * systems/gltf_ik.h: inverse kinematics on a glTF pose (a limb onto a
 * target, a joint aimed at a point)
 *
 * WHAT IT IS. A clip says how a figure moves on flat ground with empty
 * hands; the world it walks in has steps, slopes and things to hold. These
 * two functions change a GltfPose (systems/gltf_pose.h) after its clips and
 * layers (systems/gltf_layers.h), so that:
 *   - TWO-BONE IK (gltf_ik_two_bone): the end of a limb of three joints (a
 *     thigh, its shin and its foot; an upper arm, its forearm and its hand)
 *     reaches a TARGET, the middle joint bending out towards a POLE
 *     direction (forward for a knee, back and out for an elbow). A foot is
 *     planted on a step, a hand on a weapon's grip. The end joint may keep
 *     the turn it had in the world (a foot stays level as its leg bends).
 *   - AIM (gltf_ik_aim): one joint turns so a direction of its own (its
 *     "forward") points at a target: a spine at an enemy, a head at a
 *     sound, a turret at a ship; at most a LIMIT of an angle, so a figure
 *     aiming behind itself does not wring its own neck.
 * Both take a WEIGHT, 0 to 1: the joints' turns before and after are
 * blended by it (the shorter way round), so IK fades in and out smoothly.
 *
 * HOW. The limb's joints are placed in the model's space by the pose
 * (gltf_pose_world); systems/ik2.h says where the middle and the end must
 * go (both bones keep their lengths; a target out of reach is reached as
 * nearly as the bones allow, the limb pointing at it); then each joint is
 * TURNED by the shortest turn that carries its bone to its new place. A
 * turn D found in the model's space becomes the joint's own (local) turn
 * through its parent's frame: if the parent's frame (the parent joint's
 * world matrix times the joint's 'above', systems/gltf_read.h) turns by Q,
 * the new local rotation is Q^-1 D Q times the old.
 *
 * ASSUMED: the frames along a limb scale evenly (the same in every
 * direction, as every rig a modelling program exports for animation does);
 * a frame stretched more one way than another is turned as if it were not.
 * The target, the pole and the aim's target are in the MODEL'S space (the
 * game moves a point of the world into it by its copy's placement).
 *
 * PURE AND DETERMINISTIC: the pose in, the pose out, nothing kept and
 * nothing allocated; a scratch array of world matrices is the caller's. A
 * game's World may run it each fixed tick (a hand's place is then the same
 * on every machine and headless) and its drawing again at the moment
 * drawn.
 *
 * OWNERSHIP: 'pose' and 'world' are the caller's; the model is only read.
 *
 * Example (from systems/gltf_anim.c: a figure's limbs onto their targets, after its layers):
 *     const GltfAnimChain *c = &rig->chain[i];
 *     const GltfAnimGoal *g = &a->chain[i];
 *     if (g->weight > 0.0f) (void)gltf_ik_two_bone(out, m, c->joint, g->target, g->pole, g->weight, c->keep_end, w->world);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"
#include "systems/gltf_pose.h"

/* Limb joint[0] (its root: a thigh, an upper arm), joint[1] (its middle:
 * a shin, a forearm, below joint[0]) and joint[2] (its end: a foot, a hand,
 * below joint[1]) of 'm' turned in 'pose' so the end's joint is at
 * 'target' (the model's space), the middle bent towards 'pole' (a
 * direction in the model's space), all by 'weight' (0: unchanged, 1: the
 * whole solve; clamped). 'keep_end': the end keeps its turn in the world
 * (it does not follow the bones that moved); else it rides on them.
 * 'world' is scratch: room for GLTF_MODEL_MAX_JOINTS matrices. True when
 * the target was in reach; false when it was not (then the limb points
 * at it, as far as it goes), or for joints not in the model, a pose not of
 * it, or a bone of no length (then the pose is unchanged). */
bool gltf_ik_two_bone(GltfPose *pose, const GltfModel *m, const int joint[3], Vec3 target, Vec3 pole, float weight,
                      bool keep_end, GltfMatrix *world);

/* Joint 'joint' of 'm' turned in 'pose' so its own direction 'axis' (in
 * the joint's space: (0, 0, 1) for a joint whose forward is its +z)
 * points at 'target' (the model's space), by the shortest turn, at most
 * 'limit' radians (0: no limit), by 'weight' (clamped 0..1). 'world' is
 * scratch as above. False (the pose unchanged) for a joint not in the
 * model, a pose not of it, or a target on the joint. */
bool gltf_ik_aim(GltfPose *pose, const GltfModel *m, int joint, Vec3 axis, Vec3 target, float limit, float weight,
                 GltfMatrix *world);

/* Where 'world' carries the origin (a joint's place, from its world
 * matrix): its translation column. */
Vec3 gltf_matrix_origin(const GltfMatrix *world);
