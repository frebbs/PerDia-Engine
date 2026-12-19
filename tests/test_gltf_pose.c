/* =============================================================================
 * tests/test_gltf_pose.c: poses from a glTF model's clips (systems/gltf_pose.h)
 * and textured models that bend (render3d/depth3d_model_skin.h), headless
 *
 * The bar of systems/gltf_samples.h is written and read back, then posed at
 * known times: at rest its tip joint stands a metre up and every skinning
 * matrix is the identity; "bend" turns the tip about z by 0, 45 and 90
 * degrees at 0, half and the whole clip, and carries the bar's top corner
 * round with it; a looped time wraps, a clamped one stops at the ends; a
 * crossfade of "bend" (90 degrees) and "straight" (none) is half way at
 * half; "hop"'s step holds each key and its cubic spline is the Hermite
 * curve between them; two rotations more than half a turn apart are blended
 * the short way round; the same pose twice is the same bytes. Then the
 * lit pass's side: weights made into 255ths, a vertex skinned on the CPU as
 * the shader skins it, a posed copy's sphere round its bent vertices, and
 * the bar drawn posed into a collecting pass.
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d_gltf.h"
#include "render3d/depth3d_model_skin.h"
#include "systems/gltf_pose.h"
#include "systems/gltf_samples.h"

static int g_failed;
#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

static GltfModel g_bar;
static GltfPose g_pose, g_other;
static GltfMatrix g_world[GLTF_MODEL_MAX_JOINTS];
static GltfSkinMatrix g_skin[GLTF_MODEL_MAX_JOINTS];

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static bool near3(Vec3 a, float x, float y, float z)
{
    return near(a.x, x) && near(a.y, y) && near(a.z, z);
}

/* The tip's world y axis (made unit) in pose 'p': where its bend has turned it. */
static Vec3 tip_axis(const GltfPose *p)
{
    CHECK(gltf_pose_world(&g_bar, p, g_world, GLTF_MODEL_MAX_JOINTS) == 2);
    return vec3_normalise(gltf_matrix_dir(&g_world[1], vec3(0.0f, 1.0f, 0.0f)), vec3(0.0f, 0.0f, 0.0f));
}

static void test_rest(void)
{
    gltf_pose_rest(&g_pose, &g_bar);
    CHECK(g_pose.count == 2);
    CHECK(gltf_pose_world(&g_bar, &g_pose, g_world, GLTF_MODEL_MAX_JOINTS) == 2);
    CHECK(near3(gltf_matrix_point(&g_world[1], vec3(0.0f, 0.0f, 0.0f)), 0.0f, 1.0f, 0.0f));   /* the tip's joint */
    CHECK(gltf_pose_skin(&g_bar, g_world, g_skin, GLTF_MODEL_MAX_JOINTS) == 2);
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 12; k++) CHECK(near(g_skin[j].m[k], (k % 5 == 0) ? 1.0f : 0.0f));   /* the identity's top rows */
    }
    CHECK(gltf_pose_world(&g_bar, &g_pose, g_world, 1) == 0);   /* no room */
    CHECK(gltf_pose_skin(&g_bar, g_world, g_skin, 1) == 0);
}

static void test_bend(void)
{
    const int bend = gltf_model_clip(&g_bar, "bend");
    const float h = SDL_sqrtf(0.5f);
    gltf_pose_clip(&g_pose, &g_bar, bend, 0.0f, false);
    CHECK(near3(tip_axis(&g_pose), 0.0f, 1.0f, 0.0f));
    gltf_pose_clip(&g_pose, &g_bar, bend, 0.5f * GLTF_SAMPLE_CLIP, false);
    CHECK(near3(tip_axis(&g_pose), -h, h, 0.0f));   /* 45 degrees */
    gltf_pose_clip(&g_pose, &g_bar, bend, GLTF_SAMPLE_CLIP, false);
    CHECK(near3(tip_axis(&g_pose), -1.0f, 0.0f, 0.0f));   /* 90 degrees */
    /* The top end of the bar, a metre above the tip's joint, now a metre to its -x side. */
    CHECK(near3(gltf_matrix_point(&g_world[1], vec3(0.0f, 1.0f, 0.0f)), -1.0f, 1.0f, 0.0f));
    /* The bar's top corner (0.1, 2, 0.1), skinned by the tip alone, carried round the joint (0, 1, 0). */
    CHECK(gltf_pose_skin(&g_bar, g_world, g_skin, GLTF_MODEL_MAX_JOINTS) == 2);
    const Vec3 corner = skin3_matrix_point((const Skin3Matrix *)(const void *)&g_skin[1], vec3(0.1f, 2.0f, 0.1f));
    CHECK(near3(corner, -1.0f, 1.1f, 0.1f));
    /* Looped, 1.25 clips is a quarter of one: 22.5 degrees. Clamped, past the end stays at 90, before 0 at 0. */
    const float q = 22.5f * SDL_PI_F / 180.0f;
    gltf_pose_clip(&g_pose, &g_bar, bend, 1.25f * GLTF_SAMPLE_CLIP, true);
    CHECK(near3(tip_axis(&g_pose), -SDL_sinf(q), SDL_cosf(q), 0.0f));
    gltf_pose_clip(&g_pose, &g_bar, bend, -0.75f * GLTF_SAMPLE_CLIP, true);   /* wraps from the end: a quarter too */
    CHECK(near3(tip_axis(&g_pose), -SDL_sinf(q), SDL_cosf(q), 0.0f));
    gltf_pose_clip(&g_pose, &g_bar, bend, 5.0f, false);
    CHECK(near3(tip_axis(&g_pose), -1.0f, 0.0f, 0.0f));
    gltf_pose_clip(&g_pose, &g_bar, bend, -1.0f, false);
    CHECK(near3(tip_axis(&g_pose), 0.0f, 1.0f, 0.0f));
    gltf_pose_clip(&g_pose, &g_bar, 99, 0.5f, false);   /* no such clip: the rest pose */
    CHECK(near3(tip_axis(&g_pose), 0.0f, 1.0f, 0.0f));
}

