/* =============================================================================
 * render3d/depth3d_lamp_shadow_pass.c: the lamps' shadows drawn (see
 * depth3d_lamp_shadow.h and depth3d_lamp_shadow_internal.h)
 *
 * The atlas and its objects, made on the first frame a lamp casts; the pass
 * that draws the faces chosen this frame (depth3d_lamp_shadow_gpu.c chose
 * them); the binding the opaque shaders read them through; the stats.
 *
 * THE ATLAS is a depth texture of the sun's map's own format, so the sun's
 * shadow pipelines (streamed casters, mesh copies, models, skinned copies)
 * draw into it as they are, given a lamp's face matrix in place of the sun's.
 * It is drawn into with its old contents LOADED (not cycled, not cleared: the
 * cached faces are the point), and a face drawn again is first cleared on its
 * own: one triangle over the tile at the far plane, depth test off
 * (engine_shadow3d_clear.vert). A new atlas is cleared whole by the pass.
 *
 * OWNERSHIP: the atlas, the records' buffer and its transfer buffer and the
 * clearing pipeline are d->lamp_shadow's, made here and released by
 * depth3_lamp_shadow_release (depth3_shutdown); the compare sampler is the
 * sun's (d->shadow_sampler), borrowed.
 * ============================================================================= */
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"
#include "render3d/depth3d_internal.h"
#include "render3d/skin3d_internal.h"   /* skin3_pass_draw_shadow: the skinned copies into a face */
#include "render3d/depth3d_blocks_internal.h"   /* depth3_blocks_draw_lamp_shadow: a block world's sections into a face */
#include "render/gpu_ledger.h"          /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/shader.h"

static const Uint32 RECORD_BYTES = LS3_RECORD_FLOATS * (Uint32)sizeof(float);

/* ---- The objects ------------------------------------------------------------------------------- */

/* The atlas alone (the records stay). */
static void release_atlas(Depth3 *d, struct Depth3LampShadowPass *p)
{
    if (p->atlas != NULL) gpu_release_texture(d->gpu, p->atlas);
    if (p->clear != NULL) gpu_release_pipeline(d->gpu, p->clear);
    p->atlas = NULL;
    p->clear = NULL;
    for (int s = 0; s < DEPTH3_LAMP_SHADOW_FACES; s++) p->faces[s].valid = false;   /* their depth went with it */
}

void depth3_lamp_shadow_release(Depth3 *d)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL) return;
    if (d->gpu != NULL) {
        release_atlas(d, p);
        if (p->records != NULL) gpu_release_buffer(d->gpu, p->records);
        if (p->transfer != NULL) gpu_release_transfer(d->gpu, p->transfer);
    }
    SDL_free(p);
    d->lamp_shadow = NULL;
}

/* The pipeline that clears a tile: a triangle over it at the far plane, written whatever is there. */
static SDL_GPUGraphicsPipeline *make_clear(Depth3 *d, SDL_GPUTextureFormat format)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_shadow3d_clear.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_shadow3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,   /* no vertex buffer: the shader places its corners */
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_ALWAYS, .enable_depth_test = true, .enable_depth_write = true,
            },
            .target_info = { .num_color_targets = 0, .depth_stencil_format = format, .has_depth_stencil_target = true },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "depth3.lamp_shadow");
        if (pipeline == NULL) SDL_Log("depth3: the lamps' tile clearing pipeline failed: %s", SDL_GetError());
    }
    if (vs != NULL) gpu_release_shader(d->gpu, vs);
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The atlas for this frame's size and the sun's format, the records' buffers and the clear: made again only on a
 * change. False (logged) when one cannot be made: no lamp casts this frame. */
