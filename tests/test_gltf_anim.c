/* =============================================================================
 * tests/test_gltf_anim.c: layers, masks and root motion (systems/gltf_layers.h,
 * systems/gltf_anim.h) on the walking figure of systems/gltf_samples.h
 *
 * The figure is written and read back, then: a mask of a branch holds that
 * branch alone; an override layer moves only the masked joints, all the
 * way at weight 1 and half at 0.5; an additive layer equal to its reference
 * adds nothing, and on a base equal to its reference gives the layer. Root
 * motion: the ticks of one whole walk add up to the walk's travel, many
 * turns to as many travels, ticks that do not divide the clip too, a walk
 * and a run mixed travel the mixed distance in the mixed time, and a layer
 * fading in over the base blends the travels by its weight; the pose holds
 * the root where its clip starts, so a planted foot moved by the root
 * motion STAYS PUT in the world (no sliding) and stands on the ground.
 * Weights fade at their rate; a state between two ticks goes the short way
 * round a loop; the animator's limbs put a foot on a raised target; the
 * same run twice is the same bytes.
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "systems/gltf_anim.h"
#include "systems/gltf_ik.h"
#include "systems/gltf_layers.h"
#include "systems/gltf_samples.h"

static int g_failed;
#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

static GltfModel g_fig;
static GltfAnimRig g_rig;
static GltfAnimWork g_work;
static GltfPose g_base, g_layer, g_ref, g_out;
static GltfMatrix g_world[GLTF_MODEL_MAX_JOINTS];
static int g_walk, g_run, g_aim;

static bool near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static bool joint_same(const GltfPose *a, const GltfPose *b, int j)
{
    return SDL_memcmp(a->translation[j], b->translation[j], sizeof a->translation[j]) == 0 &&
           SDL_memcmp(a->rotation[j], b->rotation[j], sizeof a->rotation[j]) == 0 &&
           SDL_memcmp(a->scale[j], b->scale[j], sizeof a->scale[j]) == 0;
}

static bool joint_near(const GltfPose *a, const GltfPose *b, int j)
{
    float d = 0.0f;
    for (int k = 0; k < 4; k++) d += a->rotation[j][k] * b->rotation[j][k];
    return SDL_fabsf(d) > 1.0f - 1e-5f && near(a->translation[j][0], b->translation[j][0], 1e-5f) &&
           near(a->translation[j][1], b->translation[j][1], 1e-5f) && near(a->translation[j][2], b->translation[j][2], 1e-5f);
}

static int joint(const char *name)
{
    const int j = gltf_model_joint(&g_fig, name);
    CHECK(j >= 0);
    return j;
}

/* ---- Masks and layers ---------------------------------------------------------------------- */

