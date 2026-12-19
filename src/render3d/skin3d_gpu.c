/* =============================================================================
 * render3d/skin3d_gpu.c: skinned copies on the GPU (see skin3d.h)
 *
 * The pass's skinning objects, made once: two pipelines (the main pass's,
 * engine_depth3d_skin.vert feeding the lit pass's own engine_depth3d.frag,
 * so a skinned body is lit, shadowed, fogged and aired exactly as any face;
 * and the shadow maps', engine_shadow3d_skin.vert), the instance buffer
 * (every copy of every pass), the ROWS (a storage buffer the vertex shaders
 * read poses and palettes from) and one transfer buffer that fills both.
 *
 * Each frame, after the lit pass's own upload (skin3_pass_prepare): each
 * copy is culled for the three passes (render3d/depth3d_cull.h), the list
 * is sorted by mesh (a heapsort: core/sort.h, no allocation), each pass's
 * copies are written one after another with a RUN per mesh, and the copies
 * and the rows used go to the GPU in one copy pass. Then each pass draws
 * its runs: ONE instanced draw a mesh, each instance finding its pose by
 * the row number it carries.
 * ============================================================================= */
#include "render3d/skin3d_internal.h"
#include "core/sort.h"            /* sort_array: SDL_qsort would allocate each frame */
#include "render/gpu_ledger.h"    /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"        /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

#include <stddef.h>   /* offsetof */

enum {
    INSTANCE_BYTES = (int)sizeof(Skin3Instance),
    INSTANCES_BYTES = SKIN3_MAX_DRAWS * INSTANCE_BYTES * DEPTH3_CULL_PASSES,   /* room for every copy in every pass */
    LAMP_BYTES = SKIN3_MAX_DRAWS * INSTANCE_BYTES,   /* the lamps' tiles' part: a buffer of its own, made on first use */
    ROWS_BYTES = SKIN3_MAX_ROWS * 16,                                          /* a row is a vec4: 16 bytes */
};

/* ---- The pass's objects ------------------------------------------------------- */

struct Skin3Pass *skin3_pass_get(Depth3 *d)
{
    if (d->skin != NULL) return d->skin;
    d->skin = SDL_calloc(1, sizeof *d->skin);   /* once (about 7 MB of lists): freed by skin3_pass_shutdown */
    if (d->skin == NULL) SDL_Log("skin3: no memory for the skinned copies' lists");
    return d->skin;
}

/* The vertex inputs: a Skin3Vertex a vertex (slot 0), a Skin3Instance a
 * copy (slot 1). 'lit' false: the shadow shader's few (the point, bones,
 * weights and the copy). 'a' must hold 11 attributes. */
