/* =============================================================================
 * render3d/probe3d_gpu.c: the probe bake on the GPU (see render3d/probe3d_gpu.h)
 *
 * THE STEPS, the CPU bake's stages on the GPU:
 *   1. the CPU flattens the level (probe3_scene_make), lays out the grids
 *      and finds every probe's free rows (probe3_probe_free), as the CPU
 *      bake does;
 *   2. the rows go up into storage buffers (planes, boxes, lamps, free,
 *      grids), and buffers are made for the hits (a vec2 a ray), one layer's
 *      direct light (a vec4 a ray) and two passes' light (three vec4 a
 *      probe each);
 *   3. one dispatch traces every ray (submitted and waited for);
 *   4. for each layer: one dispatch for its direct light, then its passes,
 *      each reading the light the one before wrote and writing the other
 *      buffer (ping-pong); submitted and waited for, and the last pass's
 *      light read back into the block's layer.
 * The uniforms (Probe3GpuUniforms) are engine_probe3d_bake.glsl's block.
 *
 * Ownership: every buffer is made and released inside probe3_bake_gpu (a
 * Kit, released on every way out); the pipelines are the Probe3Gpu's.
 * ============================================================================= */
#include "render3d/probe3d_gpu.h"
#include "render3d/probe3d_internal.h"

#include "render/gpu_ledger.h"    /* gpu_release_buffer */
#include "render/gpu_staging.h"   /* uploads */

enum { THREADS = 64 };   /* local_size_x of the three shaders (PR3_THREADS) */

/* engine_probe3d_bake.glsl's uniform block, std140: every row 16 bytes. */
typedef struct Probe3GpuUniforms {
    Uint32 counts[4];       /* probes, rays a probe, brushes, grids */
    Uint32 job[4];          /* seed, layer, pass, groups along x */
    Sint32 lamps[4];        /* the layer's first lamp, its lamps */
    float  params[4];       /* max_distance, bias_share, lift */
    float  kind[4];
    float  sun[4];
    float  sun_dir[4];
    float  sky_ambient[4];
    float  sky_up[4];
} Probe3GpuUniforms;

_Static_assert(sizeof(Probe3GpuUniforms) == 9 * 16, "the uniform block is nine rows");

static const GpuComputeDesc TRACE_DESC = { .readonly_buffers = 4, .readwrite_buffers = 1, .uniform_buffers = 1,
                                           .threads_x = THREADS, .threads_y = 1, .threads_z = 1 };
static const GpuComputeDesc DIRECT_DESC = { .readonly_buffers = 5, .readwrite_buffers = 1, .uniform_buffers = 1,
                                            .threads_x = THREADS, .threads_y = 1, .threads_z = 1 };
static const GpuComputeDesc PASS_DESC = { .readonly_buffers = 6, .readwrite_buffers = 1, .uniform_buffers = 1,
                                          .threads_x = THREADS, .threads_y = 1, .threads_z = 1 };
static const GpuComputeDesc MIX_DESC = { .readonly_buffers = 1, .readwrite_buffers = 1, .uniform_buffers = 1,
                                         .threads_x = THREADS, .threads_y = 1, .threads_z = 1 };

/* engine_probe3d_mix.comp's uniform block, std140. */
typedef struct Probe3MixUniforms {
    Uint32 counts[4];                       /* rows, layers, groups along x, the first row written in the read buffer */
    float  weights[PROBE3_MAX_LAYERS][4];   /* rgb each layer's */
} Probe3MixUniforms;

bool probe3_gpu_load(Probe3Gpu *g, SDL_GPUDevice *gpu)
{
    SDL_zerop(g);
    g->made = gpu_compute_load(&g->trace, gpu, "engine_probe3d_trace.comp.spv", &TRACE_DESC, "probe3.trace") &&
              gpu_compute_load(&g->direct, gpu, "engine_probe3d_direct.comp.spv", &DIRECT_DESC, "probe3.direct") &&
              gpu_compute_load(&g->pass, gpu, "engine_probe3d_pass.comp.spv", &PASS_DESC, "probe3.pass") &&
              gpu_compute_load(&g->mix, gpu, "engine_probe3d_mix.comp.spv", &MIX_DESC, "probe3.mix");
    if (!g->made) probe3_gpu_release(g, gpu);
    return g->made;
}

