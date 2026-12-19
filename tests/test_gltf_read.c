/* =============================================================================
 * tests/test_gltf_read.c: reading glTF files (systems/gltf_read.h), the
 * writer's extras (systems/gltf_write.h) they are made with, and the lit
 * pass's bridge (render3d/depth3d_gltf.h), headless
 *
 * The two samples (systems/gltf_samples.h) are WRITTEN here, into the
 * test's working folder (the build's), and read back: the box's counts,
 * bounds, normals, u, v, material colour and decoded picture; the bar's
 * skin (two joints in order, their rest poses and inverse bind matrices,
 * each vertex's weights adding up to 1) and its three clips (names,
 * durations, channel kinds). The same box is read from memory too. A plain
 * file of the writer (no extras) is read back as it was written. A .gltf
 * text with its buffer as a data: address and one with its buffer in a file
 * beside it are read. A rig as an exporter writes it (an armature node
 * turned above the root, the skin's joints listed child first, a channel on
 * the armature) is read parents first, its vertices' joints renumbered, the
 * armature's turn kept, that channel skipped, and at rest every skinning
 * matrix is the identity. Refused, with a zeroed model: no file, bytes that are
 * not glTF, a cut-short file, a vertex number past the vertices, and the
 * writer refuses a skin whose parent comes after its child.
 * The bridge: the pictures' size and texels (as they are: the factors are
 * numbers), a normal picture leaning one known way leaning the pass's way
 * (its y turned round), roughness, metalness and occlusion packed where the
 * pass reads them, every number across, and a model made on a collecting
 * pass and drawn: its triangles written out, moved by the copy.
 * How a model LOOKS lit is the GLTF lab's to show (labs/game/lab_gltf.c).
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d_gltf.h"
#include "systems/gltf_pose.h"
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
/* CHECK, and on a failure leave the test function (it returns void): for what the next lines read through. */
#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            g_failed++;                                                        \
            return;                                                            \
        }                                                                      \
    } while (0)

static const char *BOX = "test_gltf_read_box.glb";
static const char *BAR = "test_gltf_read_bar.glb";

static bool near(float a, float b)
{
    return SDL_fabsf(a - b) < 1e-4f;
}

static bool zeroed(const GltfModel *m)
{
    return m->parts == NULL && m->part_count == 0 && m->materials == NULL && m->joints == NULL && m->clips == NULL;
}

/* ---- The box --------------------------------------------------------------------- */

static void check_box(const GltfModel *m)
{
    CHECK(m->part_count == 1 && m->material_count == 1 && m->joint_count == 0 && m->clip_count == 0);
    if (m->part_count != 1 || m->material_count != 1) return;
    const GltfModelPart *p = &m->parts[0];
    CHECK(p->vertex_count == GLTF_SAMPLE_BOX_VERTICES && p->index_count == GLTF_SAMPLE_BOX_INDICES);
    CHECK(p->material == 0 && !p->skinned);
    CHECK(near(m->min[0], -1.0f) && near(m->min[1], 0.0f) && near(m->min[2], -0.5f));
    CHECK(near(m->max[0], 1.0f) && near(m->max[1], 1.0f) && near(m->max[2], 0.5f));
    for (Uint32 i = 0; i < p->vertex_count; i++) {
        const float *n = p->vertices[i].normal;
        CHECK(near(n[0] * n[0] + n[1] * n[1] + n[2] * n[2], 1.0f));
        CHECK(p->vertices[i].uv[0] >= 0.0f && p->vertices[i].uv[0] <= 1.0f && p->vertices[i].weights[0] == 0.0f);
    }
    /* The first face (+x): its normal, its first corner at u 0, v 1 (the bottom left). */
    CHECK(near(p->vertices[0].normal[0], 1.0f) && near(p->vertices[0].position[0], 1.0f));
    CHECK(near(p->vertices[0].uv[0], 0.0f) && near(p->vertices[0].uv[1], 1.0f));
    const GltfModelMaterial *mat = &m->materials[0];
    CHECK(near(mat->base_color[0], GLTF_SAMPLE_BOX_COLOUR_R) && near(mat->base_color[1], GLTF_SAMPLE_BOX_COLOUR_G));
    CHECK(near(mat->base_color[2], GLTF_SAMPLE_BOX_COLOUR_B) && near(mat->base_color[3], 1.0f));
    CHECK(near(mat->metallic, 0.0f) && near(mat->roughness, 1.0f));
    const GltfModelPicture *pic = &mat->picture[GLTF_SLOT_BASE];
    CHECK(pic->pixels != NULL && pic->width == GLTF_SAMPLE_PICTURE && pic->height == GLTF_SAMPLE_PICTURE);
    CHECK(pic->wrap_u == GLTF_WRAP_REPEAT && pic->wrap_v == GLTF_WRAP_REPEAT && mat->picture[GLTF_SLOT_NORMAL].pixels == NULL);
    CHECK(mat->alpha == GLTF_ALPHA_OPAQUE && !mat->double_sided && near(mat->emissive_strength, 1.0f) && near(mat->normal_scale, 1.0f));
    if (pic->pixels != NULL) {
        CHECK(pic->pixels[0] == 255 && pic->pixels[3] == 255);                 /* texel (0, 0): white */
        CHECK(pic->pixels[2 * 4] == GLTF_SAMPLE_CHECKER);                       /* texel (2, 0): grey */
        CHECK(pic->pixels[(2 * GLTF_SAMPLE_PICTURE + 2) * 4] == 255);          /* texel (2, 2): white again */
    }
}

