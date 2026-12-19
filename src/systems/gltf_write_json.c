/* =============================================================================
 * systems/gltf_write_json.c: the JSON chunk of a .glb (see gltf_write.h)
 *
 * The JSON says what the BIN chunk's bytes are. Everything in it follows
 * from the description (GltfDesc), except the POSITION accessors' min and
 * max (known once every vertex is written) and each channel's times' min
 * and max (read from the borrowed times at gltf_end). So it is printed
 * twice: once with those numbers at their widest ('worst', -FLT_MAX:
 * "-3.40282347e+38", 15 characters) to size the room gltf_begin keeps for
 * it, once with the true ones at gltf_end. The targets' POSITION min and
 * max are read from the borrowed deltas at gltf_end too. Any other number
 * is the same in both printings.
 *
 * NUMBERING. glTF refers to things by their place in their array:
 *   - nodes:        0 the mesh (skinned by skin 0 with a skin), 1 + j joint j;
 *   - buffer views: 2p primitive p's vertices, 2p + 1 its numbers; then the
 *                   inverse bind matrices; then 2 a channel (times, values);
 *                   then 1 a primitive's target (its deltas, 24 bytes a
 *                   vertex), primitive after primitive; then 1 a picture;
 *   - accessors:    primitive p's, 'per' of them (position, normal, colour,
 *                   uv, joints, weights, tangent: those written; its
 *                   numbers last);
 *                   then the inverse bind matrices; then 2 a channel; then
 *                   2 a primitive's target (its POSITION and NORMAL deltas);
 *   - textures, samplers and images: one each a picture, the same number.
 * With none of the extras asked for, the text is exactly what it was before
 * they existed: every piece is printed as it was, and the extras only add
 * pieces when asked for (tests/test_gltf_write.c reads such a file back).
 * ============================================================================= */

#include "systems/gltf_write_internal.h"

#include <float.h>   /* FLT_MAX */
#include <stdarg.h>  /* va_list */
#include <stdio.h>   /* vsnprintf: "%.9g" as the C library prints it */
#include <SDL3/SDL.h>

/* Text appended to a fixed buffer; 'over' once it did not fit. */
typedef struct Json {
    char  *text;   /* BORROWED: the caller's buffer */
    size_t size, used;
    bool   over;
} Json;

