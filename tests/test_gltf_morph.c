/* =============================================================================
 * tests/test_gltf_morph.c: morph targets, headless: the writer and the
 * reader (systems/gltf_write.h, systems/gltf_read.h), the weights through
 * clips, poses, layers and a figure's state (systems/gltf_pose.h,
 * systems/gltf_layers.h, systems/gltf_anim.h), and the CPU's morph and the
 * lit pass's bridge on a collecting pass (render3d/depth3d_model_morph.h,
 * render3d/depth3d_gltf.h)
 *
 * The face sample (systems/gltf_samples.h) is WRITTEN into the folder of
 * the test's program (the build's, never the repository's) and read back:
 * its targets' names, default weights and every delta where the sample put
 * it; its "talk" clip's weights channel. A file of the writer's own with two
 * targets, default weights, names and weights channels of every
 * interpolation is read back identical, bit for bit. A .gltf text from
 * memory whose node is stretched and whose target is SPARSE is read with its
 * deltas moved as its points are (a hand answer). A weights channel is
 * sampled at known times (linear, step, cubic); poses, override and
 * additive layers and a crossfade blend the weights as the header says, and
 * leave alone those a clip does not set; a figure's own morph weights fade
 * by the tick, add to the clips' and are drawn between ticks. A vertex
 * morphed at weights 0, 1 and mixed equals the sum by hand, its normal made
 * length 1; morphed then skinned equals the hand answer; the face drawn on a
 * collecting pass with its eyes shut puts every eye vertex on the eyes'
 * bottom edge, and the copy's reach is the swelling's.
 * How a morph LOOKS on the GPU is the MORPH lab's to show (labs/game/lab_morph.c).
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d_gltf.h"
#include "render3d/depth3d_model_morph.h"
#include "systems/gltf_anim.h"
#include "systems/gltf_layers.h"
#include "systems/gltf_read.h"
#include "systems/gltf_samples.h"
#include "systems/gltf_write.h"

static int g_failed;
#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                        \
        }                                                                      \
    } while (0)

static GltfModel g_face;   /* read once: about 3 KB of fields, the arrays on the heap */

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-5f;
}

/* 'name' in the folder of the test's program (the build's): never the repository's root. */
static const char *beside(const char *name)
{
    static char path[1024];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%s%s", base != NULL ? base : "", name);
    return path;
}

/* Delta k of vertex v of target t of part 'p'. */
static float delta(const GltfModelPart *p, int t, Uint32 v, int k)
{
    return p->targets[((size_t)t * p->vertex_count + v) * GLTF_MODEL_TARGET_FLOATS + (size_t)k];
}

/* ---- The face, written and read ------------------------------------------------------- */