static void test_box(void)
{
    CHECK(gltf_sample_box(BOX));
    GltfModel m;
    CHECK(gltf_model_load(&m, BOX));
    check_box(&m);
    gltf_model_free(&m);
    CHECK(zeroed(&m));
    gltf_model_free(&m);   /* twice: safe */

    size_t size = 0;
    void *bytes = SDL_LoadFile(BOX, &size);
    CHECK(bytes != NULL && gltf_model_read(&m, bytes, size));   /* from memory: the picture is inside the file */
    check_box(&m);
    gltf_model_free(&m);
    SDL_free(bytes);
}

/* ---- The bar ----------------------------------------------------------------------- */

static void test_bar(void)
{
    CHECK(gltf_sample_bar(BAR));
    GltfModel m;
    CHECK(gltf_model_load(&m, BAR));
    CHECK(m.part_count == 1 && m.joint_count == 2 && m.clip_count == 3 && m.channel_count == 4 && m.skipped_channels == 0);
    if (m.part_count != 1 || m.joint_count != 2 || m.clip_count != 3) {
        gltf_model_free(&m);
        return;
    }
    const GltfModelPart *p = &m.parts[0];
    CHECK(p->skinned && p->vertex_count == GLTF_SAMPLE_BAR_VERTICES && p->index_count == GLTF_SAMPLE_BAR_INDICES);
    CHECK(near(m.min[1], 0.0f) && near(m.max[1], 2.0f) && near(m.max[0], 0.1f));
    for (Uint32 i = 0; i < p->vertex_count; i++) {
        const GltfModelVertex *v = &p->vertices[i];
        CHECK(near(v->weights[0] + v->weights[1] + v->weights[2] + v->weights[3], 1.0f));
    }
    CHECK(near(p->vertices[8].weights[0], 0.5f) && p->vertices[8].joints[1] == 1);   /* ring 2: halves */
    CHECK(near(m.materials[0].base_color[1], GLTF_SAMPLE_BAR_COLOUR_G) && m.materials[0].picture[GLTF_SLOT_BASE].pixels == NULL);
    CHECK(SDL_strcmp(m.joints[0].name, "root") == 0 && m.joints[0].parent == -1);
    CHECK(SDL_strcmp(m.joints[1].name, "tip") == 0 && m.joints[1].parent == 0);
    CHECK(near(m.joints[1].translation[1], 1.0f) && near(m.joints[1].rotation[3], 1.0f) && near(m.joints[1].scale[0], 1.0f));
    CHECK(near(m.joints[1].inverse_bind[13], -1.0f) && near(m.joints[1].above[0], 1.0f) && near(m.joints[1].above[12], 0.0f));
    CHECK(gltf_model_joint(&m, "tip") == 1 && gltf_model_joint(&m, "hand") == -1);
    const int bend = gltf_model_clip(&m, "bend"), hop = gltf_model_clip(&m, "hop");
    CHECK(bend == 0 && gltf_model_clip(&m, "straight") == 1 && hop == 2 && gltf_model_clip(&m, "walk") == -1);
    CHECK(near(m.clips[bend].duration, GLTF_SAMPLE_CLIP) && m.clips[bend].channel_count == 1);
    const GltfModelChannel *c = &m.channels[m.clips[bend].first_channel];
    CHECK(c->joint == 1 && c->target == GLTF_TARGET_ROTATION && c->interpolation == GLTF_INTERP_LINEAR && c->keys == 3);
    CHECK(m.clips[hop].channel_count == 2);
    const GltfModelChannel *h = &m.channels[m.clips[hop].first_channel];
    CHECK(h[0].target == GLTF_TARGET_TRANSLATION && h[0].interpolation == GLTF_INTERP_STEP);
    CHECK(h[1].target == GLTF_TARGET_SCALE && h[1].interpolation == GLTF_INTERP_CUBIC && near(h[1].values[4], 1.0f));
    gltf_model_free(&m);
}

