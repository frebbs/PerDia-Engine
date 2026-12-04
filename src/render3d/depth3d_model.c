/* =============================================================================
 * render3d/depth3d_model.c: textured models and their materials (see
 * depth3d_model.h)
 *
 * A model's vertices and vertex numbers go to GPU buffers once; a
 * material's two pictures go to textures once, with their mipmaps. Each
 * frame depth3_model_draw appends an entry to the pass's list (a fixed
 * array: the model, the material, whether it casts, the sphere round the
 * copy, and the numbers the shaders are given). depth3_end then asks the
 * culling in which passes each entry may be drawn (depth3_model_prepare)
 * and draws them in the order they were added, ONE DRAW EACH: the copy's
 * place and tint are a small uniform block pushed before its draw, its
 * material's pictures are bound when they differ from the last entry's.
 *
 * The shaders: engine_depth3d_model.vert and .frag in the main pass,
 * engine_shadow3d_model.vert (with the pass's empty shadow fragment shader)
 * into the sun's shadow maps.
 * ============================================================================= */
#include "render3d/depth3d_model.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"
#include "render3d/depth3d_internal.h"

#include <stddef.h>   /* offsetof */

/* The block 'Model' (set 1, binding 1) of engine_depth3d_model.vert and
 * engine_shadow3d_model.vert, member for member (std140: five vec4s;
 * render3d/depth3d_internal.h says why it is checked when the code compiles). */
typedef struct Depth3ModelPlaceUniforms {
    float pos[4];    /* xyz: where the model's origin goes */
    float x[4];      /* xyz: where its axes go */
    float y[4];
    float z[4];
    float tint[4];   /* rgb */
} Depth3ModelPlaceUniforms;
_Static_assert(sizeof(Depth3ModelPlaceUniforms) == 80, "engine_depth3d_model.vert, block Model: 80 bytes");
_Static_assert(offsetof(Depth3ModelPlaceUniforms, tint) == 64, "engine_depth3d_model.vert, block Model: m_tint");

/* The block 'Material' (set 3, binding 1) of engine_depth3d_model.frag. */
typedef struct Depth3ModelMaterialUniforms {
    float shine[4];   /* x: specular, y: gloss, z: glow (the material's times the copy's), w: relief */
} Depth3ModelMaterialUniforms;
_Static_assert(sizeof(Depth3ModelMaterialUniforms) == 16, "engine_depth3d_model.frag, block Material: 16 bytes");

/* One entry of the frame's list. */
typedef struct Depth3ModelItem {
    const Depth3Model       *model;      /* BORROWED until depth3_end */
    const Depth3Material    *material;   /* BORROWED until depth3_end */
    Uint32                   casts;      /* 1: added before depth3_end_casters */
    Uint32                   passes;     /* the passes it is drawn in (bit 0 main, 1 + c shadow map c): depth3_model_prepare */
    float                    sphere[4];  /* x, y, z: the centre of the sphere round it, w: its radius (world) */
    float                    glow;       /* the copy's own (Depth3Instance.glow) */
    Depth3ModelPlaceUniforms place;
} Depth3ModelItem;

/* The pass's model objects. Private: depth3d.h only names the struct. */
struct Depth3ModelPass {
    SDL_GPUGraphicsPipeline *pipeline;          /* OWNED: the main pass's */
    SDL_GPUGraphicsPipeline *shadow_pipeline;   /* OWNED: made with the shadow map (depth3_model_shadow_init) */
    bool                     shadow_failed;     /* it could not be made (logged once): models cast no shadows */
    SDL_GPUSampler          *sampler;           /* OWNED: filtered, mipmapped, clamped at the pictures' edges */
    Depth3ModelItem          items[DEPTH3_MAX_MODEL_DRAWS];
};

/* A surface picture's texel when the game gives none: no lean, no shine, no glow. */
static const Uint8 FLAT_SURFACE[4] = { 128, 128, 0, 0 };
enum { FLAT_SIZE = 4 };   /* the flat surface picture's texels a side */

/* ---- Pure arithmetic --------------------------------------------------------- */