static void test_face_read(void)
{
    const GltfModel *m = &g_face;
    CHECK(m->part_count == GLTF_SAMPLE_FACE_PARTS && m->joint_count == 2 && m->target_count == GLTF_SAMPLE_FACE_TARGETS);
    CHECK(m->skipped_channels == 0 && m->skipped_targets == 0 && m->clip_count == 2);
    CHECK(gltf_model_target(m, "blink") == 0 && gltf_model_target(m, "open") == 1 && gltf_model_target(m, "swell") == 2);
    CHECK(gltf_model_target(m, "frown") == -1 && gltf_model_target(m, "") == -1 && gltf_model_target(m, NULL) == -1);
    for (int t = 0; t < 3; t++) CHECK(m->target_weights[t] == 0.0f);
    if (m->part_count != GLTF_SAMPLE_FACE_PARTS) return;
    for (int p = 0; p < m->part_count; p++) CHECK(m->parts[p].targets != NULL && m->parts[p].skinned);
    /* The head moves under no target; the eyes' top corners (2, 3 of each) under blink alone. */
    float head = 0.0f;
    for (Uint32 v = 0; v < m->parts[0].vertex_count; v++) {
        for (int t = 0; t < 3; t++) for (int k = 0; k < 6; k++) head += SDL_fabsf(delta(&m->parts[0], t, v, k));
    }
    CHECK(head == 0.0f);
    const GltfModelPart *eyes = &m->parts[1], *mouth = &m->parts[2], *wound = &m->parts[3];
    for (Uint32 v = 0; v < 8; v++) {
        const bool top = (v % 4) >= 2;
        CHECK(near(delta(eyes, 0, v, 1), top ? -GLTF_SAMPLE_FACE_BLINK : 0.0f) && delta(eyes, 1, v, 1) == 0.0f);
        CHECK(near(eyes->vertices[v].position[1], top ? GLTF_SAMPLE_FACE_EYE_LOW + GLTF_SAMPLE_FACE_BLINK : GLTF_SAMPLE_FACE_EYE_LOW));
    }
    CHECK(near(delta(mouth, 1, 0, 1), -GLTF_SAMPLE_FACE_OPEN) && near(delta(mouth, 1, 1, 1), -GLTF_SAMPLE_FACE_OPEN));
    CHECK(delta(mouth, 1, 2, 1) == 0.0f && delta(mouth, 0, 0, 1) == 0.0f);
    CHECK(near(delta(wound, 2, 4, 2), GLTF_SAMPLE_FACE_SWELL) && near(delta(wound, 2, 1, 2), 0.5f * GLTF_SAMPLE_FACE_SWELL));
    CHECK(delta(wound, 2, 0, 2) == 0.0f && near(delta(wound, 2, 3, 3), -0.6f) && near(delta(wound, 2, 5, 3), 0.6f));
    /* The talk clip: one weights channel of three numbers a key. */
    const int talk = gltf_model_clip(m, "talk");
    CHECK(talk >= 0);
    if (talk < 0) return;
    const GltfModelChannel *c = &m->channels[m->clips[talk].first_channel];
    CHECK(m->clips[talk].channel_count == 1 && c->target == GLTF_TARGET_WEIGHTS && c->joint == -1 && c->width == 3);
    CHECK(c->keys == 3 && near(c->values[4], 1.0f) && near(m->clips[talk].duration, GLTF_SAMPLE_CLIP));
}

/* ---- A file of the writer's own, read back bit for bit ---------------------------------- */

static const float RT_TIMES[2] = { 0.0f, 2.0f };
static const float RT_LINEAR[4] = { 0.25f, -0.5f, 1.5f, 0.125f };                 /* two keys of two weights */
static const float RT_CUBIC[12] = { 0.1f, 0.2f, 0.0f, 1.0f, 0.3f, 0.4f,         /* key 0: in-tangents, values, out-tangents */
                                    0.5f, 0.6f, 1.0f, 0.0f, 0.7f, 0.8f };      /* key 1 */
static float g_rt_delta[2][4 * GLTF_TARGET_FLOATS];