static void test_crossfade(void)
{
    const int bend = gltf_model_clip(&g_bar, "bend"), straight = gltf_model_clip(&g_bar, "straight");
    const float h = SDL_sqrtf(0.5f);
    /* Held at the end of "bend" (just before the loop wraps) into "straight". */
    const float end = GLTF_SAMPLE_CLIP * 0.99999f;
    gltf_pose_crossfade(&g_pose, &g_bar, bend, end, straight, 0.3f, 0.0f);
    CHECK(near3(tip_axis(&g_pose), -1.0f, 0.0f, 0.0f));
    gltf_pose_crossfade(&g_pose, &g_bar, bend, end, straight, 0.3f, 0.5f);
    CHECK(near3(tip_axis(&g_pose), -h, h, 0.0f));
    gltf_pose_crossfade(&g_pose, &g_bar, bend, end, straight, 0.3f, 1.0f);
    CHECK(near3(tip_axis(&g_pose), 0.0f, 1.0f, 0.0f));
    /* The same pose twice: the same bytes (a pure function). */
    gltf_pose_crossfade(&g_pose, &g_bar, bend, 0.37f, straight, 0.81f, 0.42f);
    gltf_pose_crossfade(&g_other, &g_bar, bend, 0.37f, straight, 0.81f, 0.42f);
    CHECK(SDL_memcmp(&g_pose, &g_other, sizeof g_pose) == 0);
}

static void test_step_and_cubic(void)
{
    const int hop = gltf_model_clip(&g_bar, "hop");
    gltf_pose_clip(&g_pose, &g_bar, hop, 0.25f, false);
    CHECK(near(g_pose.translation[0][1], 0.0f));        /* the step's first key, held */
    CHECK(near(g_pose.scale[0][1], 1.15625f));          /* Hermite at a quarter: 0.84375 x 1 + 0.15625 x 2 */
    gltf_pose_clip(&g_pose, &g_bar, hop, 0.75f, false);
    CHECK(near(g_pose.translation[0][1], 0.5f));        /* the second key, from half time */
    gltf_pose_clip(&g_pose, &g_bar, hop, 0.5f, false);
    CHECK(near(g_pose.scale[0][0], 1.5f) && near(g_pose.scale[0][2], 1.5f));
    /* The root half a metre up and half as big again: the tip's joint at 0.5 + 1.5 m. */
    CHECK(gltf_pose_world(&g_bar, &g_pose, g_world, GLTF_MODEL_MAX_JOINTS) == 2);
    CHECK(near3(gltf_matrix_point(&g_world[1], vec3(0.0f, 0.0f, 0.0f)), 0.0f, 2.0f, 0.0f));
}

static void test_short_way(void)
{
    /* 0 and 20 degrees about z, the second stored as its negative (the same turn): half way is 10, not 190. */
    const float a = 20.0f * SDL_PI_F / 180.0f;
    const float times[2] = { 0.0f, 1.0f };
    const float values[8] = { 0, 0, 0, 1, 0, 0, -SDL_sinf(a * 0.5f), -SDL_cosf(a * 0.5f) };
    GltfModelChannel c = { 0, GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 2, (float *)times, (float *)values, 4 };
    float q[4];
    gltf_pose_sample(&c, 0.5f, q);
    CHECK(near(SDL_fabsf(q[3]), SDL_cosf(a * 0.25f)) && near(SDL_fabsf(q[2]), SDL_sinf(a * 0.25f)));
    gltf_pose_blend(&g_pose, &g_pose, 0.5f, &g_other);   /* a pose with itself: itself */
    CHECK(near(g_other.rotation[1][3], g_pose.rotation[1][3]) && g_other.count == g_pose.count);
}

/* ---- The lit pass's side ------------------------------------------------------------ */