Uint8 depth3_model_lean_byte(float lean)
{
    return (Uint8)(128.0f + SDL_clamp(lean, -1.0f, 1.0f) * 127.0f + 0.5f);
}

static Vec3 vertex_point(const Depth3ModelVertex *v) { return vec3(v->x, v->y, v->z); }
static Vec3 vertex_normal(const Depth3ModelVertex *v) { return vec3(v->nx, v->ny, v->nz); }

/* One triangle's share of its corners' tangents: its tangent (the way u
 * grows across it), as long as its area, added to each corner's tx, ty,
 * tz; and to each corner's tw, +1 or -1: the side v grows there. */
static void add_triangle_tangent(Depth3ModelVertex *a, Depth3ModelVertex *b, Depth3ModelVertex *c)
{
    const Vec3 e1 = vec3_sub(vertex_point(b), vertex_point(a)), e2 = vec3_sub(vertex_point(c), vertex_point(a));
    const float du1 = b->u - a->u, dv1 = b->v - a->v, du2 = c->u - a->u, dv2 = c->v - a->v;
    const float det = du1 * dv2 - du2 * dv1;
    const float area = vec3_length(vec3_cross(e1, e2));
    if (SDL_fabsf(det) < 1e-12f || area < 1e-12f) return;   /* no area in the picture, or none in space */
    /* Solving e1 = T du1 + B dv1, e2 = T du2 + B dv2 for T and B: */
    const Vec3 t = vec3_scale(vec3_sub(vec3_scale(e1, dv2), vec3_scale(e2, dv1)), 1.0f / det);
    const Vec3 bt = vec3_scale(vec3_sub(vec3_scale(e2, du1), vec3_scale(e1, du2)), 1.0f / det);
    const Vec3 share = vec3_scale(vec3_normalise(t, vec3(0.0f, 0.0f, 0.0f)), area);
    Depth3ModelVertex *corner[3] = { a, b, c };
    for (int i = 0; i < 3; i++) {
        Depth3ModelVertex *v = corner[i];
        v->tx += share.x; v->ty += share.y; v->tz += share.z;
        v->tw += vec3_dot(vec3_cross(vertex_normal(v), t), bt) < 0.0f ? -1.0f : 1.0f;
    }
}

void depth3_model_tangents(Depth3ModelVertex *vertices, Uint32 vertex_count, const Uint32 *indices, Uint32 index_count)
{
    if (vertices == NULL || indices == NULL) return;
    for (Uint32 i = 0; i < vertex_count; i++) vertices[i].tx = vertices[i].ty = vertices[i].tz = vertices[i].tw = 0.0f;
    for (Uint32 i = 0; i + 2 < index_count; i += 3) {
        const Uint32 a = indices[i], b = indices[i + 1], c = indices[i + 2];
        if (a >= vertex_count || b >= vertex_count || c >= vertex_count) continue;
        add_triangle_tangent(&vertices[a], &vertices[b], &vertices[c]);
    }
    for (Uint32 i = 0; i < vertex_count; i++) {
        Depth3ModelVertex *v = &vertices[i];
        const Vec3 n = vertex_normal(v), sum = vec3(v->tx, v->ty, v->tz);
        /* Square to the normal (what is left of the sum after its part along n is taken off). */
        const Vec3 flat = vec3_sub(sum, vec3_scale(n, vec3_dot(n, sum)));
        /* No tangent reached it: any direction square to the normal (the axis it leans least along). */
        const Vec3 other = SDL_fabsf(n.x) < 0.9f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 1.0f, 0.0f);
        const Vec3 spare = vec3_normalise(vec3_cross(n, other), vec3(1.0f, 0.0f, 0.0f));
        const Vec3 t = vec3_length(flat) > 1e-9f ? vec3_normalise(flat, spare) : spare;
        v->tx = t.x; v->ty = t.y; v->tz = t.z;
        v->tw = v->tw < 0.0f ? -1.0f : 1.0f;
    }
}

