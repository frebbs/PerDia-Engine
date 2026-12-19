/* =============================================================================
 * tests/test_gltf_ik.c: two-bone IK and aiming (systems/ik2.h,
 * systems/gltf_ik.h) and the quaternions they share (systems/gltf_pose.h)
 *
 * The geometry against known answers: a 3-4-5 triangle's knee where the
 * law of cosines puts it, on the side the pole asks; a target too far
 * (the limb straight, pointing at it, short of it) and too near (folded as
 * far as it goes); a target on the root and a pole along the limb (no NaN,
 * both bones their lengths). Then on a pose of a skeleton built here by
 * hand, with turned and scaled frames between its joints (an 'above' that
 * turns, moves and doubles; a parent turned): the end reaches its target,
 * the bones keep their lengths, a limb straight at rest bends to its pole,
 * weight 0 changes nothing and 0.5 goes part way, the end keeps its turn
 * in the world when asked, and an aim points a joint's axis at a target, at
 * most its limit. The quaternions: the turn between two directions, a
 * matrix's turn read back, a product's order.
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "systems/gltf_ik.h"
#include "systems/gltf_pose.h"
#include "systems/ik2.h"

static int g_failed;
#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static bool near3(Vec3 a, Vec3 b, float eps)
{
    return vec3_length(vec3_sub(a, b)) <= eps;
}

static float dist(Vec3 a, Vec3 b)
{
    return vec3_length(vec3_sub(a, b));
}

/* ---- The geometry (systems/ik2.h) ---------------------------------------------------- */

static void test_ik2(void)
{
    /* 3-4-5: upper 3, lower 4, target 5 away along x. The knee: 'along' = (9 - 16 + 25) / 10 = 1.8 from the root, out 2.4. */
    const Vec3 root = vec3(1, 2, 3);
    Ik2 limb = ik2_solve(root, vec3(6, 2, 3), 3.0f, 4.0f, vec3(0, 1, 0));
    CHECK(limb.reached && near3(limb.end, vec3(6, 2, 3), 1e-5f));
    CHECK(near3(limb.middle, vec3(2.8f, 4.4f, 3.0f), 1e-4f));
    limb = ik2_solve(root, vec3(6, 2, 3), 3.0f, 4.0f, vec3(0, -1, 0));   /* the other side: mirrored */
    CHECK(near3(limb.middle, vec3(2.8f, -0.4f, 3.0f), 1e-4f));
    /* Moved from the walkers' tests: in reach, both lengths, the side asked. */
    const Vec3 hip = vec3(1, 2, 3);
    limb = ik2_solve(hip, vec3(1.2f, 1.1f, 3.1f), 0.6f, 0.7f, vec3(0, 0, 1));
    CHECK(limb.reached && near3(limb.end, vec3(1.2f, 1.1f, 3.1f), 1e-5f));
    CHECK(near(dist(limb.middle, hip), 0.6f, 1e-4f) && near(dist(limb.end, limb.middle), 0.7f, 1e-4f));
    CHECK(limb.middle.z > vec3_lerp(hip, limb.end, 0.5f).z + 0.2f);
    /* Too far: straight at the target, stopping short; too near: folded as far as it goes. */
    limb = ik2_solve(hip, vec3(1, 2, 13), 0.6f, 0.7f, vec3(0, 1, 0));
    CHECK(!limb.reached && near(dist(limb.end, hip), 1.3f, 1e-3f) && limb.end.z > 4.2f);
    CHECK(near(dist(limb.middle, hip), 0.6f, 1e-4f) && near(dist(limb.end, limb.middle), 0.7f, 1e-3f));
    limb = ik2_solve(hip, vec3(1, 2, 3.01f), 0.6f, 0.9f, vec3(0, 1, 0));
    CHECK(!limb.reached && near(dist(limb.end, hip), 0.3f, 1e-3f));
    /* Exactly at full stretch: the end on the target, the limb straight (the middle on the line, to a centimetre). */
    limb = ik2_solve(vec3(0, 0, 0), vec3(0, 0, 1.3f), 0.6f, 0.7f, vec3(0, 1, 0));
    CHECK(near3(limb.end, vec3(0, 0, 1.3f), 2e-4f) && near(dist(limb.middle, vec3(0, 0, 0)), 0.6f, 1e-4f));
    CHECK(limb.middle.y >= 0.0f && limb.middle.y < 0.01f && near(limb.middle.z, 0.6f, 1e-3f) && limb.middle.x == 0.0f);
    /* A target on the root, a pole along the limb: still the right lengths, no NaN. */
    limb = ik2_solve(hip, hip, 0.5f, 0.5f, vec3(0, -1, 0));
    CHECK(limb.middle.x == limb.middle.x && near(dist(limb.middle, hip), 0.5f, 1e-4f));
    limb = ik2_solve(hip, vec3(1, 1, 3), 0.6f, 0.7f, vec3(0, -1, 0));   /* pole straight down the line to the target */
    CHECK(limb.reached && near(dist(limb.middle, hip), 0.6f, 1e-4f) && near(dist(limb.end, limb.middle), 0.7f, 1e-4f));
}

