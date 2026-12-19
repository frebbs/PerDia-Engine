/* =============================================================================
 * render3d/depth3d_points_gpu.c: the point sets' GPU side (see depth3d_points.h)
 *
 * What the pass keeps for points (struct Depth3PointsPass in
 * depth3d_points_internal.h; through the ledger's wrappers,
 * render/gpu_ledger.h, tagged "points.*"), made on the first frame that has
 * a set: ONE pipeline (and a second for sets of LINES, made by the first
 * frame with one); and, made by the first frame with a CHUNKED set, the
 * chunk table's storage buffer and its transfer buffer (written each frame,
 * cycled, copied on the frame's copy pass with the pass's other uploads).
 *
 * There is no vertex buffer. A set is drawn as 6 x count vertices, and the
 * vertex shader (engine_points3d.vert) works out from the vertex's number
 * which point it belongs to and which of the spot's six corners it is, then
 * READS that point from the caller's buffer, bound as a STORAGE BUFFER (an
 * array the shader indexes itself: "vertex pulling"). So the buffer a
 * compute shader wrote a moment ago is drawn as it is, never copied.
 *
 * The draw happens inside the blended sub-pass (depth3d_blend_gpu.c), on
 * the main pass's colour and depth: the depth is tested (reversed, as
 * everywhere) and not written. The blending is the quads' own
 * (premultiplied: result = src + dst x (1 - src.a)); a point writes
 * (light, 0), so its light is added and the target's alpha (the scene's
 * depth, read by the quads and the volumes) is left alone.
 * ============================================================================= */
#include "render3d/depth3d_points.h"
#include "render3d/depth3d_points_internal.h"

#include "render/gpu_compute.h"  /* gpu_compute_buffer: a storage buffer graphics shaders may read */
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

/* The points' pipeline (or, 'lines', the lines'): the lit pass's targets
 * and multisampling, no vertex input, the depth test without the write,
 * light added. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d, bool lines)
{
    /* Vertex: no sampler, two storage buffers (the points, the chunk table),
     * two blocks (the camera's, Points). Fragment: nothing but what the
     * vertex shader hands it. The two shaders of lines bind the same. */
    SDL_GPUShader *vs = shader_load_storage(d->gpu, lines ? "engine_lines3d.vert.spv" : "engine_points3d.vert.spv",
                                            SDL_GPU_SHADERSTAGE_VERTEX, 0, 2, 2);
    SDL_GPUShader *fs = shader_load(d->gpu, lines ? "engine_lines3d.frag.spv" : "engine_points3d.frag.spv",
                                    SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = {
            .format = POSTFX_HDR_FORMAT,
            .blend_state = {
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,   /* the target's alpha stays: the scene's depth */
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            },
        };
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .multisample_state = { .sample_count = d->samples },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_GREATER,   /* reversed depth, as the rest of the pass */
                .enable_depth_test = true,
                .enable_depth_write = false,               /* a point never hides another */
            },
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true,
            },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, lines ? "points.line_pipeline" : "points.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the %s pipeline failed: %s", lines ? "lines'" : "points'", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The frame's chunk table into its transfer buffer (both made the first
 * time): false (logged) if it could not be, and then no chunked set is drawn. */
static bool write_chunks(Depth3 *d)
{
    struct Depth3PointsPass *p = d->points;
    const Uint32 bytes = (Uint32)DEPTH3_POINTS_MAX_CHUNKS * 16u;   /* one vec4 a row */
    if (p->chunk_buffer == NULL) p->chunk_buffer = gpu_compute_buffer(d->gpu, bytes, "points.chunks");
    if (p->chunk_transfer == NULL) {
        const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
        p->chunk_transfer = gpu_create_transfer(d->gpu, &info, "points.chunks_transfer");
    }
    if (p->chunk_buffer == NULL || p->chunk_transfer == NULL) return false;
    /* cycle = true: last frame's table may still be on its way to the GPU. */
    float *rows = SDL_MapGPUTransferBuffer(d->gpu, p->chunk_transfer, true);
    if (rows == NULL) {
        SDL_Log("depth3: the points' chunk table could not be mapped: %s", SDL_GetError());
        return false;
    }
    for (Uint32 i = 0; i < p->chunk_used; i++) {
        rows[i * 4 + 0] = p->chunk_copy[i].x;
        rows[i * 4 + 1] = p->chunk_copy[i].y;
        rows[i * 4 + 2] = p->chunk_copy[i].z;
        rows[i * 4 + 3] = 0.0f;
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, p->chunk_transfer);
    return true;
}