void probe3_gpu_release(Probe3Gpu *g, SDL_GPUDevice *gpu)
{
    gpu_compute_release(&g->trace, gpu);
    gpu_compute_release(&g->direct, gpu);
    gpu_compute_release(&g->pass, gpu);
    gpu_compute_release(&g->mix, gpu);
    SDL_zerop(g);
}

/* One bake's buffers and CPU rows. */
typedef struct Kit {
    SDL_GPUDevice *gpu;
    GpuStaging     staging;
    SDL_GPUBuffer *planes, *boxes, *lamps, *free, *grids, *hits, *direct, *light[2];
    Probe3Scene    sc;
    int            rays;
} Kit;

static void kit_release(Kit *k)
{
    SDL_GPUBuffer **all[] = { &k->planes, &k->boxes, &k->lamps, &k->free, &k->grids, &k->hits, &k->direct, &k->light[0], &k->light[1] };
    for (size_t i = 0; i < SDL_arraysize(all); i++) {
        if (*all[i] != NULL) gpu_release_buffer(k->gpu, *all[i]);
        *all[i] = NULL;
    }
    gpu_staging_release(&k->staging);
    probe3_scene_free(&k->sc);
}

/* A buffer of 'bytes' (at least 16) holding 'data' (may be NULL: left as it is). */
static SDL_GPUBuffer *buffer_with(Kit *k, const void *data, size_t bytes, const char *tag)
{
    const Uint32 size = (Uint32)SDL_max(bytes, (size_t)16);
    SDL_GPUBuffer *b = gpu_compute_buffer(k->gpu, size, tag);
    if (b != NULL && data != NULL && bytes > 0 && !gpu_staging_upload_buffer(&k->staging, b, 0, data, (Uint32)bytes, false)) {
        gpu_release_buffer(k->gpu, b);
        return NULL;
    }
    return b;
}

/* The rows up, and room for the hits, the direct light and two passes. */
static bool kit_make(Kit *k, const Probe3Block *out)
{
    const Probe3Scene *sc = &k->sc;
    const size_t n = (size_t)out->probe_count, rays = n * (size_t)k->rays;
    if (rays * 16u > (size_t)SDL_MAX_UINT32) return false;
    k->planes = buffer_with(k, sc->planes, sizeof(float) * PROBE3_PLANE_FLOATS * (size_t)sc->plane_count, "probe3.planes");
    k->boxes = buffer_with(k, sc->boxes, sizeof(float) * PROBE3_BOX_FLOATS * (size_t)sc->brush_count, "probe3.boxes");
    k->lamps = buffer_with(k, sc->lamps, sizeof(float) * PROBE3_LAMP_FLOATS * (size_t)sc->lamp_count, "probe3.lamps");
    k->free = buffer_with(k, out->free, sizeof(float) * PROBE3_FREE_FLOATS * n, "probe3.free");
    k->grids = buffer_with(k, out->grids, sizeof(Probe3Grid) * (size_t)out->grid_count, "probe3.grids");
    k->hits = buffer_with(k, NULL, sizeof(float) * 2u * rays, "probe3.hits");
    k->direct = buffer_with(k, NULL, sizeof(float) * 4u * rays, "probe3.direct");
    k->light[0] = buffer_with(k, NULL, sizeof(float) * PROBE3_LIGHT_FLOATS * n, "probe3.light");
    k->light[1] = buffer_with(k, NULL, sizeof(float) * PROBE3_LIGHT_FLOATS * n, "probe3.light");
    return k->planes != NULL && k->boxes != NULL && k->lamps != NULL && k->free != NULL && k->grids != NULL && k->hits != NULL &&
           k->direct != NULL && k->light[0] != NULL && k->light[1] != NULL;
}