/* ---- Quaternions ----------------------------------------------------------------------- */

static void turn(Vec3 axis, float angle, float *q)
{
    const Vec3 a = vec3_normalise(axis, vec3(0, 1, 0));
    const float s = SDL_sinf(angle * 0.5f);
    q[0] = a.x * s; q[1] = a.y * s; q[2] = a.z * s; q[3] = SDL_cosf(angle * 0.5f);
}

/* T R S as a GltfMatrix (column after column). */
static GltfMatrix trs(Vec3 t, const float *q, float s)
{
    GltfMatrix m;
    SDL_memset(&m, 0, sizeof m);
    const Vec3 c[3] = { gltf_quat_rotate(q, vec3(1, 0, 0)), gltf_quat_rotate(q, vec3(0, 1, 0)), gltf_quat_rotate(q, vec3(0, 0, 1)) };
    for (int k = 0; k < 3; k++) {
        m.m[k * 4 + 0] = c[k].x * s; m.m[k * 4 + 1] = c[k].y * s; m.m[k * 4 + 2] = c[k].z * s;
    }
    m.m[12] = t.x; m.m[13] = t.y; m.m[14] = t.z; m.m[15] = 1.0f;
    return m;
}

static bool same_turn(const float *a, const float *b, float eps)
{
    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    return SDL_fabsf(d) >= 1.0f - eps;   /* q and -q are the same turn */
}

static void test_quaternions(void)
{
    float q[4], r[4], p[4];
    gltf_quat_between(vec3(1, 0, 0), vec3(0, 2, 0), q);
    CHECK(near3(gltf_quat_rotate(q, vec3(1, 0, 0)), vec3(0, 1, 0), 1e-5f));
    gltf_quat_between(vec3(0, 0, 1), vec3(0, 0, -3), q);   /* opposite: half a turn about some axis square to them */
    CHECK(near3(gltf_quat_rotate(q, vec3(0, 0, 1)), vec3(0, 0, -1), 1e-5f));
    gltf_quat_between(vec3(0, 0, 0), vec3(1, 0, 0), q);
    CHECK(q[3] == 1.0f);
    /* A matrix's turn read back, a scale on it taken off: four turns, one for each branch of the reading. */
    const float angles[4] = { 0.3f, 2.9f, 3.1f, -2.5f };
    const Vec3 axes[4] = { vec3(1, 2, 3), vec3(1, 0.1f, 0), vec3(0, 1, 0.2f), vec3(0.1f, 0.2f, 1) };
    for (int i = 0; i < 4; i++) {
        turn(axes[i], angles[i], q);
        const GltfMatrix m = trs(vec3(4, 5, 6), q, 2.5f);
        gltf_quat_of_matrix(&m, r);
        CHECK(same_turn(q, r, 1e-5f));
    }
    /* The product's order: a b is b's turn first. */
    turn(vec3(0, 0, 1), SDL_PI_F * 0.5f, q);   /* x to y */
    turn(vec3(1, 0, 0), SDL_PI_F * 0.5f, r);   /* y to z */
    gltf_quat_mul(r, q, p);                    /* x to y, then y to z */
    CHECK(near3(gltf_quat_rotate(p, vec3(1, 0, 0)), vec3(0, 0, 1), 1e-5f));
}

