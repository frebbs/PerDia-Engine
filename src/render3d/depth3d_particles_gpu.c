/* =============================================================================
 * render3d/depth3d_particles_gpu.c: the particles' GPU side (see depth3d_particles.h)
 *
 * What the pass keeps for particles (struct Depth3ParticlePass in
 * depth3d_particles_internal.h; every GPU object through the ledger's
 * wrappers, render/gpu_ledger.h, tagged "particles.*"), made by the first
 * frame with a particle in flight:
 *   - the STEP, a compute pipeline (assets/shaders/engine_particles3d.comp);
 *   - the POOL, a storage buffer of DEPTH3_PARTICLES_MAX particles (64 bytes
 *     each) that only the step reads and writes: it is never cycled, so it
 *     keeps the particles from one frame to the next;
 *   - the QUADS, a buffer of as many blended quads' instances (80 bytes
 *     each) that the step writes and the blended sub-pass reads as its
 *     vertex buffer (made with both usages);
 *   - the LIST (the kinds and the frame's emissions) and its transfer buffer.
 *
 * Each frame with particles (depth3_blend_prepare -> depth3_particles_prepare):
 * the CPU's plan is made, the block and the list written. Then, between the
 * opaque pass and the blended one (depth3_blend_pass, once the scene copy
 * holds this frame's depth), a copy pass sends the list and ONE dispatch
 * steps the live stretch and writes its quads; inside the blended pass the
 * quads are drawn by the blended quads' own pipeline (depth3d_blend_gpu.c),
 * in one draw call, with nothing listed by the CPU per particle.
 * ============================================================================= */
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_particles_internal.h"
#include "render3d/depth3d_blend_internal.h"   /* depth3_blend_draw_instances: the quads' pipeline and bindings */

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

/* The step's bindings (engine_particles3d.comp): the scene copy, the list, the pool and the quads, the block. */
static const GpuComputeDesc STEP_DESC = {
    .samplers = 1, .readonly_buffers = 1, .readwrite_buffers = 2, .uniform_buffers = 1,
    .threads_x = DEPTH3_PARTICLES_THREADS, .threads_y = 1, .threads_z = 1,
};

/* Releases the GPU objects (each safe on NULL / zeroed) and forgets them. */
static void release_objects(Depth3 *d, struct Depth3ParticlePass *p)
{
    gpu_compute_release(&p->step, d->gpu);
    gpu_release_buffer(d->gpu, p->pool);
    gpu_release_buffer(d->gpu, p->quads);
    gpu_release_buffer(d->gpu, p->params);
    gpu_release_transfer(d->gpu, p->transfer);
    p->pool = p->quads = p->params = NULL;
    p->transfer = NULL;
}

bool depth3_particles_ensure(Depth3 *d)
{
    struct Depth3ParticlePass *p = d->particles;
    if (p == NULL || p->failed || d->gpu == NULL) return false;
    if (p->step.pipeline != NULL) return true;
    const Uint32 list = (Uint32)DEPTH3_PARTICLES_PARAM_ROWS * 16u;   /* a row is a vec4: 16 bytes */
    const SDL_GPUBufferCreateInfo quads = {
        /* Written by the step (read-write storage), read by the blended pass as instances. */
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
        .size = (Uint32)(DEPTH3_PARTICLES_MAX * sizeof(Depth3BlendInstance)),
    };
    const SDL_GPUTransferBufferCreateInfo transfer = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = list };
    const bool step = gpu_compute_load(&p->step, d->gpu, "engine_particles3d.comp.spv", &STEP_DESC, "particles.step");
    p->pool = gpu_compute_buffer(d->gpu, (Uint32)(DEPTH3_PARTICLES_MAX * sizeof(Depth3Particle)), "particles.pool");
    p->quads = gpu_create_buffer(d->gpu, &quads, "particles.quads");
    p->params = gpu_compute_buffer(d->gpu, list, "particles.list");
    p->transfer = gpu_create_transfer(d->gpu, &transfer, "particles.list");
    /* The pool ZEROED once: a slot the step never wrote (a frame planned whose pass did not run) reads as a
     * particle of no life, never drawn, rather than whatever the memory held. A buffer of zeros for the call. */
    void *zeros = SDL_calloc(DEPTH3_PARTICLES_MAX, sizeof(Depth3Particle));
    const bool zeroed = zeros != NULL && p->pool != NULL &&
                        depth3_upload_buffer(d, p->pool, 0, zeros, (Uint32)(DEPTH3_PARTICLES_MAX * sizeof(Depth3Particle)), false);
    SDL_free(zeros);
    if (!step || !zeroed || p->quads == NULL || p->params == NULL || p->transfer == NULL) {
        SDL_Log("depth3: the particles could not be set up (%s): none are drawn", SDL_GetError());
        release_objects(d, p);
        p->failed = true;
        return false;
    }
    return true;
}