Depth3ModelVertex depth3_model_vertex_placed(const Depth3Instance *in, const Depth3ModelVertex *v)
{
    Depth3ModelVertex out = *v;   /* u, v as they were */
    const Vec3 p = vec3_add(in->pos, vec3_add(vec3_add(vec3_scale(in->x, v->x), vec3_scale(in->y, v->y)),
                                              vec3_scale(in->z, v->z)));
    /* The normal: by the cofactor matrix, its sign kept (depth3_instance_vertex_look explains). */
    const Vec3 c0 = vec3_cross(in->y, in->z), c1 = vec3_cross(in->z, in->x), c2 = vec3_cross(in->x, in->y);
    const float sign = vec3_dot(in->x, c0) < 0.0f ? -1.0f : 1.0f;
    const Vec3 n = vec3_scale(vec3_add(vec3_add(vec3_scale(c0, v->nx), vec3_scale(c1, v->ny)), vec3_scale(c2, v->nz)), sign);
    const Vec3 unit = vec3_normalise(n, vertex_normal(v));
    /* The tangent lies in the surface: moved by the basis itself. */
    const Vec3 t = vec3_add(vec3_add(vec3_scale(in->x, v->tx), vec3_scale(in->y, v->ty)), vec3_scale(in->z, v->tz));
    const Vec3 tangent = vec3_normalise(t, vec3(v->tx, v->ty, v->tz));
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.nx = unit.x; out.ny = unit.y; out.nz = unit.z;
    out.tx = tangent.x; out.ty = tangent.y; out.tz = tangent.z;
    out.tw = v->tw * sign;
    return out;
}

/* The sphere round 'm''s vertices: centred in their box, as wide as the farthest. */
static void model_sphere(Depth3Model *m, const Depth3ModelVertex *vertices, Uint32 n)
{
    Vec3 lo = vertex_point(&vertices[0]), hi = lo;
    for (Uint32 i = 1; i < n; i++) {
        const Vec3 p = vertex_point(&vertices[i]);
        lo = vec3(SDL_min(lo.x, p.x), SDL_min(lo.y, p.y), SDL_min(lo.z, p.z));
        hi = vec3(SDL_max(hi.x, p.x), SDL_max(hi.y, p.y), SDL_max(hi.z, p.z));
    }
    m->centre = vec3_scale(vec3_add(lo, hi), 0.5f);
    float far2 = 0.0f;
    for (Uint32 i = 0; i < n; i++) {
        const Vec3 to = vec3_sub(vertex_point(&vertices[i]), m->centre);
        far2 = SDL_max(far2, vec3_dot(to, to));
    }
    m->radius = SDL_sqrtf(far2) * 1.0001f + 1e-6f;   /* a hair wider: rounding never cuts a vertex */
}

float depth3_model_bounds(const Depth3Model *m, const Depth3Instance *in, Vec3 *centre)
{
    return depth3_sphere_placed(m->centre, m->radius, in->pos, in->x, in->y, in->z, centre);
}

/* ---- Set-up --------------------------------------------------------------------- */

/* The shadow pass's pipeline: one Depth3ModelVertex after another, of
 * which only the point is read. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_shadow_pipeline(Depth3 *d, float slope_bias)
{
    const SDL_GPUVertexBufferDescription buffer = {
        .slot = 0, .pitch = sizeof(Depth3ModelVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
    };
    const SDL_GPUVertexAttribute point = {
        .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3ModelVertex, x),
    };
    const SDL_GPUVertexInputState input = {
        .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1, .vertex_attributes = &point, .num_vertex_attributes = 1,
    };
    /* engine_shadow3d_model.vert: no sampler, two blocks (the sun's matrix, the copy's place). */
    return depth3_make_shadow_pipeline(d, "engine_shadow3d_model.vert.spv", 0, 2, &input, slope_bias);
}

