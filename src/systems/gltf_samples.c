/* =============================================================================
 * systems/gltf_samples.c: the box and the bending bar (see gltf_samples.h),
 * and the PNG every sample's pictures are written as
 *
 * Both are built in arrays here and handed to the glTF writer
 * (systems/gltf_write.h) in one piece each: they are tiny. The box's
 * picture is made as a PNG in memory first (core/png_write.h into SDL's
 * growing memory stream), and the writer puts its bytes inside the file.
 * ============================================================================= */

#include "systems/gltf_samples.h"

#include <SDL3/SDL.h>
#include "core/png_write.h"
#include "systems/gltf_write.h"

static const char *const GENERATOR = "PerDia Engine glTF samples";

static GltfWriter g_writer;   /* about 90 KB: a static, not the stack */

/* Writes 'desc' with one primitive's 'v' and 'ix' to 'path'. */
static bool write_one(const char *path, const GltfDesc *desc, const GltfVertex *v, const Uint32 *ix)
{
    if (!gltf_begin(&g_writer, path, desc)) return false;
    const bool ok = gltf_vertices(&g_writer, v, desc->vertices[0]) && gltf_indices(&g_writer, ix, desc->indices[0]);
    if (!ok) {
        gltf_abandon(&g_writer);
        return false;
    }
    return gltf_end(&g_writer);
}

/* ---- The box --------------------------------------------------------------------- */

/* One face: its outward normal, and the two axes across it (s x t = n, so
 * the corners in the order (-s -t), (+s -t), (+s +t), (-s +t) go round
 * counter-clockwise seen from outside). */
typedef struct BoxFace {
    float n[3], s[3], t[3];
} BoxFace;