static bool ensure_objects(Depth3 *d, struct Depth3LampShadowPass *p)
{
    if (p->records == NULL) {
        const SDL_GPUBufferCreateInfo b = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = RECORD_BYTES };
        const SDL_GPUTransferBufferCreateInfo t = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = RECORD_BYTES };
        p->records = gpu_create_buffer(d->gpu, &b, "depth3.lamp_shadow");
        p->transfer = gpu_create_transfer(d->gpu, &t, "depth3.lamp_shadow");
        if (p->records == NULL || p->transfer == NULL) {
            SDL_Log("depth3: the lamps' shadow records could not be made: %s", SDL_GetError());
            return false;
        }
    }
    const Uint32 size = (Uint32)p->atlas_size;
    if (p->atlas != NULL && size == (Uint32)p->stats.atlas && p->format == d->shadow_format) return true;
    release_atlas(d, p);
    p->stats.atlas = 0;
    p->stats.atlas_bytes = 0;
    p->format = d->shadow_format;   /* the sun's: its shadow pipelines draw into this target */
    const SDL_GPUTextureCreateInfo tex = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = p->format,
        .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = size, .height = size, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    p->atlas = gpu_create_texture(d->gpu, &tex, "depth3.lamp_shadow");
    p->clear = make_clear(d, p->format);
    if (p->atlas == NULL || p->clear == NULL) {
        SDL_Log("depth3: the lamps' shadow atlas (%u texels) could not be made: %s", (unsigned)size, SDL_GetError());
        release_atlas(d, p);
        return false;
    }
    p->stats.atlas = size;
    p->stats.atlas_bytes = (Uint64)size * size * (p->format == SDL_GPU_TEXTUREFORMAT_D16_UNORM ? 2u : 4u);
    p->fresh = true;
    return true;
}

/* ---- The pass ---------------------------------------------------------------------------------- */

/* The records to the GPU, in a copy pass of their own. False (logged) if they could not be mapped. */
static bool upload_records(Depth3 *d, struct Depth3LampShadowPass *p, SDL_GPUCommandBuffer *cmd)
{
    /* cycle = true: last frame's records may still be read. */
    void *dst = SDL_MapGPUTransferBuffer(d->gpu, p->transfer, true);
    if (dst == NULL) {
        SDL_Log("depth3: the lamps' shadow records could not be mapped: %s", SDL_GetError());
        return false;
    }
    SDL_memcpy(dst, p->rec, RECORD_BYTES);
    SDL_UnmapGPUTransferBuffer(d->gpu, p->transfer);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->transfer, .offset = 0 };
    const SDL_GPUBufferRegion region = { .buffer = p->records, .offset = 0, .size = RECORD_BYTES };
    SDL_UploadToGPUBuffer(copy, &src, &region, true);
    SDL_EndGPUCopyPass(copy);
    return true;
}

/* One face: its tile cleared, then every caster drawn through 'matrix'. */
static void draw_face(Depth3 *d, struct Depth3LampShadowPass *p, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                      const Depth3LampTile *t, int role)
{
    int x, y;
    (void)depth3_lamp_shadow_slot(p->atlas_size, t->slot[role], &x, &y);
    const int size = depth3_lamp_shadow_tile_texels(p->atlas_size, t->tile_class);
    const SDL_GPUViewport view = { .x = (float)x, .y = (float)y, .w = (float)size, .h = (float)size, .min_depth = 0.0f, .max_depth = 1.0f };
    const SDL_Rect clip = { x, y, size, size };
    SDL_SetGPUViewport(pass, &view);
    SDL_SetGPUScissor(pass, &clip);
    if (!p->fresh) {   /* a new atlas was cleared whole */
        SDL_BindGPUGraphicsPipeline(pass, p->clear);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    }
    if ((d->cull.skip & RENDERER_SKIP_SHADOW) != 0) return;   /* the benchmark: empty faces */
    float rows[4][4], matrix[16];
    depth3_lamp_shadow_face_rows(t->pos, t->dir, t->cone, t->reach, role, size, rows, NULL);
    depth3_lamp_shadow_rows_to_matrix(&rows[0][0], matrix);
    const Uint32 casters = (d->cull.skip & RENDERER_SKIP_STREAM) != 0 ? 0u : SDL_min(d->cast_end, d->count);
    if (casters > 0) {
        SDL_BindGPUGraphicsPipeline(pass, d->shadow_pipeline);
        const SDL_GPUBufferBinding binding = { .buffer = d->vertex_buffer, .offset = 0 };
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, matrix, sizeof matrix);
        SDL_DrawGPUPrimitives(pass, casters, 1, 0, 0);
    }
    depth3_mesh_draw_lamp_shadow(d, pass, cmd, matrix);                     /* the mesh copies (depth3d_mesh.c) */
    depth3_model_draw_shadow(d, pass, cmd, matrix, DEPTH3_SHADOW_CASCADES);   /* models: "map" 2 is the lamp bit */
    skin3_pass_draw_shadow(d, pass, cmd, matrix, DEPTH3_SHADOW_CASCADES);     /* skinned copies: the same */
    depth3_blocks_draw_lamp_shadow(d, pass, cmd, matrix);                    /* a block world's sections in a lamp's reach */
}

