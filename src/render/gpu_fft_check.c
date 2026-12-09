/* =============================================================================
 * render/gpu_fft_check.c: the GPU's transform and Poisson solver checked
 * against the CPU's in doubles, and timed (see gpu_fft.h and gpu_poisson.h,
 * "Checking and timing it on this GPU")
 *
 * A check makes its grid on the CPU, sends it to a GPU buffer (a transfer
 * through render/gpu_staging.h), records the work on a command buffer of
 * its own, submits it and waits (gpu_compute_submit_wait), reads the result
 * back (gpu_compute_buffer_read) and compares it with core/fft.h's or
 * core/poisson.h's answer. Everything made is released before it returns:
 * the buffers on the GPU and the arrays on the CPU (SDL_malloc'd here).
 * ============================================================================= */

#include "render/gpu_fft.h"
#include "render/gpu_poisson.h"

#include "render/gpu_ledger.h"    /* gpu_release_buffer */
#include "render/gpu_staging.h"   /* sending a grid to the GPU */

/* A repeatable "random" number in -1..1 (a 64-bit LCG). */
static double rand_pm1(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (double)(*state >> 11) / (double)(1ull << 53) * 2.0 - 1.0;
}

/* 'count' complex doubles from 'grid' as floats into the GPU buffer 'dst'.
 * 'floats' is the caller's scratch of 2 * count floats. */
static bool send(SDL_GPUDevice *gpu, SDL_GPUBuffer *dst, const double *grid, float *floats, Uint32 count)
{
    for (Uint32 i = 0; i < 2 * count; i++) floats[i] = (float)grid[i];
    GpuStaging staging;
    gpu_staging_init(&staging, gpu, "fft.check");
    const bool sent = gpu_staging_upload_buffer(&staging, dst, 0, floats, count * 2u * (Uint32)sizeof(float), false);
    gpu_staging_release(&staging);
    return sent;
}

/* The largest |a| of 'count' doubles 'stride' apart from 'a'. */
static double largest(const double *a, size_t count, size_t stride)
{
    double most = 0.0;
    for (size_t i = 0; i < count; i++) most = SDL_max(most, SDL_fabs(a[i * stride]));
    return most;
}

/* Records one direction of the transform on a command buffer of its own and waits. */
static bool run_and_wait(const GpuFft *f, SDL_GPUDevice *gpu, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz,
                         FftDirection dir)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == NULL) return false;
    if (!gpu_fft_run(f, cmd, data, nx, ny, nz, dir)) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    return gpu_compute_submit_wait(gpu, cmd);
}

/* The largest |GPU - expected| over 'count' cells: the GPU's floats
 * 'got' against the doubles 'want', both complex. */
static double complex_diff(const float *got, const double *want, Uint32 count)
{
    double most = 0.0;
    for (Uint32 i = 0; i < 2 * count; i++) most = SDL_max(most, SDL_fabs((double)got[i] - want[i]));
    return most;
}

bool gpu_fft_check(const GpuFft *f, SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, Uint64 seed,
                   GpuFftCheck *out)
{
    SDL_zerop(out);
    if (gpu == NULL || !gpu_fft_supports(f, nx, ny, nz)) return false;
    const Uint32 count = nx * ny * nz, bytes = gpu_fft_bytes(nx, ny, nz);
    /* OWNED here, freed below: the field, its CPU transform (doubles), the floats sent and read. */
    double *field = SDL_malloc(sizeof(double) * 4u * count);
    float *floats = SDL_malloc(bytes);
    SDL_GPUBuffer *data = gpu_fft_buffer(gpu, nx, ny, nz, "fft.check");
    bool ok = field != NULL && floats != NULL && data != NULL;
    if (ok) {
        double *spectrum = field + 2u * count;
        for (Uint32 i = 0; i < 2 * count; i++) field[i] = rand_pm1(&seed);
        SDL_memcpy(spectrum, field, sizeof(double) * 2u * count);
        ok = fft_cpu(spectrum, nx, ny, nz, FFT_FORWARD) && send(gpu, data, field, floats, count) &&
             run_and_wait(f, gpu, data, nx, ny, nz, FFT_FORWARD) && gpu_compute_buffer_read(gpu, data, 0, floats, bytes);
        if (ok) out->forward_error = complex_diff(floats, spectrum, count) / largest(spectrum, 2u * count, 1);
        ok = ok && run_and_wait(f, gpu, data, nx, ny, nz, FFT_INVERSE) && gpu_compute_buffer_read(gpu, data, 0, floats, bytes);
        if (ok) out->round_trip_error = complex_diff(floats, field, count) / largest(field, 2u * count, 1);
    }
    gpu_release_buffer(gpu, data);   /* safe on NULL */
    SDL_free(floats);
    SDL_free(field);
    if (!ok) {
        SDL_Log("gpu_fft_check: %u x %u x %u could not be run", nx, ny, nz);
        SDL_zerop(out);
        return false;
    }
    out->limit = GPU_FFT_CHECK_EPS * SDL_max(1, fft_log2(count));
    out->passed = out->forward_error <= out->limit && out->round_trip_error <= out->limit;
    return true;
}