/* ---- On a pose ------------------------------------------------------------------------------ */

static GltfModelJoint g_joints[4];
static GltfModel g_model;
static GltfPose g_pose, g_before;
static GltfMatrix g_world[GLTF_MODEL_MAX_JOINTS];

static void set_above(GltfModelJoint *j, GltfMatrix m)
{
    SDL_memcpy(j->above, m.m, sizeof j->above);
}

/* A base turned 0.7 about y; under it, through an 'above' that turns 0.5 about x, moves up 1 and
 * doubles everything, a limb hanging straight down: upper -> middle 1 (2 m after the doubling),
 * middle -> end 1.5 (3 m), its upper turned 0.4 about z at rest. */
static void build_model(void)
{
    static const char *const NAMES[4] = { "base", "upper", "middle", "end" };
    const float none[4] = { 0, 0, 0, 1 };
    for (int j = 0; j < 4; j++) {
        GltfModelJoint *jt = &g_joints[j];
        SDL_memset(jt, 0, sizeof *jt);
        SDL_strlcpy(jt->name, NAMES[j], sizeof jt->name);
        jt->parent = j - 1;
        jt->rotation[3] = 1.0f;
        jt->scale[0] = jt->scale[1] = jt->scale[2] = 1.0f;
        set_above(jt, trs(vec3(0, 0, 0), none, 1.0f));
    }
    g_joints[0].translation[0] = 1.0f;
    turn(vec3(0, 1, 0), 0.7f, g_joints[0].rotation);
    float q[4];
    turn(vec3(1, 0, 0), 0.5f, q);
    set_above(&g_joints[1], trs(vec3(0, 1, 0), q, 2.0f));
    turn(vec3(0, 0, 1), 0.4f, g_joints[1].rotation);
    g_joints[2].translation[1] = -1.0f;
    g_joints[3].translation[1] = -1.5f;
    SDL_memset(&g_model, 0, sizeof g_model);
    g_model.joints = g_joints;
    g_model.joint_count = 4;
}

static Vec3 place(int j)
{
    CHECK(gltf_pose_world(&g_model, &g_pose, g_world, GLTF_MODEL_MAX_JOINTS) == 4);
    return gltf_matrix_origin(&g_world[j]);
}

