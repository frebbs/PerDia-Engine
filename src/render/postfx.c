/* =============================================================================
 * render/postfx.c: bloom + tone mapping (see postfx.h for the overview)
 * ============================================================================= */

#include "render/postfx.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

#include <stddef.h>   /* offsetof */
#include <string.h>   /* memset */
#include "render/shader.h"

/* Parameter blocks sent to the fragment shaders as uniforms. Their layout
 * must match the 'uniform Params' blocks in the .frag files. GLSL's "std140"
 * layout rules pad blocks to multiples of 16 bytes, so each struct is four
 * floats, with an unused 'pad' where needed. */
typedef struct DownParams {
    float texel[2];    /* size of ONE source pixel in texture coordinates (1/width, 1/height) */
    float ceiling;     /* above 0 on the first pass only (it applies the threshold and tames tiny bright spots): the brightest a pixel is to the glow */
    float threshold;   /* brightness below which nothing blooms */
} DownParams;
/* The layout is CHECKED when the code compiles: a block's bytes follow
 * std140 (a vec2 on an 8-byte boundary, a vec4 on a 16-byte one, the whole a
 * multiple of 16), and nothing at run time notices a member out of place,
 * the picture is only wrong. sizeof gives a struct's bytes, offsetof a
 * member's distance from its start; a wrong one stops the build. */
_Static_assert(sizeof(DownParams) == 16, "bloom_down.frag, block Params: 16 bytes");
_Static_assert(offsetof(DownParams, ceiling) == 8, "bloom_down.frag, block Params: ceiling");
_Static_assert(offsetof(DownParams, threshold) == 12, "bloom_down.frag, block Params: threshold");

typedef struct UpParams {
    float texel[2];   /* source pixel size, as above */
    float radius;     /* filter spread, in source pixels */
    float spread;     /* 0..1: the share the wider level gets in the mix */
} UpParams;
_Static_assert(sizeof(UpParams) == 16, "bloom_up.frag, block Params: 16 bytes");
_Static_assert(offsetof(UpParams, radius) == 8, "bloom_up.frag, block Params: radius");

typedef struct CompositeParams {
    float bloom_strength;
    float exposure;
    float crt;          /* 0 = off, 1 = on */
    float scanlines;    /* number of scanlines across the image height */
    float texel[2];     /* size of one output pixel in texture coordinates (1/width, 1/height) */
    float tone;         /* a PostTone: which tone map */
    float pad;          /* unused: GPU uniform blocks come in 16-byte steps, so the struct
                         * is padded to 32 bytes to match the shader's block exactly */
} CompositeParams;
_Static_assert(sizeof(CompositeParams) == 32, "composite.frag, block Params: 32 bytes");
_Static_assert(offsetof(CompositeParams, scanlines) == 12, "composite.frag, block Params: scanlines");
_Static_assert(offsetof(CompositeParams, texel) == 16, "composite.frag, block Params: texel");
_Static_assert(offsetof(CompositeParams, tone) == 24, "composite.frag, block Params: tone");

/* ---------------------------------------------------------------------------
 * Creation helpers
 * --------------------------------------------------------------------------- */

/* Builds a pipeline that draws one full-screen triangle (no vertex buffer:
 * fullscreen.vert makes up the corners from the vertex number) with the
 * given fragment shader. 'mixing' turns on "result = src * a + dst * (1 - a)"
 * blending (a: the alpha the shader writes), used to MIX each upsampled
 * bloom level into the next. */