static SDL_GPUVertexInputState vertex_input(bool lit, SDL_GPUVertexBufferDescription *buffers, SDL_GPUVertexAttribute *a)
{
    buffers[0] = (SDL_GPUVertexBufferDescription){ .slot = 0, .pitch = sizeof(Skin3Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    buffers[1] = (SDL_GPUVertexBufferDescription){ .slot = 1, .pitch = sizeof(Skin3Instance), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE };
    const SDL_GPUVertexElementFormat f3 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, f4 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    const SDL_GPUVertexElementFormat u4 = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, n4 = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    /* Each input's location is its place in the list (the shaders number them so). */
    Uint32 n = 0;
    const SDL_GPUVertexAttribute point = { 0, 0, f3, offsetof(Skin3Vertex, x) };
    a[n] = point;
    n++;
    if (lit) {
        const SDL_GPUVertexAttribute normal = { 1, 0, f3, offsetof(Skin3Vertex, nx) }, colour = { 2, 0, f3, offsetof(Skin3Vertex, r) };
        a[n] = normal;
        a[n + 1] = colour;
        n += 2;
    }
    const SDL_GPUVertexAttribute bones = { n, 0, u4, offsetof(Skin3Vertex, bone) };       /* whole numbers: uvec4 in the shader */
    const SDL_GPUVertexAttribute weights = { n + 1, 0, n4, offsetof(Skin3Vertex, weight) };   /* 0..255 read as 0..1 */
    a[n] = bones;
    a[n + 1] = weights;
    n += 2;
    if (lit) {
        const SDL_GPUVertexAttribute paint = { n, 0, u4, offsetof(Skin3Vertex, paint) };   /* paint, pattern, spare */
        a[n] = paint;
        n++;
    }
    for (Uint32 k = 0; k < 5; k++) {   /* the copy's rows: pos, x, y, z, ref */
        const SDL_GPUVertexAttribute row = { n, 1, f4, k * 16u };
        a[n] = row;
        n++;
    }
    return (SDL_GPUVertexInputState){ .vertex_buffer_descriptions = buffers, .num_vertex_buffers = 2,
                                      .vertex_attributes = a, .num_vertex_attributes = n };
}

/* A pipeline of the main pass ('lit') or of the shadow maps, as the lit
 * pass makes its own (depth3_make_lit_pipeline, depth3_make_shadow_pipeline),
 * with a vertex shader that reads one storage buffer, the rows. NULL
 * (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d, bool lit, float slope_bias)
{
    SDL_GPUVertexBufferDescription buffers[2];
    SDL_GPUVertexAttribute attributes[11];
    const SDL_GPUVertexInputState input = vertex_input(lit, buffers, attributes);
    /* Vertex: no sampler, one storage buffer (Rows), one block (Uniforms: the lit pass's, or the sun's matrix). */
    SDL_GPUShader *vs = shader_load_storage(d->gpu, lit ? "engine_depth3d_skin.vert.spv" : "engine_shadow3d_skin.vert.spv",
                                            SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 1);
    /* Fragment: the lit pass's own, with every sampler, buffer and block it
     * reads (depth3_load_lit_fragment: the counts are the lit pass's, never
     * copied here), or the empty shadow one. */
    SDL_GPUShader *fs = lit ? depth3_load_lit_fragment(d)
                            : shader_load(d->gpu, "engine_shadow3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };   /* opaque: no blending */
        SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = input,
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
        if (!lit) {   /* the shadow maps': depth only, plain depth, the map's slope bias */
            info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
            info.rasterizer_state.enable_depth_bias = true;
            info.rasterizer_state.depth_bias_slope_factor = slope_bias;
            info.rasterizer_state.depth_bias_constant_factor = slope_bias * 0.5f;
            info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            info.target_info.color_target_descriptions = NULL;
            info.target_info.num_color_targets = 0;
            info.target_info.depth_stencil_format = d->shadow_format;
        }
        pipeline = gpu_create_pipeline(d->gpu, &info, lit ? "skin3.pipeline" : "skin3.shadow");
        if (pipeline == NULL) SDL_Log("skin3: the %s pipeline failed: %s", lit ? "lit" : "shadow", SDL_GetError());
    }
    if (vs != NULL) gpu_release_shader(d->gpu, vs);   /* the pipeline keeps what it needs */
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* Releases the GPU objects of 'p' (not the struct). */
static void release_gpu(Depth3 *d, struct Skin3Pass *p)
{
    if (d->gpu == NULL) return;
    skin3_pass_shadow_release(d);
    if (p->pipeline != NULL) gpu_release_pipeline(d->gpu, p->pipeline);
    if (p->instances != NULL) gpu_release_buffer(d->gpu, p->instances);
    if (p->rows_buffer != NULL) gpu_release_buffer(d->gpu, p->rows_buffer);
    if (p->transfer != NULL) gpu_release_transfer(d->gpu, p->transfer);
    if (p->lamp_instances != NULL) gpu_release_buffer(d->gpu, p->lamp_instances);
    if (p->lamp_transfer != NULL) gpu_release_transfer(d->gpu, p->lamp_transfer);
    p->pipeline = NULL;
    SDL_free(p->lamp_runs);   /* SDL_free(NULL) is safe */
    p->lamp_runs = NULL;
    p->instances = p->rows_buffer = p->lamp_instances = NULL;
    p->transfer = p->lamp_transfer = NULL;
}

bool skin3_pass_enable_gpu(Depth3 *d)
{
    struct Skin3Pass *p = skin3_pass_get(d);
    if (p == NULL || d->collecting || d->gpu == NULL || p->gpu_failed) return false;
    if (p->pipeline != NULL) return true;
    const SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = INSTANCES_BYTES };
    const SDL_GPUBufferCreateInfo rb = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = ROWS_BYTES };
    const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = INSTANCES_BYTES + ROWS_BYTES };
    p->instances = gpu_create_buffer(d->gpu, &ib, "skin3.instances");
    p->rows_buffer = gpu_create_buffer(d->gpu, &rb, "skin3.rows");
    p->transfer = gpu_create_transfer(d->gpu, &tb, "skin3.transfer");
    p->pipeline = make_pipeline(d, true, 0.0f);
    if (p->instances == NULL || p->rows_buffer == NULL || p->transfer == NULL || p->pipeline == NULL) {
        SDL_Log("skin3: the skinned copies' set-up failed: %s", SDL_GetError());
        release_gpu(d, p);
        p->gpu_failed = true;   /* remembered: not tried (and logged) again */
        return false;
    }
    return true;
}

