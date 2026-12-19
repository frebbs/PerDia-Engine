/* =============================================================================
 * render3d/depth3d_blend_gpu.c: the blended sub-pass's GPU side (see depth3d_blend.h)
 *
 * What the pass keeps for blended quads (struct Depth3BlendPass in
 * depth3d_blend_internal.h; every GPU object through the ledger's wrappers,
 * render/gpu_ledger.h, tagged "blend.*"), made on the first frame that has
 * a quad:
 *   - ONE pipeline for every quad, alpha or added: the blending is
 *     "premultiplied" (result = src + dst x (1 - src.a)), so the shader
 *     writes (colour x opacity, opacity) for an alpha quad and (light, 0)
 *     for an added one, and both kinds are drawn in ONE sorted run, in one
 *     draw call. There is no vertex buffer of corners: each quad is one
 *     INSTANCE (five vec4s), and the vertex shader makes its six corners
 *     from the vertex number;
 *   - the SCENE COPY: the opaque picture resolved to one sample, which the
 *     quads' shader reads for the depth behind each pixel (in such a frame
 *     the main pass writes the depth into the picture's alpha: a texture
 *     being drawn into cannot be read, and a multisampled depth texture
 *     cannot be read at all);
 *   - a second small pipeline: one triangle over the screen that writes
 *     alpha 1 and no colour, so the picture handed to the 2D batch is
 *     opaque again.
 *
 * Each frame with quads: depth3_blend_prepare sorts them and writes the
 * instances; the main pass (depth3d.c) keeps its multisampled colour and
 * depth and resolves into the scene copy; depth3_blend_pass begins a second
 * render pass on the same targets (loaded, not cleared), draws, and
 * resolves into the pass's picture. Without multisampling the main pass
 * draws straight into the picture, which is copied (a blit) for reading.
 *
 * VOLUMES (render3d/depth3d_volume.h) are drawn in this same pass and need
 * the same scene copy: a frame with a volume and no quad runs it too. The
 * volumes and the quads go far to near by their centres: the quads are one
 * sorted run, drawn in pieces, each volume between the quads farther and
 * nearer than it.
 *
 * POINT SETS (render3d/depth3d_points.h) are drawn in this pass too, and a
 * frame with a set and nothing else runs it: the sets not marked 'over'
 * first, then the quads and the volumes, then the sets marked 'over'.
 *
 * PARTICLES (render3d/depth3d_particles.h) are stepped by a compute dispatch
 * once the scene copy is made (it reads their collisions there) and drawn
 * as instances of this pass's own pipeline, from their own buffer: after
 * the point sets not marked 'over', before the quads and the volumes.
 * ============================================================================= */
#include "render3d/depth3d_blend.h"
#include "render3d/depth3d_blend_internal.h"
#include "render3d/depth3d_volume_internal.h"   /* the volumes, drawn in this same pass (depth3d_volume.h) */
#include "render3d/depth3d_points_internal.h"   /* the point sets, the same (depth3d_points.h) */
#include "render3d/depth3d_particles_internal.h"   /* the particles: stepped before this pass, drawn in it (depth3d_particles.h) */
#include "render3d/depth3d_probes_internal.h"   /* depth3_probes_bind_buffer: the quads lit by the probes (depth3d_probes.h) */
#include "render3d/depth3d_blocks_internal.h"   /* a block world's clear sections, drawn in this pass (depth3d_blocks.h) */

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

/* The block 'Blend' of engine_depth3d_blend.frag (its second), member for member (std140: one vec4). */
typedef struct BlendUniforms {
    float fade[4];   /* x: the near plane, y: metres from the eye a quad is gone, z: where it starts thinning, w: unused */
} BlendUniforms;
_Static_assert(sizeof(BlendUniforms) == 16, "engine_depth3d_blend.frag, block Blend: 16 bytes");
/* An instance is five vec4s, read 16 bytes apart. */
_Static_assert(sizeof(Depth3BlendInstance) == 80, "engine_depth3d_blend.vert: an instance is five vec4s");

/* ---- Set-up ------------------------------------------------------------------------- */