static SDL_GPUGraphicsPipeline *make_pipeline(SDL_GPUDevice *gpu, SDL_GPUShader *vs,
                                              const char *frag_file, Uint32 num_samplers,
                                              SDL_GPUTextureFormat format, bool mixing)
{
    SDL_GPUShader *fs = shader_load(gpu, frag_file, SDL_GPU_SHADERSTAGE_FRAGMENT, num_samplers, 1);
    if (fs == NULL) {
        return NULL;
    }

    SDL_GPUColorTargetDescription target = { .format = format };
    if (mixing) {
        target.blend_state.enable_blend          = true;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op        = SDL_GPU_BLENDOP_ADD;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;   /* the target's alpha stays 1 */
        target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.alpha_blend_op        = SDL_GPU_BLENDOP_ADD;
    }

    /* Fields we don't mention in a designated initialiser are set to zero,
     * so 'vertex_input_state' is empty: this pipeline reads no vertex buffer. */
    SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader   = vs,
        .fragment_shader = fs,
        .primitive_type  = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .target_info = {
            .color_target_descriptions = &target,
            .num_color_targets         = 1,
        },
    };
    SDL_GPUGraphicsPipeline *pipeline = gpu_create_pipeline(gpu, &info, "postfx.pipeline");
    gpu_release_shader(gpu, fs);
    if (pipeline == NULL) {
        SDL_Log("Creating pipeline for '%s' failed: %s", frag_file, SDL_GetError());
    }
    return pipeline;
}

/* An HDR texture to draw into. With 'samples' = 1 it can also be READ
 * (sampled) in a later pass. A multisampled texture can't be sampled
 * directly: it must first be resolved into a normal one. */
static SDL_GPUTexture *make_target(SDL_GPUDevice *gpu, Uint32 width, Uint32 height,
                                   SDL_GPUSampleCount samples)
{
    SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    if (samples == SDL_GPU_SAMPLECOUNT_1) {
        usage |= SDL_GPU_TEXTUREUSAGE_SAMPLER;   /* '|=' adds a bit flag to the set */
    }
    SDL_GPUTextureCreateInfo info = {
        .type                 = SDL_GPU_TEXTURETYPE_2D,
        .format               = POSTFX_HDR_FORMAT,
        .usage                = usage,
        .width                = width,
        .height               = height,
        .layer_count_or_depth = 1,
        .num_levels           = 1,
        .sample_count         = samples,
    };
    SDL_GPUTexture *tex = gpu_create_texture(gpu, &info, "postfx.target");   /* render/gpu_ledger.h: counted */
    static bool told;   /* logged once: a pass that asks again every frame (a refusal by the GPU budget) would fill the log */
    if (tex == NULL && !told) {
        SDL_Log("Creating a %ux%u HDR texture failed: %s", width, height, SDL_GetError());
        told = true;
    }
    return tex;
}

/* Releases the size-dependent textures. Safe to call when none exist.
 * Releasing a texture the GPU is still reading from a previous frame is
 * fine: SDL waits until the GPU is done before really freeing it. */
static void release_targets(PostFx *fx)
{
    for (int i = 0; i < fx->bloom_levels; i++) {
        gpu_release_texture(fx->gpu, fx->bloom[i]);
        fx->bloom[i] = NULL;
    }
    fx->bloom_levels = 0;
    if (fx->scene) {
        gpu_release_texture(fx->gpu, fx->scene);
        fx->scene = NULL;
    }
    if (fx->scene_msaa) {
        gpu_release_texture(fx->gpu, fx->scene_msaa);
        fx->scene_msaa = NULL;
    }
    fx->width  = 0;
    fx->height = 0;
}

PostLook postfx_look_default(void)
{
    return (PostLook){ .bloom_strength = 1.0f, .bloom_threshold = 0.6f, .bloom_spread = 0.6f, .bloom_ceiling = 12.0f,
                       .exposure = 1.0f, .tone = POST_TONE_FILM };
}

