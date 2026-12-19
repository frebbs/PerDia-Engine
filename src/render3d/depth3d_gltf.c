/* =============================================================================
 * render3d/depth3d_gltf.c: a GltfModel into textured models (see depth3d_gltf.h)
 *
 * depth3_gltf_init copies each part's vertices into Depth3ModelVertex (the
 * file's tangents, their handedness turned to the pass's, or, with none,
 * worked out by depth3_model_tangents from the triangles' u, v; the file's
 * vertex colours as bytes) and hands them to depth3_model_init, which keeps
 * its own copies; each material's pictures (one to three) are made in
 * arrays of their own, handed to depth3_material_init (which copies them to
 * the GPU) and freed. So the Depth3Gltf holds nothing of the GltfModel
 * afterwards.
 *
 * TWO CONVENTIONS MEET HERE. glTF's bitangent, cross(normal, tangent) * w,
 * points UP its pictures (a normal picture's green is "up", OpenGL's way),
 * while v grows DOWN them, and the pass's bitangent is the way v grows
 * (render3d/depth3d_model.h). So a file's w is turned round (tw = -w) and a
 * normal picture's y is too (its lean along the pass's bitangent is -y):
 * both together keep every normal where the file meant it (the test leans
 * a picture one known way and checks).
 *
 * THE RESAMPLING is bilinear, texel centre to texel centre: the target
 * texel (x + 0.5) / size across the picture reads the source at
 * (x + 0.5) / size * width - 0.5, between its two nearest texels, clamped
 * at the edges (as the pass's sampler clamps a model's pictures). A
 * picture made smaller loses detail as a mipmap would; made larger it is
 * only smoothed.
 * ============================================================================= */

#include "render3d/depth3d_gltf.h"

#include <SDL3/SDL.h>

_Static_assert((int)GLTF_MODEL_MAX_VERTICES == (int)DEPTH3_MODEL_MAX_VERTICES, "a part read is a part the pass takes");
_Static_assert((int)GLTF_MODEL_MAX_INDICES == (int)DEPTH3_MODEL_MAX_INDICES, "a part read is a part the pass takes");
_Static_assert((int)DEPTH3_GLTF_MAX_PICTURE <= (int)DEPTH3_MATERIAL_MAX_SIZE, "a picture the pass takes");
_Static_assert(sizeof(GltfSkinMatrix) == sizeof(Skin3Matrix), "a pose's matrices are the frame's rows, three a joint");
_Static_assert((int)GLTF_MODEL_MAX_JOINTS <= (int)SKIN3_MAX_POSE_BONES, "a skeleton read is a pose the frame takes");
_Static_assert((int)GLTF_MODEL_MAX_TARGETS == (int)DEPTH3_MODEL_MAX_TARGETS, "a model's targets read are a morph the pass takes");
_Static_assert((int)GLTF_MODEL_TARGET_FLOATS == (int)DEPTH3_MODEL_TARGET_FLOATS, "a part's deltas are the morph's, as they are");

/* ---- Pictures and numbers ------------------------------------------------------- */

/* The picture in 'slot' of 'mat', or NULL when the slot is empty. */
static const GltfModelPicture *picture_of(const GltfModelMaterial *mat, GltfSlot slot)
{
    if (mat == NULL) return NULL;
    const GltfModelPicture *p = &mat->picture[slot];
    return p->pixels != NULL && p->width > 0 && p->height > 0 ? p : NULL;
}

Uint32 depth3_gltf_picture_size(const GltfModelMaterial *mat)
{
    Uint32 size = DEPTH3_GLTF_MIN_PICTURE, longer = 0;
    for (int k = 0; k < GLTF_SLOTS; k++) {
        const GltfModelPicture *p = picture_of(mat, (GltfSlot)k);
        if (p != NULL) longer = SDL_max(longer, SDL_max(p->width, p->height));
    }
    while (size < longer && size < DEPTH3_GLTF_MAX_PICTURE) size *= 2u;
    return size;
}