static void put(Json *j, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(2);
static void put(Json *j, const char *fmt, ...)
{
    if (j->over) return;
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(j->text + j->used, j->size - j->used, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= j->size - j->used) {
        j->over = true;
        return;
    }
    j->used += (size_t)n;
}

/* 'n' numbers as a JSON array, after ',"name":'. */
static void put_floats(Json *j, const char *name, const float *v, int n)
{
    put(j, ",\"%s\":[", name);
    for (int i = 0; i < n; i++) put(j, "%s%.9g", i == 0 ? "" : ",", (double)v[i]);
    put(j, "]");
}

/* A name inside JSON quotes: a '"', '\\' or control character becomes '?'
 * (so no name can break the JSON), at most GLTF_NAME_MAX - 1 characters. */
static void put_quoted(Json *j, const char *name)
{
    char safe[GLTF_NAME_MAX];
    size_t n = 0;
    for (; name[n] != '\0' && n + 1 < sizeof safe; n++) {
        const char c = name[n];
        safe[n] = (c == '"' || c == '\\' || (unsigned char)c < 0x20u || c == 0x7F) ? '?' : c;
    }
    safe[n] = '\0';
    put(j, "\"%s\"", safe);
}

/* '"name":' and the name, quoted. */
static void put_name(Json *j, const char *name)
{
    put(j, "\"name\":");
    put_quoted(j, name);
}

/* ---- The layout, shared with gltf_write.c ---------------------------------- */

GltfLayout gltf_layout(const GltfDesc *d)
{
    GltfLayout l = { 0, 0, 0, 0, 0, 24 };   /* position and normal: 24 bytes */
    if (d->color) { l.color = l.stride; l.stride += 4; }
    if (d->uv) { l.uv = l.stride; l.stride += 8; }
    if (d->skin) {
        l.joints = l.stride; l.stride += 4;
        l.weights = l.stride; l.stride += 16;
    }
    if (d->tangent) { l.tangent = l.stride; l.stride += 16; }   /* last: the layout before it is as it was */
    return l;
}

Uint32 gltf_channel_floats(const GltfDesc *d, const GltfChannel *c)
{
    const Uint32 n = c->target == GLTF_TARGET_WEIGHTS ? (Uint32)d->targets : c->target == GLTF_TARGET_ROTATION ? 4u : 3u;
    return c->interpolation == GLTF_INTERP_CUBIC ? 3u * n : n;
}

Uint64 gltf_primitives_length(const GltfDesc *d)
{
    const Uint32 stride = gltf_layout(d).stride;
    Uint64 n = 0;
    for (int p = 0; p < d->primitives; p++) n += (Uint64)d->vertices[p] * stride + (Uint64)d->indices[p] * 4u;
    return n;
}

Uint64 gltf_tail_length(const GltfDesc *d)
{
    Uint64 n = d->skin ? (Uint64)d->joints * 64u : 0u;
    for (int c = 0; c < d->channels; c++) {
        const GltfChannel *ch = &d->channel[c];
        n += (Uint64)ch->keys * 4u + (Uint64)ch->keys * gltf_channel_floats(d, ch) * 4u;
    }
    for (int p = 0; p < d->primitives; p++) n += (Uint64)d->vertices[p] * GLTF_TARGET_FLOATS * 4u * (Uint64)d->targets;
    for (int k = 0; k < d->pictures; k++) n += ((Uint64)d->picture[k].bytes + 3u) & ~(Uint64)3u;   /* each padded to a multiple of 4 */
    return n;
}

/* ---- Pieces of the JSON ------------------------------------------------------ */

/* Accessors a primitive has. */
static int per_primitive(const GltfDesc *d)
{
    return 3 + (d->color ? 1 : 0) + (d->uv ? 1 : 0) + (d->skin ? 2 : 0) + (d->tangent ? 1 : 0);
}

/* Primitive 'p''s morph targets (their accessors from 'first'), and after
 * the last primitive the mesh's default weights and the targets' names. */
static void put_targets(Json *j, const GltfDesc *d, int p, int first)
{
    if (d->targets == 0) return;
    put(j, ",\"targets\":[");
    for (int t = 0; t < d->targets; t++) {
        const int a = first + 2 * (p * d->targets + t);
        put(j, "%s{\"POSITION\":%d,\"NORMAL\":%d}", t == 0 ? "" : ",", a, a + 1);
    }
    put(j, "]");
}

static void put_mesh_weights(Json *j, const GltfDesc *d)
{
    if (d->targets == 0) return;
    put_floats(j, "weights", d->target_weight, d->targets);
    put(j, ",\"extras\":{\"targetNames\":[");
    for (int t = 0; t < d->targets; t++) {
        put(j, "%s", t == 0 ? "" : ",");
        put_quoted(j, d->target_name[t]);
    }
    put(j, "]}");
}

/* The scene's nodes, the nodes, and the mesh's primitives ('first_target':
 * the first target accessor). */
static void put_nodes_and_mesh(Json *j, const GltfDesc *d, int first_target)
{
    put(j, "\"scene\":0,\"scenes\":[{\"nodes\":[0");
    for (int k = 0; d->skin && k < d->joints; k++) {
        if (d->joint[k].parent < 0) put(j, ",%d", 1 + k);   /* each root joint is in the scene */
    }
    put(j, "]}],\"nodes\":[{\"mesh\":0%s}", d->skin ? ",\"skin\":0" : "");
    for (int k = 0; d->skin && k < d->joints; k++) {
        const GltfJoint *jt = &d->joint[k];
        put(j, ",{");
        put_name(j, jt->name);
        put_floats(j, "translation", jt->translation, 3);
        put_floats(j, "rotation", jt->rotation, 4);
        put_floats(j, "scale", jt->scale, 3);
        bool first = true;
        for (int c = k + 1; c < d->joints; c++) {   /* children come after their parent */
            if (d->joint[c].parent != k) continue;
            put(j, "%s%d", first ? ",\"children\":[" : ",", 1 + c);
            first = false;
        }
        put(j, "%s}", first ? "" : "]");
    }
    put(j, "],\"meshes\":[{\"primitives\":[");
    const int per = per_primitive(d);
    for (int p = 0; p < d->primitives; p++) {
        const int a = p * per;
        int next = a + 2;
        put(j, "%s{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d", p == 0 ? "" : ",", a, a + 1);
        if (d->color) put(j, ",\"COLOR_0\":%d", next++);
        if (d->uv) put(j, ",\"TEXCOORD_0\":%d", next++);
        if (d->skin) {
            put(j, ",\"JOINTS_0\":%d,\"WEIGHTS_0\":%d", next, next + 1);
            next += 2;
        }
        if (d->tangent) put(j, ",\"TANGENT\":%d", next++);
        put(j, "},\"indices\":%d,\"mode\":%d", next, GLTF_W_TRIANGLES);
        if (d->materials) put(j, ",\"material\":%d", p);
        put_targets(j, d, p, first_target);
        put(j, "}");
    }
    put(j, "]");
    put_mesh_weights(j, d);
    put(j, "}]");
}

/* A material's picture in 'slot' as a texture reference (',"name":{"index":k' and, open, what follows). */
static bool put_texture(Json *j, const GltfMaterial *m, GltfSlot slot, const char *name)
{
    if (m->picture[slot] == 0) return false;
    put(j, ",\"%s\":{\"index\":%d", name, m->picture[slot] - 1);
    return true;
}

/* Material 'm': glTF's metallic-roughness block, then what is not its default. */
static void put_material(Json *j, const GltfMaterial *m, bool first)
{
    float c[4];
    for (int k = 0; k < 4; k++) c[k] = SDL_clamp(m->base_color[k], 0.0f, 1.0f);   /* glTF: 0..1 */
    put(j, "%s{\"pbrMetallicRoughness\":{\"baseColorFactor\":[%.9g,%.9g,%.9g,%.9g]", first ? "" : ",",
        (double)c[0], (double)c[1], (double)c[2], (double)c[3]);
    if (put_texture(j, m, GLTF_SLOT_BASE, "baseColorTexture")) put(j, "}");
    put(j, ",\"metallicFactor\":%.9g,\"roughnessFactor\":%.9g", (double)SDL_clamp(m->metallic, 0.0f, 1.0f),
        (double)SDL_clamp(m->roughness, 0.0f, 1.0f));
    if (put_texture(j, m, GLTF_SLOT_METAL_ROUGH, "metallicRoughnessTexture")) put(j, "}");
    put(j, "}");
    if (put_texture(j, m, GLTF_SLOT_NORMAL, "normalTexture")) put(j, ",\"scale\":%.9g}", (double)m->normal_scale);
    if (put_texture(j, m, GLTF_SLOT_OCCLUSION, "occlusionTexture")) put(j, ",\"strength\":%.9g}", (double)m->occlusion_strength);
    if (put_texture(j, m, GLTF_SLOT_EMISSIVE, "emissiveTexture")) put(j, "}");
    if (m->emissive[0] != 0.0f || m->emissive[1] != 0.0f || m->emissive[2] != 0.0f) {
        float e[3];
        for (int k = 0; k < 3; k++) e[k] = SDL_clamp(m->emissive[k], 0.0f, 1.0f);
        put_floats(j, "emissiveFactor", e, 3);
    }
    if (m->alpha == GLTF_ALPHA_MASK) put(j, ",\"alphaMode\":\"MASK\",\"alphaCutoff\":%.9g", (double)m->alpha_cutoff);
    if (m->alpha == GLTF_ALPHA_BLEND) put(j, ",\"alphaMode\":\"BLEND\"");
    if (m->double_sided) put(j, ",\"doubleSided\":true");
    if (m->emissive_strength > 1.0f) {
        put(j, ",\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":%.9g}}", (double)m->emissive_strength);
    }
    put(j, "}");
}