/* ---- Other files ----------------------------------------------------------------- */

/* A plain file of the writer (no extras): read back as it was written. */
static void test_plain_round_trip(void)
{
    static GltfWriter w;
    GltfDesc d = { .generator = "test", .color = true, .primitives = 1 };
    d.vertices[0] = 3;
    d.indices[0] = 3;
    const GltfVertex v[3] = {
        { { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
        { { 2, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
        { { 0, 3, 0 }, { 0, 0, 1 }, { 1, 0, 0, 1 }, { 0, 0 }, { 0 }, { 0 }, { 0 } },
    };
    const Uint32 ix[3] = { 0, 1, 2 };
    CHECK(gltf_begin(&w, "test_gltf_read_plain.glb", &d) && gltf_vertices(&w, v, 3) && gltf_indices(&w, ix, 3) && gltf_end(&w));
    GltfModel m;
    CHECK(gltf_model_load(&m, "test_gltf_read_plain.glb"));
    CHECK(m.part_count == 1 && m.material_count == 0 && m.parts != NULL && m.parts[0].material == -1);
    if (m.part_count == 1) CHECK(m.parts[0].vertex_count == 3 && near(m.parts[0].vertices[2].position[1], 3.0f));
    gltf_model_free(&m);
}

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

/* One triangle as a .gltf text whose buffer is 'uri'. */
static void write_gltf_text(const char *path, const char *uri)
{
    char json[1024];
    SDL_snprintf(json, sizeof json,
                 "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
                 "\"nodes\":[{\"mesh\":0,\"translation\":[0,5,0]}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
                 "\"buffers\":[{\"byteLength\":36,\"uri\":\"%s\"}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
                 "\"min\":[0,0,0],\"max\":[1,1,0]}]}", uri);
    CHECK(SDL_SaveFile(path, json, SDL_strlen(json)));
}

static void check_triangle(const char *path)
{
    GltfModel m;
    CHECK(gltf_model_load(&m, path));
    CHECK(m.part_count == 1);
    if (m.part_count == 1) {
        const GltfModelPart *p = &m.parts[0];
        CHECK(p->vertex_count == 3 && p->index_count == 3 && p->indices[2] == 2);   /* no indices: 0, 1, 2 */
        CHECK(near(p->vertices[1].position[0], 1.0f) && near(p->vertices[1].position[1], 5.0f));   /* the node's move */
        CHECK(near(p->vertices[0].normal[2], 1.0f));   /* no normals: worked out, facing +z */
    }
    gltf_model_free(&m);
}

static void test_gltf_text(void)
{
    const float tri[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    char b64[64], uri[96];
    base64((const Uint8 *)tri, sizeof tri, b64);
    SDL_snprintf(uri, sizeof uri, "data:application/octet-stream;base64,%s", b64);
    write_gltf_text("test_gltf_read_inside.gltf", uri);
    check_triangle("test_gltf_read_inside.gltf");
    CHECK(SDL_SaveFile("test_gltf_read_beside.bin", tri, sizeof tri));
    write_gltf_text("test_gltf_read_beside.gltf", "test_gltf_read_beside.bin");
    check_triangle("test_gltf_read_beside.gltf");
    /* From memory a buffer in a file is not read: refused. */
    size_t size = 0;
    void *bytes = SDL_LoadFile("test_gltf_read_beside.gltf", &size);
    GltfModel m;
    CHECK(bytes != NULL && !gltf_model_read(&m, bytes, size) && zeroed(&m));
    SDL_free(bytes);
}

/* ---- A rig as an exporter writes it ------------------------------------------------- */

/* An "Armature" node turned 90 degrees about x holds the root joint, which holds the child a metre up; the skin
 * lists the child FIRST; the inverse bind matrices are the true inverses of the joints' rest places; one channel
 * moves the armature (not a joint: skipped), one the child. */
static void write_rig(const char *path)
{
    enum { POS = 0, JOINTS = 36, WEIGHTS = 48, IBM = 96, TIMES = 224, MOVES = 232, TURNS = 256, BYTES = 288 };
    static Uint8 bin[BYTES];
    SDL_memset(bin, 0, sizeof bin);
    const float pos[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
    SDL_memcpy(bin + POS, pos, sizeof pos);
    bin[JOINTS + 0] = 0;   /* vertex 0 on the file's joint 0 (the child) ... */
    bin[JOINTS + 4] = 1;   /* ... vertices 1 and 2 on joint 1 (the root) */
    bin[JOINTS + 8] = 1;
    const float w[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
    SDL_memcpy(bin + WEIGHTS, w, sizeof w);
    /* The inverse of a turn of 90 degrees about x (column after column), and of it after a metre up. */
    const float child_ibm[16] = { 1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, -1, 0, 1 };
    const float root_ibm[16] = { 1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1 };
    SDL_memcpy(bin + IBM, child_ibm, sizeof child_ibm);
    SDL_memcpy(bin + IBM + 64, root_ibm, sizeof root_ibm);
    const float times[2] = { 0, 1 }, moves[6] = { 0, 0, 0, 0, 5, 0 }, turns[8] = { 0, 0, 0, 1, 0, 0, 0, 1 };
    SDL_memcpy(bin + TIMES, times, sizeof times);
    SDL_memcpy(bin + MOVES, moves, sizeof moves);
    SDL_memcpy(bin + TURNS, turns, sizeof turns);
    static char b64[BYTES * 2], json[4096];
    base64(bin, sizeof bin, b64);
    const float h = SDL_sqrtf(0.5f);
    SDL_snprintf(json, sizeof json,
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1]}],"
        "\"nodes\":[{\"mesh\":0,\"skin\":0},{\"name\":\"Armature\",\"rotation\":[%.9g,0,0,%.9g],\"children\":[2]},"
        "{\"name\":\"root\",\"children\":[3]},{\"name\":\"child\",\"translation\":[0,1,0]}],"
        "\"skins\":[{\"joints\":[3,2],\"inverseBindMatrices\":3}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
        "\"animations\":[{\"name\":\"wave\",\"samplers\":[{\"input\":4,\"output\":5},{\"input\":4,\"output\":6}],"
        "\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},"
        "{\"sampler\":1,\"target\":{\"node\":3,\"path\":\"rotation\"}}]}],"
        "\"buffers\":[{\"byteLength\":%d,\"uri\":\"data:application/octet-stream;base64,%s\"}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":12},"
        "{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":128},"
        "{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":8},{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":24},"
        "{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":32}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
        "{\"bufferView\":1,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
        "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
        "{\"bufferView\":3,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
        "{\"bufferView\":4,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1]},"
        "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},"
        "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}]}",
        (double)h, (double)h, BYTES, b64, POS, JOINTS, WEIGHTS, IBM, TIMES, MOVES, TURNS);
    CHECK(SDL_SaveFile(path, json, SDL_strlen(json)));
}

static void test_rig(void)
{
    write_rig("test_gltf_read_rig.gltf");
    GltfModel m;
    CHECK(gltf_model_load(&m, "test_gltf_read_rig.gltf"));
    CHECK(m.joint_count == 2 && m.part_count == 1 && m.clip_count == 1);
    if (m.joint_count != 2 || m.part_count != 1 || m.clip_count != 1) {
        gltf_model_free(&m);
        return;
    }
    /* Parents first: the root (the file's joint 1) is joint 0 now, the child joint 1. */
    CHECK(SDL_strcmp(m.joints[0].name, "root") == 0 && m.joints[0].parent == -1);
    CHECK(SDL_strcmp(m.joints[1].name, "child") == 0 && m.joints[1].parent == 0);
    CHECK(m.parts[0].skinned && m.parts[0].vertices[0].joints[0] == 1 && m.parts[0].vertices[1].joints[0] == 0);
    CHECK(near(m.joints[0].above[6], 1.0f) && near(m.joints[0].above[9], -1.0f));   /* the armature's turn, kept */
    CHECK(near(m.joints[1].above[0], 1.0f) && near(m.joints[1].above[6], 0.0f));    /* nothing between child and root */
    CHECK(m.skipped_channels == 1 && m.channel_count == 1 && m.channels[0].joint == 1);
    static GltfPose pose;
    static GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
    static GltfSkinMatrix skin[GLTF_MODEL_MAX_JOINTS];
    gltf_pose_rest(&pose, &m);
    CHECK(gltf_pose_world(&m, &pose, world, GLTF_MODEL_MAX_JOINTS) == 2);
    const Vec3 child = gltf_matrix_point(&world[1], vec3(0.0f, 0.0f, 0.0f));
    CHECK(near(child.x, 0.0f) && near(child.y, 0.0f) && near(child.z, 1.0f));   /* a metre up, turned onto +z */
    CHECK(gltf_pose_skin(&m, world, skin, GLTF_MODEL_MAX_JOINTS) == 2);
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 12; k++) CHECK(near(skin[j].m[k], (k % 5 == 0) ? 1.0f : 0.0f));   /* at rest: as bound */
    }
    gltf_model_free(&m);
}

