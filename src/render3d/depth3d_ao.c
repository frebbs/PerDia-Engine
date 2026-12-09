/* =============================================================================
 * render3d/depth3d_ao.c: AMBIENT OCCLUSION of the lit pass (see depth3d_ao_internal.h)
 *
 * Two steps a frame, both one triangle over the screen (fullscreen.vert):
 *   1. depth3_ao_compute: a render pass into a half-size, one-channel
 *      texture; engine_ao3d.frag reads the opaque picture's depth (its
 *      alpha) and writes how open each pixel is to the sky's light (1: all
 *      of it). Half size: a quarter of the pixels to work out, and the
 *      result is smooth enough to be scaled up.
 *   2. depth3_ao_apply: the first draw of the blended sub-pass;
 *      engine_ao3d_apply.frag blurs that among pixels of like depth and the
 *      pipeline MULTIPLIES the picture by it (blend: result = what is
 *      there x the shader's colour; only red, green and blue are written,
 *      so the depth in the alpha stays for the quads that follow).
 *
 * Every GPU object goes through the ledger's wrappers (render/gpu_ledger.h),
 * tagged "ao.*".
 * ============================================================================= */
#include "render3d/depth3d_ao_internal.h"

#include "render/gpu_ledger.h"
#include "render/postfx.h"   /* POSTFX_HDR_FORMAT: the picture's format */
#include "render/shader.h"

/* The block 'Ao' of engine_ao3d.frag, member for member (std140: two vec4s). */
typedef struct AoUniforms {
    float view[4];    /* x: tan(half the view across), y: tan(half the view up), z: the near plane, w: the radius (metres) */
    float shape[4];   /* x: the strength, y, z: one picture pixel in uv, w: unused */
} AoUniforms;
_Static_assert(sizeof(AoUniforms) == 32, "engine_ao3d.frag, block Ao: 32 bytes");

/* The block 'Apply' of engine_ao3d_apply.frag (std140: one vec4). */
typedef struct ApplyUniforms {
    float texel[4];   /* x, y: one pixel of the occlusion in uv */
} ApplyUniforms;
_Static_assert(sizeof(ApplyUniforms) == 16, "engine_ao3d_apply.frag, block Apply: 16 bytes");

static const SDL_GPUTextureFormat AO_FORMAT = SDL_GPU_TEXTUREFORMAT_R8_UNORM;   /* one number 0..1 a pixel */
static const float AO_RADIUS_DEFAULT = 0.5f;   /* metres: a scene that gives none */

float depth3_ao_strength(const Depth3Scene *scene)
{
    const float s = scene->ambient_occlusion;
    if (!(s > 0.0f)) return 0.0f;   /* 0, below, or a NaN (which fails every comparison) */
    return SDL_min(s, DEPTH3_AO_STRENGTH_MAX);
}

float depth3_ao_radius(const Depth3Scene *scene)
{
    const float r = scene->ambient_occlusion_radius;
    if (!(r > 0.0f)) return AO_RADIUS_DEFAULT;
    return SDL_max(r, DEPTH3_AO_RADIUS_MIN);
}

float depth3_ao_reach(float radius, float distance, float tan_half)
{
    return radius / (2.0f * SDL_max(tan_half, 1e-6f) * SDL_max(distance, 1e-6f));
}

/* The pipeline that works the occlusion out: one triangle into the map, no blending. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_ao3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = AO_FORMAT };
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .target_info = { .color_target_descriptions = &target, .num_color_targets = 1 },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "ao.compute");
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The pipeline that lays it on the picture: the lit pass's own targets
 * (multisampled colour, depth present but neither tested nor written),
 * MULTIPLY blending, and a write mask without the alpha. */