/* glTF's number for a wrap: REPEAT, CLAMP_TO_EDGE, MIRRORED_REPEAT (OpenGL's). */
static int wrap_code(GltfWrap w)
{
    return w == GLTF_WRAP_CLAMP ? 33071 : w == GLTF_WRAP_MIRROR ? 33648 : 10497;
}

/* The materials, and the pictures they read (a texture, a sampler and an image a picture; a sampler that
 * repeats both ways, glTF's default, is written as {}). */
static void put_materials(Json *j, const GltfDesc *d, int image_view)
{
    if (!d->materials) return;
    put(j, ",\"materials\":[");
    for (int p = 0; p < d->primitives; p++) put_material(j, &d->material[p], p == 0);
    put(j, "]");
    if (d->pictures == 0) return;
    put(j, ",\"textures\":[");
    for (int k = 0; k < d->pictures; k++) put(j, "%s{\"source\":%d,\"sampler\":%d}", k == 0 ? "" : ",", k, k);
    put(j, "],\"samplers\":[");
    for (int k = 0; k < d->pictures; k++) {
        const GltfPicture *pic = &d->picture[k];
        if (pic->wrap_u == GLTF_WRAP_REPEAT && pic->wrap_v == GLTF_WRAP_REPEAT) {
            put(j, "%s{}", k == 0 ? "" : ",");
        } else {
            put(j, "%s{\"wrapS\":%d,\"wrapT\":%d}", k == 0 ? "" : ",", wrap_code(pic->wrap_u), wrap_code(pic->wrap_v));
        }
    }
    put(j, "],\"images\":[");
    for (int k = 0; k < d->pictures; k++) {
        put(j, "%s{\"bufferView\":%d,\"mimeType\":\"image/png\"}", k == 0 ? "" : ",", image_view + k);
    }
    put(j, "]");
}