double gpu_fft_time(const GpuFft *f, SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, int repeats)
{
    if (gpu == NULL || !gpu_fft_supports(f, nx, ny, nz) || repeats < 1) return -1.0;
    SDL_GPUBuffer *data = gpu_fft_buffer(gpu, nx, ny, nz, "fft.time");   /* OWNED here, released below */
    if (data == NULL) return -1.0;
    double ms = -1.0;
    if (run_and_wait(f, gpu, data, nx, ny, nz, FFT_FORWARD)) {   /* the warm-up: first use of the pipeline and the memory */
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
        bool ok = cmd != NULL;
        for (int i = 0; i < repeats && ok; i++) {
            ok = gpu_fft_run(f, cmd, data, nx, ny, nz, FFT_FORWARD) && gpu_fft_run(f, cmd, data, nx, ny, nz, FFT_INVERSE);
        }
        if (cmd != NULL && !ok) SDL_CancelGPUCommandBuffer(cmd);
        const Uint64 start = SDL_GetTicksNS();   /* the clock starts at the submit: the recording is not timed */
        if (ok && gpu_compute_submit_wait(gpu, cmd)) ms = (double)(SDL_GetTicksNS() - start) / 1e6 / repeats;
    }
    gpu_release_buffer(gpu, data);
    return ms;
}

/* The check's density: a uniform floor and four balls of mass placed by
 * 'seed', each a few cells wide (so both schemes resolve it). */
static void make_density(const PoissonGrid *g, Uint64 seed, double *rho)
{
    double ball[4][4];   /* x, y, z in cells, width in cells */
    for (int b = 0; b < 4; b++) {
        ball[b][0] = (rand_pm1(&seed) * 0.5 + 0.5) * g->nx;
        ball[b][1] = (rand_pm1(&seed) * 0.5 + 0.5) * g->ny;
        ball[b][2] = (rand_pm1(&seed) * 0.5 + 0.5) * g->nz;
        ball[b][3] = 1.5 + (rand_pm1(&seed) * 0.5 + 0.5);
    }
    for (Uint32 l = 0; l < g->nz; l++) {
        for (Uint32 j = 0; j < g->ny; j++) {
            for (Uint32 i = 0; i < g->nx; i++) {
                double sum = 0.2;
                for (int b = 0; b < 4; b++) {
                    const double dx = i - ball[b][0], dy = j - ball[b][1], dz = l - ball[b][2];
                    sum += SDL_exp(-(dx * dx + dy * dy + dz * dz) / (2.0 * ball[b][3] * ball[b][3]));
                }
                rho[i + g->nx * (j + (size_t)g->ny * l)] = sum;
            }
        }
    }
}

/* The largest |GPU - CPU| of one real output: the GPU's 'got' read every
 * second float from 'part' on, the CPU's 'want'. */
static double real_diff(const float *got, int part, const double *want, Uint32 count)
{
    double most = 0.0;
    for (Uint32 i = 0; i < count; i++) most = SDL_max(most, SDL_fabs((double)got[2 * i + part] - want[i]));
    return most;
}

/* Runs the solve on the GPU and reads 'field' and 'force' back into 'out_field' and 'out_force'. */
static bool solve_and_read(const GpuPoisson *p, SDL_GPUDevice *gpu, const PoissonGrid *g, SDL_GPUBuffer *field,
                           SDL_GPUBuffer *force, float *out_field, float *out_force, Uint32 bytes)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    if (cmd == NULL) return false;
    if (!gpu_poisson_solve(p, cmd, g, field, force)) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    return gpu_compute_submit_wait(gpu, cmd) && gpu_compute_buffer_read(gpu, field, 0, out_field, bytes) &&
           gpu_compute_buffer_read(gpu, force, 0, out_force, bytes);
}