void postfx_set_look(PostFx *fx, const PostLook *look)
{
    /* Every number kept where the shaders can work with it: a threshold or
     * a ceiling of 0 would divide by 0 or mark every pass as "not the first". */
    fx->look.bloom_strength  = SDL_clamp(look->bloom_strength, 0.0f, 8.0f);
    fx->look.bloom_threshold = SDL_clamp(look->bloom_threshold, 0.0f, 64.0f);
    fx->look.bloom_spread    = SDL_clamp(look->bloom_spread, 0.0f, 0.95f);
    fx->look.bloom_ceiling   = SDL_clamp(look->bloom_ceiling, 0.25f, 4096.0f);
    fx->look.exposure        = SDL_clamp(look->exposure, 0.01f, 64.0f);
    fx->look.tone            = look->tone == POST_TONE_NEUTRAL ? POST_TONE_NEUTRAL : POST_TONE_FILM;
}

/* ---------------------------------------------------------------------------
 * Init / shutdown / resize
 * --------------------------------------------------------------------------- */

bool postfx_init(PostFx *fx, SDL_GPUDevice *gpu, SDL_GPUTextureFormat output_format)
{
    memset(fx, 0, sizeof *fx);
    fx->gpu            = gpu;
    fx->bloom_enabled  = true;
    fx->look           = postfx_look_default();

    /* Not every GPU can render into every format. RGBA16F is supported by
     * practically all Vulkan GPUs, but asking first gives a clear message. */
    if (!SDL_GPUTextureSupportsFormat(gpu, POSTFX_HDR_FORMAT, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        SDL_Log("This GPU can't render to RGBA16F textures");
        return false;
    }

    /* Anti-aliasing: use 4x MSAA if the GPU supports it for our format,
     * otherwise carry on without (the game still works, just more jaggy). */
    fx->sample_count = SDL_GPU_SAMPLECOUNT_1;
    if (SDL_GPUTextureSupportsSampleCount(gpu, POSTFX_HDR_FORMAT, POSTFX_MSAA_SAMPLES)) {
        fx->sample_count = POSTFX_MSAA_SAMPLES;
    } else {
        SDL_Log("4x MSAA not supported; anti-aliasing is off");
    }

    /* Linear filtering blends the 4 nearest pixels when we sample between
     * them; that's what makes downsampling smooth. CLAMP_TO_EDGE stops the
     * blur from wrapping round and pulling in light from the opposite edge. */
    SDL_GPUSamplerCreateInfo sampler_info = {
        .min_filter     = SDL_GPU_FILTER_LINEAR,
        .mag_filter     = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    fx->sampler = gpu_create_sampler(gpu, &sampler_info, "postfx.sampler");

    /* All three passes share the same vertex shader, so load it once. */
    SDL_GPUShader *vs = shader_load(gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    if (vs != NULL) {
        /* The counts are the samplers each .frag declares (src; scene and
         * bloom); make_pipeline adds its one uniform block, Params. */
        fx->down_pipeline      = make_pipeline(gpu, vs, "bloom_down.frag.spv", 1, POSTFX_HDR_FORMAT, false);
        fx->up_pipeline        = make_pipeline(gpu, vs, "bloom_up.frag.spv",   1, POSTFX_HDR_FORMAT, true);
        fx->composite_pipeline = make_pipeline(gpu, vs, "composite.frag.spv",  2, output_format, false);
        gpu_release_shader(gpu, vs);
    }

    if (fx->sampler == NULL || fx->down_pipeline == NULL || fx->up_pipeline == NULL ||
        fx->composite_pipeline == NULL) {
        SDL_Log("Post-processing setup failed: %s", SDL_GetError());
        postfx_shutdown(fx);
        return false;
    }
    return true;
}

void postfx_shutdown(PostFx *fx)
{
    if (fx->gpu == NULL) {
        return;   /* never initialised */
    }
    release_targets(fx);
    if (fx->composite_pipeline) gpu_release_pipeline(fx->gpu, fx->composite_pipeline);
    if (fx->up_pipeline)        gpu_release_pipeline(fx->gpu, fx->up_pipeline);
    if (fx->down_pipeline)      gpu_release_pipeline(fx->gpu, fx->down_pipeline);
    if (fx->sampler)            gpu_release_sampler(fx->gpu, fx->sampler);
    fx->composite_pipeline = NULL;
    fx->up_pipeline        = NULL;
    fx->down_pipeline      = NULL;
    fx->sampler            = NULL;
}

bool postfx_resize(PostFx *fx, Uint32 width, Uint32 height)
{
    if (fx->scene != NULL && fx->width == width && fx->height == height) {
        return true;   /* already the right size: the usual case */
    }
    release_targets(fx);
    if (width == 0 || height == 0) {
        return false;
    }

    fx->scene = make_target(fx->gpu, width, height, SDL_GPU_SAMPLECOUNT_1);
    if (fx->scene == NULL) {
        return false;
    }
    if (fx->sample_count != SDL_GPU_SAMPLECOUNT_1) {
        fx->scene_msaa = make_target(fx->gpu, width, height, fx->sample_count);
        if (fx->scene_msaa == NULL) {
            release_targets(fx);
            return false;
        }
    }
    fx->width  = width;
    fx->height = height;

    /* Each bloom level is half the size of the one before (integer division
     * rounds down). Stop before they get uselessly tiny. */
    Uint32 w = width / 2, h = height / 2;
    while (fx->bloom_levels < POSTFX_MAX_BLOOM_LEVELS && w >= 8 && h >= 8) {
        int i = fx->bloom_levels;
        fx->bloom[i] = make_target(fx->gpu, w, h, SDL_GPU_SAMPLECOUNT_1);
        if (fx->bloom[i] == NULL) {
            release_targets(fx);
            return false;
        }
        fx->bloom_width[i]  = w;
        fx->bloom_height[i] = h;
        fx->bloom_levels++;   /* count it only once it exists, so release_targets frees exactly these */
        w /= 2;
        h /= 2;
    }
    return true;
}

/* ---------------------------------------------------------------------------
 * Per frame
 * --------------------------------------------------------------------------- */

void postfx_scene_target(const PostFx *fx, SDL_GPUColorTargetInfo *info)
{
    /* '*info = (SDL_GPUColorTargetInfo){...}' overwrites the whole struct
     * the pointer points at; unnamed fields become zero. */
    *info = (SDL_GPUColorTargetInfo){
        .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f },
        .load_op     = SDL_GPU_LOADOP_CLEAR,
    };
    if (fx->scene_msaa != NULL) {
        info->texture         = fx->scene_msaa;
        /* RESOLVE: average the samples into 'scene' when the pass ends,
         * and throw the multisampled data away (it's never needed again,
         * and not storing it saves memory bandwidth). */
        info->store_op        = SDL_GPU_STOREOP_RESOLVE;
        info->resolve_texture = fx->scene;
    } else {
        info->texture  = fx->scene;
        info->store_op = SDL_GPU_STOREOP_STORE;
    }
}

/* One full-screen pass: bind 'pipeline', read 'num_inputs' textures, write
 * 'target'. 'load_op' says what happens to the target's old contents:
 * DONT_CARE (we overwrite every pixel anyway), LOAD (keep them, so additive
 * blending adds on top) or CLEAR. */
static void run_pass(PostFx *fx, SDL_GPUCommandBuffer *cmd, SDL_GPUGraphicsPipeline *pipeline,
                     SDL_GPUTexture *target, SDL_GPULoadOp load_op, const SDL_GPUViewport *viewport,
                     SDL_GPUTexture *const *inputs, Uint32 num_inputs,
                     const void *params, Uint32 params_size)
{
    SDL_GPUColorTargetInfo target_info = {
        .texture     = target,
        .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f },
        .load_op     = load_op,
        .store_op    = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target_info, 1, NULL);
    if (viewport != NULL) {
        SDL_SetGPUViewport(pass, viewport);   /* otherwise: the whole target */
    }
    SDL_BindGPUGraphicsPipeline(pass, pipeline);

    /* Pair each input texture with our sampler. A small fixed array on the
     * stack is enough: no pass reads more than 2 textures. */
    SDL_GPUTextureSamplerBinding bindings[2];
    for (Uint32 i = 0; i < num_inputs && i < 2; i++) {
        bindings[i].texture = inputs[i];
        bindings[i].sampler = fx->sampler;
    }
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, num_inputs);

    /* 'params' is a 'const void *': a pointer to bytes of any type. SDL just
     * copies 'params_size' bytes from there, so any of our Params structs works. */
    SDL_PushGPUFragmentUniformData(cmd, 0, params, params_size);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);   /* 3 vertices = the one big triangle */
    SDL_EndGPURenderPass(pass);
}