/* The uniforms every dispatch of this bake shares. */
static Probe3GpuUniforms uniforms_for(const Kit *k, const Probe3Block *out, const Probe3Settings *s)
{
    const Probe3Scene *sc = &k->sc;
    return (Probe3GpuUniforms){
        .counts = { (Uint32)out->probe_count, (Uint32)k->rays, (Uint32)sc->brush_count, (Uint32)out->grid_count },
        .job = { s->seed, 0, 0, 0 },
        .params = { s->max_distance, s->bias_share, PROBE3_SURFACE_LIFT, 0.0f },
        .sun_dir = { sc->sun_dir.x, sc->sun_dir.y, sc->sun_dir.z, 0.0f },
        .sky_ambient = { sc->sky_ambient.r, sc->sky_ambient.g, sc->sky_ambient.b, 0.0f },
        .sky_up = { sc->sky_up.r, sc->sky_up.g, sc->sky_up.b, 0.0f },
    };
}

/* One dispatch of 'c' over 'threads' threads with these buffers and uniforms. */
static bool dispatch(SDL_GPUCommandBuffer *cmd, const GpuCompute *c, SDL_GPUBuffer *const *reads, SDL_GPUBuffer *write,
                     Probe3GpuUniforms *u, Uint32 threads)
{
    Uint32 gx = 0, gy = 0;
    gpu_compute_split_groups(gpu_compute_groups(threads, THREADS), &gx, &gy);
    u->job[3] = gx;
    SDL_GPUBuffer *const writes[1] = { write };
    const GpuComputeBinds binds = { .readonly_buffers = reads, .readwrite_buffers = writes, .uniforms = { u },
                                    .uniform_sizes = { sizeof *u } };
    return gpu_compute_dispatch(cmd, c, &binds, gx, gy, 1);
}

/* One layer: its direct light, its passes; the last pass read back into the block. */
static bool bake_layer(Probe3Gpu *g, Kit *k, Probe3Block *out, const Probe3Settings *s, Probe3GpuUniforms *u, int layer)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(k->gpu);
    if (cmd == NULL) return false;
    const Uint32 probes = (Uint32)out->probe_count, rays = probes * (Uint32)k->rays;
    const PR3Vec4 sun = probe3_layer_sun(&k->sc, layer);
    u->job[1] = (Uint32)layer;
    u->lamps[0] = k->sc.lamp_first[layer];
    u->lamps[1] = k->sc.lamp_count_of[layer];
    SDL_memcpy(u->sun, &sun, sizeof u->sun);
    SDL_GPUBuffer *const direct_reads[5] = { k->planes, k->boxes, k->lamps, k->grids, k->hits };
    bool ok = dispatch(cmd, &g->direct, direct_reads, k->direct, u, rays);
    const int passes = SDL_clamp(s->bounces, 0, PROBE3_MAX_PASSES - 1) + 1;
    int now = 0;   /* the buffer the next pass writes */
    for (int pass = 0; pass < passes && ok; pass++) {
        const PR3Vec4 kind = probe3_layer_kind(layer, pass, s->bias_share);
        SDL_memcpy(u->kind, &kind, sizeof u->kind);
        u->job[2] = (Uint32)pass;
        SDL_GPUBuffer *const pass_reads[6] = { k->planes, k->free, k->grids, k->hits, k->direct, k->light[1 - now] };
        ok = dispatch(cmd, &g->pass, pass_reads, k->light[now], u, probes);
        now = 1 - now;
    }
    if (!ok) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    const size_t floats = probe3_mix_floats(out);
    return gpu_compute_submit_wait(k->gpu, cmd) &&
           gpu_compute_buffer_read(k->gpu, k->light[1 - now], 0, out->light + (size_t)layer * floats,
                                   (Uint32)(sizeof(float) * floats));
}

