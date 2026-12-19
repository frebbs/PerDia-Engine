/* =============================================================================
 * render3d/depth3d_lens.c: the lens: the clock its adaptation steps by, the
 * metering on the GPU, the exposure laid on the lit picture, its own glow,
 * and the hand-over of the picture to the 2D batch (see depth3d_lens.h)
 *
 * depth3_end calls depth3_lens_hand_over after the lit picture is drawn. A
 * MANUAL lens is only a number: the hand-over sprite's tint (2^EV; the 2D
 * batch's colours are floats, so a tint above 1 brightens), which costs
 * nothing. An AUTO one first makes its GPU objects (once), then records on
 * the frame's command buffer:
 *   1. (the first frame only) a CLEAR of the bins;
 *   2. the COUNT: engine_lens3d_meter.comp over the picture, a thread for
 *      every 2 x 2 pixels, into the bins: the picture BEFORE any exposure;
 *   3. the ADAPT: engine_lens3d_adapt.comp, one thread: the mean, the
 *      target, the step by the clock's keeps, the 1 x 1 texture written,
 *      the bins zeroed for the next frame;
 *   4. the APPLY: one triangle over the picture (engine_lens3d_apply.frag),
 *      blended by MULTIPLYING: the picture times the 1 x 1 texture's red.
 * Each dispatch is a compute pass of its own (render/gpu_compute.h), so each
 * sees the one before it; the apply's render pass comes after them. Then,
 * for a lens with its own GLOW, the glow's passes over the (exposed) picture
 * (depth3d_glow.c), and last the 2D batch's sprite. Only the lit picture is
 * exposed and glows by the lens: 2D drawn after it, in any layer, keeps its
 * colours.
 * ============================================================================= */
#include "render3d/depth3d.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_glow_internal.h"   /* the lens's own glow: depth3_glow_run */
#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/shader.h"       /* shader_load: the apply's two shaders */
#include "render/layer.h"        /* renderer_set_kind: the hand-over's RENDER_KIND_OWN_GLOW */
#include "core/config.h"         /* GAME_TICK_DT, GAME_WIDTH, GAME_HEIGHT */

/* What a lens keeps between frames: the metering's GPU objects and its
 * clock, and the glow's pass. OWNED by the Depth3 (d->lens), made on the
 * first frame that meters or glows by the lens. */
struct Depth3LensPass {
    GpuCompute        meter;      /* engine_lens3d_meter.comp: clear, count */
    GpuCompute        adapt;      /* engine_lens3d_adapt.comp: mean, target, step */
    GpuComputeTexture exposure;   /* 1 x 1, RGBA16F: red the multiplier the apply reads */
    SDL_GPUGraphicsPipeline *apply;   /* the picture times that multiplier (engine_lens3d_apply.frag) */
    SDL_GPUBuffer    *bins;       /* DEPTH3_LENS_BINS counts, then the state (the EV in force, the target, the mean) */
    SDL_GPUSampler   *sampler;    /* linear, clamped: the count reads the picture's 2 x 2 averages through it */
    Depth3LensClock   clock;
    bool              failed;     /* the metering's objects could not be made: not tried again (the lens is then MANUAL) */
    struct Depth3GlowPass *glow;  /* OWNED: the lens's own glow (depth3d_glow.c), NULL until a scene asks for it */
};

/* The bins buffer: the counts and four words of state after them (engine_lens3d_adapt.comp). */
#define LENS_BUFFER_BYTES ((Uint32)((DEPTH3_LENS_BINS + 4) * sizeof(Uint32)))
/* The count's group: 16 x 16 threads, each 2 x 2 pixels (engine_lens3d_meter.comp's local size). */
enum { LENS_THREADS = 16 };

static const GpuComputeDesc METER_DESC = { .samplers = 1, .readwrite_buffers = 1, .uniform_buffers = 1,
                                           .threads_x = LENS_THREADS, .threads_y = LENS_THREADS, .threads_z = 1 };
static const GpuComputeDesc ADAPT_DESC = { .readwrite_textures = 1, .readwrite_buffers = 1, .uniform_buffers = 1,
                                           .threads_x = 1, .threads_y = 1, .threads_z = 1 };

/* ---- The pure parts ---------------------------------------------------------- */

Depth3Lens depth3_lens_glow(Depth3Lens lens)
{
    lens.glow = DEPTH3_GLOW_LENS;
    lens.glow_share = DEPTH3_LENS_GLOW_SHARE;
    lens.glow_spread = DEPTH3_LENS_GLOW_SPREAD;
    return lens;
}

Depth3Lens depth3_lens_auto(Uint64 tick)
{
    return (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_AUTO, .ev = 0.0f, .ev_min = DEPTH3_LENS_EV_MIN,
                         .ev_max = DEPTH3_LENS_EV_MAX, .to_light = DEPTH3_LENS_TO_LIGHT, .to_dark = DEPTH3_LENS_TO_DARK,
                         .tick = tick };
}