static void test_masks_and_layers(void)
{
    float mask[GLTF_MODEL_MAX_JOINTS];
    gltf_mask_fill(mask, &g_fig, 0.0f);
    CHECK(gltf_mask_branch(mask, &g_fig, joint("arm_l"), 1.0f));
    CHECK(!gltf_mask_branch(mask, &g_fig, -1, 1.0f) && !gltf_mask_branch(mask, &g_fig, g_fig.joint_count, 1.0f));
    int in = 0;
    for (int j = 0; j < g_fig.joint_count; j++) in += mask[j] > 0.0f;
    CHECK(in == 3 && mask[joint("arm_l")] == 1.0f && mask[joint("forearm_l")] == 1.0f && mask[joint("hand_l")] == 1.0f);
    /* Override: the walk at a quarter, the aim over the left arm only. */
    gltf_pose_clip(&g_base, &g_fig, g_walk, 0.25f, true);
    gltf_pose_clip(&g_layer, &g_fig, g_aim, 0.0f, false);
    g_out = g_base;
    gltf_pose_layer(&g_out, &g_layer, mask, 1.0f);
    for (int j = 0; j < g_fig.joint_count; j++) {
        CHECK(mask[j] > 0.0f ? joint_near(&g_out, &g_layer, j) : joint_same(&g_out, &g_base, j));
    }
    g_out = g_base;
    gltf_pose_layer(&g_out, &g_layer, mask, 0.5f);
    static GltfPose half;
    gltf_pose_blend(&g_base, &g_layer, 0.5f, &half);
    CHECK(joint_near(&g_out, &half, joint("arm_l")) && joint_same(&g_out, &g_base, joint("arm_r")));
    /* Additive: a layer equal to its reference adds nothing; on a base equal to the reference it gives the layer. */
    g_out = g_base;
    gltf_pose_add(&g_out, &g_layer, &g_layer, NULL, 1.0f);
    for (int j = 0; j < g_fig.joint_count; j++) CHECK(joint_near(&g_out, &g_base, j));
    gltf_pose_rest(&g_ref, &g_fig);
    g_out = g_ref;
    gltf_pose_add(&g_out, &g_layer, &g_ref, NULL, 1.0f);
    for (int j = 0; j < g_fig.joint_count; j++) CHECK(joint_near(&g_out, &g_layer, j));
    /* ... and on a walking base, the arm turned by the aim's turn relative to rest, the legs walking on. */
    g_out = g_base;
    gltf_pose_add(&g_out, &g_layer, &g_ref, mask, 1.0f);
    float want[4];
    gltf_quat_mul(g_base.rotation[joint("arm_l")], g_layer.rotation[joint("arm_l")], want);   /* rest is no turn */
    float d = 0.0f;
    for (int k = 0; k < 4; k++) d += want[k] * g_out.rotation[joint("arm_l")][k];
    CHECK(SDL_fabsf(d) > 1.0f - 1e-5f && joint_same(&g_out, &g_base, joint("thigh_l")));
}

/* ---- Root motion ------------------------------------------------------------------------------ */

static void walk_state(GltfAnim *a)
{
    gltf_anim_init(a);
    gltf_anim_play(a, 0, g_walk, true, 0.0f);
    a->layer[0].weight = 1.0f;
}

/* The root motion of 'ticks' ticks of 'dt', added up. */
static Vec3 travel(GltfAnim *a, int ticks, float dt)
{
    Vec3 sum = vec3(0, 0, 0);
    for (int i = 0; i < ticks; i++) sum = vec3_add(sum, gltf_anim_step(a, &g_rig, &g_fig, dt));
    return sum;
}

static void test_root_motion(void)
{
    static GltfAnim a;
    walk_state(&a);
    Vec3 sum = travel(&a, 60, 1.0f / 60.0f);   /* one whole walk */
    CHECK(near(sum.z, GLTF_SAMPLE_WALK_TRAVEL, 1e-4f) && near(sum.x, 0.0f, 1e-6f) && sum.y == 0.0f);
    CHECK(near(a.layer[0].phase, 0.0f, 1e-4f) || near(a.layer[0].phase, 1.0f, 1e-4f));
    walk_state(&a);
    sum = travel(&a, 600, 1.0f / 60.0f);   /* ten */
    CHECK(near(sum.z, 10.0f * GLTF_SAMPLE_WALK_TRAVEL, 2e-3f));
    walk_state(&a);
    sum = travel(&a, 77, 0.013f);   /* ticks that do not divide the clip: as far as the time says */
    CHECK(near(sum.z, 77.0f * 0.013f / GLTF_SAMPLE_WALK_TIME * GLTF_SAMPLE_WALK_TRAVEL, 1e-3f));
    /* Backwards: the travel goes back. */
    walk_state(&a);
    a.layer[0].speed = -1.0f;
    sum = travel(&a, 30, 1.0f / 60.0f);
    CHECK(near(sum.z, -0.5f * GLTF_SAMPLE_WALK_TRAVEL, 1e-3f));
    /* A walk and a run mixed at half, in step: one turn lasts the mixed time and travels the mixed distance. */
    walk_state(&a);
    a.layer[0].clip_b = g_run;
    a.layer[0].mix = 0.5f;
    const float time = 0.5f * (GLTF_SAMPLE_WALK_TIME + GLTF_SAMPLE_RUN_TIME);   /* 0.85 s */
    sum = travel(&a, 85, time / 85.0f);
    CHECK(near(sum.z, 0.5f * (GLTF_SAMPLE_WALK_TRAVEL + GLTF_SAMPLE_RUN_TRAVEL), 1e-3f));
    /* A run layer over the walk at weight 0.25: a quarter of the way from the walk's travel to the run's, a tick at a time. */
    walk_state(&a);
    a.layer[1] = a.layer[0];
    a.layer[1].clip = g_run;
    a.layer[1].weight = a.layer[1].goal = 0.25f;
    const Vec3 tick = gltf_anim_step(&a, &g_rig, &g_fig, 0.01f);
    const float walk = 0.01f / GLTF_SAMPLE_WALK_TIME * GLTF_SAMPLE_WALK_TRAVEL, run = 0.01f / GLTF_SAMPLE_RUN_TIME * GLTF_SAMPLE_RUN_TRAVEL;
    CHECK(near(tick.z, walk + 0.25f * (run - walk), 1e-5f));
    /* No root: no motion. */
    GltfAnimRig none = g_rig;
    none.root = -1;
    walk_state(&a);
    sum = gltf_anim_step(&a, &none, &g_fig, 0.1f);
    CHECK(sum.x == 0.0f && sum.z == 0.0f);
}