/* The layout and the free rows, on the CPU (probe3_bake's own). */
static bool lay_out(Kit *k, const Probe3Level *level, const Probe3Settings *s, Probe3Block *out)
{
    if (!probe3_scene_make(&k->sc, level)) return false;
    out->grid_count = probe3_layout(s, &k->sc, out->grids, &out->probe_count);
    if (out->grid_count == 0) return false;
    out->layer_count = k->sc.layer_count;
    out->bias_share = s->bias_share;
    out->hash = probe3_hash(level, s);
    const size_t n = (size_t)out->probe_count;
    out->free = SDL_malloc(sizeof(float) * PROBE3_FREE_FLOATS * n);
    out->light = SDL_malloc(sizeof(float) * PROBE3_LIGHT_FLOATS * n * (size_t)out->layer_count);
    if (out->free == NULL || out->light == NULL) return false;
    for (int p = 0; p < out->probe_count; p++) {
        probe3_probe_free(&k->sc, probe3_grid_place(out->grids, out->grid_count, p), probe3_probe_spacing(out, p),
                          &out->free[(size_t)p * PROBE3_FREE_FLOATS]);
    }
    return true;
}

static void fill_stats(Probe3Stats *st, const Probe3Block *out, const Kit *k, const Probe3Settings *s)
{
    SDL_zerop(st);
    st->probes = out->probe_count;
    st->rays = k->rays;
    st->passes = SDL_clamp(s->bounces, 0, PROBE3_MAX_PASSES - 1) + 1;
    st->bytes = sizeof(float) * (PROBE3_FREE_FLOATS + PROBE3_LIGHT_FLOATS * (size_t)out->layer_count) * (size_t)out->probe_count;
    for (int p = 0; p < out->probe_count; p++) st->invalid += out->free[(size_t)p * PROBE3_FREE_FLOATS + 3u] > 0.5f ? 0 : 1;
}

bool probe3_bake_gpu(Probe3Gpu *g, SDL_GPUDevice *gpu, const Probe3Level *level, const Probe3Settings *s, Probe3Block *out,
                     Probe3Stats *stats)
{
    SDL_zerop(out);
    if (g == NULL || !g->made || gpu == NULL) return false;
    Kit k = { .gpu = gpu, .rays = PROBE3_SYMMETRIES * SDL_clamp(s->ray_sets, 1, PROBE3_MAX_RAY_SETS) };
    gpu_staging_init(&k.staging, gpu, "probe3.upload");
    bool ok = lay_out(&k, level, s, out) && kit_make(&k, out);
    Probe3GpuUniforms u = uniforms_for(&k, out, s);
    if (ok) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
        SDL_GPUBuffer *const trace_reads[4] = { k.planes, k.boxes, k.free, k.grids };
        ok = cmd != NULL && dispatch(cmd, &g->trace, trace_reads, k.hits, &u, (Uint32)out->probe_count * (Uint32)k.rays);
        if (ok) {
            ok = gpu_compute_submit_wait(gpu, cmd);
        } else if (cmd != NULL) {
            SDL_CancelGPUCommandBuffer(cmd);
        }
    }
    for (int layer = 0; ok && layer < out->layer_count; layer++) ok = bake_layer(g, &k, out, s, &u, layer);
    if (ok && stats != NULL) fill_stats(stats, out, &k, s);
    kit_release(&k);
    if (!ok) probe3_free(out);
    return ok;
}

/* ---- The readers' block ---------------------------------------------------------- */

bool probe3_gpu_load_mix(Probe3Gpu *g, SDL_GPUDevice *gpu)
{
    SDL_zerop(g);
    return gpu_compute_load(&g->mix, gpu, "engine_probe3d_mix.comp.spv", &MIX_DESC, "probe3.mix");
}

