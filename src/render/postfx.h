/* =============================================================================
 * render/postfx.h: HDR render target, bloom and tone mapping
 *
 * Instead of drawing shapes straight into the window, the renderer draws
 * them into an off-screen "scene" texture. Afterwards this module turns that
 * texture into the final image in a few full-screen passes:
 *
 *   scene (HDR) --down--> bloom[0] --down--> bloom[1] ... --down--> bloom[N-1]
 *                                                                     |
 *   bloom[0] <--up+mix-- bloom[1] <--up+mix-- ...  <-----------------+
 *      |
 *   composite: scene + bloom * strength -> tone map -> window (letterboxed)
 *
 * WHY HDR? The scene texture stores each colour channel as a 16-bit FLOAT,
 * not an 8-bit 0..255 number. Floats can hold values above 1.0, so a neon
 * tube can be "brighter than white". Those bright values are what make the
 * bloom glow strongly, and the tone-mapping step at the end squeezes the
 * whole range back into what a monitor can show (0..1).
 *
 * ANTI-ALIASING (MSAA): without it, a thin diagonal line covers pixels either
 * fully or not at all, giving "stair-step" edges. With 4x multisampling the
 * GPU tests 4 points inside every pixel and stores up to 4 colours per
 * pixel, so a pixel half-covered by a line ends up half-coloured. Shapes
 * are drawn into the multisampled texture 'scene_msaa'; at the end of that
 * pass the GPU "resolves" it (averages each pixel's samples) into 'scene',
 * a normal texture the bloom passes can read.
 *
 * WHY THE MIP CHAIN? Blurring a big area directly needs a huge filter.
 * Halving the image several times and blurring a little at each size, then
 * adding the sizes back together, gives a wide, smooth glow very cheaply.
 * (This is the technique used in many modern games, e.g. "Call of Duty:
 * Advanced Warfare" as presented at SIGGRAPH 2014.)
 *
 * Used by every game, but only through the renderer: render/renderer.c owns
 * the one PostFx (renderer.postfx), creates it in renderer_init and runs the
 * passes in renderer_end_frame; a game never calls these functions itself.
 * The App copies the player's settings into the plain setting fields
 * (core/app.c). The pattern: an init / shutdown pair that owns GPU objects,
 * borrowing the device, which must outlive it.
 *
 * Example (from render/renderer.c):
 *     if (!postfx_init(&r->postfx, gpu, r->output_format)) return false;
 *     postfx_scene_target(&r->postfx, &target);           // the scene pass draws here
 *     if (postfx_resize(&r->postfx, scene_w, scene_h)) {
 *         postfx_apply(&r->postfx, r->cmd, swapchain, &viewport);
 *     }
 *     postfx_shutdown(&r->postfx);                         // before the device goes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* 16-bit float RGBA: 8 bytes per pixel, values above 1.0 allowed. */
#define POSTFX_HDR_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT

/* Samples per pixel for anti-aliasing. 4 is supported by every desktop GPU
 * and gives most of the benefit; 8 costs twice the memory for little gain. */
#define POSTFX_MSAA_SAMPLES SDL_GPU_SAMPLECOUNT_4

/* At most this many half-size bloom levels. 1080p uses all 6:
 * 960x540, 480x270, 240x135, 120x67, 60x33, 30x16. */
enum { POSTFX_MAX_BLOOM_LEVELS = 6 };

/* Which curve squeezes the HDR picture into what a screen shows (composite.frag). */
typedef enum PostTone {
    POST_TONE_FILM,      /* a film curve (a fit of ACES): contrast added, bright colours fade to white. A game's look. */
    POST_TONE_NEUTRAL,   /* colours up to about 0.76 shown as they are, brighter ones compressed with their hue
                          * kept: for a picture that must be read (a colour scale, a diagram) */
} PostTone;

/* THE LOOK of the chain: how much glows, how far, and the curve at the end.
 * A host or a game sets it once, or for each world it shows
 * (renderer_set_look in render/renderer.h); postfx_look_default is what a
 * new renderer has.
 *
 * The glow SPREADS light and makes none: the levels are mixed with weights
 * that add up to 1 (level i gets spread^i x (1 - spread), the last one the
 * rest), so 'bloom_strength' is the share of a bright pixel's light (what
 * is over the threshold) that is laid round it as glow, whatever the
 * number of levels. */
typedef struct PostLook {
    float bloom_strength;    /* the glow added back, as a share of the light over the threshold (0: none) */
    float bloom_threshold;   /* brightness (linear, before the tone map) below which a pixel does not glow.
                              * Under 1, a white wall in the sun glows; at 1 or over, only light sources do */
    float bloom_spread;      /* 0..0.95: how much of the glow goes to the wider levels (0: a tight rim only) */
    float bloom_ceiling;     /* the brightest a pixel counts for in the glow: a highlight or a heap of
                              * additive points beyond it glows as if it were this bright */
    float exposure;          /* the picture times this before the tone map (1: as drawn) */
    PostTone tone;
} PostLook;