/* The left ankle's place in the world as the figure walks by its root motion, its first stance:
 * how far it slides (out: the worst move along z) and how high it stands (lowest, highest), with the
 * walk mixed towards the run by 'mix', rising by 'ramp' a second. */
static void planted(float mix, float ramp, float *worst, float *lowest, float *highest)
{
    static GltfAnim a;
    walk_state(&a);
    a.layer[0].clip_b = g_run;
    const int ankle = joint("foot_l"), root = joint("root");
    Vec3 body = vec3(0, 0, 0);
    float first_z = 0.0f;
    bool first = true;
    *worst = 0.0f;
    *lowest = 1.0f;
    *highest = 0.0f;
    for (int i = 0; i < 60 && a.layer[0].phase < 0.5f; i++) {
        a.layer[0].mix = SDL_min(mix + ramp * (float)i / 60.0f, 1.0f);
        const float phase = a.layer[0].phase;
        gltf_anim_pose(&a, &g_rig, &g_fig, &g_work, &g_out);
        CHECK(g_out.translation[root][0] == 0.0f && g_out.translation[root][2] == 0.0f);   /* held where the clip starts */
        CHECK(gltf_pose_world(&g_fig, &g_out, g_world, GLTF_MODEL_MAX_JOINTS) == g_fig.joint_count);
        const Vec3 foot = vec3_add(body, gltf_matrix_origin(&g_world[ankle]));
        if (phase > 0.02f && phase < 0.48f) {   /* the left foot down */
            if (first) first_z = foot.z;
            first = false;
            *worst = SDL_max(*worst, SDL_fabsf(foot.z - first_z));
            *lowest = SDL_min(*lowest, foot.y);
            *highest = SDL_max(*highest, foot.y);
        }
        body = vec3_add(body, gltf_anim_step(&a, &g_rig, &g_fig, 1.0f / 60.0f));
    }
}

/* A planted foot stays put: the walk alone to 0.6 mm, the run to 2 mm (its longer strides between the
 * same 17 keys); mixed half and half 4 mm, while the mix rises at 0.6 a second 7 mm (the legs' angles
 * are blended, not their reach: a stance foot lock by IK would take the rest out). */
