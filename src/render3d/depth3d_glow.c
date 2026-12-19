/* =============================================================================
 * render3d/depth3d_glow.c: the lens's own glow, laid on the lit picture
 * (render3d/depth3d_glow_internal.h; what a scene sets: render3d/depth3d_lens.h;
 * the sums: assets/shaders/engine_lens3d_glow.glsl)
 *
 * On the frame's command buffer, after the lens's exposure, before the
 * hand-over to the 2D batch:
 *   1. DOWN: engine_lens3d_glow_down.frag from the lit picture into level 0
 *      (half its size), the first step weighted against fireflies, then from
 *      each level into the next, half again;
 *   2. UP: engine_lens3d_glow_up.frag from the smallest level into the one
 *      above it, blended by the spread (bigger x (1 - spread) + tent x spread),
 *      up to level 0;
 *   3. MIX: the same shader from level 0 over the lit picture itself, blended
 *      by the share (picture x (1 - share) + glow x share), its alpha kept.
 * Each a render pass of its own: a pass may not read the texture it draws
 * into, so each reads the level the one before it wrote. Render passes, not
 * compute, because each step is a full-screen filter with bilinear taps
 * (the sampler averages 2 x 2 pixels in each tap for nothing) and the up
 * steps' mix is the blender's work, also for nothing.
 *
 * THE PICTURES: RGBA16F like the lit picture (render/postfx.h's format), so
 * a lamp a hundred times white keeps its light down the chain; a third of the
 * lit picture's bytes in all. They share nothing with the lens's metering,
 * which reads the picture BEFORE its exposure, where the glow wants it after.
 * ============================================================================= */
#include "render3d/depth3d.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_glow_internal.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"       /* shader_load */

/* What the glow keeps between frames. OWNED by the lens's pass (*glow). */
struct Depth3GlowPass {
    SDL_GPUGraphicsPipeline *down;   /* engine_lens3d_glow_down.frag, no blending */
    SDL_GPUGraphicsPipeline *up;     /* engine_lens3d_glow_up.frag, mixed by its alpha, the target's alpha kept */
    SDL_GPUSampler *sampler;         /* linear, clamped at the edges */
    SDL_GPUTexture *level[DEPTH3_GLOW_LEVELS];
    Uint32 level_w[DEPTH3_GLOW_LEVELS], level_h[DEPTH3_GLOW_LEVELS];
    int    levels;                   /* how many of level[] exist */
    Uint32 width, height;            /* the lit picture's size they were made for */
    bool   failed;                   /* the pipelines could not be made: not tried again */
};

/* ---- The pure parts ---------------------------------------------------------- */

int depth3_glow_sizes(Uint32 width, Uint32 height, Uint32 *w, Uint32 *h)
{
    int n = 0;
    Uint32 lw = width / 2, lh = height / 2;
    while (n < DEPTH3_GLOW_LEVELS && lw >= 8 && lh >= 8) {
        w[n] = lw;
        h[n] = lh;
        n++;
        lw /= 2;
        lh /= 2;
    }
    return n;
}

Uint64 depth3_glow_bytes(Uint32 width, Uint32 height)
{
    Uint32 w[DEPTH3_GLOW_LEVELS], h[DEPTH3_GLOW_LEVELS];
    const int n = depth3_glow_sizes(width, height, w, h);
    Uint64 bytes = 0;
    for (int i = 0; i < n; i++) bytes += (Uint64)w[i] * h[i] * 8u;   /* RGBA16F: four half floats a pixel */
    return bytes;
}

/* ---- The GPU objects ------------------------------------------------------------- */

static void release_levels(struct Depth3 *d, struct Depth3GlowPass *g)
{
    for (int i = 0; i < g->levels; i++) gpu_release_texture(d->gpu, g->level[i]);
    SDL_memset(g->level, 0, sizeof g->level);
    g->levels = 0;
    g->width = g->height = 0;
}

/* A full-screen pipeline (fullscreen.vert) with 'frag', into an RGBA16F
 * target: no blending, or (mixing) target = shader x a + target x (1 - a)
 * with the target's own alpha kept. */
static SDL_GPUGraphicsPipeline *make_pipeline(struct Depth3 *d, const char *frag, bool mixing, const char *tag)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };
        if (mixing) {
            target.blend_state = (SDL_GPUColorTargetBlendState){
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,   /* the target's alpha stays as it was */
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            };
        }
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .target_info = { .color_target_descriptions = &target, .num_color_targets = 1 },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, tag);
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The pass with its pipelines and sampler, made on the first call. NULL if they could not be made. */
static struct Depth3GlowPass *ensure(struct Depth3 *d, struct Depth3GlowPass **glow)
{
    if (*glow == NULL) {
        *glow = SDL_calloc(1, sizeof **glow);   /* zeroed: nothing made yet */
        if (*glow == NULL) return NULL;
    }
    struct Depth3GlowPass *g = *glow;
    if (g->failed) return NULL;
    if (g->up != NULL) return g;
    const SDL_GPUSamplerCreateInfo linear = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    g->sampler = gpu_create_sampler(d->gpu, &linear, "depth3.glow");
    g->down = g->sampler != NULL ? make_pipeline(d, "engine_lens3d_glow_down.frag.spv", false, "depth3.glow") : NULL;
    g->up = g->down != NULL ? make_pipeline(d, "engine_lens3d_glow_up.frag.spv", true, "depth3.glow") : NULL;
    if (g->up == NULL) {
        SDL_Log("depth3: the lens's glow could not be set up (%s): the picture is handed over without it", SDL_GetError());
        depth3_glow_release(d, glow);
        *glow = SDL_calloc(1, sizeof **glow);   /* kept, marked, so it is not tried again every frame */
        if (*glow != NULL) (*glow)->failed = true;
        return NULL;
    }
    return g;
}