/* The quads' pipeline: the lit pass's targets, the depth test without the
 * write, premultiplied blending that leaves the target's alpha alone (it
 * holds the scene's depth until the alpha pipeline puts 1 there). */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d)
{
    /* Vertex: no sampler, one block (the camera's). Fragment: 2 samplers (the
     * shadow map, the scene copy), 3 storage buffers (the lights, their
     * clusters, the irradiance probes), 2 blocks (Scene, Blend). */
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_depth3d_blend.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *fs = shader_load_storage(d->gpu, "engine_depth3d_blend.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 3, 2);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUVertexBufferDescription buffer = {
            .slot = 0, .pitch = sizeof(Depth3BlendInstance), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE,
        };
        SDL_GPUVertexAttribute rows[5];
        for (Uint32 i = 0; i < 5; i++) {   /* five vec4s, 16 bytes apart */
            rows[i] = (SDL_GPUVertexAttribute){ .location = i, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
                                                .offset = i * 4 * (Uint32)sizeof(float) };
        }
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
            .vertex_input_state = { .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1,
                                    .vertex_attributes = rows, .num_vertex_attributes = 5 },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .multisample_state = { .sample_count = d->samples },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_GREATER,   /* reversed depth, as the rest of the pass */
                .enable_depth_test = true,
                .enable_depth_write = false,               /* a quad never hides another */
            },
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true,
            },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "blend.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the blended quads' pipeline failed: %s", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The pipeline that puts the picture's alpha back to 1: the engine's
 * whole-screen triangle (fullscreen.vert), a fragment shader that writes
 * (0, 0, 0, 1), and a WRITE MASK that lets only the alpha through. */