static void test_planted(void)
{
    float worst, lowest, highest;
    planted(0.0f, 0.0f, &worst, &lowest, &highest);
    CHECK(worst < 0.002f && lowest > 0.045f && highest < 0.051f);   /* the ankle at its 5 cm, the sole on the ground */
    printf("planted foot, walk: slides %.4f m, ankle %.4f..%.4f m\n", (double)worst, (double)lowest, (double)highest);
    planted(1.0f, 0.0f, &worst, &lowest, &highest);   /* the run's longer strides between the same keys: 2 mm */
    CHECK(worst < 0.003f && lowest > 0.045f && highest < 0.051f);
    printf("planted foot, run: slides %.4f m, ankle %.4f..%.4f m\n", (double)worst, (double)lowest, (double)highest);
    planted(0.5f, 0.0f, &worst, &lowest, &highest);
    CHECK(worst < 0.006f && lowest > 0.04f && highest < 0.06f);
    printf("planted foot, mixed half: slides %.4f m, ankle %.4f..%.4f m\n", (double)worst, (double)lowest, (double)highest);
    planted(0.0f, 0.6f, &worst, &lowest, &highest);   /* the lab's rate of change */
    CHECK(worst < 0.01f && lowest > 0.04f && highest < 0.06f);
    printf("planted foot, mix rising 0.6 a second: slides %.4f m, ankle %.4f..%.4f m\n", (double)worst, (double)lowest, (double)highest);
}

/* ---- Fades, the state between ticks, limbs, replay ----------------------------------------------- */

static void test_fades_and_lerp(void)
{
    static GltfAnim a, b, mid;
    walk_state(&a);
    gltf_anim_play(&a, 1, g_aim, false, 0.5f);   /* off before: fades in from nothing over half a second */
    CHECK(a.layer[1].weight == 0.0f && a.layer[1].goal == 1.0f);
    for (int i = 0; i < 15; i++) (void)gltf_anim_step(&a, &g_rig, &g_fig, 1.0f / 60.0f);
    CHECK(near(a.layer[1].weight, 0.5f, 1e-4f));
    for (int i = 0; i < 30; i++) (void)gltf_anim_step(&a, &g_rig, &g_fig, 1.0f / 60.0f);
    CHECK(a.layer[1].weight == 1.0f);
    /* Round a loop's end the short way: 0.95 to 0.05 is 0.0 half way, not 0.5. */
    a.layer[0].phase = 0.95f;
    b = a;
    b.layer[0].phase = 0.05f;
    b.chain[0].target = vec3(2, 0, 0);
    gltf_anim_lerp(&a, &b, 0.5f, &mid);
    CHECK(near(mid.layer[0].phase, 0.0f, 1e-5f) || near(mid.layer[0].phase, 1.0f, 1e-5f));
    CHECK(near(mid.chain[0].target.x, 0.5f * (a.chain[0].target.x + 2.0f), 1e-6f));
    gltf_anim_lerp(&b, &a, 0.25f, &mid);   /* and backwards */
    CHECK(near(mid.layer[0].phase, 0.025f, 1e-5f));
    gltf_anim_lerp(&a, &b, 0.5f, &a);      /* 'out' may be an input */
    CHECK(near(a.layer[0].phase, 0.0f, 1e-5f) || near(a.layer[0].phase, 1.0f, 1e-5f));
}

static void test_limbs(void)
{
    static GltfAnim a;
    walk_state(&a);
    a.layer[0].phase = 0.25f;   /* the left foot down, under the hip */
    gltf_anim_pose(&a, &g_rig, &g_fig, &g_work, &g_out);
    CHECK(gltf_pose_world(&g_fig, &g_out, g_world, GLTF_MODEL_MAX_JOINTS) > 0);
    const Vec3 was = gltf_matrix_origin(&g_world[joint("foot_l")]);
    a.chain[0] = (GltfAnimGoal){ .target = vec3_add(was, vec3(0, 0.2f, 0)), .pole = vec3(0, 0, 1), .weight = 1.0f, .goal = 1.0f };
    gltf_anim_pose(&a, &g_rig, &g_fig, &g_work, &g_out);
    CHECK(gltf_pose_world(&g_fig, &g_out, g_world, GLTF_MODEL_MAX_JOINTS) > 0);
    const Vec3 now = gltf_matrix_origin(&g_world[joint("foot_l")]), knee = gltf_matrix_origin(&g_world[joint("shin_l")]);
    CHECK(vec3_length(vec3_sub(now, a.chain[0].target)) < 1e-3f);
    CHECK(knee.z > gltf_matrix_origin(&g_world[joint("thigh_l")]).z + 0.05f);   /* bent forward, to its pole */
    /* The foot kept level: its world turn as the clip had it (the clip keeps the sole flat: no turn). */
    float q[4];
    gltf_quat_of_matrix(&g_world[joint("foot_l")], q);
    CHECK(SDL_fabsf(q[3]) > 1.0f - 1e-4f);
}