static SDL_GPUGraphicsPipeline *make_apply_pipeline(Depth3 *d)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_ao3d_apply.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = {
            .format = POSTFX_HDR_FORMAT,
            .blend_state = {
                .enable_blend = true,
                /* result = source x DST_COLOR + destination x 0: the picture times the shader's colour. */
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
                .enable_color_write_mask = true,
                .color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B,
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
        pipeline = gpu_create_pipeline(d->gpu, &info, "ao.apply");
    }
    gpu_release_shader(d->gpu, vs);
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The pipelines and the sampler, made once. False (logged once, remembered): no occlusion. */
static bool ensure_objects(Depth3 *d, Depth3Ao *ao)
{
    if (ao->failed) return false;
    if (ao->pipeline != NULL) return true;
    const SDL_GPUSamplerCreateInfo linear = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    const bool format_ok = SDL_GPUTextureSupportsFormat(d->gpu, AO_FORMAT, SDL_GPU_TEXTURETYPE_2D,
                                                        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (format_ok) {
        ao->pipeline = make_pipeline(d);
        ao->apply_pipeline = make_apply_pipeline(d);
        ao->linear = gpu_create_sampler(d->gpu, &linear, "ao.sampler");
    }
    if (ao->pipeline == NULL || ao->apply_pipeline == NULL || ao->linear == NULL) {
        SDL_Log("depth3: ambient occlusion could not be set up: %s", SDL_GetError());
        ao->failed = true;
        return false;
    }
    return true;
}

/* The map at half the picture's size (rounded up), made again when that changes. */
static bool ensure_map(Depth3 *d, Depth3Ao *ao)
{
    const Uint32 w = (d->width + 1u) / 2u, h = (d->height + 1u) / 2u;
    if (ao->map != NULL && ao->map_w == w && ao->map_h == h) return true;
    if (ao->map != NULL) gpu_release_texture(d->gpu, ao->map);
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = AO_FORMAT,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    ao->map = gpu_create_texture(d->gpu, &info, "ao.map");
    ao->map_w = w;
    ao->map_h = h;
    if (ao->map == NULL) SDL_Log("depth3: the ambient occlusion's texture failed: %s", SDL_GetError());
    return ao->map != NULL;
}

bool depth3_ao_prepare(Depth3 *d, Depth3Ao *ao, const Depth3Scene *scene)
{
    ao->on = false;
    ao->strength = depth3_ao_strength(scene);
    if (ao->strength <= 0.0f || d->gpu == NULL || d->width == 0 || d->height == 0) return false;
    if (!ensure_objects(d, ao) || !ensure_map(d, ao)) return false;
    ao->radius = depth3_ao_radius(scene);
    ao->tan_x = SDL_tanf(scene->fov_x * 0.5f);
    ao->tan_y = ao->tan_x * (float)d->height / (float)d->width;   /* the view up, by the picture's shape (depth3_view_projection) */
    ao->on = true;
    return true;
}

void depth3_ao_compute(Depth3 *d, Depth3Ao *ao, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene_copy, SDL_GPUSampler *nearest,
                       float near)
{
    if (!ao->on || scene_copy == NULL) return;
    const SDL_GPUColorTargetInfo target = {
        .texture = ao->map,
        .load_op = SDL_GPU_LOADOP_DONT_CARE,   /* every pixel is written */
        .store_op = SDL_GPU_STOREOP_STORE,
        .cycle = true,                         /* last frame's may still be read by the GPU */
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    if (pass == NULL) {
        SDL_Log("depth3: the ambient occlusion's pass could not begin: %s", SDL_GetError());
        ao->on = false;   /* nothing to lay on the picture this frame */
        return;
    }
    SDL_BindGPUGraphicsPipeline(pass, ao->pipeline);
    const SDL_GPUTextureSamplerBinding sampler = { .texture = scene_copy, .sampler = nearest };
    SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
    const AoUniforms u = {
        .view = { ao->tan_x, ao->tan_y, near, ao->radius },
        .shape = { ao->strength, 1.0f / (float)d->width, 1.0f / (float)d->height, 0.0f },
    };
    SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void depth3_ao_apply(Depth3 *d, const Depth3Ao *ao, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                     SDL_GPUTexture *scene_copy, SDL_GPUSampler *nearest)
{
    (void)d;
    if (!ao->on || scene_copy == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, ao->apply_pipeline);
    const SDL_GPUTextureSamplerBinding samplers[2] = {
        { .texture = ao->map, .sampler = ao->linear },
        { .texture = scene_copy, .sampler = nearest },
    };
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
    const ApplyUniforms u = { .texel = { 1.0f / (float)ao->map_w, 1.0f / (float)ao->map_h, 0.0f, 0.0f } };
    SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

void depth3_ao_shutdown(Depth3 *d, Depth3Ao *ao)
{
    if (d->gpu == NULL) return;
    gpu_release_pipeline(d->gpu, ao->pipeline);   /* each safe on NULL */
    gpu_release_pipeline(d->gpu, ao->apply_pipeline);
    gpu_release_sampler(d->gpu, ao->linear);
    if (ao->map != NULL) gpu_release_texture(d->gpu, ao->map);
    *ao = (Depth3Ao){ 0 };
}