/* The main pass's pipeline: the lit pass's targets, depth test and
 * multisampling (as depth3_make_lit_pipeline), with the model's own
 * fragment shader. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_lit_pipeline(Depth3 *d)
{
    const SDL_GPUVertexBufferDescription buffer = {
        .slot = 0, .pitch = sizeof(Depth3ModelVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
    };
    const SDL_GPUVertexElementFormat f2 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, f3 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                                     f4 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    const SDL_GPUVertexAttribute a[4] = {
        { .location = 0, .buffer_slot = 0, .format = f3, .offset = offsetof(Depth3ModelVertex, x) },
        { .location = 1, .buffer_slot = 0, .format = f3, .offset = offsetof(Depth3ModelVertex, nx) },
        { .location = 2, .buffer_slot = 0, .format = f4, .offset = offsetof(Depth3ModelVertex, tx) },
        { .location = 3, .buffer_slot = 0, .format = f2, .offset = offsetof(Depth3ModelVertex, u) },
    };
    /* Vertex: no sampler, two blocks (Uniforms, Model). Fragment: three samplers (the shadow map, the
     * colour and surface pictures), two storage buffers (the lights), two blocks (Scene, Material). */
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_depth3d_model.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 2);
    SDL_GPUShader *fs = shader_load_storage(d->gpu, "engine_depth3d_model.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 2, 2);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };   /* opaque: no blending */
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = {
                .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1, .vertex_attributes = a, .num_vertex_attributes = 4,
            },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .multisample_state = { .sample_count = d->samples },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_GREATER,   /* reversed depth, as the rest of the pass */
                .enable_depth_test = true,
                .enable_depth_write = true,
            },
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true,
            },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "model.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the models' pipeline failed: %s", SDL_GetError());
    }
    if (vs != NULL) gpu_release_shader(d->gpu, vs);   /* the pipeline keeps what it needs */
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

void depth3_model_shadow_release(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL) return;
    if (p->shadow_pipeline != NULL && d->gpu != NULL) gpu_release_pipeline(d->gpu, p->shadow_pipeline);
    p->shadow_pipeline = NULL;
    p->shadow_failed = false;   /* a new map gives it one new try */
}

void depth3_model_shutdown(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p != NULL && d->gpu != NULL) {
        depth3_model_shadow_release(d);
        if (p->pipeline != NULL) gpu_release_pipeline(d->gpu, p->pipeline);
        if (p->sampler != NULL) gpu_release_sampler(d->gpu, p->sampler);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->model = NULL;
    d->model_count = 0;
}

/* The pass's model objects, made by the first model or material. */
static bool enable_models(Depth3 *d)
{
    if (d->model != NULL) return true;
    d->model = SDL_calloc(1, sizeof *d->model);   /* once: freed by depth3_model_shutdown */
    if (d->model == NULL) return false;
    const SDL_GPUSamplerCreateInfo info = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        /* Clamped: a model's pictures do not repeat, and a texel just past an edge must not be the far side's. */
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_lod = 1000.0f,
        .enable_anisotropy = true, .max_anisotropy = 8.0f,   /* sharp on a surface seen at a slant */
    };
    d->model->sampler = gpu_create_sampler(d->gpu, &info, "model.sampler");
    d->model->pipeline = make_lit_pipeline(d);
    if (d->model->sampler == NULL || d->model->pipeline == NULL) {
        SDL_Log("depth3: the models' set-up failed: %s", SDL_GetError());
        depth3_model_shutdown(d);
        return false;
    }
    return true;
}

void depth3_model_shadow_init(Depth3 *d, float slope_bias)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || p->shadow_pipeline != NULL || p->shadow_failed) return;   /* no models, made, or tried */
    p->shadow_pipeline = make_shadow_pipeline(d, slope_bias);
    if (p->shadow_pipeline == NULL) {
        p->shadow_failed = true;   /* remembered: not tried (and not logged) again every frame */
        SDL_Log("depth3: the models' shadow pipeline could not be made: models cast no shadows");
    }
}

/* ---- Models ----------------------------------------------------------------------- */

static bool model_arguments_ok(const Depth3ModelVertex *vertices, Uint32 vertex_count, const Uint32 *indices, Uint32 index_count)
{
    if (vertices == NULL || indices == NULL) return false;
    if (vertex_count < 3 || vertex_count > DEPTH3_MODEL_MAX_VERTICES) return false;
    if (index_count < 3 || index_count % 3 != 0 || index_count > DEPTH3_MODEL_MAX_INDICES) return false;
    for (Uint32 i = 0; i < index_count; i++) {
        if (indices[i] >= vertex_count) return false;
    }
    return true;
}