void skin3_pass_shadow_init(Depth3 *d, float slope_bias)
{
    struct Skin3Pass *p = d->skin;
    if (p == NULL || p->pipeline == NULL || p->shadow_pipeline != NULL || p->shadow_failed) return;   /* none, made, or tried */
    p->shadow_pipeline = make_pipeline(d, false, slope_bias);
    if (p->shadow_pipeline == NULL) {
        p->shadow_failed = true;
        SDL_Log("skin3: the shadow pipeline could not be made: skinned copies cast no shadows");
    }
}

void skin3_pass_shadow_release(Depth3 *d)
{
    struct Skin3Pass *p = d->skin;
    if (p == NULL) return;
    if (p->shadow_pipeline != NULL && d->gpu != NULL) gpu_release_pipeline(d->gpu, p->shadow_pipeline);
    p->shadow_pipeline = NULL;
    p->shadow_failed = false;   /* a new map gives it one new try */
}

void skin3_pass_shutdown(Depth3 *d)
{
    if (d->skin != NULL && !d->collecting) release_gpu(d, d->skin);
    SDL_free(d->skin);   /* SDL_free(NULL) is safe */
    d->skin = NULL;
    d->skin_count = 0;
}

/* ---- A frame ---------------------------------------------------------------------- */

void skin3_pass_begin(Depth3 *d)
{
    d->skin_count = 0;
    struct Skin3Pass *p = d->skin;
    if (p == NULL) return;
    p->row_count = 0;
    p->dropped = 0;
    p->in_main = 0;
    p->ready = false;
    p->rows_ready = false;
    for (int i = 0; i < SKIN3_PASSES; i++) p->run_count[i] = p->pass_first[i] = 0;
}

/* By mesh (its number), then in the order added: the same order every run. */
static int compare_items(const void *a, const void *b)
{
    const Skin3Item *x = a, *y = b;
    if (x->mesh->id != y->mesh->id) return x->mesh->id < y->mesh->id ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq ? 1 : 0;
}

/* Which passes each copy is drawn in (d->cull), counted as mesh copies are. */
static void cull_items(Depth3 *d, struct Skin3Pass *p)
{
    const bool skip = (d->cull.skip & RENDERER_SKIP_MESHES) != 0;   /* the benchmark's "meshes": skinned copies with them */
    for (Uint32 i = 0; i < d->skin_count; i++) {
        Skin3Item *it = &p->items[i];
        const Vec3 centre = vec3(it->sphere[0], it->sphere[1], it->sphere[2]);
        it->passes = skip ? 0u : depth3_cull_sphere(&d->cull, centre, it->sphere[3], it->casts != 0);
    }
}

/* Each pass's copies into 'dst' one pass after another, a run per mesh; returns how many in all. */
static Uint32 write_passes(Depth3 *d, struct Skin3Pass *p, Skin3Instance *dst)
{
    Uint32 written = 0;
    for (int pass = 0; pass < DEPTH3_CULL_PASSES; pass++) {
        p->pass_first[pass] = written;
        for (Uint32 i = 0; i < d->skin_count; i++) {
            const Skin3Item *it = &p->items[i];
            if ((it->passes & (1u << pass)) == 0) continue;
            Skin3Run *last = p->run_count[pass] > 0 ? &p->runs[pass][p->run_count[pass] - 1u] : NULL;
            if (last == NULL || last->mesh != it->mesh) {
                last = &p->runs[pass][p->run_count[pass]++];
                *last = (Skin3Run){ it->mesh, written - p->pass_first[pass], 0 };
            }
            last->count++;
            dst[written++] = it->gpu;
        }
        if (pass == 0) d->cull.counts.instances_main += written;
        else d->cull.counts.instances_shadow += written - p->pass_first[pass];
    }
    d->cull.counts.instances += d->skin_count;   /* counted with the mesh copies: the overlay's and the benchmark's */
    p->in_main = p->pass_first[1];
    return written;
}