/* The extensions the file uses (glTF asks for them to be listed), after the asset. */
static void put_extensions_used(Json *j, const GltfDesc *d)
{
    bool strength = false;
    for (int p = 0; d->materials && p < d->primitives; p++) strength = strength || d->material[p].emissive_strength > 1.0f;
    if (strength) put(j, "\"extensionsUsed\":[\"KHR_materials_emissive_strength\"],");
}

/* The skin and the animations. */
static void put_skin_and_clips(Json *j, const GltfDesc *d, int ibm_accessor, int first_channel_accessor)
{
    if (d->skin) {
        put(j, ",\"skins\":[{\"inverseBindMatrices\":%d,\"joints\":[", ibm_accessor);
        for (int k = 0; k < d->joints; k++) put(j, "%s%d", k == 0 ? "" : ",", 1 + k);
        put(j, "]}]");
    }
    if (d->clips == 0) return;
    static const char *const PATHS[4] = { "translation", "rotation", "scale", "weights" };
    static const char *const INTERPS[3] = { "LINEAR", "STEP", "CUBICSPLINE" };
    put(j, ",\"animations\":[");
    for (int k = 0; k < d->clips; k++) {
        put(j, "%s{", k == 0 ? "" : ",");
        put_name(j, d->clip_name[k]);
        put(j, ",\"samplers\":[");
        int n = 0;
        for (int c = 0; c < d->channels; c++) {
            const GltfChannel *ch = &d->channel[c];
            if (ch->clip != k) continue;
            const int a = first_channel_accessor + 2 * c;
            put(j, "%s{\"input\":%d,\"output\":%d,\"interpolation\":\"%s\"}", n++ == 0 ? "" : ",", a, a + 1,
                INTERPS[ch->interpolation]);
        }
        put(j, "],\"channels\":[");
        n = 0;
        for (int c = 0; c < d->channels; c++) {
            const GltfChannel *ch = &d->channel[c];
            if (ch->clip != k) continue;
            const int node = ch->target == GLTF_TARGET_WEIGHTS ? 0 : 1 + ch->joint;   /* the weights: the mesh's node */
            put(j, "%s{\"sampler\":%d,\"target\":{\"node\":%d,\"path\":\"%s\"}}", n == 0 ? "" : ",", n, node,
                PATHS[ch->target]);
            n++;
        }
        put(j, "]}");
    }
    put(j, "]");
}

/* A buffer view with no target (the skin's and the animations' blocks, a picture). */
static void put_plain_view(Json *j, Uint64 offset, Uint64 bytes)
{
    put(j, ",{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu}", (unsigned long long)offset, (unsigned long long)bytes);
}