/* ---- Broken files ------------------------------------------------------------------ */

static void test_broken(void)
{
    GltfModel m;
    CHECK(!gltf_model_load(&m, "test_gltf_read_no_such_file.glb") && zeroed(&m));
    CHECK(!gltf_model_load(&m, NULL) && zeroed(&m));
    const char junk[] = "this is not a model";
    CHECK(!gltf_model_read(&m, junk, sizeof junk) && zeroed(&m));
    CHECK(!gltf_model_read(&m, NULL, 0) && zeroed(&m));

    size_t size = 0;
    Uint8 *bytes = SDL_LoadFile(BOX, &size);
    CHECK(bytes != NULL && size > 200);
    if (bytes == NULL || size <= 200) return;
    CHECK(!gltf_model_read(&m, bytes, size - 100) && zeroed(&m));   /* cut short */
    /* A vertex number past the 24 vertices: the box's numbers follow its vertices (24 of 32 bytes) in the BIN chunk. */
    const Uint32 json_len = (Uint32)bytes[12] | (Uint32)bytes[13] << 8 | (Uint32)bytes[14] << 16 | (Uint32)bytes[15] << 24;
    const size_t first_number = 20u + json_len + 8u + GLTF_SAMPLE_BOX_VERTICES * 32u;
    bytes[first_number] = 200;
    CHECK(!gltf_model_read(&m, bytes, size) && zeroed(&m));
    SDL_free(bytes);

    /* The writer refuses a joint whose parent comes after it. */
    static GltfWriter w;
    static GltfDesc d;
    SDL_memset(&d, 0, sizeof d);
    d.primitives = 1; d.vertices[0] = 3; d.indices[0] = 3; d.skin = true; d.joints = 2;
    d.joint[0].parent = 1;
    CHECK(!gltf_begin(&w, "test_gltf_read_refused.glb", &d) && gltf_file_size(&d) == 0);
}