bool probe3_gpu_upload(Probe3GpuBlock *out, SDL_GPUDevice *gpu, const Probe3Block *b)
{
    SDL_zerop(out);
    if (gpu == NULL || b->probe_count <= 0 || b->light == NULL || b->free == NULL) return false;
    Kit k = { .gpu = gpu };   /* for buffer_with's staging only */
    gpu_staging_init(&k.staging, gpu, "probe3.upload");
    const size_t floats = probe3_mix_floats(b), n = (size_t)b->probe_count;
    const Uint32 light_row = PROBE3_GPU_FREE_ROW + (Uint32)(n * (PROBE3_FREE_FLOATS / 4u));
    const size_t read_bytes = 16u * ((size_t)light_row + n * (PROBE3_LIGHT_FLOATS / 4u));
    out->layers = buffer_with(&k, b->light, sizeof(float) * floats * (size_t)b->layer_count, "probe3.layers");
    out->read = read_bytes <= (size_t)SDL_MAX_UINT32 ? buffer_with(&k, NULL, read_bytes, "probe3.read") : NULL;
    /* The grids' rows at 0, the free rows after the room for every grid's: the light is the mix's to write. */
    bool ok = out->layers != NULL && out->read != NULL &&
              gpu_staging_upload_buffer(&k.staging, out->read, 0, b->grids, (Uint32)(sizeof(Probe3Grid) * (size_t)b->grid_count), false) &&
              gpu_staging_upload_buffer(&k.staging, out->read, 16u * PROBE3_GPU_FREE_ROW, b->free,
                                        (Uint32)(sizeof(float) * PROBE3_FREE_FLOATS * n), false);
    gpu_staging_release(&k.staging);
    out->probe_count = b->probe_count;
    out->layer_count = b->layer_count;
    out->grid_count = b->grid_count;
    out->bias_share = b->bias_share;
    out->light_row = light_row;
    out->bytes = (Uint64)read_bytes + (Uint64)(sizeof(float) * floats * (size_t)b->layer_count);
    if (!ok) {
        SDL_Log("probe3: the readers' block (%d probes, %d layers) could not be made", b->probe_count, b->layer_count);
        probe3_gpu_block_release(out, gpu);
        return false;
    }
    return true;
}

void probe3_gpu_block_release(Probe3GpuBlock *b, SDL_GPUDevice *gpu)
{
    SDL_GPUBuffer *all[] = { b->layers, b->read };
    for (size_t i = 0; i < SDL_arraysize(all); i++) {
        if (all[i] != NULL) gpu_release_buffer(gpu, all[i]);
    }
    SDL_zerop(b);
}

bool probe3_gpu_mix(const Probe3Gpu *g, SDL_GPUCommandBuffer *cmd, const Probe3GpuBlock *b, const Color *weights)
{
    if (g == NULL || g->mix.pipeline == NULL || cmd == NULL || b->read == NULL) return false;
    Probe3MixUniforms u = { .counts = { (Uint32)b->probe_count * 3u, (Uint32)b->layer_count, 0, b->light_row } };
    for (int l = 0; l < b->layer_count && l < PROBE3_MAX_LAYERS; l++) {
        u.weights[l][0] = weights[l].r;
        u.weights[l][1] = weights[l].g;
        u.weights[l][2] = weights[l].b;
    }
    Uint32 gx = 0, gy = 0;
    gpu_compute_split_groups(gpu_compute_groups(u.counts[0], THREADS), &gx, &gy);
    u.counts[2] = gx;
    SDL_GPUBuffer *const reads[1] = { b->layers };
    SDL_GPUBuffer *const writes[1] = { b->read };
    const GpuComputeBinds binds = { .readonly_buffers = reads, .readwrite_buffers = writes, .uniforms = { &u },
                                    .uniform_sizes = { sizeof u } };
    return gpu_compute_dispatch(cmd, &g->mix, &binds, gx, gy, 1);
}