static void test_round_trip(void)
{
    static GltfDesc d;
    static GltfWriter w;
    SDL_memset(&d, 0, sizeof d);
    d.generator = "test_gltf_morph";
    d.primitives = 1;
    d.vertices[0] = 4;
    d.indices[0] = 6;
    d.targets = 2;
    SDL_strlcpy(d.target_name[0], "smile", sizeof d.target_name[0]);
    SDL_strlcpy(d.target_name[1], "frown \"x\"", sizeof d.target_name[1]);   /* a '"' becomes '?' */
    d.target_weight[0] = 0.25f;
    d.target_weight[1] = -0.5f;
    for (int t = 0; t < 2; t++) {
        for (int i = 0; i < 4 * GLTF_TARGET_FLOATS; i++) g_rt_delta[t][i] = 0.001f * (float)(i * 7 + t * 3) - 0.01f;
        d.target_delta[0][t] = g_rt_delta[t];
    }
    d.clips = 2;
    SDL_strlcpy(d.clip_name[0], "a", sizeof d.clip_name[0]);
    SDL_strlcpy(d.clip_name[1], "b", sizeof d.clip_name[1]);
    d.channel[0] = (GltfChannel){ 0, 0, GLTF_TARGET_WEIGHTS, GLTF_INTERP_LINEAR, 2, RT_TIMES, RT_LINEAR };
    d.channel[1] = (GltfChannel){ 1, 0, GLTF_TARGET_WEIGHTS, GLTF_INTERP_CUBIC, 2, RT_TIMES, RT_CUBIC };
    d.channels = 2;
    const GltfVertex v[4] = { { .position = { 0, 0, 0 }, .normal = { 0, 0, 1 } }, { .position = { 1, 0, 0 }, .normal = { 0, 0, 1 } },
                              { .position = { 1, 1, 0 }, .normal = { 0, 0, 1 } }, { .position = { 0, 1, 0 }, .normal = { 0, 0, 1 } } };
    const Uint32 ix[6] = { 0, 1, 2, 0, 2, 3 };
    const char *path = beside("test_gltf_morph_round.glb");
    CHECK(gltf_begin(&w, path, &d) && gltf_vertices(&w, v, 4) && gltf_indices(&w, ix, 6) && gltf_end(&w));
    GltfModel m;
    CHECK(gltf_model_load(&m, path));
    CHECK(m.part_count == 1 && m.target_count == 2 && m.clip_count == 2 && m.channel_count == 2 && m.skipped_channels == 0);
    CHECK(SDL_strcmp(m.target_names[0], "smile") == 0 && SDL_strcmp(m.target_names[1], "frown ?x?") == 0);
    CHECK(m.target_weights[0] == 0.25f && m.target_weights[1] == -0.5f);
    if (m.part_count == 1 && m.parts[0].targets != NULL) {
        CHECK(SDL_memcmp(m.parts[0].targets, g_rt_delta[0], sizeof g_rt_delta[0]) == 0);   /* identical bits */
        CHECK(SDL_memcmp(m.parts[0].targets + 4 * GLTF_TARGET_FLOATS, g_rt_delta[1], sizeof g_rt_delta[1]) == 0);
    }
    if (m.channel_count == 2) {
        CHECK(m.channels[0].width == 2 && m.channels[0].interpolation == GLTF_INTERP_LINEAR && m.channels[0].keys == 2);
        CHECK(SDL_memcmp(m.channels[0].values, RT_LINEAR, sizeof RT_LINEAR) == 0);
        CHECK(m.channels[1].interpolation == GLTF_INTERP_CUBIC && SDL_memcmp(m.channels[1].values, RT_CUBIC, sizeof RT_CUBIC) == 0);
    }
    gltf_model_free(&m);
    /* Refused: weights with no targets; a delta that is not a number. */
    d.targets = 0;
    CHECK(gltf_file_size(&d) == 0);
    d.targets = 2;
    g_rt_delta[1][5] = SDL_sqrtf(-1.0f);
    CHECK(gltf_file_size(&d) == 0);
}

/* ---- A stretched node and a sparse target, from a .gltf text ------------------------------- */

/* Base64 of 'n' bytes into 'out' (room for 4 (n + 2) / 3 + 1). */
static void base64(const Uint8 *in, size_t n, char *out)
{
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        const Uint32 b = (Uint32)in[i] << 16 | (i + 1 < n ? (Uint32)in[i + 1] << 8 : 0u) | (i + 2 < n ? in[i + 2] : 0u);
        out[o++] = A[(b >> 18) & 63u];
        out[o++] = A[(b >> 12) & 63u];
        out[o++] = i + 1 < n ? A[(b >> 6) & 63u] : '=';
        out[o++] = i + 2 < n ? A[b & 63u] : '=';
    }
    out[o] = '\0';
}