/* ---- Materials ------------------------------------------------------------------------- */

/* A material with every number off its default and a picture in every slot (two slots sharing one, as glTF
 * packs occlusion with roughness), written and read back: every number, every texel and every wrap the same. */
static void test_material_round_trip(void)
{
    static const char *PATH = "test_gltf_read_material.glb";
    enum { N = 4 };
    Uint8 px[3][N * N * 4];
    for (int p = 0; p < 3; p++) {
        for (int i = 0; i < N * N * 4; i++) px[p][i] = (Uint8)(i * 7 + p * 50 + (i % 4 == 3 ? 3 : 0));
    }
    Uint8 *png[3];
    Uint32 bytes[3];
    for (int p = 0; p < 3; p++) {
        png[p] = gltf_sample_png(px[p], N, N, &bytes[p]);
        CHECK(png[p] != NULL);
    }
    static GltfDesc d;
    SDL_memset(&d, 0, sizeof d);
    d.primitives = 1; d.vertices[0] = 3; d.indices[0] = 3;
    d.uv = d.color = d.tangent = d.materials = true;
    d.material[0] = (GltfMaterial){ .base_color = { 0.25f, 0.5f, 0.75f, 0.6f }, .metallic = 0.3f, .roughness = 0.7f,
                                    .emissive = { 0.1f, 0.2f, 0.3f }, .emissive_strength = 2.5f, .normal_scale = 0.5f,
                                    .occlusion_strength = 0.25f, .alpha = GLTF_ALPHA_MASK, .alpha_cutoff = 0.4f, .double_sided = true,
                                    .picture = { 1, 2, 3, 2, 1 } };
    d.pictures = 3;
    d.picture[0] = (GltfPicture){ png[0], bytes[0], GLTF_WRAP_CLAMP, GLTF_WRAP_MIRROR };
    d.picture[1] = (GltfPicture){ png[1], bytes[1], GLTF_WRAP_REPEAT, GLTF_WRAP_REPEAT };
    d.picture[2] = (GltfPicture){ png[2], bytes[2], GLTF_WRAP_MIRROR, GLTF_WRAP_CLAMP };
    GltfVertex v[3];
    SDL_memset(v, 0, sizeof v);
    for (int i = 0; i < 3; i++) {
        v[i].position[i] = 1.0f;
        v[i].normal[2] = 1.0f;
        v[i].tangent[0] = 1.0f;
        v[i].tangent[3] = i == 1 ? -1.0f : 1.0f;
        v[i].color[0] = 0.2f * (float)i; v[i].color[1] = v[i].color[2] = 1.0f; v[i].color[3] = 0.5f;
    }
    const Uint32 ix[3] = { 0, 1, 2 };
    static GltfWriter w;
    CHECK(gltf_begin(&w, PATH, &d) && gltf_vertices(&w, v, 3) && gltf_indices(&w, ix, 3) && gltf_end(&w));
    for (int p = 0; p < 3; p++) SDL_free(png[p]);
    GltfModel m;
    REQUIRE(gltf_model_load(&m, PATH));
    REQUIRE(m.material_count == 1 && m.part_count == 1);
    const GltfModelMaterial *r = &m.materials[0];
    const GltfMaterial *want = &d.material[0];
    for (int k = 0; k < 4; k++) CHECK(near(r->base_color[k], want->base_color[k]));
    for (int k = 0; k < 3; k++) CHECK(near(r->emissive[k], want->emissive[k]));
    CHECK(near(r->metallic, 0.3f) && near(r->roughness, 0.7f) && near(r->emissive_strength, 2.5f));
    CHECK(near(r->normal_scale, 0.5f) && near(r->occlusion_strength, 0.25f) && near(r->alpha_cutoff, 0.4f));
    CHECK(r->alpha == GLTF_ALPHA_MASK && r->double_sided);
    for (int slot = 0; slot < GLTF_SLOTS; slot++) {
        const GltfModelPicture *pic = &r->picture[slot];
        const int k = want->picture[slot] - 1;
        REQUIRE(pic->pixels != NULL && pic->width == N && pic->height == N);
        CHECK(SDL_memcmp(pic->pixels, px[k], sizeof px[k]) == 0);   /* every texel, as written */
        CHECK(pic->wrap_u == d.picture[k].wrap_u && pic->wrap_v == d.picture[k].wrap_v);
    }
    const GltfModelPart *part = &m.parts[0];
    CHECK(part->tangents && part->colours);
    for (int i = 0; i < 3; i++) {
        CHECK(near(part->vertices[i].tangent[0], 1.0f) && near(part->vertices[i].tangent[3], v[i].tangent[3]));
        CHECK(SDL_fabsf(part->vertices[i].color[0] - v[i].color[0]) < 0.003f && near(part->vertices[i].color[3], 128.0f / 255.0f));
    }
    gltf_model_free(&m);
    /* A file with neither: no tangents (all 0), white. */
    REQUIRE(gltf_model_load(&m, BOX));
    CHECK(!m.parts[0].tangents && !m.parts[0].colours && near(m.parts[0].vertices[0].color[3], 1.0f));
    CHECK(near(m.parts[0].vertices[0].tangent[0], 0.0f) && near(m.parts[0].vertices[0].tangent[3], 0.0f));
    gltf_model_free(&m);
}