/* The faces chosen this frame, in one render pass over the atlas. False (logged) if it could not begin. */
static bool draw_faces(Depth3 *d, struct Depth3LampShadowPass *p, SDL_GPUCommandBuffer *cmd)
{
    const SDL_GPUDepthStencilTargetInfo target = {
        .texture = p->atlas,
        .clear_depth = 1.0f,   /* nothing: as far from every lamp as can be */
        .load_op = p->fresh ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,   /* LOAD: the cached faces are kept */
        .store_op = SDL_GPU_STOREOP_STORE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle = false,   /* the same texture: a cycled one would lose them */
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &target);
    if (pass == NULL) {
        SDL_Log("depth3: the lamps' shadow pass failed: %s", SDL_GetError());
        return false;
    }
    const bool empty = (d->cull.skip & RENDERER_SKIP_SHADOW) != 0;
    for (int k = 0; k < p->tile_count; k++) {
        const Depth3LampTile *t = &p->tiles[k];
        if (!t->draw) continue;
        for (int role = 0; role < t->faces; role++) draw_face(d, p, pass, cmd, t, role);
    }
    SDL_EndGPURenderPass(pass);
    depth3_lamp_shadow_mark_drawn(p, empty);
    p->fresh = false;
    return true;
}

void depth3_lamp_shadow_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    struct Depth3LampShadowPass *p = d->lamp_shadow;
    if (p == NULL) return;
    p->ready = false;
    if (p->tile_count > 0 && !ensure_objects(d, p)) p->tile_count = 0;   /* no shadows this frame (logged) */
    if (p->drawn_bias != d->shadow_bias) {   /* the pipelines were made again with another slope bias */
        for (int s = 0; s < DEPTH3_LAMP_SHADOW_FACES; s++) p->faces[s].valid = false;
        p->drawn_bias = d->shadow_bias;
    }
    depth3_lamp_shadow_choose(d, p);
    bool any = p->fresh;
    for (int k = 0; k < p->tile_count; k++) any = any || p->tiles[k].draw;
    if (p->tile_count > 0 && upload_records(d, p, cmd) && (!any || draw_faces(d, p, cmd))) p->ready = true;
    if (!p->ready) p->stats.faces_drawn = p->stats.faces_cached = 0;
    depth3_lamp_shadow_keep_watch(p);
}

/* ---- What the shaders and the game read ----------------------------------------------------------- */

bool depth3_lamp_shadow_active(const Depth3 *d)
{
    return d->lamp_shadow != NULL && d->lamp_shadow->ready;
}

float depth3_lamp_shadow_texel(const Depth3 *d)
{
    return depth3_lamp_shadow_active(d) ? 1.0f / (float)d->lamp_shadow->atlas_size : 0.0f;
}

void depth3_lamp_shadow_bind(const Depth3 *d, SDL_GPURenderPass *pass, Uint32 sampler_slot)
{
    const struct Depth3LampShadowPass *p = d->lamp_shadow;
    const bool own = p != NULL && p->atlas != NULL && p->records != NULL;
    /* With none, the sun's map and the lamps' buffer stand in: bound, never read (the uniforms say no lamp casts). */
    const SDL_GPUTextureSamplerBinding atlas = { .texture = own ? p->atlas : d->shadow_map, .sampler = d->shadow_sampler };
    SDL_BindGPUFragmentSamplers(pass, sampler_slot, &atlas, 1);
    SDL_GPUBuffer *records = own ? p->records : depth3_lights_lamp_buffer(d);
    if (records != NULL) SDL_BindGPUFragmentStorageBuffers(pass, 2, &records, 1);
}

Depth3LampShadowStats depth3_lamp_shadow_stats(const struct Depth3 *d)
{
    const Depth3LampShadowStats none = { 0 };
    return d != NULL && d->lamp_shadow != NULL ? d->lamp_shadow->stats : none;
}

void depth3_lamp_shadows_reset(struct Depth3 *d)
{
    if (d != NULL && d->lamp_shadow != NULL) d->lamp_shadow->reset = true;
}