bool depth3_particles_prepare(Depth3 *d, const Depth3Scene *scene)
{
    struct Depth3ParticlePass *p = d->particles;
    if (p == NULL) return false;
    p->ready = false;
    if (!depth3_particles_advance(d) || !depth3_particles_ensure(d)) return false;   /* the plan is made either way */
    depth3_particles_block(p, scene, d->width, d->height, true, &p->uniforms);
    /* cycle = true: last frame's list may still be on its way to the GPU. */
    float (*rows)[4] = SDL_MapGPUTransferBuffer(d->gpu, p->transfer, true);
    if (rows == NULL) {
        SDL_Log("depth3: the particles' list could not be mapped: %s", SDL_GetError());
        return false;
    }
    p->rows = depth3_particles_pack(p, rows);
    SDL_UnmapGPUTransferBuffer(d->gpu, p->transfer);
    p->ready = true;
    return true;
}

bool depth3_particles_record(SDL_GPUCommandBuffer *cmd, const GpuCompute *step, SDL_GPUTransferBuffer *transfer,
                             SDL_GPUBuffer *params, Uint32 rows, SDL_GPUBuffer *pool, SDL_GPUBuffer *quads,
                             SDL_GPUTexture *scene, SDL_GPUSampler *sampler, const Depth3ParticlesUniforms *u)
{
    if (cmd == NULL || u->ring[1] == 0) return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (copy == NULL) return false;
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = transfer, .offset = 0 };
    const SDL_GPUBufferRegion dst = { .buffer = params, .offset = 0, .size = rows * 16u };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);   /* cycle: the list is written whole each frame */
    SDL_EndGPUCopyPass(copy);
    const SDL_GPUTextureSamplerBinding samplers[1] = { { .texture = scene, .sampler = sampler } };
    SDL_GPUBuffer *read[1] = { params };
    SDL_GPUBuffer *written[2] = { pool, quads };
    const GpuComputeBinds binds = { .samplers = samplers, .readonly_buffers = read, .readwrite_buffers = written,
                                    .uniforms = { u }, .uniform_sizes = { sizeof *u } };
    return gpu_compute_dispatch(cmd, step, &binds, gpu_compute_groups(u->ring[1], DEPTH3_PARTICLES_THREADS), 1, 1);
}

void depth3_particles_compute(Depth3 *d, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene, SDL_GPUSampler *sampler)
{
    struct Depth3ParticlePass *p = d->particles;
    if (p == NULL || !p->ready) return;
    p->ready = depth3_particles_record(cmd, &p->step, p->transfer, p->params, p->rows, p->pool, p->quads, scene, sampler,
                                       &p->uniforms);
}

void depth3_particles_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu)
{
    const struct Depth3ParticlePass *p = d->particles;
    if (p == NULL || !p->ready) return;
    /* One draw call: the live stretch's quads in the ring's order (the oldest first), six corners each. */
    depth3_blend_draw_instances(d, pass, cmd, vu, fu, p->quads, 0, p->in_flight);
}

void depth3_particles_shutdown(Depth3 *d)
{
    struct Depth3ParticlePass *p = d->particles;
    if (p != NULL && d->gpu != NULL) release_objects(d, p);
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->particles = NULL;
}
