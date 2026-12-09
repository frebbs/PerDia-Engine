/* =============================================================================
 * render3d/depth3d_field_gpu.c: the height fields' GPU side (see depth3d_field.h)
 *
 * What the pass keeps for fields (struct Depth3FieldPass in
 * depth3d_field_internal.h; through the ledger's wrappers,
 * render/gpu_ledger.h, tagged "field.*"): ONE pipeline, made by the first
 * field a pass with a GPU is given.
 *
 * There is no vertex buffer. A field is drawn as 6 x (cols - 1) x (rows - 1)
 * vertices, and the vertex shader (engine_depth3d_field.vert) works out from
 * the vertex's number which cell and which corner it is, then READS the
 * value there, and its four neighbours' for the normal, from the caller's
 * buffer bound as a STORAGE BUFFER ("vertex pulling"), as the point sets do
 * (depth3d_points_gpu.c). The fragment shader (engine_depth3d_field.frag)
 * reads the same buffer again for the water's caustics.
 *
 * A water field over a SCREEN (Depth3FieldWater.screen and screen_reach)
 * is followed by a second draw of six vertices, its look 2 in the block:
 * the screen's quad round the tank, shaded by the same fragment shader.
 *
 * The draw is part of the main pass, with the opaque things: the depth
 * tested (reversed, as everywhere) and written, the colour replaced. Its
 * light is the pass's own: the shadow map, the sky's cube map, the many
 * lights' two storage buffers and the block Scene are bound as
 * engine_depth3d.frag has them, so the field is lit, shadowed and fogged by
 * the same lines of engine_lit3d.glsl.
 * ============================================================================= */
#include "render3d/depth3d_field.h"
#include "render3d/depth3d_field_internal.h"

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

/* The fields' pipeline: the lit pass's targets and multisampling, no vertex
 * input, opaque. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d)
{
    /* Vertex: no sampler, one storage buffer (the values), two blocks (the
     * camera's, Field). Fragment: two samplers (the shadow map, the sky's
     * cube), three storage buffers (the lights, their clusters, the values),
     * two blocks (Scene, Field). */
    SDL_GPUShader *vs = shader_load_storage(d->gpu, "engine_depth3d_field.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2);
    SDL_GPUShader *fs = shader_load_storage(d->gpu, "engine_depth3d_field.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 3, 2);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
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
        pipeline = gpu_create_pipeline(d->gpu, &info, "field.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the height fields' pipeline failed: %s", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

bool depth3_field_make_pipeline(Depth3 *d)
{
    struct Depth3FieldPass *p = d->field;
    if (p == NULL || p->failed) return false;
    if (p->pipeline == NULL) {
        p->pipeline = make_pipeline(d);
        p->failed = p->pipeline == NULL;   /* logged once: not tried again */
    }
    return p->pipeline != NULL;
}

void depth3_field_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu)
{
    struct Depth3FieldPass *p = d->field;
    if (d->field_count == 0 || p == NULL || p->pipeline == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
    const SDL_GPUTextureSamplerBinding samplers[2] = {
        { .texture = d->shadow_map, .sampler = d->shadow_sampler },
        { .texture = depth3_reflect_bound(d), .sampler = d->sky_cube_sampler },
    };
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
    depth3_lights_bind(d, pass);   /* the lights and their clusters: fragment storage buffers 0 and 1 */
    SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
    SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
    for (Uint32 i = 0; i < d->field_count; i++) {
        const Depth3Field *f = &p->list[i];
        if (f->buffer == NULL) continue;   /* kept in the list for a test; nothing to draw */
        Depth3FieldUniforms u;
        depth3_field_pack(f, &u);
        SDL_GPUBuffer *values = f->buffer;
        SDL_BindGPUVertexStorageBuffers(pass, 0, &values, 1);
        SDL_BindGPUFragmentStorageBuffers(pass, 2, &values, 1);   /* after the lights' two */
        SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
        SDL_PushGPUFragmentUniformData(cmd, 1, &u, sizeof u);
        const Uint32 cells = (Uint32)(f->cols - 1) * (Uint32)(f->rows - 1);
        SDL_DrawGPUPrimitives(pass, cells * 6u, 1, 0, 0);
        if (f->look == DEPTH3_FIELD_WATER && f->water.screen > 0.0f && f->water.screen_reach > 0.0f) {
            /* The screen under the glass floor: one quad, the same pipeline and buffer (the caustics read it). */
            u.window[3] = 2.0f;
            SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
            SDL_PushGPUFragmentUniformData(cmd, 1, &u, sizeof u);
            SDL_DrawGPUPrimitives(pass, 6u, 1, 0, 0);
        }
    }
}

void depth3_field_shutdown(Depth3 *d)
{
    struct Depth3FieldPass *p = d->field;
    if (p != NULL && p->pipeline != NULL && d->gpu != NULL) gpu_release_pipeline(d->gpu, p->pipeline);
    SDL_free(p);   /* safe on NULL */
    d->field = NULL;
    d->field_count = 0;
    d->field_dropped = 0;
}