/* The materials sample: its twenty parts' numbers as gltf_samples.h gives them, read back. */
static void test_materials_sample(void)
{
    static const char *PATH = "test_gltf_read_materials.glb";
    static const float ROUGH[4] = GLTF_SAMPLE_BALL_ROUGH;
    CHECK(gltf_sample_materials(PATH));
    GltfModel m;
    REQUIRE(gltf_model_load(&m, PATH));
    REQUIRE(m.part_count == GLTF_SAMPLE_MATERIALS_PARTS && m.material_count == GLTF_SAMPLE_MATERIALS_PARTS);
    for (int b = 0; b < GLTF_SAMPLE_BALLS; b++) {
        const GltfModelMaterial *mat = &m.materials[m.parts[b].material];
        CHECK(near(mat->metallic, (float)(b / 4) / 3.0f) && near(mat->roughness, ROUGH[b % 4]));
        CHECK(near(mat->base_color[0], GLTF_SAMPLE_BALL_COLOUR_R) && mat->alpha == GLTF_ALPHA_OPAQUE);
        CHECK(m.parts[b].tangents && m.parts[b].colours);
    }
    const GltfModelMaterial *panel = &m.materials[GLTF_SAMPLE_PANEL];
    CHECK(near(panel->normal_scale, GLTF_SAMPLE_NORMAL_SCALE) && near(panel->occlusion_strength, GLTF_SAMPLE_OCCLUSION));
    for (int slot = GLTF_SLOT_BASE; slot <= GLTF_SLOT_OCCLUSION; slot++) CHECK(panel->picture[slot].pixels != NULL);
    const GltfModelPicture *mr = &panel->picture[GLTF_SLOT_METAL_ROUGH], *occ = &panel->picture[GLTF_SLOT_OCCLUSION];
    if (mr->pixels != NULL && occ->pixels != NULL) {   /* one picture in two slots: decoded alike */
        CHECK(SDL_memcmp(mr->pixels, occ->pixels, (size_t)mr->width * mr->height * 4u) == 0);
    }
    const GltfModelMaterial *strip = &m.materials[GLTF_SAMPLE_STRIP];
    CHECK(near(strip->emissive_strength, GLTF_SAMPLE_STRIP_STRENGTH) && near(strip->emissive[1], GLTF_SAMPLE_STRIP_GLOW_G));
    CHECK(strip->picture[GLTF_SLOT_EMISSIVE].pixels != NULL);
    const GltfModelMaterial *leaf = &m.materials[GLTF_SAMPLE_LEAF];
    CHECK(leaf->alpha == GLTF_ALPHA_MASK && near(leaf->alpha_cutoff, GLTF_SAMPLE_LEAF_CUTOFF) && leaf->double_sided);
    CHECK(leaf->picture[GLTF_SLOT_BASE].wrap_u == GLTF_WRAP_CLAMP);
    const GltfModelMaterial *pane = &m.materials[GLTF_SAMPLE_PANE];
    CHECK(pane->alpha == GLTF_ALPHA_BLEND && near(pane->base_color[3], GLTF_SAMPLE_PANE_ALPHA) && pane->double_sided);
    CHECK(m.parts[GLTF_SAMPLE_PANE].vertices[0].color[0] < 0.9f);   /* its vertices tinted */
    /* On a collecting pass: every part made, the cut-out ones cut out. */
    static Depth3Vertex out[16];
    Depth3 d;
    depth3_begin_collect(&d, out, 16);
    Depth3Gltf g;
    CHECK(depth3_gltf_init(&g, &d, &m));
    CHECK(g.part_count == GLTF_SAMPLE_MATERIALS_PARTS && g.materials[GLTF_SAMPLE_LEAF].alpha == DEPTH3_ALPHA_MASK);
    CHECK(near(g.materials[GLTF_SAMPLE_STRIP].glow[0], GLTF_SAMPLE_STRIP_GLOW_R * GLTF_SAMPLE_STRIP_STRENGTH));
    CHECK(g.parts[GLTF_SAMPLE_PANE].coloured && near(g.parts[GLTF_SAMPLE_PANEL].vertices[0].tw, -1.0f));   /* w turned round */
    depth3_gltf_release(&g);
    gltf_model_free(&m);
}