static void test_sparse_placed(void)
{
    /* points, normals, the target's normal deltas, its sparse indices and values, a clip's times and weights */
    float bin[35];
    const float points[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 }, normals[9] = { 0, 0, 1, 0, 0, 1, 0, 0, 1 };
    const float leans[9] = { 0.5f, 0, 0, 0.5f, 0, 0, 0.5f, 0, 0 }, value[3] = { 1, 0, 0 }, times[2] = { 0, 1 }, weights[2] = { 0, 1 };
    const Uint32 index = 2;
    SDL_memcpy(&bin[0], points, sizeof points);
    SDL_memcpy(&bin[9], normals, sizeof normals);
    SDL_memcpy(&bin[18], leans, sizeof leans);
    SDL_memcpy(&bin[27], &index, sizeof index);
    SDL_memcpy(&bin[28], value, sizeof value);
    SDL_memcpy(&bin[31], times, sizeof times);
    SDL_memcpy(&bin[33], weights, sizeof weights);
    static char b64[256], json[4096];
    base64((const Uint8 *)bin, sizeof bin, b64);
    SDL_snprintf(json, sizeof json,
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"mesh\":0,\"translation\":[0,5,0],\"scale\":[2,1,1],\"weights\":[0.5]}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1},\"targets\":[{\"POSITION\":2,\"NORMAL\":3}]}],"
        "\"weights\":[0.25],\"extras\":{\"targetNames\":[\"lean\"]}}],"
        "\"animations\":[{\"samplers\":[{\"input\":4,\"output\":5}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"weights\"}}]}],"
        "\"buffers\":[{\"byteLength\":140,\"uri\":\"data:application/octet-stream;base64,%s\"}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36},"
        "{\"buffer\":0,\"byteOffset\":72,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":108,\"byteLength\":4},"
        "{\"buffer\":0,\"byteOffset\":112,\"byteLength\":12},{\"buffer\":0,\"byteOffset\":124,\"byteLength\":8},"
        "{\"buffer\":0,\"byteOffset\":132,\"byteLength\":8}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
        "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
        "{\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,0,0],"
        "\"sparse\":{\"count\":1,\"indices\":{\"bufferView\":3,\"componentType\":5125},\"values\":{\"bufferView\":4}}},"
        "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
        "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1]},"
        "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"}]}", b64);
    GltfModel m;
    CHECK(gltf_model_read(&m, json, SDL_strlen(json)));
    CHECK(m.part_count == 1 && m.target_count == 1 && m.channel_count == 1 && m.skipped_channels == 0);
    CHECK(SDL_strcmp(m.target_names[0], "lean") == 0 && m.target_weights[0] == 0.5f);   /* the node's, not the mesh's */
    if (m.part_count == 1 && m.parts[0].targets != NULL) {
        const GltfModelPart *p = &m.parts[0];
        /* The sparse point delta (1, 0, 0) of vertex 2 stretched by the node's x scale; the others 0. */
        CHECK(near(delta(p, 0, 2, 0), 2.0f) && delta(p, 0, 0, 0) == 0.0f && delta(p, 0, 1, 0) == 0.0f);
        /* The normal delta (0.5, 0, 0) by the cofactor diag(1, 2, 2), over |C n0| = 2: (0.25, 0, 0) ... */
        CHECK(near(delta(p, 0, 0, 3), 0.25f) && near(delta(p, 0, 0, 5), 0.0f));
        /* ... so the morphed normal points as the placed one of n0 + dn: C (0.5, 0, 1) = (0.5, 0, 2). */
        const float nx = p->vertices[0].normal[0] + delta(p, 0, 0, 3), nz = p->vertices[0].normal[2] + delta(p, 0, 0, 5);
        CHECK(near(nx / nz, 0.25f));
    }
    if (m.channel_count == 1) CHECK(m.channels[0].target == GLTF_TARGET_WEIGHTS && m.channels[0].width == 1);
    gltf_model_free(&m);
}

/* ---- Weights in channels, poses, layers and a figure's state ---------------------------------- */

