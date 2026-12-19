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
 * TWO PIPELINES share the box: the MARCH (engine_volume3d.frag: every
 * pixel marched here, a glow, a medium or a surface) and the UPSAMPLE
 * (engine_volume3d_up.frag: a volume marched at 2 x 2 or 4 x 4 pixels by
 * a compute shader before this pass, depth3d_volume_compute.c, drawn full
 * size). Which one a volume takes is decided at its draw: the upsample
 * only if its marched picture was made this frame.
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

/* A volumes' pipeline with the pixel shader 'fragment' reading 'samplers'
 * textures: the lit pass's targets and multisampling, no vertex input, both
 * faces (the shader picks), no depth test or write, the quads'
 * premultiplied blending. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d, const char *fragment, Uint32 samplers, const char *tag)
{
    /* Vertex: no sampler, two blocks (the camera's, Volume). Fragment: its
     * samplers, two blocks (Scene, Volume). */
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_volume3d.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 2);
    SDL_GPUShader *fs = shader_load(d->gpu, fragment, SDL_GPU_SHADERSTAGE_FRAGMENT, samplers, 2);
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
        pipeline = gpu_create_pipeline(d->gpu, &info, tag);
        if (pipeline == NULL) SDL_Log("depth3: the volumes' pipeline %s failed: %s", fragment, SDL_GetError());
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
    /* The march reads 4 textures (the scene copy, the volume, its light, the
     * shadow maps), the upsample 3 (the scene copy, the marched picture, its depth). */
    p->pipeline = make_pipeline(d, "engine_volume3d.frag.spv", 4, "volume.pipeline");
    p->up_pipeline = make_pipeline(d, "engine_volume3d_up.frag.spv", 3, "volume.upsample");
    p->linear = gpu_create_sampler(d->gpu, &linear, "volume.sampler");
    if (p->pipeline == NULL || p->up_pipeline == NULL || p->linear == NULL) {
        SDL_Log("depth3: volumes could not be set up: %s", SDL_GetError());
        p->failed = true;
        return false;
    }
    return true;
}

bool depth3_volume_prepare(Depth3 *d, const Depth3Scene *scene)
{
    const Depth3Volume *list = depth3_volumes(d);
    if (list == NULL || d->gpu == NULL || d->collecting || !ensure_objects(d)) return false;
    d->volume->camera = scene->view;   /* the marched rays are this camera's (depth3d_volume_compute.c) */
    d->volume->camera_fov_x = scene->fov_x;
    d->volume->camera_near = SDL_max(scene->near, 1e-6f);
    for (Uint32 i = 0; i < d->volume_count; i++) {
        if (list[i].texture != NULL) return true;   /* at least one to draw */
    }
    return false;
}

void depth3_volume_block(const Depth3 *d, Uint32 index, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu,
                         Depth3VolumeUniforms *u)
{
    const struct Depth3VolumePass *p = d->volume;
    depth3_volume_pack(&p->list[index], u);
    u->sun_way[3] = p->ready_light[index] ? 1.0f : 0.0f;   /* the march reads its light texture only when filled */
    depth3_volume_pack_frame(u, vu, fu, &p->camera, p->camera_fov_x, p->camera_near, d->width, d->height);
    u->surface_light[0] = fu->reflect_info[3];   /* a surface mirrors the scene's studio ... */
    u->surface_light[1] = fu->detail[3];         /* ... and its highlight has the scene's ceiling */
}

void depth3_volume_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                        const Depth3FragmentUniforms *fu, Uint32 index, SDL_GPUTexture *scene, SDL_GPUSampler *nearest)
{
    const struct Depth3VolumePass *p = d->volume;
    if (p == NULL || p->pipeline == NULL || index >= d->volume_count) return;
    const Depth3Volume *v = &p->list[index];
    if (v->texture == NULL) return;
    Depth3VolumeUniforms u;
    depth3_volume_block(d, index, vu, fu, &u);
    if (p->ready_low[index]) {
        /* Marched small before this pass: drawn full size by the upsample. */
        SDL_BindGPUGraphicsPipeline(pass, p->up_pipeline);
        const SDL_GPUTextureSamplerBinding samplers[3] = {
            { .texture = scene, .sampler = nearest },
            { .texture = p->low[index].texture, .sampler = nearest },
            { .texture = p->low_depth[index].texture, .sampler = nearest },
        };
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, 3);
    } else {
        SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
        /* A volume with no light texture (a glow, or a medium whose could not be made) binds its own
         * texture in that place: the shader does not read it (Volume.sun_way.w is 0). */
        SDL_GPUTexture *light = p->ready_light[index] ? p->light[index].texture : v->texture;
        const SDL_GPUTextureSamplerBinding samplers[4] = {
            { .texture = scene, .sampler = nearest },        /* the opaque picture: its alpha is the depth */
            { .texture = v->texture, .sampler = p->linear },
            { .texture = light, .sampler = p->linear },
            { .texture = d->shadow_map, .sampler = d->shadow_sampler },
        };
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, 4);
    }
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
        depth3_volume_compute_shutdown(d);           /* the compute shaders and their textures */
        gpu_release_pipeline(d->gpu, p->pipeline);   /* each safe on NULL */
        gpu_release_pipeline(d->gpu, p->up_pipeline);
        gpu_release_sampler(d->gpu, p->linear);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->volume = NULL;
    d->volume_count = 0;
}