static Uint8 to_byte(float v)
{
    return (Uint8)(SDL_clamp(v, 0.0f, 255.0f) + 0.5f);
}

/* Channel 'c' of picture 'p' at the target texel (x, y) of a 'size' square:
 * the source read at its own texel centres, bilinear, clamped at the edges
 * (0..255); 'none' where there is no picture. */
static float sample(const GltfModelPicture *p, Uint32 x, Uint32 y, Uint32 size, int c, float none)
{
    if (p == NULL) return none;
    const int w = (int)p->width, h = (int)p->height;
    const float fx = ((float)x + 0.5f) / (float)size * (float)w - 0.5f, fy = ((float)y + 0.5f) / (float)size * (float)h - 0.5f;
    const float sx = SDL_clamp(fx, 0.0f, (float)(w - 1)), sy = SDL_clamp(fy, 0.0f, (float)(h - 1));
    const int x0 = (int)sx, y0 = (int)sy, x1 = SDL_min(x0 + 1, w - 1), y1 = SDL_min(y0 + 1, h - 1);
    const float ax = sx - (float)x0, ay = sy - (float)y0;
    const Uint8 *px = p->pixels;
    const float top = (float)px[(y0 * w + x0) * 4 + c] * (1.0f - ax) + (float)px[(y0 * w + x1) * 4 + c] * ax;
    const float bottom = (float)px[(y1 * w + x0) * 4 + c] * (1.0f - ax) + (float)px[(y1 * w + x1) * 4 + c] * ax;
    return top * (1.0f - ay) + bottom * ay;
}

/* A glTF normal picture's texel (r, g, b: x, y, z as 0..255 for -1..1) as
 * the pass's two lean bytes: made length 1, x as it is, y turned round (the
 * header's two conventions). */
static void lean_bytes(float r, float g, float b, Uint8 *out)
{
    float n[3] = { r / 255.0f * 2.0f - 1.0f, g / 255.0f * 2.0f - 1.0f, b / 255.0f * 2.0f - 1.0f };
    const float len = SDL_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len > 1e-6f) {
        for (int k = 0; k < 3; k++) n[k] /= len;
    } else {
        n[0] = n[1] = 0.0f;   /* a texel of no direction: no lean */
    }
    out[0] = depth3_model_lean_byte(n[0]);
    out[1] = depth3_model_lean_byte(-n[1]);
}

bool depth3_gltf_has_finish(const GltfModelMaterial *mat)
{
    return picture_of(mat, GLTF_SLOT_NORMAL) != NULL || picture_of(mat, GLTF_SLOT_METAL_ROUGH) != NULL;
}

bool depth3_gltf_has_light(const GltfModelMaterial *mat)
{
    return picture_of(mat, GLTF_SLOT_EMISSIVE) != NULL || picture_of(mat, GLTF_SLOT_OCCLUSION) != NULL;
}

void depth3_gltf_pictures(const GltfModelMaterial *mat, Uint32 size, Uint8 *colour, Uint8 *finish, Uint8 *light)
{
    const GltfModelPicture *base = picture_of(mat, GLTF_SLOT_BASE), *mr = picture_of(mat, GLTF_SLOT_METAL_ROUGH);
    const GltfModelPicture *normal = picture_of(mat, GLTF_SLOT_NORMAL), *occ = picture_of(mat, GLTF_SLOT_OCCLUSION);
    const GltfModelPicture *glow = picture_of(mat, GLTF_SLOT_EMISSIVE);
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const size_t at = ((size_t)y * size + x) * 4u;
            for (int c = 0; c < 4; c++) colour[at + c] = to_byte(sample(base, x, y, size, c, 255.0f));
            if (finish != NULL) {
                if (normal != NULL) {
                    lean_bytes(sample(normal, x, y, size, 0, 128.0f), sample(normal, x, y, size, 1, 128.0f),
                               sample(normal, x, y, size, 2, 255.0f), &finish[at]);
                } else {
                    finish[at] = finish[at + 1] = 128;   /* no lean */
                }
                finish[at + 2] = to_byte(sample(mr, x, y, size, 1, 255.0f));   /* glTF: roughness in G ... */
                finish[at + 3] = to_byte(sample(mr, x, y, size, 2, 255.0f));   /* ... metalness in B */
            }
            if (light != NULL) {
                for (int c = 0; c < 3; c++) light[at + c] = to_byte(sample(glow, x, y, size, c, 255.0f));
                light[at + 3] = to_byte(sample(occ, x, y, size, 0, 255.0f));   /* glTF: occlusion in R */
            }
        }
    }
}