static void test_sampling(void)
{
    static GltfPose pose;
    const int talk = gltf_model_clip(&g_face, "talk");
    gltf_pose_clip(&pose, &g_face, talk, 0.25f * GLTF_SAMPLE_CLIP, false);
    CHECK(pose.weight_count == 3 && pose.weights_set == 7u && near(pose.weights[1], 0.5f) && pose.weights[0] == 0.0f);
    gltf_pose_clip(&pose, &g_face, talk, 0.5f * GLTF_SAMPLE_CLIP, false);
    CHECK(near(pose.weights[1], 1.0f));
    gltf_pose_clip(&pose, &g_face, talk, 1.75f * GLTF_SAMPLE_CLIP, true);   /* looped: a quarter from the end */
    CHECK(near(pose.weights[1], 0.5f));
    gltf_pose_rest(&pose, &g_face);
    CHECK(pose.weights_set == 0 && pose.weights[1] == 0.0f);
    /* Step and cubic, by hand: two weights, keys at 0 and 2 s. */
    float out[2];
    GltfModelChannel step = { -1, GLTF_TARGET_WEIGHTS, GLTF_INTERP_STEP, 2, (float *)RT_TIMES, (float *)RT_LINEAR, 2 };
    gltf_pose_sample(&step, 1.9f, out);
    CHECK(out[0] == 0.25f && out[1] == -0.5f);
    gltf_pose_sample(&step, 2.0f, out);
    CHECK(out[0] == 1.5f && out[1] == 0.125f);
    GltfModelChannel cubic = { -1, GLTF_TARGET_WEIGHTS, GLTF_INTERP_CUBIC, 2, (float *)RT_TIMES, (float *)RT_CUBIC, 2 };
    gltf_pose_sample(&cubic, 1.0f, out);
    /* u = 1/2, dt = 2: 0.5 p0 + 0.125 dt b0 + 0.5 p1 - 0.125 dt a1, with p0 (0, 1), b0 (0.3, 0.4), p1 (1, 0), a1 (0.5, 0.6). */
    CHECK(near(out[0], 0.5f * 0.0f + 0.25f * 0.3f + 0.5f * 1.0f - 0.25f * 0.5f));
    CHECK(near(out[1], 0.5f * 1.0f + 0.25f * 0.4f + 0.5f * 0.0f - 0.25f * 0.6f));
}

static void test_layers(void)
{
    static GltfPose base, talk_pose, nod_pose, ref, mixed;
    const int talk = gltf_model_clip(&g_face, "talk"), nod = gltf_model_clip(&g_face, "nod");
    gltf_pose_clip(&talk_pose, &g_face, talk, 0.25f * GLTF_SAMPLE_CLIP, false);   /* open 0.5 */
    gltf_pose_clip(&nod_pose, &g_face, nod, 0.25f * GLTF_SAMPLE_CLIP, false);     /* no weight set */
    CHECK(nod_pose.weights_set == 0);
    base = nod_pose;
    base.weights[1] = 0.2f;
    gltf_pose_layer(&base, &talk_pose, NULL, 0.5f);   /* halfway from 0.2 to 0.5 */
    CHECK(near(base.weights[1], 0.35f) && base.weights_set == 7u);
    float zero_mask[GLTF_MODEL_MAX_JOINTS] = { 0 };
    base = nod_pose;
    gltf_pose_layer(&base, &talk_pose, zero_mask, 1.0f);   /* a mask weighs joints, not weights */
    CHECK(near(base.weights[1], 0.5f));
    base = talk_pose;
    gltf_pose_layer(&base, &nod_pose, NULL, 1.0f);   /* the nod sets no weight: the talk's stays */
    CHECK(near(base.weights[1], 0.5f));
    /* Additive: + w (layer - reference), reference the talk's first key (open 0). */
    gltf_pose_clip(&ref, &g_face, talk, 0.0f, false);
    base = nod_pose;
    base.weights[1] = 0.1f;
    gltf_pose_add(&base, &talk_pose, &ref, NULL, 0.5f);
    CHECK(near(base.weights[1], 0.1f + 0.5f * 0.5f));
    /* A crossfade: straight, set where either sets them. */
    gltf_pose_blend(&nod_pose, &talk_pose, 0.25f, &mixed);
    CHECK(near(mixed.weights[1], 0.125f) && mixed.weights_set == 7u);
}

