/* =============================================================================
 * render/gpu_poisson.h: Poisson's equation on a periodic grid, on the GPU:
 * a density's gravitational potential and pull, by Fourier transform
 *
 * WHAT IT IS FOR. Gravity on a PARTICLE MESH: a simulation deposits its
 * particles' mass on a grid (a compute shader of its own), solves for the
 * potential here, and moves each particle by the pull read back at its
 * place. The law, the two schemes (POISSON_SPECTRAL, POISSON_FINITE), the
 * mean's mode and the units are core/poisson.h's: this is the same solve in
 * floats, on a grid already on the GPU.
 *
 * THE STEPS (gpu_poisson_solve, all recorded on the caller's command buffer):
 *   1. the forward transform of the density (render/gpu_fft.h,
 *      gpu_fft_run_real: each cell's y read as 0), in place;
 *   2. one dispatch (assets/shaders/engine_poisson_green.comp) turns each
 *      wave rho_k into phi_k = -4 pi G rho_k / k^2, and, with the pull, the
 *      pull's waves g_k = -i k phi_k, packed two real fields to a buffer;
 *   3. the inverse transform of each buffer it wrote.
 * Cost: one forward transform and one inverse (potential only), or two
 * inverses (with the pull), plus a dispatch that reads and writes the grid.
 *
 * THE BUFFERS (each gpu_fft_bytes of the grid: vec2 a cell, x fastest):
 *   field   IN: the density in each cell's x (its y is ignored: a deposit
 *           may write x alone, and the last solve's g_x there does no harm).
 *           OUT: the potential in x, and with the pull g_x in y.
 *   force   with the pull: OUT g_y in x, g_z in y (0 on a plane). NULL: only
 *           the potential is wanted (field's y is then about 0).
 * So a particle reads two vec2 at its cell: (phi, g_x) and (g_y, g_z).
 *
 * ACCURACY: float. Each output's error is about 1e-7 times log2 of the cell
 * count times the largest value in the same buffer: with the pull, phi
 * shares a buffer with g_x, so choose units in which the two are of a size
 * (a cell near 1 does it) when the potential matters too.
 *
 * OWNERSHIP. A GpuPoisson owns its transform (a GpuFft), its pipeline and a
 * small stand-in buffer (bound for the force when there is none); made by
 * gpu_poisson_init, given back by gpu_poisson_release before the device
 * goes. The field and force buffers are the CALLER's; a solve borrows them.
 *
 * Example (from labs/game/lab_fft.c: the potential and pull of a few masses on a plane):
 *     static const PoissonGrid PLANE = { .nx = SIDE, .ny = SIDE, .nz = 1, .cell = 1.0, .G = 1.0,
 *                                        .scheme = POISSON_FINITE };
 *     ...   // each frame: a shader writes the masses' density into g.masses (x; y 0), then
 *     (void)gpu_poisson_solve(&g.poisson, cmd, &PLANE, g.masses, g.pull);   // masses: (phi, g_x); pull: (g_y, g_z)
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/poisson.h"        /* PoissonGrid, PoissonScheme */
#include "render/gpu_compute.h"  /* GpuCompute */
#include "render/gpu_fft.h"      /* GpuFft */

/* The solver's GPU objects. Zero it, then gpu_poisson_init. */
typedef struct GpuPoisson {
    GpuFft         fft;      /* the transforms; OWNED */
    GpuCompute     green;    /* engine_poisson_green.comp; OWNED */
    SDL_GPUBuffer *spare;    /* OWNED: a few bytes bound as the force when the caller wants none */
} GpuPoisson;

/* Zeroes '*out', then makes the transform, the pipeline and the stand-in
 * buffer (waiting for the twiddle table's upload: call it at load time).
 * False (logged; nothing kept) if 'gpu' is NULL or anything failed. */
bool gpu_poisson_init(GpuPoisson *out, SDL_GPUDevice *gpu);

/* Releases what gpu_poisson_init made and zeroes '*p'. Safe on a zeroed one. */
void gpu_poisson_release(GpuPoisson *p, SDL_GPUDevice *gpu);

/* Records the solve of grid 'g' on 'cmd' (see THE STEPS and THE BUFFERS
 * above; 'field' and 'force' BORROWED, 'force' may be NULL and is never
 * 'field'). False and nothing recorded if 'cmd' is NULL (quietly), or
 * (logged) if 'p' is not made, 'field' is NULL or is 'force', or
 * poisson_grid_ok or gpu_fft_supports refuses the grid: all checked before
 * the first pass. False after recording some passes only if SDL refuses a
 * pass (logged): cancel 'cmd' then. */
bool gpu_poisson_solve(const GpuPoisson *p, SDL_GPUCommandBuffer *cmd, const PoissonGrid *g, SDL_GPUBuffer *field,
                       SDL_GPUBuffer *force);

/* ---- Checking and timing it on this GPU (render/gpu_fft_check.c) ------------
 * Both WAIT for the GPU: for a self-check, a lab, a measurement. */

/* What gpu_poisson_check measured: each output against poisson_cpu in
 * doubles, the largest difference over the largest |CPU| value of that
 * output (the pull's three components together). */
typedef struct GpuPoissonCheck {
    double potential_error;
    double pull_error;
    double limit;     /* GPU_FFT_CHECK_EPS * log2(cells) * GPU_POISSON_CHECK_FACTOR */
    bool   passed;    /* both within the limit */
} GpuPoissonCheck;

/* The solve has three transforms and a multiply, and the potential shares
 * its buffer with g_x: its limit is this many times a transform's. */
#define GPU_POISSON_CHECK_FACTOR 4.0

/* Solves for a "random" density on grid 'g' (a few balls of mass placed by
 * 'seed', over a uniform floor) on the GPU with the pull, and compares it
 * with poisson_cpu. False ('*out' zeroed) if 'p' is not made or the grid is
 * refused (poisson_grid_ok, gpu_fft_supports), or (logged) if a buffer, the
 * memory or the GPU failed. */
bool gpu_poisson_check(const GpuPoisson *p, SDL_GPUDevice *gpu, const PoissonGrid *g, Uint64 seed,
                       GpuPoissonCheck *out);

/* The milliseconds one solve with the pull takes on grid 'g' (two buffers
 * made and released for the call), the mean of 'repeats' after one to warm
 * up (wall time from the submit to the fence). -1 if it could not run (a
 * grid refused, a buffer too big for the GPU). */
double gpu_poisson_time(const GpuPoisson *p, SDL_GPUDevice *gpu, const PoissonGrid *g, int repeats);