/* A glTF wrap as the pass's. */
static Depth3Wrap wrap_of(GltfWrap w)
{
    return w == GLTF_WRAP_CLAMP ? DEPTH3_WRAP_CLAMP : w == GLTF_WRAP_MIRROR ? DEPTH3_WRAP_MIRROR : DEPTH3_WRAP_REPEAT;
}

void depth3_gltf_material_numbers(const GltfModelMaterial *mat, Depth3Material *out)
{
    static const GltfModelMaterial WHITE = {   /* a part with no material: white, a rough dielectric */
        .base_color = { 1.0f, 1.0f, 1.0f, 1.0f }, .metallic = 0.0f, .roughness = 1.0f, .emissive_strength = 1.0f,
        .normal_scale = 1.0f, .occlusion_strength = 1.0f, .alpha_cutoff = 0.5f,
    };
    const GltfModelMaterial *m = mat != NULL ? mat : &WHITE;
    for (int k = 0; k < 4; k++) out->base[k] = m->base_color[k];
    out->metallic = m->metallic;
    out->roughness = m->roughness;
    out->relief = m->normal_scale;
    out->occlusion = m->occlusion_strength;
    for (int k = 0; k < 3; k++) out->glow[k] = m->emissive[k] * m->emissive_strength;
    out->alpha = m->alpha == GLTF_ALPHA_MASK ? DEPTH3_ALPHA_MASK : m->alpha == GLTF_ALPHA_BLEND ? DEPTH3_ALPHA_BLEND
                                                                                              : DEPTH3_ALPHA_OPAQUE;
    out->cutoff = m->alpha_cutoff;
    out->double_sided = m->double_sided;
    /* The sampler: the base colour picture's (or the first picture there): one a material in the pass. */
    out->wrap_u = out->wrap_v = DEPTH3_WRAP_REPEAT;   /* glTF's default */
    for (int k = 0; k < GLTF_SLOTS; k++) {
        const GltfModelPicture *p = picture_of(mat, (GltfSlot)k);
        if (p == NULL) continue;
        out->wrap_u = wrap_of(p->wrap_u);
        out->wrap_v = wrap_of(p->wrap_v);
        break;
    }
}

/* ---- Set-up --------------------------------------------------------------------- */

/* Material 'i' of 'g' from 'mat' (NULL: the white one). False (logged by the pass) when it cannot be made. */
static bool make_material(Depth3Gltf *g, int i, Depth3 *d, const GltfModelMaterial *mat)
{
    const Uint32 size = depth3_gltf_picture_size(mat);
    const size_t bytes = (size_t)size * size * 4u;
    const bool finishes = depth3_gltf_has_finish(mat), lights = depth3_gltf_has_light(mat);
    Uint8 *colour = SDL_malloc(bytes);   /* at set-up only: freed below */
    Uint8 *finish = finishes ? SDL_malloc(bytes) : NULL, *light = lights ? SDL_malloc(bytes) : NULL;
    bool ok = colour != NULL && (finish != NULL) == finishes && (light != NULL) == lights;
    if (ok) {
        depth3_gltf_pictures(mat, size, colour, finish, light);
        const Depth3ModelPictures px = { .size = size, .colour = colour, .finish = finish, .light = light };
        ok = depth3_material_init(&g->materials[i], d, &px);
        if (ok) depth3_gltf_material_numbers(mat, &g->materials[i]);
    }
    SDL_free(colour);
    SDL_free(finish);
    SDL_free(light);
    return ok;
}