static void test_anim(void)
{
    static GltfAnimRig rig;
    static GltfAnimWork work;
    static GltfAnim a, prev, between;
    static GltfPose pose;
    gltf_anim_rig_init(&rig, &g_face);
    const int swell = gltf_anim_rig_morph(&rig, &g_face, "swell");
    CHECK(swell == 0 && gltf_anim_rig_morph(&rig, &g_face, "frown") == -1);
    gltf_anim_init(&a);
    gltf_anim_play(&a, 0, gltf_model_clip(&g_face, "nod"), true, 0.0f);
    gltf_anim_play(&a, 1, gltf_model_clip(&g_face, "talk"), true, 0.0f);
    a.layer[0].weight = a.layer[1].weight = 1.0f;
    a.morph[swell] = (GltfAnimMorph){ .goal = 1.0f, .fade = 0.5f };
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < 15; i++) {   /* a quarter second: the swelling half way, the talk a quarter through */
        prev = a;
        (void)gltf_anim_step(&a, &rig, &g_face, dt);
    }
    CHECK(near(a.morph[swell].weight, 0.5f) && SDL_fabsf(a.layer[1].phase - 0.25f) < 1e-4f);
    gltf_anim_pose(&a, &rig, &g_face, &work, &pose);
    CHECK(SDL_fabsf(pose.weights[1] - 0.5f) < 1e-3f && near(pose.weights[2], 0.5f) && pose.weights[0] == 0.0f);
    /* The game's weight ADDS to the clips': a talk that also swelled would show both. */
    a.morph[swell].weight = 0.75f;
    gltf_anim_pose(&a, &rig, &g_face, &work, &pose);
    CHECK(near(pose.weights[2], 0.75f));
    a.morph[swell].weight = 0.5f;
    gltf_anim_lerp(&prev, &a, 0.5f, &between);   /* half a tick back */
    CHECK(near(between.morph[swell].weight, 0.5f - 0.5f * dt / 0.5f));
}

/* ---- The CPU's morph and the bridge ------------------------------------------------------------ */

static void test_vertex(void)
{
    static Depth3Vertex out[4];
    Depth3 d;
    depth3_begin_collect(&d, out, 4);
    Depth3ModelVertex v[3];
    SDL_memset(v, 0, sizeof v);
    for (int i = 0; i < 3; i++) { v[i].x = (float)i; v[i].nz = 1.0f; v[i].tx = 1.0f; v[i].tw = 1.0f; }
    const Uint32 ix[3] = { 0, 1, 2 };
    Depth3Model model;
    CHECK(depth3_model_init(&model, &d, v, 3, ix, 3));
    /* Two targets: A moves vertex 1 by (0, 1, 0) and leans its normal by (1, 0, 0); B moves it by (0, 0, 2). */
    float deltas[2 * 3 * 6] = { 0 };
    deltas[(0 * 3 + 1) * 6 + 1] = 1.0f;
    deltas[(0 * 3 + 1) * 6 + 3] = 1.0f;
    deltas[(1 * 3 + 1) * 6 + 2] = 2.0f;
    Depth3ModelMorph mo;
    CHECK(depth3_model_morph_init(&mo, &d, &model, deltas, 2) && mo.targets == 2 && near(mo.reach[0], 1.0f) && near(mo.reach[1], 2.0f));
    const float none[2] = { 0, 0 }, one[2] = { 1, 0 }, mix[2] = { 0.5f, -0.25f };
    Depth3ModelVertex r = depth3_model_vertex_morphed(&v[1], &mo, 1, none);
    CHECK(r.x == 1.0f && r.y == 0.0f && r.z == 0.0f && r.nz == 1.0f);
    r = depth3_model_vertex_morphed(&v[1], &mo, 1, one);
    CHECK(near(r.y, 1.0f) && near(r.nx, SDL_sqrtf(0.5f)) && near(r.nz, SDL_sqrtf(0.5f)));   /* (1, 0, 1) made length 1 */
    r = depth3_model_vertex_morphed(&v[1], &mo, 1, mix);
    CHECK(near(r.x, 1.0f) && near(r.y, 0.5f) && near(r.z, -0.5f));
    const float n = SDL_sqrtf(0.25f + 1.0f);
    CHECK(near(r.nx, 0.5f / n) && near(r.nz, 1.0f / n) && r.tx == 1.0f);   /* the tangent as it was */
    CHECK(near(depth3_model_morph_reach(&mo, mix), 0.5f * 1.0f + 0.25f * 2.0f));
    /* Morphed, then skinned: vertex 1 at 'one' is (1, 1, 0); a joint turned 90 degrees about z round (0, 1, 0)
     * takes it to (0, 1 + 1, 0) ... and the normal (0.71, 0, 0.71) to (0, 0.71, 0.71). */
    Skin3Matrix turn = { { 0, -1, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0 } };
    const int joints[4] = { 0, 0, 0, 0 };
    const float all[4] = { 1, 0, 0, 0 };
    const Depth3ModelSkinVertex w = depth3_model_skin_weights(joints, all);
    r = depth3_model_vertex_morphed(&v[1], &mo, 1, one);
    r = depth3_model_vertex_skinned(&r, &w, &turn);
    CHECK(near(r.x, 0.0f) && near(r.y, 2.0f) && near(r.ny, SDL_sqrtf(0.5f)) && near(r.nz, SDL_sqrtf(0.5f)));
    depth3_model_morph_release(&mo);
    CHECK(mo.deltas == NULL && mo.targets == 0);
    CHECK(!depth3_model_morph_init(&mo, &d, &model, deltas, 0) && mo.deltas == NULL);   /* refused: no targets */
    deltas[3] = SDL_sqrtf(-1.0f);
    CHECK(!depth3_model_morph_init(&mo, &d, &model, deltas, 2));                        /* refused: not a number */
    depth3_model_release(&model);
    depth3_shutdown(&d);
}