static SDL_GPUGraphicsPipeline *make_alpha_pipeline(Depth3 *d)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_depth3d_alpha.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = {
            .format = POSTFX_HDR_FORMAT,
            .blend_state = { .enable_color_write_mask = true, .color_write_mask = SDL_GPU_COLORCOMPONENT_A },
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
        pipeline = gpu_create_pipeline(d->gpu, &info, "blend.alpha");
        if (pipeline == NULL) SDL_Log("depth3: the blended pass's alpha pipeline failed: %s", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The GPU objects, made on the first frame with quads. False (logged once,
 * remembered in 'failed'): nothing blended is drawn. */
static bool ensure_objects(Depth3 *d)
{
    struct Depth3BlendPass *p = d->blend;
    if (p->failed) return false;
    if (p->pipeline != NULL) return true;
    const Uint32 bytes = (Uint32)(DEPTH3_BLEND_MAX_QUADS * sizeof(Depth3BlendInstance));
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
    const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
    const SDL_GPUSamplerCreateInfo nearest = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    p->pipeline = make_pipeline(d);
    p->alpha_pipeline = make_alpha_pipeline(d);
    p->buffer = gpu_create_buffer(d->gpu, &vb, "blend.instances");
    p->transfer = gpu_create_transfer(d->gpu, &tb, "blend.instances");
    p->nearest = gpu_create_sampler(d->gpu, &nearest, "blend.sampler");
    if (p->pipeline == NULL || p->alpha_pipeline == NULL || p->buffer == NULL || p->transfer == NULL || p->nearest == NULL) {
        SDL_Log("depth3: the blended sub-pass could not be set up: %s", SDL_GetError());
        p->failed = true;
        return false;
    }
    return true;
}

/* The scene copy at the pass's picture size, made again when that changes. */
static bool ensure_scene(Depth3 *d)
{
    struct Depth3BlendPass *p = d->blend;
    if (p->scene != NULL && p->scene_w == d->width && p->scene_h == d->height) return true;
    if (p->scene != NULL) gpu_release_texture(d->gpu, p->scene);
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = POSTFX_HDR_FORMAT,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = d->width, .height = d->height, .layer_count_or_depth = 1, .num_levels = 1,
        .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    p->scene = gpu_create_texture(d->gpu, &info, "blend.scene");
    p->scene_w = d->width;
    p->scene_h = d->height;
    if (p->scene == NULL) SDL_Log("depth3: the blended pass's scene copy failed: %s", SDL_GetError());
    return p->scene != NULL;
}

void depth3_blend_shutdown(Depth3 *d)
{
    struct Depth3BlendPass *p = d->blend;
    if (p != NULL && d->gpu != NULL) {
        gpu_release_pipeline(d->gpu, p->pipeline);   /* each safe on NULL */
        gpu_release_pipeline(d->gpu, p->alpha_pipeline);
        gpu_release_buffer(d->gpu, p->buffer);
        gpu_release_transfer(d->gpu, p->transfer);
        gpu_release_sampler(d->gpu, p->nearest);
        if (p->scene != NULL) gpu_release_texture(d->gpu, p->scene);
        depth3_ao_shutdown(d, &p->ao);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->blend = NULL;
    d->blend_count = 0;
}

/* ---- Each frame ----------------------------------------------------------------------- */

bool depth3_blend_prepare(Depth3 *d, const Depth3Scene *scene)
{
    /* Volumes or point sets to draw: this pass runs for them too (both are readied, whatever the first says). */
    bool volumes = depth3_volume_prepare(d, scene);
    if (depth3_points_prepare(d, scene)) volumes = true;
    if (depth3_particles_prepare(d, scene)) volumes = true;   /* the particles' plan made, their list written */
    if (depth3_blocks_clear_any(d)) volumes = true;   /* a block world's water and glass (depth3d_blocks.h) */
    /* AMBIENT OCCLUSION (depth3d_ao.c) is laid on the picture in this pass, from the same scene copy: a scene
     * that asks for it makes the pass run with nothing blended. */
    const bool wants_ao = d->gpu != NULL && depth3_ao_strength(scene) > 0.0f;
    if (d->blend == NULL && (volumes || wants_ao)) d->blend = SDL_calloc(1, sizeof *d->blend);   /* zeroed: no GPU object yet */
    struct Depth3BlendPass *p = d->blend;
    if (p == NULL) return false;
    p->draw_count = 0;
    p->ao.on = false;
    if ((d->blend_count == 0 && !volumes && !wants_ao) || d->gpu == NULL || !ensure_objects(d) || !ensure_scene(d)) return false;
    p->near = SDL_max(scene->near, 1e-6f);
    const bool ao = depth3_ao_prepare(d, &p->ao, scene);
    if (d->blend_count == 0 && !volumes) return ao;   /* occlusion alone, or (it could not be made) nothing */
    if (d->blend_count == 0) return true;   /* volumes or points alone */
    depth3_blend_order(p->quads, d->blend_count, scene->eye, p->keys);
    /* cycle = true: last frame's instances may still be read by the GPU. */
    Depth3BlendInstance *dst = SDL_MapGPUTransferBuffer(d->gpu, p->transfer, true);
    if (dst == NULL) {
        SDL_Log("depth3: the blended quads could not be mapped: %s", SDL_GetError());
        return false;
    }
    for (Uint32 i = 0; i < d->blend_count; i++) {
        depth3_blend_instance(&p->quads[p->keys[i].index], scene->eye, &scene->view, &dst[i]);
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, p->transfer);
    p->draw_count = d->blend_count;
    return true;
}

void depth3_blend_upload(Depth3 *d, SDL_GPUCopyPass *copy)
{
    const struct Depth3BlendPass *p = d->blend;
    if (p == NULL || p->draw_count == 0) return;
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->transfer, .offset = 0 };
    const SDL_GPUBufferRegion dst = { .buffer = p->buffer, .offset = 0, .size = p->draw_count * (Uint32)sizeof(Depth3BlendInstance) };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);
}

SDL_GPUTexture *depth3_blend_scene(const Depth3 *d)
{
    return d->blend != NULL ? d->blend->scene : NULL;
}

void depth3_blend_draw_instances(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                                 const Depth3FragmentUniforms *fu, SDL_GPUBuffer *instances, Uint32 first, Uint32 count)
{
    const struct Depth3BlendPass *p = d->blend;
    if (count == 0 || p == NULL || p->pipeline == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
    const SDL_GPUBufferBinding binding = { .buffer = instances, .offset = 0 };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    const SDL_GPUTextureSamplerBinding samplers[2] = {
        { .texture = d->shadow_map, .sampler = d->shadow_sampler },
        { .texture = p->scene, .sampler = p->nearest },
    };
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
    depth3_lights_bind(d, pass);   /* the main pass's light lists (storage buffers after the two samplers) */
    depth3_probes_bind_buffer(d, pass, 2);   /* storage buffer 2: the irradiance probes (depth3d_probes.c) */
    const BlendUniforms bu = { .fade = { p->near, d->look.veil_near, d->look.veil_near_fade, 0.0f } };
    SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
    SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
    SDL_PushGPUFragmentUniformData(cmd, 1, &bu, sizeof bu);
    SDL_DrawGPUPrimitives(pass, 6, count, 0, first);   /* six corners a quad, one instance each, from 'first' on */
}

/* Quads 'first' .. 'first' + 'count' - 1 of the frame's sorted run, with
 * everything they read bound again (a volume drawn between two pieces
 * binds its own pipeline, samplers and second block). */
static void draw_quads(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                       const Depth3FragmentUniforms *fu, Uint32 first, Uint32 count)
{
    depth3_blend_draw_instances(d, pass, cmd, vu, fu, d->blend->buffer, first, count);
}

/* The quads from '*next' on and a block world's clear sections (depth3d_blocks.h) that are at least as far
 * as 'limit2' (squared, from the eye), far to near by their centres: each run of quads farther than the next
 * section, then each run of sections farther than the next quad (a tie: the quad first). */
static void draw_farther(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                         const Depth3FragmentUniforms *fu, Uint32 *next, float limit2)
{
    const struct Depth3BlendPass *p = d->blend;
    for (;;) {
        const float quad = *next < p->draw_count && p->keys[*next].distance2 >= limit2 ? p->keys[*next].distance2 : -1.0f;
        const float next_block = depth3_blocks_clear_next(d);
        const float block = next_block >= 0.0f && next_block >= limit2 ? next_block : -1.0f;
        if (quad < 0.0f && block < 0.0f) return;
        if (quad >= block) {   /* the quads down to the next section (each drawn at least once: progress) */
            Uint32 end = *next;
            while (end < p->draw_count && p->keys[end].distance2 >= limit2 && p->keys[end].distance2 >= block) end++;
            draw_quads(d, pass, cmd, vu, fu, *next, end - *next);
            *next = end;
        } else {               /* the sections down to the next quad */
            if (quad >= limit2) depth3_blocks_draw_clear(d, pass, cmd, vu, fu, quad, true);   /* strictly farther than the quad */
            else depth3_blocks_draw_clear(d, pass, cmd, vu, fu, limit2, false);
        }
    }
}

/* The quads, a block world's clear sections and the volumes, far to near: each volume after the quads and
 * sections farther than it (the quads' keys and the sections are sorted far to near too). */
static void draw_all(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                     const Depth3FragmentUniforms *fu)
{
    const struct Depth3BlendPass *p = d->blend;
    Depth3BlendKey volumes[DEPTH3_MAX_VOLUMES];
    const Vec3 eye = vec3(fu->eye_time[0], fu->eye_time[1], fu->eye_time[2]);
    depth3_volume_order(d, eye, volumes);   /* nothing written when there is none */
    Uint32 next = 0;                        /* the first quad not drawn yet */
    depth3_points_draw(d, pass, cmd, vu, false);   /* the point sets under everything blended */
    depth3_particles_draw(d, pass, cmd, vu, fu);    /* then the particles, the oldest first (depth3d_particles.h) */
    for (Uint32 i = 0; i < d->volume_count && depth3_volumes(d) != NULL; i++) {
        draw_farther(d, pass, cmd, vu, fu, &next, volumes[i].distance2);
        depth3_volume_draw(d, pass, cmd, vu, fu, volumes[i].index, p->scene, p->nearest);
    }
    draw_farther(d, pass, cmd, vu, fu, &next, -1.0f);
    depth3_points_draw(d, pass, cmd, vu, true);    /* ... and those over it */
}

void depth3_blend_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    struct Depth3BlendPass *p = d->blend;
    const bool particles = d->particles != NULL && d->particles->ready;
    if (p == NULL || (p->draw_count == 0 && depth3_volumes(d) == NULL && depth3_point_sets(d) == NULL && !p->ao.on && !particles &&
                      !depth3_blocks_clear_any(d))) {
        return;
    }
    const bool msaa = d->color_msaa != NULL;
    if (!msaa) {
        /* No multisampling: the main pass drew straight into the picture,
         * which cannot be read while it is drawn into again. A copy, alpha and all. */
        const SDL_GPUBlitInfo blit = {
            .source = { .texture = d->color, .w = d->width, .h = d->height },
            .destination = { .texture = p->scene, .w = d->width, .h = d->height },
            .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST,
        };
        SDL_BlitGPUTexture(cmd, &blit);
    }
    depth3_ao_compute(d, &p->ao, cmd, p->scene, p->nearest, p->near);   /* a pass of its own, from the scene copy */
    depth3_volume_compute(d, cmd, vu, fu, p->scene, p->nearest);   /* media's light, volumes marched small (depth3d_volume_compute.c) */
    depth3_particles_compute(d, cmd, p->scene, p->nearest);   /* stepped and collided on this frame's depth (depth3d_particles_gpu.c) */
    /* The same targets as the main pass, LOADED: what it drew is kept. */
    const SDL_GPUColorTargetInfo color = {
        .texture = msaa ? d->color_msaa : d->color,
        .load_op = SDL_GPU_LOADOP_LOAD,
        .store_op = msaa ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
        .resolve_texture = msaa ? d->color : NULL,
    };
    const SDL_GPUDepthStencilTargetInfo depth = {
        .texture = d->depth,
        .load_op = SDL_GPU_LOADOP_LOAD,
        .store_op = SDL_GPU_STOREOP_DONT_CARE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
    if (pass == NULL) {
        SDL_Log("depth3: the blended pass could not begin: %s", SDL_GetError());
        return;
    }
    depth3_ao_apply(d, &p->ao, pass, cmd, p->scene, p->nearest);   /* the opaque picture shaded, before any light is added */
    draw_all(d, pass, cmd, vu, fu);   /* the quads and the volumes, far to near */
    /* The picture's alpha back to 1: it goes into the 2D batch as an opaque picture. */
    SDL_BindGPUGraphicsPipeline(pass, p->alpha_pipeline);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}