bool depth3_model_init(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices, Uint32 vertex_count,
                       const Uint32 *indices, Uint32 index_count)
{
    SDL_memset(m, 0, sizeof *m);
    if (d == NULL || !model_arguments_ok(vertices, vertex_count, indices, index_count)) {
        SDL_Log("depth3: a model needs 3 to %d vertices and whole triangles of numbers below their count (3 to %d)",
                DEPTH3_MODEL_MAX_VERTICES, DEPTH3_MODEL_MAX_INDICES);
        return false;
    }
    const Uint32 vertex_bytes = vertex_count * (Uint32)sizeof *vertices, index_bytes = index_count * (Uint32)sizeof *indices;
    m->vertices = SDL_malloc(vertex_bytes);
    m->indices = SDL_malloc(index_bytes);
    if (m->vertices == NULL || m->indices == NULL) {
        depth3_model_release(m);
        return false;
    }
    SDL_memcpy(m->vertices, vertices, vertex_bytes);
    SDL_memcpy(m->indices, indices, index_bytes);
    m->vertex_count = vertex_count;
    m->index_count = index_count;
    model_sphere(m, vertices, vertex_count);
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copies are the model */
    if (!enable_models(d)) {
        depth3_model_release(m);
        return false;
    }
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = vertex_bytes };
    const SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = index_bytes };
    m->gpu = d->gpu;
    m->buffer = gpu_create_buffer(d->gpu, &vb, "model.vertices");
    m->index_buffer = gpu_create_buffer(d->gpu, &ib, "model.indices");
    /* Not cycled: nothing has drawn from the new buffers yet. */
    if (m->buffer == NULL || m->index_buffer == NULL ||
        !depth3_upload_buffer(d, m->buffer, 0, vertices, vertex_bytes, false) ||
        !depth3_upload_buffer(d, m->index_buffer, 0, indices, index_bytes, false)) {
        SDL_Log("depth3: a model of %u vertices could not go to the GPU: %s", (unsigned)vertex_count, SDL_GetError());
        depth3_model_release(m);
        return false;
    }
    return true;
}

bool depth3_model_refill(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices)
{
    if (m == NULL || d == NULL || vertices == NULL || m->vertices == NULL || m->vertex_count == 0) {
        SDL_Log("depth3: a model's refill needs a model and its vertices");
        return false;
    }
    if (m->buffer != NULL && m->gpu != d->gpu) {
        SDL_Log("depth3: a model is refilled through the pass it was made on");
        return false;
    }
    const Uint32 bytes = m->vertex_count * (Uint32)sizeof *vertices;
    SDL_memcpy(m->vertices, vertices, bytes);
    model_sphere(m, vertices, m->vertex_count);
    /* Cycled: a frame still on the GPU may be drawing the old vertices. */
    if (m->buffer != NULL && !depth3_upload_buffer(d, m->buffer, 0, vertices, bytes, true)) {
        SDL_Log("depth3: a model's refill could not go to the GPU: %s", SDL_GetError());
        return false;
    }
    return true;
}

void depth3_model_release(Depth3Model *m)
{
    if (m->gpu != NULL) {
        if (m->buffer != NULL) gpu_release_buffer(m->gpu, m->buffer);   /* freed when the GPU is done with it */
        if (m->index_buffer != NULL) gpu_release_buffer(m->gpu, m->index_buffer);
    }
    SDL_free(m->vertices);
    SDL_free(m->indices);
    SDL_memset(m, 0, sizeof *m);
}

/* ---- Materials --------------------------------------------------------------------- */

static bool size_ok(Uint32 size)
{
    /* A power of two has one bit set: size & (size - 1) clears the lowest set bit, leaving 0. */
    return size >= DEPTH3_MATERIAL_MIN_SIZE && size <= DEPTH3_MATERIAL_MAX_SIZE && (size & (size - 1u)) == 0u;
}

/* A texture of 'size' a side with every mipmap level down to one texel. */
static SDL_GPUTexture *make_picture(SDL_GPUDevice *gpu, Uint32 size, const char *tag)
{
    Uint32 levels = 1;
    for (Uint32 s = size; s > 1u; s >>= 1) levels++;
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        /* Making the mipmaps renders into the texture: a COLOR_TARGET too. */
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = size, .height = size, .layer_count_or_depth = 1, .num_levels = levels,
    };
    return gpu_create_texture(gpu, &info, tag);
}