static void test_replay(void)
{
    static GltfAnim a, b;
    static GltfPose p, q;
    for (int run = 0; run < 2; run++) {
        GltfAnim *s = run == 0 ? &a : &b;
        walk_state(s);
        s->layer[0].clip_b = g_run;
        s->layer[1] = s->layer[0];
        s->layer[1].clip = g_aim;
        s->layer[1].clip_b = -1;
        s->layer[1].mask = 0;
        s->layer[1].goal = 1.0f;
        s->layer[1].fade = 0.3f;
        s->aim[0] = (GltfAnimGoal){ .target = vec3(2, 1.5f, 3), .goal = 1.0f, .fade = 0.4f };
        for (int i = 0; i < 200; i++) {
            s->layer[0].mix = 0.5f + 0.5f * SDL_sinf((float)i * 0.05f);
            (void)gltf_anim_step(s, &g_rig, &g_fig, 1.0f / 60.0f);
        }
        gltf_anim_pose(s, &g_rig, &g_fig, &g_work, run == 0 ? &p : &q);
    }
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0 && SDL_memcmp(&p, &q, sizeof p) == 0);
}

static void test_rig(void)
{
    GltfAnimRig r;
    gltf_anim_rig_init(&r, &g_fig);
    CHECK(r.root == -1 && r.joint_count == g_fig.joint_count);
    CHECK(gltf_anim_rig_mask(&r, &g_fig, "no such joint", 1.0f) == -1);
    CHECK(gltf_anim_rig_chain(&r, &g_fig, "foot_l", "shin_l", "thigh_l", true) == -1);   /* upside down */
    CHECK(gltf_anim_rig_chain(&r, &g_fig, "thigh_l", "shin_r", "foot_r", true) == -1);   /* not one limb */
    CHECK(gltf_anim_rig_chain(&r, &g_fig, "thigh_l", "shin_l", "foot_l", true) == 0);
    CHECK(!gltf_anim_rig_root(&r, &g_fig, "nowhere") && r.root == -1);
    const int m = gltf_anim_rig_mask(&r, &g_fig, "arm_l", 1.0f);
    CHECK(m == 0 && gltf_anim_rig_mask_add(&r, &g_fig, m, "arm_r", 0.5f) && r.mask[m][joint("hand_r")] == 0.5f);
    CHECK(!gltf_anim_rig_mask_add(&r, &g_fig, 3, "arm_r", 0.5f));
}

int main(void)
{
    CHECK(gltf_sample_figure("test_gltf_anim_figure.glb"));
    CHECK(gltf_model_load(&g_fig, "test_gltf_anim_figure.glb"));
    if (g_fig.joint_count != GLTF_SAMPLE_FIGURE_JOINTS || g_fig.clip_count != 3) {
        printf("FAIL: the figure was not read\n");
        return 1;
    }
    g_walk = gltf_model_clip(&g_fig, "walk");
    g_run = gltf_model_clip(&g_fig, "run");
    g_aim = gltf_model_clip(&g_fig, "aim");
    CHECK(g_walk >= 0 && g_run >= 0 && g_aim >= 0);
    gltf_anim_rig_init(&g_rig, &g_fig);
    CHECK(gltf_anim_rig_root(&g_rig, &g_fig, "root"));
    CHECK(gltf_anim_rig_mask(&g_rig, &g_fig, "arm_l", 1.0f) == 0);
    CHECK(gltf_anim_rig_chain(&g_rig, &g_fig, "thigh_l", "shin_l", "foot_l", true) == 0);
    CHECK(gltf_anim_rig_aim(&g_rig, &g_fig, "spine", vec3(0, 0, 1), 1.2f) == 0);
    test_rig();
    test_masks_and_layers();
    test_root_motion();
    test_planted();
    test_fades_and_lerp();
    test_limbs();
    test_replay();
    gltf_model_free(&g_fig);
    if (g_failed == 0) printf("gltf_anim: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
