/* =============================================================================
 * render3d/depth3d_blocks_gpu.c: a block world's meshes on the GPU (see depth3d_blocks.h)
 *
 * THE OBJECTS (made by the first depth3_blocks_draw, every one through the GPU
 * ledger, render/gpu_ledger.h, tagged "depth3.blocks"):
 *   - the POOL: one vertex buffer of Depth3BlocksConfig.pool_megabytes, a
 *     section's mesh in a range of it (depth3d_blocks.c places them);
 *   - the INDICES 0 1 2, 0 2 3, 4 5 6, 4 6 7 ... for the most quads a section
 *     can have, shared by every section (a quad's four corners are 4 vertices,
 *     drawn as two triangles; the mesher turns a quad's corners so this split
 *     falls along the diagonal it chose);
 *   - the PLACES: a vec4 a mesh (its section's low corner in the world), read
 *     as an INSTANCE-RATE attribute: each draw command's first instance is its
 *     mesh's number, so the one attribute read per draw is that section's
 *     place (not gl_InstanceIndex, which the APIs number differently);
 *   - the LISTS: the frame's draw commands (SDL_GPUIndexedIndirectDrawCommand),
 *     one a section a pass, written by the CPU after its culling and uploaded
 *     whole each frame (cycled: last frame's may still be read);
 *   - the LOOKS: BLOCK3_GPU_KIND_ROWS vec4s a kind, read by the vertex
 *     shaders (a storage buffer): sent again when the kinds change;
 *   - the pipelines: three lit (opaque, cutout, clear), the wireframe, and two
 *     shadow ones (opaque, cutout: made with the sun's shadow map's format and
 *     slope bias, so they draw into its cascades and the lamps' atlas alike).
 * The lit pipelines cull back faces (a cube's faces are seen from outside
 * only; a plant's two sides are two quads); the shadow ones cull none.
 *
 * WHAT A FRAME COSTS THE CPU: one box test a section with a mesh (the pass's
 * own culling, render3d/depth3d_cull.h), its commands written, the clear
 * sections sorted by distance; then a handful of draw calls.
 * ============================================================================= */
#include "render3d/depth3d_blocks.h"
#include "render3d/depth3d_blocks_internal.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* depth3_lamp_shadow_fold: a re-meshed section redraws its lamps' tiles */
#include "render/gpu_ledger.h"
#include "render/postfx.h"                           /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

static const char *const TAG = "depth3.blocks";


/* ---- Pipelines ---------------------------------------------------------------------------------------- */

/* The vertices' layout: slot 0 the packed vertex (two words, location 0), slot 1 the section's place, one a
 * draw (location 1). */
