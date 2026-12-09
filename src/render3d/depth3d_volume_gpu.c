/* =============================================================================
 * render3d/depth3d_volume_gpu.c: the volumes' GPU side (see depth3d_volume.h)
 *
 * What the pass keeps for volumes (struct Depth3VolumePass in
 * depth3d_volume_internal.h; every GPU object through the ledger's
 * wrappers, render/gpu_ledger.h, tagged "volume.*"), made on the first
 * frame that has a volume: ONE pipeline and a sampler that blends between
 * texels.
 *
 * A volume is drawn as its box, 36 corners (12 triangles) made by the
 * vertex shader from the vertex number: no vertex buffer. Only the box's
 * FAR faces draw (the pixel shader leaves the faces turned towards the eye
 * out): every pixel the box covers then runs the shader exactly once, from
 * outside the box and from inside it alike (inside, every face is a far
 * one). There is NO depth test: a far face behind a wall may still have a
 * stretch of cloud in front of that wall. The shader reads the scene's
 * depth itself and ends the ray there.
 *
 * The draw happens inside the blended sub-pass (depth3d_blend_gpu.c), which
 * keeps the opaque picture's colour and depth and has the opaque picture
 * resolved into a texture whose alpha is each pixel's depth: the volumes
 * read that, as the quads do. The blending is the quads' own
 * (premultiplied: result = src + dst x (1 - src.a)), leaving the target's
 * alpha alone.
 * ============================================================================= */
#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_volume_internal.h"

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

/* The volumes' pipeline: the lit pass's targets and multisampling, no
 * vertex input, both faces (the shader picks), no depth test or write,
 * the quads' premultiplied blending. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d)
{
    /* Vertex: no sampler, two blocks (the camera's, Volume). Fragment: two
     * samplers (the scene copy, the volume), two blocks (Scene, Volume). */
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_volume3d.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 2);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_volume3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 2);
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
            .depth_stencil_state = { .compare_op = SDL_GPU_COMPAREOP_ALWAYS },   /* no test, no write */
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true,
            },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "volume.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the volumes' pipeline failed: %s", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The pipeline and the sampler, made once. False (logged once, remembered
 * in 'failed'): no volume is drawn. */
static bool ensure_objects(Depth3 *d)
{
    struct Depth3VolumePass *p = d->volume;
    if (p->failed) return false;
    if (p->pipeline != NULL) return true;
    /* Linear in all three directions, clamped at the box's sides (a texel
     * at the edge is not blended with the opposite edge's). */
    const SDL_GPUSamplerCreateInfo linear = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    p->pipeline = make_pipeline(d);
    p->linear = gpu_create_sampler(d->gpu, &linear, "volume.sampler");
    if (p->pipeline == NULL || p->linear == NULL) {
        SDL_Log("depth3: volumes could not be set up: %s", SDL_GetError());
        p->failed = true;
        return false;
    }
    return true;
}

bool depth3_volume_prepare(Depth3 *d)
{
    const Depth3Volume *list = depth3_volumes(d);
    if (list == NULL || d->gpu == NULL || d->collecting || !ensure_objects(d)) return false;
    for (Uint32 i = 0; i < d->volume_count; i++) {
        if (list[i].texture != NULL) return true;   /* at least one to draw */
    }
    return false;
}

void depth3_volume_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                        const Depth3FragmentUniforms *fu, Uint32 index, SDL_GPUTexture *scene, SDL_GPUSampler *nearest)
{
    const struct Depth3VolumePass *p = d->volume;
    if (p == NULL || p->pipeline == NULL || index >= d->volume_count) return;
    const Depth3Volume *v = &p->list[index];
    if (v->texture == NULL) return;
    Depth3VolumeUniforms u;
    depth3_volume_pack(v, &u);
    u.surface_light[0] = fu->reflect_info[3];   /* a surface mirrors the scene's studio ... */
    u.surface_light[1] = fu->detail[3];         /* ... and its highlight has the scene's ceiling */
    SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
    const SDL_GPUTextureSamplerBinding samplers[2] = {
        { .texture = scene, .sampler = nearest },        /* the opaque picture: its alpha is the depth */
        { .texture = v->texture, .sampler = p->linear },
    };
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
    SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
    SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
    SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
    SDL_PushGPUFragmentUniformData(cmd, 1, &u, sizeof u);
    SDL_DrawGPUPrimitives(pass, 36, 1, 0, 0);   /* six faces, two triangles each, made from the vertex number */
}

void depth3_volume_shutdown(Depth3 *d)
{
    struct Depth3VolumePass *p = d->volume;
    if (p != NULL && d->gpu != NULL) {
        gpu_release_pipeline(d->gpu, p->pipeline);   /* each safe on NULL */
        gpu_release_sampler(d->gpu, p->linear);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->volume = NULL;
    d->volume_count = 0;
}