/* The chain's pictures for the lit picture's size (made again when it changed). False if any could not be made. */
static bool ensure_levels(struct Depth3 *d, struct Depth3GlowPass *g)
{
    if (g->levels > 0 && g->width == d->width && g->height == d->height) return true;
    release_levels(d, g);
    Uint32 w[DEPTH3_GLOW_LEVELS], h[DEPTH3_GLOW_LEVELS];
    const int n = depth3_glow_sizes(d->width, d->height, w, h);
    for (int i = 0; i < n; i++) {
        const SDL_GPUTextureCreateInfo info = {
            .type = SDL_GPU_TEXTURETYPE_2D, .format = POSTFX_HDR_FORMAT,
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = w[i], .height = h[i], .layer_count_or_depth = 1, .num_levels = 1,
            .sample_count = SDL_GPU_SAMPLECOUNT_1,
        };
        g->level[i] = gpu_create_texture(d->gpu, &info, "depth3.glow");
        if (g->level[i] == NULL) {
            release_levels(d, g);
            return false;
        }
        g->level_w[i] = w[i];
        g->level_h[i] = h[i];
        g->levels = i + 1;   /* counted once it exists, so release_levels frees exactly these */
    }
    g->width = d->width;
    g->height = d->height;
    return n > 0;
}

void depth3_glow_release(struct Depth3 *d, struct Depth3GlowPass **glow)
{
    struct Depth3GlowPass *g = *glow;
    if (g == NULL) return;
    if (d->gpu != NULL) {
        release_levels(d, g);
        if (g->down != NULL) gpu_release_pipeline(d->gpu, g->down);
        if (g->up != NULL) gpu_release_pipeline(d->gpu, g->up);
        if (g->sampler != NULL) gpu_release_sampler(d->gpu, g->sampler);
    }
    SDL_free(g);
    *glow = NULL;
}

/* ---- Each frame ---------------------------------------------------------------- */

/* One full-screen pass of 'pipeline' into 'target', reading 'source' (of
 * 'source_w' x 'source_h' pixels), the block's z 'z'. LOAD keeps the target
 * for the mixing passes; DONT_CARE for the down ones, which write every pixel. */
static bool pass(struct Depth3GlowPass *g, SDL_GPUCommandBuffer *cmd, SDL_GPUGraphicsPipeline *pipeline,
                 SDL_GPUTexture *target, bool load, SDL_GPUTexture *source, Uint32 source_w, Uint32 source_h, float z)
{
    const SDL_GPUColorTargetInfo info = {
        .texture = target, .load_op = load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE,
        .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &info, 1, NULL);
    if (rp == NULL) return false;
    SDL_BindGPUGraphicsPipeline(rp, pipeline);
    const SDL_GPUTextureSamplerBinding binding = { .texture = source, .sampler = g->sampler };
    SDL_BindGPUFragmentSamplers(rp, 0, &binding, 1);
    const float block[4] = { 1.0f / (float)source_w, 1.0f / (float)source_h, z, 0.0f };   /* std140: one vec4 */
    SDL_PushGPUFragmentUniformData(cmd, 0, block, sizeof block);
    SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);   /* the one big triangle */
    SDL_EndGPURenderPass(rp);
    return true;
}

bool depth3_glow_run(struct Depth3 *d, struct Depth3GlowPass **glow, SDL_GPUCommandBuffer *cmd, float share,
                     float spread, float seen)
{
    if (d->gpu == NULL || cmd == NULL || d->color == NULL) return false;
    struct Depth3GlowPass *g = ensure(d, glow);
    if (g == NULL || !ensure_levels(d, g)) return false;
    share = SDL_clamp(share, 0.0f, 1.0f);   /* also turns a NaN into 0 .. 1 */
    spread = SDL_clamp(spread, 0.0f, 0.95f);
    const float karis = seen > 0.0f ? seen : 1.0f;   /* the firefly weighting judges the picture as it is seen */
    bool ok = true;
    SDL_GPUTexture *src = d->color;
    Uint32 sw = d->width, sh = d->height;
    for (int i = 0; i < g->levels && ok; i++) {
        ok = pass(g, cmd, g->down, g->level[i], false, src, sw, sh, i == 0 ? karis : 0.0f);
        src = g->level[i];
        sw = g->level_w[i];
        sh = g->level_h[i];
    }
    for (int i = g->levels - 1; i > 0 && ok; i--) {
        ok = pass(g, cmd, g->up, g->level[i - 1], true, g->level[i], g->level_w[i], g->level_h[i], spread);
    }
    if (ok) ok = pass(g, cmd, g->up, d->color, true, g->level[0], g->level_w[0], g->level_h[0], share);
    return ok;
}
