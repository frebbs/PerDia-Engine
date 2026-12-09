/* =============================================================================
 * render/gpu_poisson.c: the GPU's Poisson solver (see gpu_poisson.h; the
 * shader is assets/shaders/engine_poisson_green.comp, and core/poisson.c is
 * the same in doubles on the CPU)
 * ============================================================================= */

#include "render/gpu_poisson.h"

#include "render/gpu_ledger.h"   /* gpu_release_buffer */

/* The green shader's group, and the most groups a dispatch puts along x. */
enum {
    GREEN_THREADS = 256,
    MOST_GROUPS_X = 32768,
    SPARE_BYTES   = 16,   /* the stand-in force buffer: one vec2 and room */
};

/* What the shader's uniform block 'Grid' holds (std140: a uvec4, a vec4). */
typedef struct GridUniforms {
    Uint32 size[4];     /* nx, ny, nz, groups along x */
    float  params[4];   /* cell, G, scheme (0 or 1), 1 to write the pull */
} GridUniforms;

bool gpu_poisson_init(GpuPoisson *out, SDL_GPUDevice *gpu)
{
    SDL_zerop(out);
    if (gpu == NULL) return false;
    /* Set 1: the field and the force (read-write buffers); set 2: the uniforms. */
    const GpuComputeDesc desc = { .readwrite_buffers = 2, .uniform_buffers = 1,
                                  .threads_x = GREEN_THREADS, .threads_y = 1, .threads_z = 1 };
    const bool made = gpu_fft_init(&out->fft, gpu) &&
                      gpu_compute_load(&out->green, gpu, "engine_poisson_green.comp.spv", &desc, "poisson") &&
                      (out->spare = gpu_compute_buffer(gpu, SPARE_BYTES, "poisson")) != NULL;
    if (!made) {
        SDL_Log("gpu_poisson_init: the solver could not be made");
        gpu_poisson_release(out, gpu);
    }
    return made;
}

void gpu_poisson_release(GpuPoisson *p, SDL_GPUDevice *gpu)
{
    if (p == NULL) return;
    gpu_fft_release(&p->fft, gpu);
    gpu_compute_release(&p->green, gpu);
    gpu_release_buffer(gpu, p->spare);   /* safe on NULL */
    SDL_zerop(p);
}

bool gpu_poisson_solve(const GpuPoisson *p, SDL_GPUCommandBuffer *cmd, const PoissonGrid *g, SDL_GPUBuffer *field,
                       SDL_GPUBuffer *force)
{
    if (cmd == NULL) return false;   /* no GPU this frame */
    /* Every check before the first pass, so a refusal records nothing. */
    if (p == NULL || p->green.pipeline == NULL || p->spare == NULL || field == NULL || field == force ||
        !poisson_grid_ok(g) || !gpu_fft_supports(&p->fft, g->nx, g->ny, g->nz)) {
        SDL_Log("gpu_poisson_solve: no solver made, no field, the field given as the force, or a grid it refuses");
        return false;
    }
    /* Real input: the density is .x; whatever .y holds (the pull of the last
     * solve, say) is read as 0. */
    if (!gpu_fft_run_real(&p->fft, cmd, field, g->nx, g->ny, g->nz)) return false;

    /* One thread a cell: the cell count is a power of two, so the groups are
     * too, and split exactly between x and y. */
    const Uint32 count = g->nx * g->ny * g->nz;
    const Uint32 groups = gpu_compute_groups(count, GREEN_THREADS);
    const Uint32 groups_x = groups < MOST_GROUPS_X ? groups : MOST_GROUPS_X;
    const GridUniforms u = {
        .size = { g->nx, g->ny, g->nz, groups_x },
        .params = { (float)g->cell, (float)g->G, g->scheme == POISSON_FINITE ? 1.0f : 0.0f, force != NULL ? 1.0f : 0.0f },
    };
    SDL_GPUBuffer *written[2] = { field, force != NULL ? force : p->spare };
    const GpuComputeBinds binds = { .readwrite_buffers = written, .uniforms = { &u }, .uniform_sizes = { sizeof u } };
    if (!gpu_compute_dispatch(cmd, &p->green, &binds, groups_x, groups / groups_x, 1)) return false;

    if (!gpu_fft_run(&p->fft, cmd, field, g->nx, g->ny, g->nz, FFT_INVERSE)) return false;
    return force == NULL || gpu_fft_run(&p->fft, cmd, force, g->nx, g->ny, g->nz, FFT_INVERSE);
}