/* Part 'i' of 'g' from 'part'. */
static bool make_part(Depth3Gltf *g, int i, Depth3 *d, const GltfModelPart *part)
{
    Depth3ModelVertex *v = SDL_calloc(part->vertex_count, sizeof *v);   /* at set-up only: freed below */
    if (v == NULL) return false;
    for (Uint32 k = 0; k < part->vertex_count; k++) {
        const GltfModelVertex *in = &part->vertices[k];
        v[k].x = in->position[0]; v[k].y = in->position[1]; v[k].z = in->position[2];
        v[k].nx = in->normal[0]; v[k].ny = in->normal[1]; v[k].nz = in->normal[2];
        v[k].u = in->uv[0]; v[k].v = in->uv[1];
        v[k].tx = in->tangent[0]; v[k].ty = in->tangent[1]; v[k].tz = in->tangent[2];
        v[k].tw = -in->tangent[3];   /* glTF's bitangent points up its pictures, the pass's down (the header) */
        for (int c = 0; part->colours && c < 4; c++) v[k].colour[c] = (Uint8)(SDL_clamp(in->color[c], 0.0f, 1.0f) * 255.0f + 0.5f);
    }
    if (!part->tangents) depth3_model_tangents(v, part->vertex_count, part->indices, part->index_count);
    bool ok = depth3_model_init(&g->parts[i], d, v, part->vertex_count, part->indices, part->index_count);
    SDL_free(v);
    if (ok && part->targets != NULL && g->target_count > 0) {   /* the same layout: handed over as it is */
        ok = depth3_model_morph_init(&g->morphs[i], d, &g->parts[i], part->targets, g->target_count);
    }
    if (!ok || !part->skinned) return ok;
    Depth3ModelSkinVertex *w = SDL_malloc(part->vertex_count * sizeof *w);   /* at set-up only: freed below */
    ok = w != NULL;
    for (Uint32 k = 0; ok && k < part->vertex_count; k++) {
        const GltfModelVertex *in = &part->vertices[k];
        const int joints[4] = { in->joints[0], in->joints[1], in->joints[2], in->joints[3] };
        w[k] = depth3_model_skin_weights(joints, in->weights);
    }
    ok = ok && depth3_model_skin_init(&g->skins[i], d, &g->parts[i], w);
    SDL_free(w);
    return ok;
}

/* The sphere round every part, from the model's box. */
static void model_sphere(Depth3Gltf *g, const GltfModel *m)
{
    const Vec3 lo = vec3(m->min[0], m->min[1], m->min[2]), hi = vec3(m->max[0], m->max[1], m->max[2]);
    g->centre = vec3_scale(vec3_add(lo, hi), 0.5f);
    g->radius = vec3_length(vec3_sub(hi, g->centre));
}

bool depth3_gltf_init(Depth3Gltf *g, Depth3 *d, const GltfModel *m)
{
    SDL_memset(g, 0, sizeof *g);
    if (d == NULL || m == NULL || m->part_count < 1) {
        SDL_Log("depth3: a glTF model needs a pass and at least one part");
        return false;
    }
    const int materials = m->material_count + 1;   /* the model's, and a white one */
    g->parts = SDL_calloc((size_t)m->part_count, sizeof *g->parts);
    g->materials = SDL_calloc((size_t)materials, sizeof *g->materials);
    g->material_of = SDL_calloc((size_t)m->part_count, sizeof *g->material_of);
    g->skins = SDL_calloc((size_t)m->part_count, sizeof *g->skins);   /* zeroed: a still part's is "none" */
    g->morphs = SDL_calloc((size_t)m->part_count, sizeof *g->morphs);
    g->joint_count = m->joint_count;
    g->target_count = SDL_clamp(m->target_count, 0, DEPTH3_MODEL_MAX_TARGETS);
    for (int t = 0; t < g->target_count; t++) {
        g->rest_weights[t] = m->target_weights[t];
        g->rest_morphed = g->rest_morphed || m->target_weights[t] != 0.0f;
    }
    bool ok = g->parts != NULL && g->materials != NULL && g->material_of != NULL && g->skins != NULL && g->morphs != NULL;
    for (int i = 0; ok && i < materials; i++) {
        ok = make_material(g, i, d, i < m->material_count ? &m->materials[i] : NULL);
        if (ok) g->material_count = i + 1;   /* counted as made: the release frees exactly these */
    }
    for (int i = 0; ok && i < m->part_count; i++) {
        ok = make_part(g, i, d, &m->parts[i]);
        g->part_count = i + 1;   /* counted made or not: a half-made part (zeroed where it failed) is released safely */
        const int mat = m->parts[i].material;
        g->material_of[i] = mat >= 0 && mat < m->material_count ? mat : m->material_count;
    }
    if (!ok) {
        SDL_Log("depth3: a glTF model could not be made on the pass");
        depth3_gltf_release(g);
        return false;
    }
    model_sphere(g, m);
    return true;
}