/* Copies 'colour' (size x size, or NULL: left as it is) and 'surface'
 * ('surface_size' a side, or NULL) into 'mat''s textures and makes their
 * mipmaps, on a command buffer of its own submitted now. 'cycle': the
 * textures may still be read by a frame on the GPU. False (logged) if the
 * GPU refused. */
static bool upload_pictures(Depth3Material *mat, const Uint8 *colour, const Uint8 *surface, Uint32 surface_size, bool cycle)
{
    const Uint32 colour_bytes = colour != NULL ? mat->size * mat->size * 4u : 0u;
    const Uint32 surface_bytes = surface != NULL ? surface_size * surface_size * 4u : 0u;
    if (colour_bytes + surface_bytes == 0u) return true;
    const SDL_GPUTransferBufferCreateInfo tb_info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = colour_bytes + surface_bytes };
    SDL_GPUTransferBuffer *tb = gpu_create_transfer(mat->gpu, &tb_info, "model.upload");
    Uint8 *mapped = tb != NULL ? SDL_MapGPUTransferBuffer(mat->gpu, tb, false) : NULL;
    SDL_GPUCommandBuffer *cmd = mapped != NULL ? SDL_AcquireGPUCommandBuffer(mat->gpu) : NULL;
    if (mapped != NULL) {
        if (colour != NULL) SDL_memcpy(mapped, colour, colour_bytes);
        if (surface != NULL) SDL_memcpy(mapped + colour_bytes, surface, surface_bytes);
        SDL_UnmapGPUTransferBuffer(mat->gpu, tb);
    }
    bool sent = false;
    if (cmd != NULL) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        if (colour != NULL) {
            const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = 0 };
            const SDL_GPUTextureRegion dst = { .texture = mat->colour, .w = mat->size, .h = mat->size, .d = 1 };
            SDL_UploadToGPUTexture(copy, &src, &dst, cycle);
        }
        if (surface != NULL) {
            const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = colour_bytes };
            const SDL_GPUTextureRegion dst = { .texture = mat->surface, .w = surface_size, .h = surface_size, .d = 1 };
            SDL_UploadToGPUTexture(copy, &src, &dst, cycle);
        }
        SDL_EndGPUCopyPass(copy);
        if (colour != NULL) SDL_GenerateMipmapsForGPUTexture(cmd, mat->colour);
        if (surface != NULL) SDL_GenerateMipmapsForGPUTexture(cmd, mat->surface);
        sent = SDL_SubmitGPUCommandBuffer(cmd);
    }
    /* Released at once: SDL keeps it until the GPU has finished the copy. */
    if (tb != NULL) gpu_release_transfer(mat->gpu, tb);
    if (!sent) SDL_Log("depth3: a material's pictures could not go to the GPU: %s", SDL_GetError());
    return sent;
}

bool depth3_material_init(Depth3Material *mat, Depth3 *d, const Depth3MaterialPixels *px)
{
    SDL_memset(mat, 0, sizeof *mat);
    if (d == NULL || px == NULL || px->colour == NULL || !size_ok(px->size)) {
        SDL_Log("depth3: a material needs a colour picture, a power of two from %d to %d texels a side",
                DEPTH3_MATERIAL_MIN_SIZE, DEPTH3_MATERIAL_MAX_SIZE);
        return false;
    }
    mat->size = px->size;
    mat->specular = 1.0f;
    mat->gloss = 32.0f;
    mat->glow = 1.0f;
    mat->relief = 1.0f;
    if (d->collecting || d->gpu == NULL) return true;   /* headless: its numbers only */
    if (!enable_models(d)) {
        SDL_memset(mat, 0, sizeof *mat);
        return false;
    }
    /* With no surface picture: a small flat one (no lean, no shine, no glow). */
    Uint8 flat[FLAT_SIZE * FLAT_SIZE * 4];
    for (Uint32 i = 0; i < sizeof flat; i++) flat[i] = FLAT_SURFACE[i % 4u];   /* sizeof an array: all its bytes */
    const Uint32 surface_size = px->surface != NULL ? px->size : (Uint32)FLAT_SIZE;
    mat->gpu = d->gpu;
    mat->colour = make_picture(d->gpu, px->size, "model.colour");
    mat->surface = make_picture(d->gpu, surface_size, "model.surface");
    if (mat->colour == NULL || mat->surface == NULL ||
        !upload_pictures(mat, px->colour, px->surface != NULL ? px->surface : flat, surface_size, false)) {
        SDL_Log("depth3: a material of %u texels a side could not be made: %s", (unsigned)px->size, SDL_GetError());
        depth3_material_release(mat);
        return false;
    }
    return true;
}

