/* =============================================================================
 * render3d/depth3d_probes.c: a bake of irradiance probes bound to the lit
 * pass (see render3d/depth3d_probes.h)
 *
 * The pass keeps a struct Depth3ProbePass behind d->probes: the block's GPU
 * copy (render3d/probe3d_gpu.h: its layers, and one buffer of grids, free
 * rows and mixed light the shaders read), the mix's compute pipeline, each
 * layer's weight as asked and as last mixed, the bake's sun and sky, and
 * the strength. Made by the first bind (or the first strength set), freed
 * by depth3_shutdown; the GPU block is released by an unbind, the pipeline
 * is kept until the shutdown (a level that binds its next bake reuses it).
 *
 * THE MIX happens in the frame a weight changes and in no other: the
 * weights the shaders' light was mixed with are kept ('mixed'), and
 * depth3_probes_prepare compares each frame's with them, float for float.
 * A lamp that flickers changes its weight each tick: a mix each frame,
 * which is what it costs (layers x probes x 3 multiply-adds on the GPU).
 * ============================================================================= */
#include "render3d/depth3d_probes_internal.h"

#include "render3d/depth3d_lamp_shadow_internal.h"   /* depth3_lights_lamp_buffer: the stand-in */
#include "render3d/probe3d_gpu.h"

struct Depth3ProbePass {
    Probe3Gpu        gpu;                          /* OWNED: the mix's pipeline (made on the first bind) */
    Probe3GpuBlock   block;                        /* OWNED: the bound bake's GPU copy (zeroed: none bound) */
    bool             bound;
    bool             mixed_once;                   /* the light rows hold a mix of this block */
    Color            weights[PROBE3_MAX_LAYERS];   /* as asked: the sky's and sun's from the scene, the rest set */
    Color            mixed[PROBE3_MAX_LAYERS];     /* as last mixed */
    Color            baked_sun, baked_sky;         /* the bake's sun, and its ambient + sky_up / 2 */
    float            strength;
    Depth3ProbeStats stats;
};

static const Color WHITE = { 1.0f, 1.0f, 1.0f, 1.0f };

/* The pass's struct, made (zeroed, strength 1) on first use. NULL if memory ran out. */
static struct Depth3ProbePass *pass_of(Depth3 *d)
{
    if (d->probes == NULL) {
        d->probes = SDL_calloc(1, sizeof *d->probes);
        if (d->probes != NULL) d->probes->strength = 1.0f;
    }
    return d->probes;
}

void depth3_probes_unbind(Depth3 *d)
{
    struct Depth3ProbePass *p = d->probes;
    if (p == NULL || !p->bound) return;
    probe3_gpu_block_release(&p->block, d->gpu);
    p->bound = false;
    p->mixed_once = false;
    const float strength = p->strength;
    SDL_zero(p->stats);
    p->stats.strength = strength;
}

bool depth3_probes_bind(Depth3 *d, const Probe3Block *b, const Probe3Level *baked)
{
    depth3_probes_unbind(d);
    if (d->collecting || d->gpu == NULL || b == NULL || baked == NULL || b->probe_count <= 0 || b->layer_count <= 0) {
        SDL_Log("depth3: no probes bound (%s)", d->gpu == NULL || d->collecting ? "the pass has no GPU" : "the block is empty");
        return false;
    }
    struct Depth3ProbePass *p = pass_of(d);
    if (p == NULL) return false;
    if (p->gpu.mix.pipeline == NULL && !probe3_gpu_load_mix(&p->gpu, d->gpu)) {
        SDL_Log("depth3: the probes' mix could not be made: no probes bound");
        return false;
    }
    if (!probe3_gpu_upload(&p->block, d->gpu, b)) return false;   /* (logged) */
    p->bound = true;
    p->mixed_once = false;
    for (int l = 0; l < PROBE3_MAX_LAYERS; l++) p->weights[l] = WHITE;
    p->baked_sun = baked->sun;
    p->baked_sky = (Color){ baked->sky_ambient.r + 0.5f * baked->sky_up.r, baked->sky_ambient.g + 0.5f * baked->sky_up.g,
                            baked->sky_ambient.b + 0.5f * baked->sky_up.b, 1.0f };
    p->stats = (Depth3ProbeStats){ .bound = true, .probes = b->probe_count, .layers = b->layer_count, .grids = b->grid_count,
                                   .gpu_bytes = p->block.bytes, .strength = p->strength };
    return true;
}