/* Every buffer view, in the order of the numbering above. */
static void put_views(Json *j, const GltfWriter *w)
{
    const GltfDesc *d = &w->desc;
    const Uint32 stride = gltf_layout(d).stride;
    Uint64 offset = 0;
    put(j, ",\"bufferViews\":[");
    for (int p = 0; p < d->primitives; p++) {
        const Uint64 vbytes = (Uint64)d->vertices[p] * stride;
        put(j, "%s{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu,\"byteStride\":%u,\"target\":%d}", p == 0 ? "" : ",",
            (unsigned long long)offset, (unsigned long long)vbytes, (unsigned)stride, GLTF_W_ARRAY_BUFFER);
        put(j, ",{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu,\"target\":%d}", (unsigned long long)(offset + vbytes),
            (unsigned long long)d->indices[p] * 4ull, GLTF_W_ELEMENT_ARRAY_BUFFER);
        offset += vbytes + (Uint64)d->indices[p] * 4u;
    }
    if (d->skin) {
        put_plain_view(j, offset, (Uint64)d->joints * 64u);
        offset += (Uint64)d->joints * 64u;
    }
    for (int c = 0; c < d->channels; c++) {
        const GltfChannel *ch = &d->channel[c];
        const Uint64 values = (Uint64)ch->keys * gltf_channel_floats(d, ch) * 4u;
        put_plain_view(j, offset, (Uint64)ch->keys * 4u);
        put_plain_view(j, offset + (Uint64)ch->keys * 4u, values);
        offset += (Uint64)ch->keys * 4u + values;
    }
    for (int p = 0; p < d->primitives; p++) {
        for (int t = 0; t < d->targets; t++) {   /* a target's deltas: interleaved, as the vertices are */
            const Uint64 bytes = (Uint64)d->vertices[p] * GLTF_TARGET_FLOATS * 4u;
            put(j, ",{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu,\"byteStride\":%d}", (unsigned long long)offset,
                (unsigned long long)bytes, GLTF_TARGET_FLOATS * 4);
            offset += bytes;
        }
    }
    for (int k = 0; k < d->pictures; k++) {
        put_plain_view(j, offset, d->picture[k].bytes);
        offset += ((Uint64)d->picture[k].bytes + 3u) & ~(Uint64)3u;
    }
    put(j, "]");
}

/* Primitive 'p's accessors: position (with its min and max), normal, then
 * those asked for, then its vertex numbers. */