/* bloom_strength 1, threshold 0.6, spread 0.6, ceiling 12, exposure 1, the film curve. */
PostLook postfx_look_default(void);

/* The post-processing chain: its GPU objects and its settings. One lives
 * inside the Renderer; postfx_init fills it, postfx_shutdown releases it. */
typedef struct PostFx {
    /* BORROWED: the App owns the device. */
    SDL_GPUDevice *gpu;

    /* OWNED, created once in postfx_init. */
    SDL_GPUGraphicsPipeline *down_pipeline;      /* scene/bloom[i] -> bloom[i+1] (half size) */
    SDL_GPUGraphicsPipeline *up_pipeline;        /* bloom[i+1] added onto bloom[i]           */
    SDL_GPUGraphicsPipeline *composite_pipeline; /* scene + bloom -> window                   */
    SDL_GPUSampler          *sampler;            /* linear filtering, clamp at the edges     */
    SDL_GPUSampleCount       sample_count;       /* MSAA samples for the scene: 4, or 1 if unsupported */

    /* OWNED, (re)created by postfx_resize whenever the output size changes.
     * The whole group is released together, so either all exist or none. */
    SDL_GPUTexture *scene_msaa;                  /* shapes are drawn here; NULL without MSAA */
    SDL_GPUTexture *scene;                       /* resolved (or directly drawn) scene, read by bloom */
    Uint32          width, height;               /* size of 'scene' in pixels */
    SDL_GPUTexture *bloom[POSTFX_MAX_BLOOM_LEVELS];
    Uint32          bloom_width[POSTFX_MAX_BLOOM_LEVELS];
    Uint32          bloom_height[POSTFX_MAX_BLOOM_LEVELS];
    int             bloom_levels;                /* how many of bloom[] are in use */

    /* Settings (plain values, changeable at any time). */
    bool  bloom_enabled;
    bool  crt_enabled;      /* scanlines + colour fringing + vignette (off by default) */
    PostLook look;          /* the glow's and the tone map's numbers: set with postfx_set_look */
} PostFx;

/* Takes 'look' as the chain's (copied; each number kept within what the
 * shaders can work with: see postfx.c). Read by the next postfx_apply. */
void postfx_set_look(PostFx *fx, const PostLook *look);

/* Zeroes 'fx', sets the default settings (bloom on, postfx_look_default,
 * CRT off), picks 4x MSAA if the GPU has it and
 * builds the pipelines and sampler. 'gpu' is BORROWED and kept in fx->gpu.
 * Returns false (logged, everything released) if the GPU cannot do it.
 * 'output_format' is the window's (swapchain's) pixel format, which the
 * final composite pass writes into. */
bool postfx_init(PostFx *fx, SDL_GPUDevice *gpu, SDL_GPUTextureFormat output_format);
/* Releases every texture, pipeline and sampler 'fx' owns. Safe on one that
 * was never initialised (fx->gpu NULL). */
void postfx_shutdown(PostFx *fx);

/* Fills in '*info' (the caller's struct, passed by pointer so we can write
 * into it) to describe where the scene pass should draw: the MSAA texture
 * with a resolve into 'scene', or 'scene' directly when MSAA is off. The
 * pass clears to black first. */
void postfx_scene_target(const PostFx *fx, SDL_GPUColorTargetInfo *info);

/* Makes sure the scene and bloom textures are 'width' x 'height' pixels
 * (the old ones are released first, so earlier texture pointers go stale).
 * Does nothing when they already are, so it's cheap to call every frame.
 * Returns false if the textures couldn't be created. */
bool postfx_resize(PostFx *fx, Uint32 width, Uint32 height);

/* Records the bloom and composite passes into 'cmd'. Reads fx->scene (which
 * the caller has drawn into) and writes the final image into 'output',
 * inside 'viewport' (the letterboxed game area). The rest of 'output' is
 * cleared to black. */
void postfx_apply(PostFx *fx, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *output,
                  const SDL_GPUViewport *viewport);

/* Only the last pass of postfx_apply: scene + the bloom made by the latest
 * postfx_apply -> tone map -> 'output'. Frame capture (render/renderer.c,
 * for core/snap.h) calls it a second time, into its own 1920x1080 texture,
 * so the bloom is not computed twice. */
void postfx_composite(PostFx *fx, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *output,
                      const SDL_GPUViewport *viewport);