void postfx_apply(PostFx *fx, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *output,
                  const SDL_GPUViewport *viewport)
{
    bool bloom = fx->bloom_enabled && fx->bloom_levels > 0;

    if (bloom) {
        /* 1. Downsample: scene -> bloom[0] -> bloom[1] -> ... Each pass reads
         *    the previous (twice as big) image. */
        SDL_GPUTexture *src = fx->scene;
        Uint32 src_w = fx->width, src_h = fx->height;
        for (int i = 0; i < fx->bloom_levels; i++) {
            DownParams p = {
                .texel = { 1.0f / (float)src_w, 1.0f / (float)src_h },
                .ceiling    = (i == 0) ? fx->look.bloom_ceiling : 0.0f,
                .threshold  = fx->look.bloom_threshold,
            };
            run_pass(fx, cmd, fx->down_pipeline, fx->bloom[i], SDL_GPU_LOADOP_DONT_CARE, NULL,
                     &src, 1, &p, sizeof p);
            src   = fx->bloom[i];
            src_w = fx->bloom_width[i];
            src_h = fx->bloom_height[i];
        }

        /* 2. Upsample: from the smallest level back up, blur each level and
         *    MIX it into the next bigger one. bloom[0] ends up holding a
         *    weighted average of all levels (weights that add up to 1): a
         *    tight glow plus ever wider, ever fainter halos. */
        for (int i = fx->bloom_levels - 1; i > 0; i--) {
            UpParams p = {
                .texel  = { 1.0f / (float)fx->bloom_width[i], 1.0f / (float)fx->bloom_height[i] },
                .radius = 1.0f,
                .spread = fx->look.bloom_spread,
            };
            run_pass(fx, cmd, fx->up_pipeline, fx->bloom[i - 1], SDL_GPU_LOADOP_LOAD, NULL,
                     &fx->bloom[i], 1, &p, sizeof p);
        }
    }

    /* 3. Composite into the window. */
    postfx_composite(fx, cmd, output, viewport);
}