bool depth3_probes_bound(const Depth3 *d)
{
    return d->probes != NULL && d->probes->bound;
}

void depth3_probes_set_weight(Depth3 *d, int layer, Color weight)
{
    struct Depth3ProbePass *p = d->probes;
    if (p == NULL || !p->bound || layer < PROBE3_LAYER_STATIC || layer >= p->block.layer_count) return;
    p->weights[layer] = (Color){ SDL_max(weight.r, 0.0f), SDL_max(weight.g, 0.0f), SDL_max(weight.b, 0.0f), 1.0f };
}

void depth3_probes_set_strength(Depth3 *d, float strength)
{
    struct Depth3ProbePass *p = pass_of(d);
    if (p == NULL) return;
    p->strength = strength > 0.0f ? strength : 0.0f;   /* a NaN fails the comparison: 0 */
    p->stats.strength = p->strength;
}

Depth3ProbeStats depth3_probes_stats(const Depth3 *d)
{
    const Depth3ProbeStats none = { .strength = 1.0f };
    return d->probes != NULL ? d->probes->stats : none;
}

/* 'now' over 'baked', channel by channel (0 where the bake had none of it). */
static Color ratio(Color now, Color baked)
{
    return (Color){ baked.r > 0.0f ? SDL_max(now.r, 0.0f) / baked.r : 0.0f, baked.g > 0.0f ? SDL_max(now.g, 0.0f) / baked.g : 0.0f,
                    baked.b > 0.0f ? SDL_max(now.b, 0.0f) / baked.b : 0.0f, 1.0f };
}

static bool same(Color a, Color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

void depth3_probes_prepare(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene)
{
    struct Depth3ProbePass *p = d->probes;
    if (p == NULL || !p->bound) return;
    p->stats.mixed_this_frame = false;
    const Color sky_now = { scene->ambient.r + 0.5f * scene->sky_up.r, scene->ambient.g + 0.5f * scene->sky_up.g,
                            scene->ambient.b + 0.5f * scene->sky_up.b, 1.0f };
    p->weights[PROBE3_LAYER_SKY] = ratio(sky_now, p->baked_sky);
    p->weights[PROBE3_LAYER_SUN] = ratio(scene->sun, p->baked_sun);
    bool changed = !p->mixed_once;
    for (int l = 0; l < p->block.layer_count && !changed; l++) changed = !same(p->weights[l], p->mixed[l]);
    if (!changed || cmd == NULL) return;
    if (!probe3_gpu_mix(&p->gpu, cmd, &p->block, p->weights)) return;
    SDL_memcpy(p->mixed, p->weights, sizeof p->mixed);
    p->mixed_once = true;
    p->stats.mixes++;
    p->stats.mixed_this_frame = true;
}

void depth3_probes_uniforms(const Depth3 *d, Depth3FragmentUniforms *u)
{
    const struct Depth3ProbePass *p = d->probes;
    const bool on = p != NULL && p->bound && p->mixed_once;
    u->probes[0] = on ? (float)p->block.grid_count : 0.0f;
    u->probes[1] = on ? p->block.bias_share : 0.0f;
    u->probes[2] = on ? (float)p->block.light_row : 0.0f;   /* exact as a float below 2^24 rows (PROBE3_MAX_PROBES: 2^20) */
    u->probes[3] = on ? p->strength : 0.0f;
}

void depth3_probes_bind_buffer(const Depth3 *d, SDL_GPURenderPass *pass, Uint32 slot)
{
    const struct Depth3ProbePass *p = d->probes;
    SDL_GPUBuffer *buffer = p != NULL && p->bound ? p->block.read : depth3_lights_lamp_buffer(d);
    if (buffer != NULL) SDL_BindGPUFragmentStorageBuffers(pass, slot, &buffer, 1);
}

void depth3_probes_shutdown(Depth3 *d)
{
    struct Depth3ProbePass *p = d->probes;
    if (p == NULL) return;
    if (d->gpu != NULL) {
        probe3_gpu_block_release(&p->block, d->gpu);
        probe3_gpu_release(&p->gpu, d->gpu);
    }
    SDL_free(p);
    d->probes = NULL;
}