bool depth3_points_chunks_pending(const Depth3 *d)
{
    return d->points != NULL && d->points->chunk_ready;
}

void depth3_points_upload_chunks(Depth3 *d, SDL_GPUCopyPass *copy)
{
    const struct Depth3PointsPass *p = d->points;
    if (p == NULL || !p->chunk_ready) return;
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->chunk_transfer, .offset = 0 };
    const SDL_GPUBufferRegion dst = { .buffer = p->chunk_buffer, .offset = 0, .size = p->chunk_used * 16u };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
}

bool depth3_points_prepare(Depth3 *d, const Depth3Scene *scene)
{
    struct Depth3PointsPass *p = d->points;
    if (p == NULL) return false;
    p->ready = false;
    if (d->points_count == 0 || d->gpu == NULL || d->collecting) return false;
    p->chunk_ready = p->chunk_used > 0 && write_chunks(d);
    for (Uint32 i = 0; i < d->points_count; i++) {
        const Depth3Points *set = &p->list[i];
        const bool lines = set->strip >= 2;
        /* Each pipeline made by the first frame that needs it; a failure is
         * logged once and not tried again every frame. */
        if (!lines && p->pipeline == NULL && !p->failed) p->failed = (p->pipeline = make_pipeline(d, false)) == NULL;
        if (lines && p->line_pipeline == NULL && !p->line_failed)
            p->line_failed = (p->line_pipeline = make_pipeline(d, true)) == NULL;
        depth3_points_pack(set, &scene->view, scene->fov_x, d->width, d->height, &p->block[i]);
        p->block[i].chunk[1] = p->chunk_row[i];
        if (set->chunks != NULL && !p->chunk_ready) p->block[i].gain[0] = 0.0f;   /* no table: not drawn */
        if ((lines ? p->line_pipeline : p->pipeline) == NULL) p->block[i].gain[0] = 0.0f;   /* no pipeline: not drawn */
        if (set->buffer != NULL && p->block[i].gain[0] > 0.0f) p->ready = true;   /* at least one to draw */
    }
    return p->ready;
}

void depth3_points_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu, bool over)
{
    const struct Depth3PointsPass *p = d->points;
    if (p == NULL || !p->ready) return;
    const SDL_GPUGraphicsPipeline *bound = NULL;   /* the pipeline bound last: switched only between spots and lines */
    for (Uint32 i = 0; i < d->points_count; i++) {
        const Depth3Points *set = &p->list[i];
        if (set->over != over || set->buffer == NULL || !(p->block[i].gain[0] > 0.0f)) continue;
        const bool lines = set->strip >= 2;
        SDL_GPUGraphicsPipeline *want = lines ? p->line_pipeline : p->pipeline;   /* made: gain is 0 otherwise */
        if (want != bound) {
            SDL_BindGPUGraphicsPipeline(pass, want);
            SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
            bound = want;
        }
        /* The table, or (a set with none, which never reads it) the points again: a binding must be there. */
        SDL_GPUBuffer *buffers[2] = { set->buffer, p->chunk_ready ? p->chunk_buffer : set->buffer };
        SDL_BindGPUVertexStorageBuffers(pass, 0, buffers, 2);
        SDL_PushGPUVertexUniformData(cmd, 1, &p->block[i], sizeof p->block[i]);
        if (lines) {
            /* Six corners a piece; the shader finds the piece as the vertex's number / 6 and its two
             * points from the block's runs ('first' is in the block). */
            SDL_DrawGPUPrimitives(pass, depth3_points_segments(set) * 6, 1, 0, 0);
        } else {
            /* Six corners a point; the shader finds the point as the vertex's number / 6, 'first' included. */
            SDL_DrawGPUPrimitives(pass, set->count * 6, 1, set->first * 6, 0);
        }
    }
}

void depth3_points_shutdown(Depth3 *d)
{
    struct Depth3PointsPass *p = d->points;
    if (p != NULL && d->gpu != NULL) {
        gpu_release_pipeline(d->gpu, p->pipeline);   /* safe on NULL, as the three below */
        gpu_release_pipeline(d->gpu, p->line_pipeline);
        gpu_release_buffer(d->gpu, p->chunk_buffer);
        gpu_release_transfer(d->gpu, p->chunk_transfer);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->points = NULL;
    d->points_count = 0;
}