static void test_two_bone(void)
{
    static const int LIMB[3] = { 1, 2, 3 };
    gltf_pose_rest(&g_pose, &g_model);
    const Vec3 a = place(1), b = place(2), c = place(3);
    CHECK(near(dist(a, b), 2.0f, 1e-4f) && near(dist(b, c), 3.0f, 1e-4f));   /* the doubling is in the lengths */
    /* A target in reach, the limb straight at rest: the end on it, the lengths kept, the knee to the pole. */
    const Vec3 target = vec3_add(a, vec3(1.5f, -2.5f, 1.0f)), pole = vec3(0, 0, 1);
    g_before = g_pose;
    CHECK(gltf_ik_two_bone(&g_pose, &g_model, LIMB, target, pole, 1.0f, false, g_world));
    const Vec3 a1 = place(1), b1 = place(2), c1 = place(3);
    CHECK(near3(a1, a, 1e-5f) && near3(c1, target, 1e-3f));
    CHECK(near(dist(a1, b1), 2.0f, 1e-3f) && near(dist(b1, c1), 3.0f, 1e-3f));
    const Vec3 line = vec3_normalise(vec3_sub(target, a), pole);
    const Vec3 side = vec3_sub(pole, vec3_scale(line, vec3_dot(pole, line)));
    CHECK(vec3_dot(vec3_sub(b1, a), side) > 0.3f);
    CHECK(g_pose.rotation[0][3] == g_before.rotation[0][3]);   /* the base is not the limb's */
    /* Weight 0 changes nothing; 0.5 goes part of the way. */
    g_pose = g_before;
    (void)gltf_ik_two_bone(&g_pose, &g_model, LIMB, target, pole, 0.0f, false, g_world);
    CHECK(SDL_memcmp(&g_pose, &g_before, sizeof g_pose) == 0);
    (void)gltf_ik_two_bone(&g_pose, &g_model, LIMB, target, pole, 0.5f, false, g_world);
    const Vec3 c_half = place(3);
    CHECK(dist(c_half, target) > 0.1f && dist(c_half, c) > 0.1f && near(dist(place(2), c_half), 3.0f, 1e-3f));
    /* Out of reach: the limb straight at the target, as long as it goes. */
    g_pose = g_before;
    const Vec3 far = vec3_add(a, vec3(9, 1, -4));
    CHECK(!gltf_ik_two_bone(&g_pose, &g_model, LIMB, far, pole, 1.0f, false, g_world));
    const Vec3 c2 = place(3);
    CHECK(near(dist(a, c2), 5.0f, 2e-3f) && vec3_dot(vec3_normalise(vec3_sub(c2, a), pole), vec3_normalise(vec3_sub(far, a), pole)) > 0.9999f);
    /* The end keeps its turn in the world when asked. */
    g_pose = g_before;
    float end_before[4], end_after[4];
    (void)place(3);
    gltf_quat_of_matrix(&g_world[3], end_before);
    CHECK(gltf_ik_two_bone(&g_pose, &g_model, LIMB, target, pole, 1.0f, true, g_world));
    (void)place(3);
    gltf_quat_of_matrix(&g_world[3], end_after);
    CHECK(same_turn(end_before, end_after, 1e-5f) && near3(place(3), target, 1e-3f));
    /* Joints not in a line are refused, the pose unchanged. */
    g_pose = g_before;
    static const int WRONG[3] = { 3, 2, 1 };
    CHECK(!gltf_ik_two_bone(&g_pose, &g_model, WRONG, target, pole, 1.0f, false, g_world));
    CHECK(SDL_memcmp(&g_pose, &g_before, sizeof g_pose) == 0);
}

static void test_aim(void)
{
    gltf_pose_rest(&g_pose, &g_model);
    const Vec3 at = place(2), target = vec3_add(at, vec3(3, 1, 2));
    const Vec3 axis = vec3(0, -1, 0);   /* the middle's own down: along its bone */
    CHECK(gltf_ik_aim(&g_pose, &g_model, 2, axis, target, 0.0f, 1.0f, g_world));
    (void)place(2);
    const Vec3 now = vec3_normalise(gltf_matrix_dir(&g_world[2], axis), axis);
    CHECK(near3(place(2), at, 1e-4f) && vec3_dot(now, vec3_normalise(vec3_sub(target, at), axis)) > 0.99999f);
    /* At most a limit: the axis turned that far towards the target and no further. */
    gltf_pose_rest(&g_pose, &g_model);
    (void)place(2);
    const Vec3 was = vec3_normalise(gltf_matrix_dir(&g_world[2], axis), axis);
    const float wanted = SDL_acosf(vec3_dot(was, vec3_normalise(vec3_sub(target, at), axis)));
    CHECK(wanted > 0.5f);
    CHECK(gltf_ik_aim(&g_pose, &g_model, 2, axis, target, 0.3f, 1.0f, g_world));
    (void)place(2);
    const Vec3 limited = vec3_normalise(gltf_matrix_dir(&g_world[2], axis), axis);
    CHECK(near(SDL_acosf(SDL_clamp(vec3_dot(was, limited), -1.0f, 1.0f)), 0.3f, 1e-3f));
    CHECK(near(SDL_acosf(SDL_clamp(vec3_dot(limited, vec3_normalise(vec3_sub(target, at), axis)), -1.0f, 1.0f)), wanted - 0.3f, 1e-3f));
    CHECK(!gltf_ik_aim(&g_pose, &g_model, 2, axis, at, 0.0f, 1.0f, g_world));   /* a target on the joint */
}

int main(void)
{
    test_ik2();
    test_quaternions();
    build_model();
    test_two_bone();
    test_aim();
    if (g_failed == 0) printf("gltf_ik: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