/* The lamps' tiles' copies (DEPTH3_CULL_LAMP_BIT, pass DEPTH3_CULL_PASSES) into their own buffer, made the
 * first time a casting lamp reaches a skinned copy, so a game whose lamps never cast pays nothing for them;
 * uploaded on 'copy'. None (and nothing drawn into the tiles) if it cannot be made (logged). */
static void write_lamp_pass(Depth3 *d, struct Skin3Pass *p, SDL_GPUCopyPass *copy)
{
    const int lamp = DEPTH3_CULL_PASSES;
    p->run_count[lamp] = p->pass_first[lamp] = 0;
    Uint32 n = 0;
    for (Uint32 i = 0; i < d->skin_count; i++) n += (p->items[i].passes & (1u << lamp)) != 0;
    if (n == 0) return;
    if (p->lamp_runs == NULL) {   /* the three are made together, or none of them kept */
        const SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = LAMP_BYTES };
        const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = LAMP_BYTES };
        p->lamp_instances = gpu_create_buffer(d->gpu, &ib, "skin3.lamp_instances");
        p->lamp_transfer = gpu_create_transfer(d->gpu, &tb, "skin3.lamp_instances");
        p->lamp_runs = SDL_malloc(SKIN3_MAX_DRAWS * sizeof *p->lamp_runs);
        if (p->lamp_instances == NULL || p->lamp_transfer == NULL || p->lamp_runs == NULL) {
            SDL_Log("skin3: the lamps' copies could not be made: %s", SDL_GetError());
            if (p->lamp_instances != NULL) gpu_release_buffer(d->gpu, p->lamp_instances);
            if (p->lamp_transfer != NULL) gpu_release_transfer(d->gpu, p->lamp_transfer);
            SDL_free(p->lamp_runs);
            p->lamp_instances = NULL;
            p->lamp_transfer = NULL;
            p->lamp_runs = NULL;
            return;   /* none this frame: tried again on the next */
        }
    }
    Skin3Instance *dst = SDL_MapGPUTransferBuffer(d->gpu, p->lamp_transfer, true);   /* cycled: last frame's may be read */
    if (dst == NULL) return;
    Uint32 written = 0;
    for (Uint32 i = 0; i < d->skin_count; i++) {
        const Skin3Item *it = &p->items[i];
        if ((it->passes & (1u << lamp)) == 0) continue;
        Skin3Run *last = p->run_count[lamp] > 0 ? &p->lamp_runs[p->run_count[lamp] - 1u] : NULL;
        if (last == NULL || last->mesh != it->mesh) {
            last = &p->lamp_runs[p->run_count[lamp]++];
            *last = (Skin3Run){ it->mesh, written, 0 };
        }
        last->count++;
        dst[written++] = it->gpu;
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, p->lamp_transfer);
    const SDL_GPUTransferBufferLocation from = { .transfer_buffer = p->lamp_transfer, .offset = 0 };
    const SDL_GPUBufferRegion to = { .buffer = p->lamp_instances, .offset = 0, .size = written * (Uint32)INSTANCE_BYTES };
    SDL_UploadToGPUBuffer(copy, &from, &to, true);
}