void postfx_composite(PostFx *fx, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *output,
                      const SDL_GPUViewport *viewport)
{
    /* CLEAR paints the letterbox bars black; the viewport limits drawing to
     * the game area. With bloom off we still need a second texture bound, so
     * pass the scene twice and add zero of it. */
    bool bloom = fx->bloom_enabled && fx->bloom_levels > 0;
    CompositeParams p = {
        .bloom_strength = bloom ? fx->look.bloom_strength : 0.0f,
        .exposure       = fx->look.exposure,
        .crt            = fx->crt_enabled ? 1.0f : 0.0f,
        /* One scanline every 3 real pixels, whatever the window size, so
         * the lines stay crisp instead of forming moire patterns. */
        .scanlines      = SDL_max(viewport->h / 3.0f, 1.0f),
        /* The CRT colour fringe is measured in real pixels (see composite.frag). */
        .texel          = { 1.0f / SDL_max(viewport->w, 1.0f), 1.0f / SDL_max(viewport->h, 1.0f) },
        .tone           = (float)fx->look.tone,
        .pad            = 0.0f,
    };
    SDL_GPUTexture *inputs[2] = { fx->scene, bloom ? fx->bloom[0] : fx->scene };
    run_pass(fx, cmd, fx->composite_pipeline, output, SDL_GPU_LOADOP_CLEAR, viewport,
             inputs, 2, &p, sizeof p);
}
