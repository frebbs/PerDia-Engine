/* =============================================================================
 * render3d/depth3d_particles_check.c: the particles' shader held to the C
 * sums on a real GPU (see depth3d_particles.h, depth3_particles_check)
 *
 * A plan of its own (a pass struct allocated for the call, never the Depth3's),
 * run frame by frame through BOTH the GPU's step (engine_particles3d.comp,
 * on buffers made for the call, with no collision: the C side has no depth
 * to hit) and the C reference (depth3_particles_run_cpu, the same .glsl
 * compiled as C). The frames step uneven runs of ticks (several, one, none,
 * the most), with a burst given every frame (made once) and a stream; at the
 * end the GPU's pool and quads are read back and compared with the CPU's.
 * What may differ: a GPU's exp, sin, cos and pow are coarser than C's
 * (Vulkan allows a few units in the last place, more for sin and cos far
 * from 0), so places drift apart by about 1e-5 m a second of flight; a
 * particle alive on one side and dead on the other means a real fault.
 *
 * It WAITS for the GPU after each frame (gpu_compute_submit_wait): for a lab
 * or a tool, never for every frame.
 * ============================================================================= */
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_particles_internal.h"

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT: a stand-in scene copy of the same format */

enum {
    CHECK_BURST = 3000,   /* particles of the burst */
    CHECK_ROOM = 4096,    /* slots the check's pool and quads hold (the burst, the stream, room to spare) */
    CHECK_SIZE = 64,      /* the stand-in picture's side, pixels */
};

/* What the check makes and frees: GPU objects and the CPU's copies. */
typedef struct CheckKit {
    GpuCompute             step;
    SDL_GPUBuffer         *pool, *quads, *params;
    SDL_GPUTransferBuffer *transfer;
    SDL_GPUTexture        *scene;
    SDL_GPUSampler        *sampler;
    struct Depth3ParticlePass *plan;   /* the plan's struct, allocated */
    Depth3Particle        *cpu_pool;   /* DEPTH3_PARTICLES_MAX: indexed by slot as the shader indexes */
    Depth3BlendInstance   *cpu_quads;  /* CHECK_ROOM */
    Depth3Particle        *gpu_pool;   /* CHECK_ROOM, read back */
    Depth3BlendInstance   *gpu_quads;  /* CHECK_ROOM, read back */
} CheckKit;

static void kit_release(CheckKit *k, SDL_GPUDevice *gpu)
{
    gpu_compute_release(&k->step, gpu);
    gpu_release_buffer(gpu, k->pool);
    gpu_release_buffer(gpu, k->quads);
    gpu_release_buffer(gpu, k->params);
    gpu_release_transfer(gpu, k->transfer);
    if (k->scene != NULL) gpu_release_texture(gpu, k->scene);
    gpu_release_sampler(gpu, k->sampler);
    SDL_free(k->plan);
    SDL_free(k->cpu_pool);
    SDL_free(k->cpu_quads);
    SDL_free(k->gpu_pool);
    SDL_free(k->gpu_quads);
    SDL_zerop(k);
}

static bool kit_make(CheckKit *k, SDL_GPUDevice *gpu)
{
    SDL_zerop(k);
    const GpuComputeDesc desc = { .samplers = 1, .readonly_buffers = 1, .readwrite_buffers = 2, .uniform_buffers = 1,
                                  .threads_x = DEPTH3_PARTICLES_THREADS, .threads_y = 1, .threads_z = 1 };
    const Uint32 list = (Uint32)DEPTH3_PARTICLES_PARAM_ROWS * 16u;
    const SDL_GPUBufferCreateInfo quads = {
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
        .size = (Uint32)(CHECK_ROOM * sizeof(Depth3BlendInstance)),
    };
    const SDL_GPUTransferBufferCreateInfo transfer = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = list };
    const SDL_GPUTextureCreateInfo scene = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = POSTFX_HDR_FORMAT, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = CHECK_SIZE, .height = CHECK_SIZE, .layer_count_or_depth = 1, .num_levels = 1,
    };
    const SDL_GPUSamplerCreateInfo nearest = { .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST };
    const bool step = gpu_compute_load(&k->step, gpu, "engine_particles3d.comp.spv", &desc, "particles.check_step");
    k->pool = gpu_compute_buffer(gpu, (Uint32)(CHECK_ROOM * sizeof(Depth3Particle)), "particles.check_pool");
    k->quads = gpu_create_buffer(gpu, &quads, "particles.check_quads");
    k->params = gpu_compute_buffer(gpu, list, "particles.check_list");
    k->transfer = gpu_create_transfer(gpu, &transfer, "particles.check_list");
    k->scene = gpu_create_texture(gpu, &scene, "particles.check_scene");   /* bound, never read: no collision */
    k->sampler = gpu_create_sampler(gpu, &nearest, "particles.check_sampler");
    k->plan = SDL_calloc(1, sizeof *k->plan);
    k->cpu_pool = SDL_calloc(DEPTH3_PARTICLES_MAX, sizeof *k->cpu_pool);
    k->cpu_quads = SDL_calloc(CHECK_ROOM, sizeof *k->cpu_quads);
    k->gpu_pool = SDL_calloc(CHECK_ROOM, sizeof *k->gpu_pool);
    k->gpu_quads = SDL_calloc(CHECK_ROOM, sizeof *k->gpu_quads);
    return step && k->pool != NULL && k->quads != NULL && k->params != NULL && k->transfer != NULL && k->scene != NULL &&
           k->sampler != NULL && k->plan != NULL && k->cpu_pool != NULL && k->cpu_quads != NULL && k->gpu_pool != NULL &&
           k->gpu_quads != NULL;
}