/* ---- The bridge to the lit pass ----------------------------------------------------- */

static void test_bridge_pictures(void)
{
    GltfModelMaterial mat;
    SDL_memset(&mat, 0, sizeof mat);
    mat.base_color[0] = 0.5f; mat.base_color[1] = 1.0f; mat.base_color[2] = 0.25f; mat.base_color[3] = 1.0f;
    mat.roughness = 0.5f; mat.metallic = 0.25f; mat.normal_scale = 0.8f; mat.occlusion_strength = 0.6f;
    mat.emissive_strength = 4.0f; mat.alpha = GLTF_ALPHA_MASK; mat.alpha_cutoff = 0.3f; mat.double_sided = true;
    CHECK(depth3_gltf_picture_size(&mat) == DEPTH3_GLTF_MIN_PICTURE && depth3_gltf_picture_size(NULL) == DEPTH3_GLTF_MIN_PICTURE);
    CHECK(!depth3_gltf_has_finish(&mat) && !depth3_gltf_has_light(&mat));
    Uint8 picture[3 * 5 * 4];   /* 3 wide, 5 tall: made a square of 8 */
    for (size_t i = 0; i < sizeof picture; i++) picture[i] = 200;
    mat.picture[GLTF_SLOT_BASE] = (GltfModelPicture){ picture, 3, 5, GLTF_WRAP_CLAMP, GLTF_WRAP_MIRROR };
    CHECK(depth3_gltf_picture_size(&mat) == 8);
    static Uint8 colour[8 * 8 * 4], finish[8 * 8 * 4], light[8 * 8 * 4];
    depth3_gltf_pictures(&mat, 8, colour, NULL, NULL);
    CHECK(colour[0] == 200 && colour[1] == 200 && colour[2] == 200 && colour[3] == 200);   /* the texel as it is: the factor is a number */
    /* A normal picture leaning one known way: +x and glTF's +y (UP the picture). The pass's lean: +x along the
     * tangent, and along its bitangent (DOWN the picture, the way v grows) the y turned round. */
    Uint8 normal[2 * 2 * 4], mr[2 * 2 * 4], occ[2 * 2 * 4];
    for (int i = 0; i < 4; i++) {
        normal[i * 4] = 128 + 64; normal[i * 4 + 1] = 128 + 64; normal[i * 4 + 2] = 128 + 90; normal[i * 4 + 3] = 255;
        mr[i * 4] = 0; mr[i * 4 + 1] = 51; mr[i * 4 + 2] = 204; mr[i * 4 + 3] = 255;   /* G roughness 0.2, B metal 0.8 */
        occ[i * 4] = 100; occ[i * 4 + 1] = occ[i * 4 + 2] = 0; occ[i * 4 + 3] = 255;   /* R occlusion */
    }
    mat.picture[GLTF_SLOT_NORMAL] = (GltfModelPicture){ normal, 2, 2, GLTF_WRAP_REPEAT, GLTF_WRAP_REPEAT };
    mat.picture[GLTF_SLOT_METAL_ROUGH] = (GltfModelPicture){ mr, 2, 2, GLTF_WRAP_REPEAT, GLTF_WRAP_REPEAT };
    mat.picture[GLTF_SLOT_OCCLUSION] = (GltfModelPicture){ occ, 2, 2, GLTF_WRAP_REPEAT, GLTF_WRAP_REPEAT };
    CHECK(depth3_gltf_has_finish(&mat) && depth3_gltf_has_light(&mat));
    depth3_gltf_pictures(&mat, 8, colour, finish, light);
    CHECK(finish[0] > 128 && finish[1] < 128 && finish[0] - 128 == 128 - finish[1]);   /* x as it is, y turned round */
    CHECK(finish[2] == 51 && finish[3] == 204);
    CHECK(light[0] == 255 && light[1] == 255 && light[2] == 255 && light[3] == 100);   /* no emissive picture: white; occlusion in a */
    Depth3Material out;
    mat.emissive[1] = 0.75f;
    depth3_gltf_material_numbers(&mat, &out);
    CHECK(near(out.base[0], 0.5f) && near(out.base[2], 0.25f) && near(out.metallic, 0.25f) && near(out.roughness, 0.5f));
    CHECK(near(out.relief, 0.8f) && near(out.occlusion, 0.6f) && near(out.glow[1], 3.0f) && near(out.glow[0], 0.0f));
    CHECK(out.alpha == DEPTH3_ALPHA_MASK && near(out.cutoff, 0.3f) && out.double_sided);
    CHECK(out.wrap_u == DEPTH3_WRAP_CLAMP && out.wrap_v == DEPTH3_WRAP_MIRROR);   /* the base colour picture's sampler */
    depth3_gltf_material_numbers(NULL, &out);
    CHECK(near(out.roughness, 1.0f) && near(out.metallic, 0.0f) && near(out.glow[0], 0.0f) && out.alpha == DEPTH3_ALPHA_OPAQUE);
}