/* ---- Each frame ----------------------------------------------------------------- */

void depth3_gltf_draw(Depth3 *d, const Depth3Gltf *g, const Depth3Instance *in)
{
    if (g->rest_morphed) {   /* the file's own shape at rest is a morphed one */
        depth3_gltf_draw_posed(d, g, in, 0, g->rest_weights);
        return;
    }
    for (int i = 0; i < g->part_count; i++) depth3_model_draw(d, &g->parts[i], &g->materials[g->material_of[i]], in);
}

Uint32 depth3_gltf_put_pose(Depth3 *d, const GltfModel *m, const GltfPose *pose)
{
    GltfMatrix world[GLTF_MODEL_MAX_JOINTS];      /* 8 KB ... */
    GltfSkinMatrix skin[GLTF_MODEL_MAX_JOINTS];   /* ... and 6 KB, on the stack for the call */
    const int n = gltf_pose_world(m, pose, world, GLTF_MODEL_MAX_JOINTS);
    if (n < 1 || gltf_pose_skin(m, world, skin, GLTF_MODEL_MAX_JOINTS) != n) {
        if (d->skin != NULL) (void)skin3_put_pose(d, NULL, 0);   /* counted as dropped */
        return 0;
    }
    /* A GltfSkinMatrix is a Skin3Matrix's twelve floats in its order (checked above when compiled). */
    return skin3_put_pose(d, (const Skin3Matrix *)(const void *)skin, n);
}

void depth3_gltf_draw_posed(Depth3 *d, const Depth3Gltf *g, const Depth3Instance *in, Uint32 pose, const float *weights)
{
    const bool morphed = weights != NULL && g->target_count > 0;
    const Uint32 w = morphed ? depth3_model_morph_put(d, weights, g->target_count) : 0;   /* once: every part shares them */
    for (int i = 0; i < g->part_count; i++) {
        const Depth3Material *mat = &g->materials[g->material_of[i]];
        const bool bent = pose != 0 && g->skins[i].vertices != NULL;
        if (morphed && g->morphs[i].deltas != NULL) {
            depth3_model_draw_morphed(d, &g->parts[i], &g->morphs[i], w, bent ? &g->skins[i] : NULL, pose, mat, in);
        } else if (bent) {
            depth3_model_draw_skinned(d, &g->parts[i], &g->skins[i], mat, in, pose);
        } else {
            depth3_model_draw(d, &g->parts[i], mat, in);
        }
    }
}

void depth3_gltf_release(Depth3Gltf *g)
{
    for (int i = 0; g->skins != NULL && i < g->part_count; i++) depth3_model_skin_release(&g->skins[i]);
    for (int i = 0; g->morphs != NULL && i < g->part_count; i++) depth3_model_morph_release(&g->morphs[i]);
    for (int i = 0; g->parts != NULL && i < g->part_count; i++) depth3_model_release(&g->parts[i]);
    for (int i = 0; g->materials != NULL && i < g->material_count; i++) depth3_material_release(&g->materials[i]);
    SDL_free(g->parts);
    SDL_free(g->materials);
    SDL_free(g->material_of);
    SDL_free(g->skins);
    SDL_free(g->morphs);
    SDL_memset(g, 0, sizeof *g);
}