static const SDL_GPUVertexBufferDescription BUFFERS[2] = {
    { .slot = 0, .pitch = sizeof(Block3MeshVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX },
    { .slot = 1, .pitch = 4 * sizeof(float), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE },
};
static const SDL_GPUVertexAttribute ATTRIBUTES[2] = {
    { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT2, .offset = 0 },
    { .location = 1, .buffer_slot = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = 0 },
};

/* How a lit pipeline differs: its fragment shader, blended (the clear run: premultiplied colour, the target's
 * alpha kept, as the blended quads'), depth written, and the fill (lines for the wireframe). */
typedef struct LitKind {
    const char *fragment;
    Uint32      samplers, storage, blocks;
    bool        blend, write, lines;
} LitKind;

static SDL_GPUGraphicsPipeline *make_lit(Depth3 *d, const LitKind *k)
{
    SDL_GPUShader *vs = shader_load_storage(d->gpu, "engine_depth3d_block.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    SDL_GPUShader *fs = shader_load_storage(d->gpu, k->fragment, SDL_GPU_SHADERSTAGE_FRAGMENT, k->samplers, k->storage, k->blocks);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };
        if (k->blend) {
            target.blend_state = (SDL_GPUColorTargetBlendState){
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE, .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO, .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,   /* alpha: the scene's depth */
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            };
        }
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = { .vertex_buffer_descriptions = BUFFERS, .num_vertex_buffers = 2,
                                    .vertex_attributes = ATTRIBUTES, .num_vertex_attributes = 2 },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = k->lines ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL,
                                  .cull_mode = SDL_GPU_CULLMODE_BACK, .front_face = SDL_GPU_FRONTFACE_CLOCKWISE },
            .multisample_state = { .sample_count = d->samples },
            .depth_stencil_state = {
                .compare_op = k->lines ? SDL_GPU_COMPAREOP_GREATER_OR_EQUAL : SDL_GPU_COMPAREOP_GREATER,   /* reversed depth */
                .enable_depth_test = true, .enable_depth_write = k->write,
            },
            .target_info = { .color_target_descriptions = &target, .num_color_targets = 1,
                             .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, TAG);
        if (pipeline == NULL) SDL_Log("depth3: the block world's pipeline (%s) failed: %s", k->fragment, SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* A shadow pipeline (depth only, the shadow map's format and slope bias, as depth3_make_shadow_pipeline's). */
static SDL_GPUGraphicsPipeline *make_shadow(Depth3 *d, const char *fragment, float slope_bias)
{
    SDL_GPUShader *vs = shader_load_storage(d->gpu, "engine_shadow3d_block.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    SDL_GPUShader *fs = shader_load(d->gpu, fragment, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = { .vertex_buffer_descriptions = BUFFERS, .num_vertex_buffers = 2,
                                    .vertex_attributes = ATTRIBUTES, .num_vertex_attributes = 2 },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE,
                                  .enable_depth_bias = true, .depth_bias_slope_factor = slope_bias,
                                  .depth_bias_constant_factor = slope_bias * 0.5f },
            .depth_stencil_state = { .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL, .enable_depth_test = true, .enable_depth_write = true },
            .target_info = { .num_color_targets = 0, .depth_stencil_format = d->shadow_format, .has_depth_stencil_target = true },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, TAG);
        if (pipeline == NULL) SDL_Log("depth3: the block world's shadow pipeline (%s) failed: %s", fragment, SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

static void release_shadow(Depth3 *d, struct Depth3BlockPass *p)
{
    for (int i = 0; i < 2; i++) {
        gpu_release_pipeline(d->gpu, p->shadow[i]);
        p->shadow[i] = NULL;
    }
}

void depth3_blocks_shadow_init(Depth3 *d, float slope_bias)
{
    struct Depth3BlockPass *p = d->blocks;
    if (p == NULL || p->pool == NULL) return;
    const bool same = p->shadow_format == d->shadow_format && SDL_fabsf(p->shadow_bias - slope_bias) < 1e-6f;
    if (same && (p->shadow[0] != NULL || p->shadow_failed)) return;
    release_shadow(d, p);
    p->shadow_format = d->shadow_format;
    p->shadow_bias = slope_bias;
    p->shadow[0] = make_shadow(d, "engine_shadow3d.frag.spv", slope_bias);
    p->shadow[1] = make_shadow(d, "engine_shadow3d_block_cut.frag.spv", slope_bias);
    p->shadow_failed = p->shadow[0] == NULL || p->shadow[1] == NULL;   /* logged by make_shadow; not tried again for this map */
    if (p->shadow_failed) release_shadow(d, p);
}

/* ---- Buffers ------------------------------------------------------------------------------------------ */

static SDL_GPUBuffer *make_buffer(Depth3 *d, SDL_GPUBufferUsageFlags usage, Uint64 bytes)
{
    const SDL_GPUBufferCreateInfo info = { .usage = usage, .size = (Uint32)bytes };
    return bytes > 0 && bytes <= 0xFFFFFFFFu ? gpu_create_buffer(d->gpu, &info, TAG) : NULL;
}

static SDL_GPUTransferBuffer *make_transfer(Depth3 *d, Uint64 bytes)
{
    const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)bytes };
    return bytes > 0 && bytes <= 0xFFFFFFFFu ? gpu_create_transfer(d->gpu, &info, TAG) : NULL;
}

/* The shared indices: quad q's two triangles, 4q 4q+1 4q+2 and 4q 4q+2 4q+3. */
static bool fill_indices(Depth3 *d, struct Depth3BlockPass *p)
{
    const Uint32 count = BLOCK3_MESH_MAX_QUADS * 6u;
    Uint32 *idx = SDL_malloc(count * sizeof *idx);
    if (idx == NULL) return false;
    static const Uint32 SPLIT[6] = { 0, 1, 2, 0, 2, 3 };
    for (Uint32 q = 0; q < BLOCK3_MESH_MAX_QUADS; q++) {
        for (Uint32 i = 0; i < 6; i++) idx[q * 6u + i] = q * 4u + SPLIT[i];
    }
    const bool ok = depth3_upload_buffer(d, p->indices, 0, idx, count * (Uint32)sizeof *idx, false);
    SDL_free(idx);
    return ok;
}

void depth3_blocks_gpu_release(Depth3 *d, struct Depth3BlockPass *p)
{
    if (d->gpu == NULL) return;
    SDL_GPUBuffer **buffers[] = { &p->pool, &p->indices, &p->places, &p->lists, &p->looks };
    for (size_t i = 0; i < SDL_arraysize(buffers); i++) {
        gpu_release_buffer(d->gpu, *buffers[i]);
        *buffers[i] = NULL;
    }
    SDL_GPUTransferBuffer **transfers[] = { &p->upload, &p->list_upload, &p->look_upload };
    for (size_t i = 0; i < SDL_arraysize(transfers); i++) {
        gpu_release_transfer(d->gpu, *transfers[i]);
        *transfers[i] = NULL;
    }
    for (int i = 0; i < BLOCK3_MESH_OUTPUTS; i++) {
        gpu_release_pipeline(d->gpu, p->lit[i]);
        p->lit[i] = NULL;
    }
    gpu_release_pipeline(d->gpu, p->wire_pipeline);
    p->wire_pipeline = NULL;
    release_shadow(d, p);
    p->shadow_failed = false;
    p->looks_kinds = 0;
    p->lists_ready = false;
    p->looks_stale = true;
}

bool depth3_blocks_gpu_make(Depth3 *d, struct Depth3BlockPass *p)
{
    if (p->pool != NULL) return true;
    const Uint32 meshes = p->config.max_meshes;
    p->upload_bytes = p->config.upload_kilobytes * 1024u + meshes * 16u;   /* the vertices' budget, then every place */
    p->pool = make_buffer(d, SDL_GPU_BUFFERUSAGE_VERTEX, (Uint64)p->pool_blocks * BLOCK3_POOL_BLOCK_BYTES);
    p->indices = make_buffer(d, SDL_GPU_BUFFERUSAGE_INDEX, (Uint64)BLOCK3_MESH_MAX_QUADS * 6u * 4u);
    p->places = make_buffer(d, SDL_GPU_BUFFERUSAGE_VERTEX, (Uint64)meshes * 16u);
    p->lists = make_buffer(d, SDL_GPU_BUFFERUSAGE_INDIRECT, (Uint64)BLOCK3_LISTS * meshes * BLOCK3_INDIRECT_BYTES);
    p->upload = make_transfer(d, p->upload_bytes);
    p->list_upload = make_transfer(d, (Uint64)BLOCK3_LISTS * meshes * BLOCK3_INDIRECT_BYTES);
    static const LitKind LIT[BLOCK3_MESH_OUTPUTS] = {
        { "engine_depth3d_block.frag.spv", DEPTH3_LIT_FRAGMENT_SAMPLERS, DEPTH3_LIT_FRAGMENT_STORAGE, DEPTH3_LIT_FRAGMENT_BLOCKS, false, true, false },
        { "engine_depth3d_block_cut.frag.spv", DEPTH3_LIT_FRAGMENT_SAMPLERS, DEPTH3_LIT_FRAGMENT_STORAGE, DEPTH3_LIT_FRAGMENT_BLOCKS, false, true, false },
        { "engine_depth3d_block_clear.frag.spv", DEPTH3_LIT_FRAGMENT_SAMPLERS, DEPTH3_LIT_FRAGMENT_STORAGE, DEPTH3_LIT_FRAGMENT_BLOCKS, true, false, false },
    };
    for (int i = 0; i < BLOCK3_MESH_OUTPUTS; i++) p->lit[i] = make_lit(d, &LIT[i]);
    bool ok = p->pool != NULL && p->indices != NULL && p->places != NULL && p->lists != NULL && p->upload != NULL &&
              p->list_upload != NULL && p->lit[0] != NULL && p->lit[1] != NULL && p->lit[2] != NULL;
    ok = ok && fill_indices(d, p);
    if (!ok) {
        SDL_Log("depth3: the block world's GPU objects could not be made: %s", SDL_GetError());
        depth3_blocks_gpu_release(d, p);
        return false;
    }
    static const LitKind WIRE = { "engine_block3d_wire.frag.spv", 0, 0, 0, false, false, true };
    p->wire_pipeline = make_lit(d, &WIRE);   /* optional: no wireframe if the GPU cannot draw lines (logged) */
    p->looks_stale = true;
    return true;
}

Uint8 *depth3_blocks_map_upload(Depth3 *d, struct Depth3BlockPass *p)
{
    Uint8 *at = SDL_MapGPUTransferBuffer(d->gpu, p->upload, true);   /* cycled: last frame's may still be uploading */
    if (at == NULL) SDL_Log("depth3: the block world's upload could not be mapped: %s", SDL_GetError());
    return at;
}

void depth3_blocks_unmap_upload(Depth3 *d, struct Depth3BlockPass *p)
{
    SDL_UnmapGPUTransferBuffer(d->gpu, p->upload);
    p->upload_map = NULL;
}