static void test_bridge_draw(void)
{
    GltfModel m;
    CHECK(gltf_model_load(&m, BOX));
    static Depth3Vertex out[64];
    Depth3 d;
    depth3_begin_collect(&d, out, 64);
    Depth3Gltf g;
    CHECK(depth3_gltf_init(&g, &d, &m));
    gltf_model_free(&m);   /* the pass keeps its own copies */
    CHECK(g.part_count == 1 && g.material_count == 2 && g.material_of[0] == 0);
    CHECK(near(g.centre.y, 0.5f) && g.radius > 1.2f && g.radius < 1.3f);
    CHECK(near(g.materials[0].metallic, 0.0f) && near(g.materials[0].roughness, 1.0f) && g.materials[1].size == DEPTH3_GLTF_MIN_PICTURE);
    CHECK(near(g.materials[0].base[0], GLTF_SAMPLE_BOX_COLOUR_R) && g.materials[0].wrap_u == DEPTH3_WRAP_REPEAT);
    CHECK(depth3_begin(&d, NULL));
    const Depth3Instance at = depth3_instance(vec3(10.0f, 0.0f, 0.0f), 0.0f, 1.0f);
    depth3_gltf_draw(&d, &g, &at);
    CHECK(d.count == GLTF_SAMPLE_BOX_INDICES && d.dropped == 0);
    CHECK(near(out[0].x, 11.0f) && near(out[0].nx, 1.0f));   /* the +x face, moved 10 m along x */
    depth3_end(&d, NULL, NULL);
    depth3_gltf_release(&g);
    CHECK(g.parts == NULL && g.part_count == 0);
    depth3_gltf_release(&g);   /* twice: safe */
    Depth3Gltf none;
    CHECK(!depth3_gltf_init(&none, &d, &m) && none.part_count == 0);   /* a freed (zeroed) model: nothing to make */
}

int main(void)
{
    test_box();
    test_bar();
    test_plain_round_trip();
    test_gltf_text();
    test_rig();
    test_broken();
    test_material_round_trip();
    test_materials_sample();
    test_bridge_pictures();
    test_bridge_draw();
    if (g_failed == 0) printf("gltf_read: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