bool depth3_material_refill(Depth3Material *mat, Depth3 *d, const Depth3MaterialPixels *px)
{
    if (mat == NULL || d == NULL || px == NULL || mat->size == 0 || px->size != mat->size) {
        SDL_Log("depth3: a material's refill needs pictures of its own size");
        return false;
    }
    if (mat->gpu == NULL) return true;   /* headless: nothing to paint */
    if (mat->gpu != d->gpu) {
        SDL_Log("depth3: a material is refilled through the pass it was made on");
        return false;
    }
    const Uint8 *surface = px->surface;
    if (surface != NULL) {
        /* It was made flat (a small picture of its own): a full one takes its place. */
        SDL_GPUTexture *full = make_picture(d->gpu, mat->size, "model.surface");
        if (full == NULL) return false;
        gpu_release_texture(d->gpu, mat->surface);   /* freed when the GPU is done with it */
        mat->surface = full;
    }
    return upload_pictures(mat, px->colour, surface, mat->size, true);
}

void depth3_material_release(Depth3Material *mat)
{
    if (mat->gpu != NULL) {
        if (mat->colour != NULL) gpu_release_texture(mat->gpu, mat->colour);
        if (mat->surface != NULL) gpu_release_texture(mat->gpu, mat->surface);
    }
    SDL_memset(mat, 0, sizeof *mat);
}

/* ---- Each frame ------------------------------------------------------------------- */

/* The copy's triangles into a collecting pass's array, as plain vertices: all or none. */
static void collect_model(Depth3 *d, const Depth3Model *m, const Depth3Instance *in)
{
    if (d->vertices == NULL || m->vertices == NULL || d->count + m->index_count > d->capacity) {
        d->dropped += m->index_count;
        return;
    }
    for (Uint32 i = 0; i < m->index_count; i++) {
        const Depth3ModelVertex v = depth3_model_vertex_placed(in, &m->vertices[m->indices[i]]);
        Depth3Vertex out;
        SDL_memset(&out, 0, sizeof out);   /* no glow, the plain pattern, solid */
        out.x = v.x; out.y = v.y; out.z = v.z;
        out.nx = v.nx; out.ny = v.ny; out.nz = v.nz;
        out.r = in->tint.r; out.g = in->tint.g; out.b = in->tint.b;
        d->vertices[d->count++] = out;
    }
}

static void set4(float *out, Vec3 v, float w)
{
    out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = w;
}

void depth3_model_draw(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3Instance *in)
{
    if (!d->in_frame || m == NULL || mat == NULL || m->index_count == 0 || mat->size == 0) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        collect_model(d, m, in);
        return;
    }
    if (m->buffer == NULL || mat->colour == NULL || d->model == NULL || d->model_count >= DEPTH3_MAX_MODEL_DRAWS) {
        d->instances_dropped++;
        return;
    }
    Depth3ModelItem *item = &d->model->items[d->model_count++];
    item->model = m;
    item->material = mat;
    item->casts = d->cast_end == UINT32_MAX ? 1u : 0u;   /* no depth3_end_casters yet: it casts */
    item->passes = 0u;
    Vec3 centre;
    item->sphere[3] = depth3_model_bounds(m, in, &centre);
    item->sphere[0] = centre.x; item->sphere[1] = centre.y; item->sphere[2] = centre.z;
    item->glow = in->glow;
    set4(item->place.pos, in->pos, 0.0f);
    set4(item->place.x, in->x, 0.0f);
    set4(item->place.y, in->y, 0.0f);
    set4(item->place.z, in->z, 0.0f);
    set4(item->place.tint, vec3(in->tint.r, in->tint.g, in->tint.b), 0.0f);
}