/* The check's calls for a frame: the burst at tick 2 (given every frame, made once) and a stream. */
static void give_calls(struct Depth3ParticlePass *p)
{
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    k.hit = DEPTH3_PARTICLE_PASS;
    k.wind = vec3(1.5f, 0.0f, -0.5f);
    k.spin = 2.0f;
    k.stretch = 0.0f;   /* a spin shows in the quad's corners; the stretch is the instance test's */
    const Depth3ParticleEmit burst = { .at = { 1.0f, 2.0f, 3.0f }, .radius = 0.4f, .direction = { 0.3f, 1.0f, 0.2f },
                                       .spread = 0.8f, .speed_min = 2.0f, .speed_max = 7.0f, .velocity = { 0.5f, 0, 0 },
                                       .size = 1.5f, .seed = 77u };
    (void)depth3_particles_add(p, &k, &burst, false, 0.0f, CHECK_BURST, 2);
    const Depth3ParticleKind smoke = depth3_particles_preset(DEPTH3_PARTICLES_SMOKE);
    const Depth3ParticleEmit chimney = { .at = { -2.0f, 0.5f, 4.0f }, .radius = 0.2f, .speed_min = 0.3f, .speed_max = 0.9f,
                                         .spread = 0.4f, .seed = 5u };
    (void)depth3_particles_add(p, &smoke, &chimney, true, 90.0f, 0, 0);
}

/* One frame at tick 'now' through both sides. False if the GPU's part could not be run. */
static bool check_frame(CheckKit *k, SDL_GPUDevice *gpu, const Depth3Scene *scene, Uint64 now)
{
    struct Depth3ParticlePass *p = k->plan;
    p->call_count = 0;
    p->refused = 0;
    p->clocked = true;
    p->now = now;
    p->alpha = 0.4f;
    give_calls(p);
    if (!depth3_particles_advance_pass(p)) return true;   /* nothing in flight: nothing to run */
    Depth3ParticlesUniforms u;
    depth3_particles_block(p, scene, CHECK_SIZE, CHECK_SIZE, false, &u);
    float (*rows)[4] = SDL_MapGPUTransferBuffer(gpu, k->transfer, true);
    if (rows == NULL) return false;
    const Uint32 count = depth3_particles_pack(p, rows);
    SDL_UnmapGPUTransferBuffer(gpu, k->transfer);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == NULL) return false;
    const bool recorded = depth3_particles_record(cmd, &k->step, k->transfer, k->params, count, k->pool, k->quads, k->scene,
                                                  k->sampler, &u);
    if (!gpu_compute_submit_wait(gpu, cmd) || !recorded) return false;
    depth3_particles_run_cpu(p, &u, k->cpu_pool, k->cpu_quads);
    return true;
}

/* The difference of two numbers relative to the larger (at least 0.01, so numbers near 0 compare absolutely). */
static float relative(float a, float b)
{
    return SDL_fabsf(a - b) / SDL_max(SDL_max(SDL_fabsf(a), SDL_fabsf(b)), 0.01f);
}

/* The read-backs compared with the CPU's, into '*out'. */
static void compare(const CheckKit *k, Depth3ParticlesCheck *out)
{
    const struct Depth3ParticlePass *p = k->plan;
    for (Uint32 i = 0; i < p->in_flight; i++) {
        const Uint32 slot = (p->first_slot + i) % DEPTH3_PARTICLES_MAX;
        const Depth3Particle *g = &k->gpu_pool[slot], *c = &k->cpu_pool[slot];
        const bool g_alive = g->age < g->life, c_alive = c->age < c->life;
        out->compared++;
        if (g_alive != c_alive) {
            out->wrong_alive++;
            continue;
        }
        if (!c_alive) continue;
        for (int a = 0; a < 3; a++) out->place_error = SDL_max(out->place_error, SDL_fabsf(g->pos[a] - c->pos[a]));
        const float *gq = (const float *)&k->gpu_quads[i], *cq = (const float *)&k->cpu_quads[i];   /* 20 floats each */
        for (int n = 0; n < 20; n++) out->quad_error = SDL_max(out->quad_error, relative(gq[n], cq[n]));
    }
}

bool depth3_particles_check(Depth3 *d, Depth3ParticlesCheck *out)
{
    SDL_zerop(out);
    if (d == NULL || d->gpu == NULL) return false;
    CheckKit k;
    bool ok = kit_make(&k, d->gpu);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    depth3_look_at(&scene, vec3(0.0f, 3.0f, -6.0f), vec3(0.0f, 2.0f, 3.0f), vec3(0, 1, 0));
    /* Uneven frames: the first clock, a run of ticks, one, none, the most, a gap past the most. */
    static const Uint64 TICKS[] = { 1, 5, 6, 6, 18, 40, 41 };
    for (size_t i = 0; ok && i < SDL_arraysize(TICKS); i++) ok = check_frame(&k, d->gpu, &scene, TICKS[i]);
    const struct Depth3ParticlePass *p = k.plan;
    ok = ok && p->in_flight > 0 && p->in_flight <= CHECK_ROOM && p->total <= CHECK_ROOM &&
         gpu_compute_buffer_read(d->gpu, k.pool, 0, k.gpu_pool, (Uint32)(CHECK_ROOM * sizeof(Depth3Particle))) &&
         gpu_compute_buffer_read(d->gpu, k.quads, 0, k.gpu_quads, (Uint32)(p->in_flight * sizeof(Depth3BlendInstance)));
    if (ok) compare(&k, out);
    kit_release(&k, d->gpu);
    return ok;
}