bool gpu_poisson_check(const GpuPoisson *p, SDL_GPUDevice *gpu, const PoissonGrid *g, Uint64 seed,
                       GpuPoissonCheck *out)
{
    SDL_zerop(out);
    if (p == NULL || p->green.pipeline == NULL || gpu == NULL || !poisson_grid_ok(g) ||
        !gpu_fft_supports(&p->fft, g->nx, g->ny, g->nz)) {
        return false;
    }
    const Uint32 count = g->nx * g->ny * g->nz, bytes = gpu_fft_bytes(g->nx, g->ny, g->nz);
    /* OWNED here, freed below. CPU: rho, phi, gx, gy, gz (5 grids of reals) and
     * the complex grid sent; floats: two grids read back. */
    double *cpu = SDL_malloc(sizeof(double) * 7u * count);
    float *floats = SDL_malloc(2u * (size_t)bytes);
    SDL_GPUBuffer *field = gpu_fft_buffer(gpu, g->nx, g->ny, g->nz, "poisson.check");
    SDL_GPUBuffer *force = gpu_fft_buffer(gpu, g->nx, g->ny, g->nz, "poisson.check");
    bool ok = cpu != NULL && floats != NULL && field != NULL && force != NULL;
    if (ok) {
        double *rho = cpu, *phi = cpu + count, *pull = cpu + 2u * count, *sent = cpu + 5u * count;
        make_density(g, seed, rho);
        for (Uint32 i = 0; i < count; i++) {
            sent[2 * i] = rho[i];
            sent[2 * i + 1] = rand_pm1(&seed) * 10.0;   /* noise in y: the solve must read the density as real */
        }
        float *got_field = floats, *got_force = floats + 2u * count;
        ok = poisson_cpu(g, rho, phi, pull, pull + count, pull + 2u * count) && send(gpu, field, sent, floats, count) &&
             solve_and_read(p, gpu, g, field, force, got_field, got_force, bytes);
        if (ok) {
            out->potential_error = real_diff(got_field, 0, phi, count) / largest(phi, count, 1);
            const double pull_most = largest(pull, 3u * count, 1);
            const double worst = SDL_max(real_diff(got_field, 1, pull, count),
                                         SDL_max(real_diff(got_force, 0, pull + count, count),
                                                 real_diff(got_force, 1, pull + 2u * count, count)));
            out->pull_error = worst / pull_most;
        }
    }
    gpu_release_buffer(gpu, field);
    gpu_release_buffer(gpu, force);
    SDL_free(floats);
    SDL_free(cpu);
    if (!ok) {
        SDL_Log("gpu_poisson_check: the %u x %u x %u grid could not be run", g->nx, g->ny, g->nz);
        SDL_zerop(out);
        return false;
    }
    out->limit = GPU_FFT_CHECK_EPS * SDL_max(1, fft_log2(count)) * GPU_POISSON_CHECK_FACTOR;
    out->passed = out->potential_error <= out->limit && out->pull_error <= out->limit;
    return true;
}

double gpu_poisson_time(const GpuPoisson *p, SDL_GPUDevice *gpu, const PoissonGrid *g, int repeats)
{
    if (p == NULL || p->green.pipeline == NULL || gpu == NULL || !poisson_grid_ok(g) || repeats < 1 ||
        !gpu_fft_supports(&p->fft, g->nx, g->ny, g->nz)) {
        return -1.0;
    }
    /* OWNED here, released below; contents undefined (the cost does not depend on them). */
    SDL_GPUBuffer *field = gpu_fft_buffer(gpu, g->nx, g->ny, g->nz, "poisson.time");
    SDL_GPUBuffer *force = field != NULL ? gpu_fft_buffer(gpu, g->nx, g->ny, g->nz, "poisson.time") : NULL;
    double ms = -1.0;
    for (int pass = 0; pass < 2 && force != NULL; pass++) {   /* pass 0 warms up, pass 1 is timed */
        const int times = pass == 0 ? 1 : repeats;
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
        bool ok = cmd != NULL;
        for (int i = 0; i < times && ok; i++) ok = gpu_poisson_solve(p, cmd, g, field, force);
        if (cmd != NULL && !ok) SDL_CancelGPUCommandBuffer(cmd);
        const Uint64 start = SDL_GetTicksNS();   /* the clock starts at the submit: the recording is not timed */
        if (!ok || !gpu_compute_submit_wait(gpu, cmd)) break;
        if (pass == 1) ms = (double)(SDL_GetTicksNS() - start) / 1e6 / repeats;
    }
    gpu_release_buffer(gpu, field);
    gpu_release_buffer(gpu, force);
    return ms;
}