void depth3_model_prepare(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->model_count == 0) return;
    const bool skip = (d->cull.skip & RENDERER_SKIP_MESHES) != 0;   /* the benchmark's "meshes": models with them */
    Uint32 in_main = 0, in_shadow = 0;
    for (Uint32 i = 0; i < d->model_count; i++) {
        Depth3ModelItem *it = &p->items[i];
        const Vec3 centre = vec3(it->sphere[0], it->sphere[1], it->sphere[2]);
        it->passes = skip ? 0u : depth3_cull_sphere(&d->cull, centre, it->sphere[3], it->casts != 0);
        if ((it->passes & 1u) != 0) in_main++;
        for (int c = 1; c < DEPTH3_CULL_PASSES; c++) {
            if ((it->passes & (1u << c)) != 0) in_shadow++;
        }
    }
    d->cull.counts.instances += d->model_count;   /* counted with the mesh copies: the overlay's and the benchmark's */
    d->cull.counts.instances_main += in_main;
    d->cull.counts.instances_shadow += in_shadow;
}

/* Binds 'm''s buffers and draws its triangles once. */
static void draw_model(SDL_GPURenderPass *pass, const Depth3Model *m, const Depth3Model **bound)
{
    if (*bound != m) {
        const SDL_GPUBufferBinding vertices = { .buffer = m->buffer, .offset = 0 };
        const SDL_GPUBufferBinding numbers = { .buffer = m->index_buffer, .offset = 0 };
        SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
        SDL_BindGPUIndexBuffer(pass, &numbers, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        *bound = m;
    }
    SDL_DrawGPUIndexedPrimitives(pass, m->index_count, 1, 0, 0, 0);
}

void depth3_model_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                              int cascade)
{
    const struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->model_count == 0 || p->shadow_pipeline == NULL) return;
    const Uint32 bit = 1u << (1 + cascade);
    const Depth3Model *bound = NULL;
    bool begun = false;
    for (Uint32 i = 0; i < d->model_count; i++) {
        const Depth3ModelItem *it = &p->items[i];
        if ((it->passes & bit) == 0 || it->model == NULL) continue;   /* (depth3_model_draw never lists a NULL) */
        if (!begun) {   /* the pipeline only when something is drawn */
            SDL_BindGPUGraphicsPipeline(pass, p->shadow_pipeline);
            SDL_PushGPUVertexUniformData(cmd, 0, sun_matrix, 16 * sizeof(float));
            begun = true;
        }
        SDL_PushGPUVertexUniformData(cmd, 1, &it->place, sizeof it->place);
        draw_model(pass, it->model, &bound);
    }
}

void depth3_model_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                           const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    const struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->model_count == 0 || p->pipeline == NULL) return;
    const Depth3Model *bound = NULL;
    const Depth3Material *material = NULL;
    bool begun = false;
    for (Uint32 i = 0; i < d->model_count; i++) {
        const Depth3ModelItem *it = &p->items[i];
        if ((it->passes & 1u) == 0 || it->model == NULL || it->material == NULL) continue;   /* bit 0: the main pass (never a NULL listed) */
        if (!begun) {
            SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
            depth3_lights_bind(d, pass);   /* the light lists: the storage buffers after the three samplers */
            SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
            SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
            begun = true;
        }
        if (material != it->material) {
            material = it->material;
            const SDL_GPUTextureSamplerBinding samplers[3] = {
                { .texture = d->shadow_map, .sampler = d->shadow_sampler },
                { .texture = material->colour, .sampler = p->sampler },
                { .texture = material->surface, .sampler = p->sampler },
            };
            SDL_BindGPUFragmentSamplers(pass, 0, samplers, 3);
        }
        const Depth3ModelMaterialUniforms mu = {
            { material->specular, material->gloss, material->glow * it->glow, material->relief },
        };
        SDL_PushGPUVertexUniformData(cmd, 1, &it->place, sizeof it->place);
        SDL_PushGPUFragmentUniformData(cmd, 1, &mu, sizeof mu);
        draw_model(pass, it->model, &bound);
    }
}