static void test_weights_and_skinning(void)
{
    const int joints[4] = { 3, 5, 0, 0 };
    const float halves[4] = { 0.5f, 0.5f, 0.0f, 0.0f }, none[4] = { 0, 0, 0, 0 };
    const Depth3ModelSkinVertex w = depth3_model_skin_weights(joints, halves);
    CHECK(w.weight[0] + w.weight[1] + w.weight[2] + w.weight[3] == 255 && w.joint[0] == 3 && w.joint[1] == 5);
    const Depth3ModelSkinVertex all = depth3_model_skin_weights(joints, none);
    CHECK(all.weight[0] == 255 && all.joint[0] == 3 && all.joint[2] == 0);
    /* A vertex on joint 1 alone, turned 90 degrees about z round (0, 1, 0): as the shader skins it. */
    Skin3Matrix m[2] = { { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 } }, { { 0, -1, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0 } } };
    const int on_tip[4] = { 1, 0, 0, 0 };
    const float one[4] = { 1, 0, 0, 0 };
    const Depth3ModelSkinVertex tip = depth3_model_skin_weights(on_tip, one);
    Depth3ModelVertex v;
    SDL_memset(&v, 0, sizeof v);
    v.x = 0.1f; v.y = 2.0f; v.nx = 1.0f; v.ty = 1.0f;
    const Depth3ModelVertex bent = depth3_model_vertex_skinned(&v, &tip, m);
    CHECK(near(bent.x, -1.0f) && near(bent.y, 1.1f) && near(bent.ny, 1.0f) && near(bent.tx, -1.0f));
    const Depth3ModelVertex as_made = depth3_model_vertex_skinned(&v, &tip, NULL);
    CHECK(near(as_made.x, 0.1f) && near(as_made.y, 2.0f));
}

static void test_draw_posed(void)
{
    static Depth3Vertex out[256];
    Depth3 d;
    depth3_begin_collect(&d, out, 256);
    Depth3Gltf g;
    CHECK(depth3_gltf_init(&g, &d, &g_bar));
    CHECK(g.part_count == 1 && g.joint_count == 2 && g.skins[0].vertices != NULL && g.skins[0].joints == 2);
    CHECK(depth3_begin(&d, NULL));
    gltf_pose_clip(&g_pose, &g_bar, gltf_model_clip(&g_bar, "bend"), GLTF_SAMPLE_CLIP, false);
    const Uint32 posed = depth3_gltf_put_pose(&d, &g_bar, &g_pose);
    CHECK(posed != 0);
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 5.0f), 0.0f, 1.0f);
    depth3_gltf_draw_posed(&d, &g, &at, posed, NULL);
    CHECK(d.count == GLTF_SAMPLE_BAR_INDICES && d.dropped == 0 && d.instances_dropped == 0);
    /* Every vertex of the bent bar left of x = 0.11 and below y = 2.01; some reached past x = -0.9 (the top, laid over). */
    float least_x = 1.0f;
    for (Uint32 i = 0; i < d.count; i++) {
        CHECK(out[i].x < 0.11f && out[i].y < 2.01f && near(SDL_fabsf(out[i].z - 5.0f), 0.1f));
        least_x = SDL_min(least_x, out[i].x);
    }
    CHECK(near(least_x, -1.0f));
    /* The copy's sphere holds every bent vertex. */
    Vec3 centre;
    GltfMatrix world[2];
    GltfSkinMatrix skin[2];
    CHECK(gltf_pose_world(&g_bar, &g_pose, world, 2) == 2 && gltf_pose_skin(&g_bar, world, skin, 2) == 2);
    const float r = depth3_model_skin_bounds(&g.parts[0], &g.skins[0], (const Skin3Matrix *)(const void *)skin, 2, &at, &centre);
    for (Uint32 i = 0; i < d.count; i++) CHECK(vec3_length(vec3_sub(vec3(out[i].x, out[i].y, out[i].z), centre)) <= r + 1e-4f);
    depth3_gltf_draw_posed(&d, &g, &at, 0, NULL);   /* no pose: as bound, straight up */
    CHECK(d.count == 2u * GLTF_SAMPLE_BAR_INDICES);
    for (Uint32 i = GLTF_SAMPLE_BAR_INDICES; i < d.count; i++) CHECK(SDL_fabsf(out[i].x) <= 0.1001f);
    depth3_gltf_draw_posed(&d, &g, &at, 12345, NULL);   /* not a handle of this frame: refused */
    CHECK(d.instances_dropped == 1);
    depth3_end(&d, NULL, NULL);
    depth3_gltf_release(&g);
    CHECK(g.skins == NULL && g.part_count == 0);
    depth3_shutdown(&d);
}

int main(void)
{
    CHECK(gltf_sample_bar("test_gltf_pose_bar.glb"));
    CHECK(gltf_model_load(&g_bar, "test_gltf_pose_bar.glb"));
    if (g_bar.joint_count != 2) {
        printf("FAIL: the bar was not read\n");
        return 1;
    }
    test_rest();
    test_bend();
    test_crossfade();
    test_step_and_cubic();
    test_short_way();
    test_weights_and_skinning();
    test_draw_posed();
    gltf_model_free(&g_bar);
    if (g_failed == 0) printf("gltf_pose: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
