/* =============================================================================
 * systems/gltf_ik.c: two-bone IK and aiming on a glTF pose (see gltf_ik.h)
 *
 * THE PARENT'S FRAME of joint j is the matrix that takes j's own local
 * transform into the model's space: world(parent) x above_j, or above_j
 * alone for a root (systems/gltf_pose.h). Only its TURN is needed here,
 * and with frames that scale evenly the turn of a product is the product
 * of the turns: Q = turn(world(parent)) x turn(above_j).
 *
 * A TURN D IN THE MODEL'S SPACE. The joint's world turn is W = Q L (L its
 * local rotation). Wanting W' = D W gives L' = Q^-1 D Q L: the turn D seen
 * from inside the parent's frame, then the old local turn.
 *
 * The world matrices are worked out again after each joint turns (the
 * middle's place depends on the root's turn): a few hundred multiplies for
 * a skeleton of tens of joints, nothing next to drawing it.
 * ============================================================================= */

#include "systems/gltf_ik.h"

#include <SDL3/SDL.h>
#include "systems/ik2.h"

static const float NO_TURN[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

Vec3 gltf_matrix_origin(const GltfMatrix *world)
{
    return vec3(world->m[12], world->m[13], world->m[14]);
}

/* The turn of joint j's parent's frame (the header's Q) into 'q'. */
static void parent_turn(const GltfModel *m, const GltfMatrix *world, int j, float *q)
{
    GltfMatrix above;
    SDL_memcpy(above.m, m->joints[j].above, sizeof above.m);
    float a[4];
    gltf_quat_of_matrix(&above, a);
    const int parent = m->joints[j].parent;
    if (parent < 0 || parent >= j) {
        SDL_memcpy(q, a, sizeof a);
        return;
    }
    float p[4];
    gltf_quat_of_matrix(&world[parent], p);
    gltf_quat_mul(p, a, q);
}

/* Joint j's local rotation in 'pose' changed so its world turn is turned by 'd' (the model's space). */
static void turn_in_world(GltfPose *pose, const GltfModel *m, const GltfMatrix *world, int j, const float *d)
{
    float q[4], q_inverse[4], t[4];
    parent_turn(m, world, j, q);
    q_inverse[0] = -q[0]; q_inverse[1] = -q[1]; q_inverse[2] = -q[2]; q_inverse[3] = q[3];
    gltf_quat_mul(q_inverse, d, t);                        /* Q^-1 D */
    gltf_quat_mul(t, q, t);                                /* Q^-1 D Q */
    gltf_quat_mul(t, pose->rotation[j], pose->rotation[j]);   /* ... L */
}

/* Joint j's local rotation set so its world turn is 'want' (the model's space). */
static void set_world_turn(GltfPose *pose, const GltfModel *m, const GltfMatrix *world, int j, const float *want)
{
    float q[4];
    parent_turn(m, world, j, q);
    const float q_inverse[4] = { -q[0], -q[1], -q[2], q[3] };
    gltf_quat_mul(q_inverse, want, pose->rotation[j]);   /* W = Q L, so L = Q^-1 W */
}

/* True when the three joints are in the model, each below the one before. */
static bool is_limb(const GltfModel *m, const int joint[3])
{
    for (int k = 0; k < 3; k++) {
        if (joint[k] < 0 || joint[k] >= m->joint_count) return false;
    }
    for (int k = 1; k < 3; k++) {   /* walk up from joint[k]: joint[k - 1] must be on the way */
        int j = joint[k];
        while (j >= 0 && j != joint[k - 1]) j = m->joints[j].parent;
        if (j < 0 || joint[k] == joint[k - 1]) return false;
    }
    return true;
}

bool gltf_ik_two_bone(GltfPose *pose, const GltfModel *m, const int joint[3], Vec3 target, Vec3 pole, float weight,
                      bool keep_end, GltfMatrix *world)
{
    const float u = SDL_clamp(weight, 0.0f, 1.0f);
    if (!is_limb(m, joint) || gltf_pose_world(m, pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return false;
    const Vec3 a = gltf_matrix_origin(&world[joint[0]]), b = gltf_matrix_origin(&world[joint[1]]),
               c = gltf_matrix_origin(&world[joint[2]]);
    const float upper = vec3_length(vec3_sub(b, a)), lower = vec3_length(vec3_sub(c, b));
    if (upper < 1e-6f || lower < 1e-6f) return false;
    const Ik2 limb = ik2_solve(a, target, upper, lower, pole);
    if (u <= 0.0f) return limb.reached;
    float before[3][4], end_turn[4], d[4];
    for (int k = 0; k < 3; k++) SDL_memcpy(before[k], pose->rotation[joint[k]], sizeof before[k]);
    gltf_quat_of_matrix(&world[joint[2]], end_turn);   /* the end's turn in the world, before */
    /* The root: its bone onto the middle's new place. */
    gltf_quat_between(vec3_sub(b, a), vec3_sub(limb.middle, a), d);
    turn_in_world(pose, m, world, joint[0], d);
    (void)gltf_pose_world(m, pose, world, GLTF_MODEL_MAX_JOINTS);
    /* The middle (now where it should be): its bone onto the end's new place. */
    const Vec3 b2 = gltf_matrix_origin(&world[joint[1]]), c2 = gltf_matrix_origin(&world[joint[2]]);
    gltf_quat_between(vec3_sub(c2, b2), vec3_sub(limb.end, b2), d);
    turn_in_world(pose, m, world, joint[1], d);
    if (keep_end) {
        (void)gltf_pose_world(m, pose, world, GLTF_MODEL_MAX_JOINTS);
        set_world_turn(pose, m, world, joint[2], end_turn);
    }
    if (u < 1.0f) {   /* faded: each joint part of the way from its turn before */
        for (int k = 0; k < 3; k++) gltf_quat_slerp(before[k], pose->rotation[joint[k]], u, pose->rotation[joint[k]]);
    }
    return limb.reached;
}

bool gltf_ik_aim(GltfPose *pose, const GltfModel *m, int joint, Vec3 axis, Vec3 target, float limit, float weight,
                 GltfMatrix *world)
{
    if (joint < 0 || joint >= m->joint_count || gltf_pose_world(m, pose, world, GLTF_MODEL_MAX_JOINTS) == 0) return false;
    const Vec3 at = gltf_matrix_origin(&world[joint]);
    const Vec3 want = vec3_sub(target, at);
    if (vec3_length(want) < 1e-6f) return false;
    float d[4];
    gltf_quat_between(gltf_matrix_dir(&world[joint], axis), want, d);
    const float angle = 2.0f * SDL_acosf(SDL_min(SDL_fabsf(d[3]), 1.0f));   /* (q and -q: the same turn) */
    float share = SDL_clamp(weight, 0.0f, 1.0f);
    if (limit > 0.0f && angle > limit) share *= limit / angle;   /* along the same great circle, only so far */
    if (share <= 0.0f) return true;
    if (share < 1.0f) gltf_quat_slerp(NO_TURN, d, share, d);
    turn_in_world(pose, m, world, joint, d);
    return true;
}