void skin3_pass_prepare(Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    struct Skin3Pass *p = d->skin;
    /* Nothing to send: no copies and no rows (a textured model that bends reads the rows alone:
     * render3d/depth3d_model_skin.h). */
    if (p == NULL || (d->skin_count == 0 && p->row_count == 0) || p->transfer == NULL) return;
    sort_array(p->items, d->skin_count, sizeof p->items[0], compare_items);
    cull_items(d, p);
    /* cycle = true: last frame's copies and rows may still be read by the GPU. */
    Uint8 *dst = SDL_MapGPUTransferBuffer(d->gpu, p->transfer, true);
    if (dst == NULL) {
        SDL_Log("skin3: the copies could not be mapped: %s", SDL_GetError());
        return;
    }
    const Uint32 written = write_passes(d, p, (Skin3Instance *)(void *)dst);
    const Uint32 row_bytes = p->row_count * 16u;
    SDL_memcpy(dst + INSTANCES_BYTES, p->rows, row_bytes);   /* the rows after the copies' room */
    SDL_UnmapGPUTransferBuffer(d->gpu, p->transfer);
    p->run_count[DEPTH3_CULL_PASSES] = 0;
    const bool lamps = d->cull.lamp_count > 0 && d->skin_count > 0;   /* a lamp casts: its tiles may draw copies */
    if (written == 0 && row_bytes == 0 && !lamps) return;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (lamps) write_lamp_pass(d, p, copy);
    if (written > 0) {
        const SDL_GPUTransferBufferLocation from_copies = { .transfer_buffer = p->transfer, .offset = 0 };
        const SDL_GPUBufferRegion to_copies = { .buffer = p->instances, .offset = 0, .size = written * (Uint32)INSTANCE_BYTES };
        SDL_UploadToGPUBuffer(copy, &from_copies, &to_copies, true);
    }
    if (row_bytes > 0) {
        const SDL_GPUTransferBufferLocation from_rows = { .transfer_buffer = p->transfer, .offset = INSTANCES_BYTES };
        const SDL_GPUBufferRegion to_rows = { .buffer = p->rows_buffer, .offset = 0, .size = row_bytes };
        SDL_UploadToGPUBuffer(copy, &from_rows, &to_rows, true);
    }
    SDL_EndGPUCopyPass(copy);
    p->ready = true;
    p->rows_ready = row_bytes > 0;
}

SDL_GPUBuffer *skin3_pass_rows(const Depth3 *d)
{
    const struct Skin3Pass *p = d->skin;
    return p != NULL && p->rows_ready ? p->rows_buffer : NULL;
}

/* Pass 'pass''s runs: each mesh's copies in one instanced draw (the pipeline,
 * its blocks and the rows already bound). */
static void draw_runs(const struct Skin3Pass *p, SDL_GPURenderPass *pass, int which)
{
    for (Uint32 r = 0; r < p->run_count[which]; r++) {
        const Skin3Run *run = which == DEPTH3_CULL_PASSES ? &p->lamp_runs[r] : &p->runs[which][r];
        const SDL_GPUBufferBinding bindings[2] = {
            { .buffer = run->mesh->buffer, .offset = 0 },
            { .buffer = which == DEPTH3_CULL_PASSES ? p->lamp_instances : p->instances,   /* the lamps' tiles': their own */
              .offset = (p->pass_first[which] + run->first) * (Uint32)INSTANCE_BYTES },   /* the run's first copy */
        };
        SDL_BindGPUVertexBuffers(pass, 0, bindings, 2);
        const SDL_GPUBufferBinding numbers = { .buffer = run->mesh->index_buffer, .offset = 0 };
        SDL_BindGPUIndexBuffer(pass, &numbers, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUIndexedPrimitives(pass, run->mesh->index_count, run->count, 0, 0, 0);
    }
}

void skin3_pass_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                         const Depth3FragmentUniforms *fu)
{
    const struct Skin3Pass *p = d->skin;
    if (p == NULL || !p->ready || p->pipeline == NULL || p->run_count[0] == 0) return;
    SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
    depth3_bind_lit(d, pass, cmd, vu, fu);   /* the lit pass's samplers, lights and blocks: lit as any face */
    SDL_BindGPUVertexStorageBuffers(pass, 0, &p->rows_buffer, 1);
    draw_runs(p, pass, 0);
}

void skin3_pass_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                            int cascade)
{
    const struct Skin3Pass *p = d->skin;
    const int which = 1 + cascade;
    if (p == NULL || !p->ready || p->shadow_pipeline == NULL || which >= SKIN3_PASSES || p->run_count[which] == 0) return;
    SDL_BindGPUGraphicsPipeline(pass, p->shadow_pipeline);
    SDL_PushGPUVertexUniformData(cmd, 0, sun_matrix, 16 * sizeof(float));
    SDL_BindGPUVertexStorageBuffers(pass, 0, &p->rows_buffer, 1);
    draw_runs(p, pass, which);
}