float depth3_lens_keep(Uint64 ticks, float seconds)
{
    if (ticks == 0) return 1.0f;
    if (!(seconds > 0.0f)) return 0.0f;   /* 0, below, or not a number: at once */
    return SDL_expf(-(float)ticks * GAME_TICK_DT / seconds);
}

bool depth3_lens_clock_step(Depth3LensClock *clock, Uint64 tick, Uint64 *ticks)
{
    *ticks = 0;
    const bool carry_on = clock->primed && tick >= clock->last;
    if (carry_on) *ticks = SDL_min(tick - clock->last, (Uint64)DEPTH3_LENS_MAX_TICKS);
    clock->last = tick;
    clock->primed = true;
    return carry_on;
}

/* ---- The GPU objects ------------------------------------------------------------- */

static void release_objects(Depth3 *d, struct Depth3LensPass *p)
{
    gpu_compute_release(&p->meter, d->gpu);
    gpu_compute_release(&p->adapt, d->gpu);
    gpu_compute_texture_release(&p->exposure, d->gpu);
    if (p->bins != NULL) gpu_release_buffer(d->gpu, p->bins);
    if (p->sampler != NULL) gpu_release_sampler(d->gpu, p->sampler);
    if (p->apply != NULL) gpu_release_pipeline(d->gpu, p->apply);
    p->bins = NULL;
    p->sampler = NULL;
    p->apply = NULL;
    p->clock = (Depth3LensClock){ 0 };
}

/* The apply's pipeline: one triangle over the lit picture (HDR, single-
 * sampled), MULTIPLY blending (picture = shader's colour x picture), the
 * picture's alpha kept (the blended sub-pass keeps depth there). */