static void put_primitive_accessors(Json *j, const GltfWriter *w, int p, bool worst)
{
    static const float WIDEST[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
    const GltfDesc *d = &w->desc;
    const GltfLayout l = gltf_layout(d);
    const unsigned n = (unsigned)d->vertices[p];
    put(j, "%s{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"", p == 0 ? "" : ",",
        2 * p, GLTF_W_FLOAT, n);
    put_floats(j, "min", worst ? WIDEST : w->min[p], 3);
    put_floats(j, "max", worst ? WIDEST : w->max[p], 3);
    put(j, "},{\"bufferView\":%d,\"byteOffset\":12,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"}", 2 * p, GLTF_W_FLOAT, n);
    if (d->color) {
        put(j, ",{\"bufferView\":%d,\"byteOffset\":%u,\"componentType\":%d,\"normalized\":true,\"count\":%u,\"type\":\"VEC4\"}",
            2 * p, (unsigned)l.color, GLTF_W_UBYTE, n);
    }
    if (d->uv) {
        put(j, ",{\"bufferView\":%d,\"byteOffset\":%u,\"componentType\":%d,\"count\":%u,\"type\":\"VEC2\"}", 2 * p,
            (unsigned)l.uv, GLTF_W_FLOAT, n);
    }
    if (d->skin) {
        put(j, ",{\"bufferView\":%d,\"byteOffset\":%u,\"componentType\":%d,\"count\":%u,\"type\":\"VEC4\"}", 2 * p,
            (unsigned)l.joints, GLTF_W_UBYTE, n);
        put(j, ",{\"bufferView\":%d,\"byteOffset\":%u,\"componentType\":%d,\"count\":%u,\"type\":\"VEC4\"}", 2 * p,
            (unsigned)l.weights, GLTF_W_FLOAT, n);
    }
    if (d->tangent) {
        put(j, ",{\"bufferView\":%d,\"byteOffset\":%u,\"componentType\":%d,\"count\":%u,\"type\":\"VEC4\"}", 2 * p,
            (unsigned)l.tangent, GLTF_W_FLOAT, n);
    }
    put(j, ",{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":%d,\"count\":%u,\"type\":\"SCALAR\"}", 2 * p + 1,
        GLTF_W_UINT, (unsigned)d->indices[p]);
}

/* The skin's accessor and each channel's two, after the primitives'. */
static void put_tail_accessors(Json *j, const GltfDesc *d, bool worst)
{
    int view = 2 * d->primitives;
    if (d->skin) {
        put(j, ",{\"bufferView\":%d,\"componentType\":%d,\"count\":%d,\"type\":\"MAT4\"}", view++, GLTF_W_FLOAT, d->joints);
    }
    for (int c = 0; c < d->channels; c++) {
        const GltfChannel *ch = &d->channel[c];
        float lo = -FLT_MAX, hi = -FLT_MAX;   /* at their widest, for the room */
        if (!worst) {
            lo = FLT_MAX;
            for (Uint32 k = 0; k < ch->keys; k++) {
                lo = SDL_min(lo, ch->times[k]);
                hi = SDL_max(hi, ch->times[k]);
            }
        }
        put(j, ",{\"bufferView\":%d,\"componentType\":%d,\"count\":%u,\"type\":\"SCALAR\",\"min\":[%.9g],\"max\":[%.9g]}",
            view++, GLTF_W_FLOAT, (unsigned)ch->keys, (double)lo, (double)hi);
        const bool weights = ch->target == GLTF_TARGET_WEIGHTS;   /* glTF: one number an element, keys x targets of them */
        const Uint32 count = (ch->interpolation == GLTF_INTERP_CUBIC ? 3u * ch->keys : ch->keys) * (weights ? (Uint32)d->targets : 1u);
        put(j, ",{\"bufferView\":%d,\"componentType\":%d,\"count\":%u,\"type\":\"%s\"}", view++, GLTF_W_FLOAT, (unsigned)count,
            weights ? "SCALAR" : ch->target == GLTF_TARGET_ROTATION ? "VEC4" : "VEC3");
    }
}

/* Target 't' of primitive 'p''s POSITION deltas' bounds (zeros for a NULL one; 'worst': at their widest). */
static void target_bounds(const GltfDesc *d, int p, int t, bool worst, float *lo, float *hi)
{
    const float *v = d->target_delta[p][t];
    for (int k = 0; k < 3; k++) {
        lo[k] = worst ? -FLT_MAX : (v != NULL ? v[k] : 0.0f);
        hi[k] = worst ? -FLT_MAX : lo[k];
    }
    for (Uint32 i = 1; !worst && v != NULL && i < d->vertices[p]; i++) {
        for (int k = 0; k < 3; k++) {
            lo[k] = SDL_min(lo[k], v[i * GLTF_TARGET_FLOATS + k]);
            hi[k] = SDL_max(hi[k], v[i * GLTF_TARGET_FLOATS + k]);
        }
    }
}

/* Each primitive's targets' two accessors (POSITION with its min and max, NORMAL), after the channels'. */
static void put_target_accessors(Json *j, const GltfDesc *d, bool worst)
{
    int view = 2 * d->primitives + (d->skin ? 1 : 0) + 2 * d->channels;
    for (int p = 0; p < d->primitives; p++) {
        for (int t = 0; t < d->targets; t++, view++) {
            float lo[3], hi[3];
            target_bounds(d, p, t, worst, lo, hi);
            put(j, ",{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"", view,
                GLTF_W_FLOAT, (unsigned)d->vertices[p]);
            put_floats(j, "min", lo, 3);
            put_floats(j, "max", hi, 3);
            put(j, "},{\"bufferView\":%d,\"byteOffset\":12,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"}", view,
                GLTF_W_FLOAT, (unsigned)d->vertices[p]);
        }
    }
}

size_t gltf_make_json(const GltfWriter *w, bool worst, char *out, size_t size)
{
    Json j = { out, size, 0, false };
    const GltfDesc *d = &w->desc;
    const int per = per_primitive(d);
    const int ibm_accessor = d->primitives * per;
    const int first_channel_accessor = ibm_accessor + (d->skin ? 1 : 0);
    const int first_target_accessor = first_channel_accessor + 2 * d->channels;
    const int image_view = 2 * d->primitives + (d->skin ? 1 : 0) + 2 * d->channels + d->primitives * d->targets;
    put(&j, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"%s\"},", w->generator);
    put_extensions_used(&j, d);
    put_nodes_and_mesh(&j, d, first_target_accessor);
    put_materials(&j, d, image_view);
    put_skin_and_clips(&j, d, ibm_accessor, first_channel_accessor);
    put(&j, ",\"buffers\":[{\"byteLength\":%llu}]", (unsigned long long)w->bin_length);
    put_views(&j, w);
    put(&j, ",\"accessors\":[");
    for (int p = 0; p < d->primitives; p++) put_primitive_accessors(&j, w, p, worst);
    put_tail_accessors(&j, d, worst);
    put_target_accessors(&j, d, worst);
    put(&j, "]}");
    return j.over ? 0 : j.used;
}