static const BoxFace FACES[6] = {
    { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },
    { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
    { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
    { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
    { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },
    { { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
};

static void box_geometry(GltfVertex *v, Uint32 *ix)
{
    static const float HALF[3] = { 1.0f, 0.5f, 0.5f }, CENTRE[3] = { 0.0f, 0.5f, 0.0f };
    static const float A[4] = { -1, 1, 1, -1 }, B[4] = { -1, -1, 1, 1 };   /* the corners' signs along s and t */
    for (int f = 0; f < 6; f++) {
        const BoxFace *face = &FACES[f];
        for (int c = 0; c < 4; c++) {
            GltfVertex *out = &v[f * 4 + c];
            SDL_memset(out, 0, sizeof *out);
            for (int k = 0; k < 3; k++) {
                out->position[k] = CENTRE[k] + (face->n[k] + A[c] * face->s[k] + B[c] * face->t[k]) * HALF[k];
                out->normal[k] = face->n[k];
            }
            out->uv[0] = (A[c] + 1.0f) * 0.5f;
            out->uv[1] = 1.0f - (B[c] + 1.0f) * 0.5f;   /* v grows DOWN the picture */
        }
        const Uint32 o = (Uint32)f * 4u;
        const Uint32 tri[6] = { o, o + 1, o + 2, o, o + 2, o + 3 };
        SDL_memcpy(&ix[f * 6], tri, sizeof tri);
    }
}

Uint8 *gltf_sample_png(const Uint8 *pixels, int width, int height, Uint32 *bytes)
{
    SDL_IOStream *io = SDL_IOFromDynamicMem();
    if (io == NULL) return NULL;
    Uint8 *out = NULL;
    if (png_write_io(io, pixels, width, height, (size_t)width * 4u, PNG_RGBA_ALPHA)) {   /* with its alpha: a leaf's outline */
        const Sint64 n = SDL_TellIO(io);
        const void *mem = SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
        out = n > 0 && mem != NULL ? SDL_malloc((size_t)n) : NULL;
        if (out != NULL) {
            SDL_memcpy(out, mem, (size_t)n);
            *bytes = (Uint32)n;
        }
    }
    SDL_CloseIO(io);   /* frees the stream's memory */
    return out;
}

/* The checker as a PNG in memory: its bytes (SDL_free them) and their count, or NULL. */
static Uint8 *checker_png(Uint32 *bytes)
{
    Uint8 px[GLTF_SAMPLE_PICTURE * GLTF_SAMPLE_PICTURE * 4];
    for (int y = 0; y < GLTF_SAMPLE_PICTURE; y++) {
        for (int x = 0; x < GLTF_SAMPLE_PICTURE; x++) {
            const Uint8 g = ((x / 2 + y / 2) % 2 == 0) ? 255 : (Uint8)GLTF_SAMPLE_CHECKER;   /* squares of 2 x 2 texels */
            Uint8 *p = &px[(y * GLTF_SAMPLE_PICTURE + x) * 4];
            p[0] = p[1] = p[2] = g;
            p[3] = 255;
        }
    }
    return gltf_sample_png(px, GLTF_SAMPLE_PICTURE, GLTF_SAMPLE_PICTURE, bytes);
}

bool gltf_sample_box(const char *path)
{
    GltfVertex v[GLTF_SAMPLE_BOX_VERTICES];
    Uint32 ix[GLTF_SAMPLE_BOX_INDICES];
    box_geometry(v, ix);
    Uint32 png_bytes = 0;
    Uint8 *png = checker_png(&png_bytes);
    if (png == NULL) {
        SDL_Log("glTF samples: the box's picture could not be made");
        return false;
    }
    GltfDesc d = { .generator = GENERATOR, .primitives = 1, .uv = true, .materials = true };
    d.vertices[0] = GLTF_SAMPLE_BOX_VERTICES;
    d.indices[0] = GLTF_SAMPLE_BOX_INDICES;
    d.material[0] = (GltfMaterial){ .base_color = { GLTF_SAMPLE_BOX_COLOUR_R, GLTF_SAMPLE_BOX_COLOUR_G, GLTF_SAMPLE_BOX_COLOUR_B, 1.0f },
                                    .roughness = 1.0f };
    d.material[0].picture[GLTF_SLOT_BASE] = 1;   /* picture 0 */
    d.pictures = 1;
    d.picture[0] = (GltfPicture){ .png = png, .bytes = png_bytes };
    const bool ok = write_one(path, &d, v, ix);
    SDL_free(png);
    return ok;
}

/* ---- The bar ----------------------------------------------------------------------- */

static void bar_geometry(GltfVertex *v, Uint32 *ix)
{
    static const float CX[4] = { 0.1f, 0.1f, -0.1f, -0.1f }, CZ[4] = { 0.1f, -0.1f, -0.1f, 0.1f };   /* round the bar */
    const float diag = SDL_sqrtf(0.5f);
    for (int r = 0; r < GLTF_SAMPLE_BAR_RINGS; r++) {
        const float y = 0.5f * (float)r;
        for (int c = 0; c < 4; c++) {
            GltfVertex *out = &v[r * 4 + c];
            SDL_memset(out, 0, sizeof *out);
            out->position[0] = CX[c]; out->position[1] = y; out->position[2] = CZ[c];
            out->normal[0] = CX[c] > 0.0f ? diag : -diag;   /* the corner's normal: out between its two sides */
            out->normal[2] = CZ[c] > 0.0f ? diag : -diag;
            out->uv[0] = (float)c / 4.0f;
            out->uv[1] = 1.0f - y / 2.0f;
            /* Rings 0 and 1 the root's, ring 2 shared, rings 3 and 4 the tip's. */
            out->joints[0] = 0; out->joints[1] = 1;
            out->weights[0] = r < 2 ? 1.0f : r == 2 ? 0.5f : 0.0f;
            out->weights[1] = 1.0f - out->weights[0];
        }
    }
    Uint32 k = 0;
    for (Uint32 r = 0; r + 1 < GLTF_SAMPLE_BAR_RINGS; r++) {
        for (Uint32 c = 0; c < 4; c++) {
            const Uint32 a = r * 4 + c, b = r * 4 + (c + 1) % 4, a1 = a + 4, b1 = b + 4;
            const Uint32 tri[6] = { a, b, b1, a, b1, a1 };   /* counter-clockwise from outside */
            SDL_memcpy(&ix[k], tri, sizeof tri);
            k += 6;
        }
    }
}

/* The joints: "root" at the origin, "tip" a metre above it. */
static void bar_joints(GltfDesc *d)
{
    d->joints = 2;
    for (int j = 0; j < 2; j++) {
        GltfJoint *jt = &d->joint[j];
        SDL_strlcpy(jt->name, j == 0 ? "root" : "tip", sizeof jt->name);
        jt->parent = j - 1;
        jt->rotation[3] = 1.0f;
        for (int k = 0; k < 3; k++) jt->scale[k] = 1.0f;
        for (int k = 0; k < 16; k++) jt->inverse_bind[k] = (k % 5 == 0) ? 1.0f : 0.0f;
    }
    d->joint[1].translation[1] = 1.0f;
    d->joint[1].inverse_bind[13] = -1.0f;   /* column 3, row 1: down a metre, into the tip's space */
}

/* The clips' keys: static, so they outlive the calls (the writer borrows them until gltf_end). */
static const float BEND_TIMES[3] = { 0.0f, 0.5f * GLTF_SAMPLE_CLIP, GLTF_SAMPLE_CLIP };
static float g_bend_values[12];
static const float STRAIGHT_TIMES[2] = { 0.0f, GLTF_SAMPLE_CLIP };
static const float STRAIGHT_VALUES[8] = { 0, 0, 0, 1, 0, 0, 0, 1 };
static const float HOP_STEP_TIMES[2] = { 0.0f, 0.5f * GLTF_SAMPLE_CLIP };
static const float HOP_STEP_VALUES[6] = { 0, 0, 0, 0, 0.5f, 0 };
static const float HOP_CUBIC_TIMES[2] = { 0.0f, GLTF_SAMPLE_CLIP };
static const float HOP_CUBIC_VALUES[18] = { 0, 0, 0, 1, 1, 1, 0, 0, 0,     /* in-tangent, value, out-tangent */
                                            0, 0, 0, 2, 2, 2, 0, 0, 0 };

static void bar_clips(GltfDesc *d)
{
    for (int k = 0; k < 3; k++) {   /* 0, half, all of the bend about z */
        const float half_angle = GLTF_SAMPLE_BEND * (SDL_PI_F / 180.0f) * 0.5f * (float)k * 0.5f;
        float *q = &g_bend_values[k * 4];
        q[0] = 0.0f; q[1] = 0.0f; q[2] = SDL_sinf(half_angle); q[3] = SDL_cosf(half_angle);
    }
    d->clips = 3;
    SDL_strlcpy(d->clip_name[0], "bend", sizeof d->clip_name[0]);
    SDL_strlcpy(d->clip_name[1], "straight", sizeof d->clip_name[1]);
    SDL_strlcpy(d->clip_name[2], "hop", sizeof d->clip_name[2]);
    d->channels = 4;
    d->channel[0] = (GltfChannel){ 0, 1, GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 3, BEND_TIMES, g_bend_values };
    d->channel[1] = (GltfChannel){ 1, 1, GLTF_TARGET_ROTATION, GLTF_INTERP_LINEAR, 2, STRAIGHT_TIMES, STRAIGHT_VALUES };
    d->channel[2] = (GltfChannel){ 2, 0, GLTF_TARGET_TRANSLATION, GLTF_INTERP_STEP, 2, HOP_STEP_TIMES, HOP_STEP_VALUES };
    d->channel[3] = (GltfChannel){ 2, 0, GLTF_TARGET_SCALE, GLTF_INTERP_CUBIC, 2, HOP_CUBIC_TIMES, HOP_CUBIC_VALUES };
}

bool gltf_sample_bar(const char *path)
{
    GltfVertex v[GLTF_SAMPLE_BAR_VERTICES];
    Uint32 ix[GLTF_SAMPLE_BAR_INDICES];
    bar_geometry(v, ix);
    static GltfDesc d;   /* about 7 KB: a static */
    SDL_memset(&d, 0, sizeof d);
    d.generator = GENERATOR;
    d.primitives = 1;
    d.vertices[0] = GLTF_SAMPLE_BAR_VERTICES;
    d.indices[0] = GLTF_SAMPLE_BAR_INDICES;
    d.uv = true;
    d.skin = true;
    d.materials = true;
    d.material[0] = (GltfMaterial){ .base_color = { GLTF_SAMPLE_BAR_COLOUR_R, GLTF_SAMPLE_BAR_COLOUR_G, GLTF_SAMPLE_BAR_COLOUR_B, 1.0f },
                                    .roughness = 1.0f };
    bar_joints(&d);
    bar_clips(&d);
    return write_one(path, &d, v, ix);
}