static void test_bridge(void)
{
    static Depth3Vertex out[512];
    static GltfPose pose;
    Depth3 d;
    depth3_begin_collect(&d, out, 512);
    Depth3Gltf g;
    CHECK(depth3_gltf_init(&g, &d, &g_face));
    CHECK(g.target_count == 3 && !g.rest_morphed && g.morphs != NULL && g.morphs[1].targets == 3 && g.skins[1].vertices != NULL);
    CHECK(depth3_begin(&d, NULL));
    gltf_pose_rest(&pose, &g_face);
    pose.weights[0] = 1.0f;   /* the eyes shut */
    const Depth3Instance at = depth3_instance(vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    depth3_gltf_draw_posed(&d, &g, &at, depth3_gltf_put_pose(&d, &g_face, &pose), pose.weights);
    CHECK(d.count == GLTF_SAMPLE_FACE_INDICES && d.dropped == 0 && d.instances_dropped == 0);
    if (d.count == GLTF_SAMPLE_FACE_INDICES) {
        for (Uint32 i = 36; i < 48; i++) CHECK(near(out[i].y, GLTF_SAMPLE_FACE_EYE_LOW));   /* the eyes' six triangles' corners */
        for (Uint32 i = 48; i < 54; i++) CHECK(out[i].y >= GLTF_SAMPLE_FACE_MOUTH_LOW - 1e-5f);   /* the mouth shut */
    }
    /* With no weights the morphing parts are drawn as made. */
    depth3_gltf_draw_posed(&d, &g, &at, 0, NULL);
    CHECK(d.count == 2u * GLTF_SAMPLE_FACE_INDICES && near(out[GLTF_SAMPLE_FACE_INDICES + 38].y, GLTF_SAMPLE_FACE_EYE_LOW + GLTF_SAMPLE_FACE_BLINK));
    /* Weights that are not a handle of this frame: refused. */
    depth3_model_draw_morphed(&d, &g.parts[1], &g.morphs[1], 12345, NULL, 0, &g.materials[0], &at);
    CHECK(d.instances_dropped == 1);
    const float swollen[3] = { 0.0f, 0.0f, 1.0f };
    CHECK(near(depth3_model_morph_reach(&g.morphs[3], swollen), GLTF_SAMPLE_FACE_SWELL));
    depth3_end(&d, NULL, NULL);
    depth3_gltf_release(&g);
    CHECK(g.morphs == NULL && g.part_count == 0);
    depth3_shutdown(&d);
}

int main(void)
{
    const char *face = beside("test_gltf_morph_face.glb");
    CHECK(gltf_sample_face(face));
    CHECK(gltf_model_load(&g_face, face));
    if (g_face.target_count != GLTF_SAMPLE_FACE_TARGETS) {
        printf("FAIL: the face was not read\n");
        return 1;
    }
    test_face_read();
    test_round_trip();
    test_sparse_placed();
    test_sampling();
    test_layers();
    test_anim();
    test_vertex();
    test_bridge();
    gltf_model_free(&g_face);
    if (g_failed == 0) printf("gltf_morph: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