static SDL_GPUGraphicsPipeline *make_apply(Depth3 *d)
{
    SDL_GPUShader *vs = shader_load(d->gpu, "fullscreen.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_lens3d_apply.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = {
            .format = POSTFX_HDR_FORMAT,
            .blend_state = {
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR,   /* source x picture + picture x 0 */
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
            .target_info = { .color_target_descriptions = &target, .num_color_targets = 1 },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "lens.apply");
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The lens's pass, made (zeroed) on the first call: NULL if there is no GPU. */
static struct Depth3LensPass *lens_pass(Depth3 *d)
{
    if (d->gpu == NULL || d->collecting) return NULL;
    if (d->lens == NULL) d->lens = SDL_calloc(1, sizeof *d->lens);   /* zeroed: no objects, the clock not primed */
    return d->lens;
}

/* The pass with the metering's objects, made on the first call: NULL
 * (logged once) if there is no GPU or they could not be made. */
static struct Depth3LensPass *ensure(Depth3 *d)
{
    struct Depth3LensPass *p = lens_pass(d);
    if (p == NULL || p->failed) return NULL;
    if (p->apply != NULL) return p;
    const SDL_GPUSamplerCreateInfo linear = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    const bool made = gpu_compute_load(&p->meter, d->gpu, "engine_lens3d_meter.comp.spv", &METER_DESC, "lens.meter") &&
                      gpu_compute_load(&p->adapt, d->gpu, "engine_lens3d_adapt.comp.spv", &ADAPT_DESC, "lens.adapt") &&
                      gpu_compute_texture_2d(&p->exposure, d->gpu, 1, 1, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                             "lens.exposure");
    p->bins = made ? gpu_compute_buffer(d->gpu, LENS_BUFFER_BYTES, "lens.bins") : NULL;
    p->sampler = p->bins != NULL ? gpu_create_sampler(d->gpu, &linear, "lens.sampler") : NULL;
    p->apply = p->sampler != NULL ? make_apply(d) : NULL;
    if (p->apply == NULL) {
        SDL_Log("depth3: the lens's metering could not be set up (%s): its exposure is set, not metered", SDL_GetError());
        release_objects(d, p);
        p->failed = true;
        return NULL;
    }
    return p;
}

void depth3_lens_shutdown(Depth3 *d)
{
    if (d->lens == NULL) return;
    if (d->gpu != NULL) release_objects(d, d->lens);
    depth3_glow_release(d, &d->lens->glow);
    SDL_free(d->lens);
    d->lens = NULL;
}

/* ---- Each frame ---------------------------------------------------------------- */

/* The three dispatches of one frame's metering (the clear only when the bins
 * were never zeroed: the adapt zeroes them after each frame). False if any
 * could not be recorded. */
static bool meter(Depth3 *d, struct Depth3LensPass *p, SDL_GPUCommandBuffer *cmd, const Depth3Lens *lens)
{
    Uint64 ticks = 0;
    const bool was_primed = p->clock.primed;
    const bool carry_on = depth3_lens_clock_step(&p->clock, lens->tick, &ticks);
    const SDL_GPUTextureSamplerBinding picture[1] = { { .texture = d->color, .sampler = p->sampler } };
    SDL_GPUBuffer *bins[1] = { p->bins };
    SDL_GPUTexture *exposure[1] = { p->exposure.texture };
    bool ok = true;
    if (!was_primed) {
        const float clear[4] = { (float)d->width, (float)d->height, 0.0f, 0.0f };
        const GpuComputeBinds binds = { .samplers = picture, .readwrite_buffers = bins, .uniforms = { clear },
                                        .uniform_sizes = { sizeof clear } };
        ok = gpu_compute_dispatch(cmd, &p->meter, &binds, 1, 1, 1);
    }
    const float count[4] = { (float)d->width, (float)d->height, 1.0f, 0.0f };
    const GpuComputeBinds count_binds = { .samplers = picture, .readwrite_buffers = bins, .uniforms = { count },
                                          .uniform_sizes = { sizeof count } };
    ok = ok && gpu_compute_dispatch(cmd, &p->meter, &count_binds, gpu_compute_groups((d->width + 1) / 2, LENS_THREADS),
                                    gpu_compute_groups((d->height + 1) / 2, LENS_THREADS), 1);
    /* The block Adapt (std140: two vec4). The limits put in order: a game that swapped them gets the same range. */
    const float lo = SDL_min(lens->ev_min, lens->ev_max), hi = SDL_max(lens->ev_min, lens->ev_max);
    const float block[8] = {
        SDL_clamp(lens->ev, -16.0f, 16.0f), SDL_clamp(lo, -16.0f, 16.0f), SDL_clamp(hi, -16.0f, 16.0f), carry_on ? 1.0f : 0.0f,
        depth3_lens_keep(ticks, lens->to_dark), depth3_lens_keep(ticks, lens->to_light), 0.0f, 0.0f,
    };
    const GpuComputeBinds adapt_binds = { .readwrite_textures = exposure, .readwrite_buffers = bins,
                                          .uniforms = { block }, .uniform_sizes = { sizeof block } };
    ok = ok && gpu_compute_dispatch(cmd, &p->adapt, &adapt_binds, 1, 1, 1);
    if (!ok) p->clock.primed = false;   /* start again from a clear next frame */
    return ok;
}

/* The picture times the exposure the adapt left in the 1 x 1 texture. False if the pass could not begin. */
static bool apply(Depth3 *d, struct Depth3LensPass *p, SDL_GPUCommandBuffer *cmd)
{
    const SDL_GPUColorTargetInfo target = {
        .texture = d->color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    if (pass == NULL) return false;
    SDL_BindGPUGraphicsPipeline(pass, p->apply);
    const SDL_GPUTextureSamplerBinding exposure = { .texture = p->exposure.texture, .sampler = p->sampler };
    SDL_BindGPUFragmentSamplers(pass, 0, &exposure, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    return true;
}

/* The exposure: metered and laid on the picture for an AUTO lens (when it
 * can be), else left to the sprite. Returns what the hand-over sprite's tint
 * multiplies the picture by: 2^ev for a MANUAL lens (or an AUTO one that
 * could not meter), 1 when the exposure was laid on the picture on the GPU. */
static float expose(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Lens *lens)
{
    /* SDL_powf(2, 0) is exactly 1: a zeroed lens hands the picture over as it always was. */
    const float set = SDL_powf(2.0f, SDL_clamp(lens->ev, -16.0f, 16.0f));
    if (lens->exposure != DEPTH3_EXPOSURE_AUTO) return set;
    struct Depth3LensPass *p = ensure(d);
    if (p == NULL || cmd == NULL || d->color == NULL) return set;   /* not metered: the compensation alone */
    (void)meter(d, p, cmd, lens);
    /* A frame whose metering could not be recorded keeps the exposure the last one left, if any. */
    if (!p->clock.primed || !apply(d, p, cmd)) return set;
    return 1.0f;   /* the compensation is inside the metered exposure */
}

void depth3_lens_hand_over(Depth3 *d, Renderer *r, SDL_GPUCommandBuffer *cmd, const Depth3Lens *lens)
{
    const float tint = expose(d, cmd, lens);
    /* The lens's own glow, over the picture as exposed so far ('tint' is what is still to come). */
    if (lens->glow == DEPTH3_GLOW_LENS && lens->glow_share > 0.0f) {
        struct Depth3LensPass *p = lens_pass(d);
        if (p != NULL) (void)depth3_glow_run(d, &p->glow, cmd, lens->glow_share, lens->glow_spread, tint);
    }
    /* The picture into the 2D batch over the whole game area. A Texture here only BORROWS d->color: nothing
     * is loaded or released. NONE and LENS: a run the renderer's glow leaves out (render/layer.h). */
    const bool own = lens->glow == DEPTH3_GLOW_NONE || lens->glow == DEPTH3_GLOW_LENS;
    const RenderKind before = own ? renderer_set_kind(r, RENDER_KIND_OWN_GLOW) : RENDER_KIND_PLAIN;
    const Texture picture = { .gpu_texture = d->color, .width = (int)d->width, .height = (int)d->height };
    renderer_sprite(r, &picture, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH,
                    (float)GAME_HEIGHT, 0.0f, (Color){ tint, tint, tint, 1.0f });
    if (own) renderer_set_kind(r, before);
}
