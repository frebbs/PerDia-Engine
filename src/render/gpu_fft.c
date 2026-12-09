/* =============================================================================
 * render/gpu_fft.c: the GPU's Fourier transform: the plan of each axis, the
 * twiddle table, the dispatches (see gpu_fft.h; the shader is
 * assets/shaders/engine_fft_lines.comp)
 *
 * The plan (gpu_fft_plan_axis) is pure, so the tests check it with no GPU:
 * that every line of the grid is in exactly one group's tile, that a tile
 * fits its shader's shared memory, and that the dispatch stays inside what a
 * GPU takes (at most 65535 groups along one direction).
 * ============================================================================= */

#include "render/gpu_fft.h"

#include "render/gpu_ledger.h"    /* gpu_release_buffer */
#include "render/gpu_staging.h"   /* the twiddle table's upload */

/* The most groups a dispatch puts along x (a power of two below 65535,
 * the least every GPU takes); more go along y. */
enum { MOST_GROUPS_X = 32768 };

bool gpu_fft_size_ok(Uint32 nx, Uint32 ny, Uint32 nz)
{
    return fft_size_ok(nx, ny, nz);
}

bool gpu_fft_supports(const GpuFft *f, Uint32 nx, Uint32 ny, Uint32 nz)
{
    if (f == NULL || f->lines.pipeline == NULL || f->twiddles == NULL || !gpu_fft_size_ok(nx, ny, nz)) return false;
    const bool long_needed = nx > GPU_FFT_TILE_SHORT || ny > GPU_FFT_TILE_SHORT || nz > GPU_FFT_TILE_SHORT;
    return !long_needed || f->long_lines.pipeline != NULL;
}

void gpu_fft_uniforms(const GpuFftPass *p, bool real_input, GpuFftUniforms *out)
{
    SDL_zerop(out);
    out->shape[0] = p->n;
    out->shape[1] = p->log2_n;
    out->shape[2] = p->stride;
    out->shape[3] = p->lines;
    out->more[0] = p->inverse;
    out->more[1] = p->groups_x;
    out->more[2] = p->log2_stride;
    out->more[3] = p->log2_lines;
    out->factor[0] = p->factor;
    out->factor[1] = real_input ? 1.0f : 0.0f;
}

void gpu_fft_twiddles(float table[FFT_MAX_SIDE])
{
    /* In doubles, each entry rounded to a float once. */
    for (Uint32 k = 0; k < FFT_MAX_SIDE / 2; k++) {
        const double angle = 2.0 * SDL_PI_D * (double)k / (double)FFT_MAX_SIDE;
        table[2 * k] = (float)SDL_cos(angle);
        table[2 * k + 1] = (float)-SDL_sin(angle);
    }
}

Uint32 gpu_fft_bytes(Uint32 nx, Uint32 ny, Uint32 nz)
{
    if (!gpu_fft_size_ok(nx, ny, nz)) return 0;
    return nx * ny * nz * 2u * (Uint32)sizeof(float);   /* at most 2^27 cells * 8 bytes = 2^30: fits */
}

bool gpu_fft_plan_axis(Uint32 nx, Uint32 ny, Uint32 nz, int axis, FftDirection dir, GpuFftPass *out)
{
    SDL_zerop(out);
    if (!gpu_fft_size_ok(nx, ny, nz) || axis < 0 || axis > 2) return false;
    const Uint32 side[3] = { nx, ny, nz };
    const Uint32 stride[3] = { 1, nx, nx * ny };
    const Uint32 n = side[axis];
    if (n == 1) return false;
    const Uint32 all_lines = nx * ny * nz / n;
    const bool long_tile = n > GPU_FFT_TILE_SHORT;
    Uint32 lines = (long_tile ? GPU_FFT_TILE_LONG : GPU_FFT_TILE_SHORT) / n;   /* as many lines as the tile holds */
    if (lines > all_lines) lines = all_lines;   /* both powers of two: lines divides all_lines */
    const Uint32 groups = all_lines / lines;
    out->n = n;
    out->log2_n = (Uint32)fft_log2(n);
    out->stride = stride[axis];
    out->log2_stride = (Uint32)fft_log2(stride[axis]);
    out->lines = lines;
    out->log2_lines = (Uint32)fft_log2(lines);
    out->long_tile = long_tile;
    out->groups_x = groups < MOST_GROUPS_X ? groups : MOST_GROUPS_X;
    out->groups_y = groups / out->groups_x;     /* powers of two: exact */
    out->inverse = dir == FFT_INVERSE ? 1u : 0u;
    out->factor = dir == FFT_INVERSE ? 1.0f / (float)n : 1.0f;
    return true;
}

bool gpu_fft_init(GpuFft *out, SDL_GPUDevice *gpu)
{
    SDL_zerop(out);
    if (gpu == NULL) return false;
    /* Set 0: the twiddles (read-only buffer); set 1: the grid (read-write
     * buffer); set 2: the uniform block. 256 threads along x. */
    const GpuComputeDesc desc = { .readonly_buffers = 1, .readwrite_buffers = 1, .uniform_buffers = 1,
                                  .threads_x = GPU_FFT_THREADS, .threads_y = 1, .threads_z = 1 };
    if (!gpu_compute_load(&out->lines, gpu, "engine_fft_lines.comp.spv", &desc, "fft")) {
        gpu_fft_release(out, gpu);
        return false;
    }
    /* The long tile is optional: it needs 32 KB of shared memory a group,
     * more than the 16 KB Vulkan guarantees. Without it the transform takes
     * lines of up to GPU_FFT_TILE_SHORT (gpu_fft_supports says which). */
    if (!gpu_compute_load(&out->long_lines, gpu, "engine_fft_lines_long.comp.spv", &desc, "fft")) {
        SDL_Log("gpu_fft_init: no long-line shader on this GPU: lines of up to %d only", GPU_FFT_TILE_SHORT);
    }

    /* 2048 vec2: 16 KB, on the stack of this one call. */
    float table[FFT_MAX_SIDE];
    gpu_fft_twiddles(table);
    out->twiddles = gpu_compute_buffer(gpu, (Uint32)sizeof table, "fft");
    GpuStaging staging;
    gpu_staging_init(&staging, gpu, "fft");
    const bool sent = out->twiddles != NULL &&
                      gpu_staging_upload_buffer(&staging, out->twiddles, 0, table, (Uint32)sizeof table, false);
    gpu_staging_release(&staging);
    if (!sent) {
        SDL_Log("gpu_fft_init: the twiddle table could not be made or sent");
        gpu_fft_release(out, gpu);
        return false;
    }
    return true;
}

void gpu_fft_release(GpuFft *f, SDL_GPUDevice *gpu)
{
    if (f == NULL) return;
    gpu_compute_release(&f->lines, gpu);
    gpu_compute_release(&f->long_lines, gpu);
    gpu_release_buffer(gpu, f->twiddles);   /* safe on NULL */
    SDL_zerop(f);
}

SDL_GPUBuffer *gpu_fft_buffer(SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, const char *tag)
{
    const Uint32 bytes = gpu_fft_bytes(nx, ny, nz);
    if (bytes == 0) {
        SDL_Log("gpu_fft_buffer: %u x %u x %u is not a size the transform takes", nx, ny, nz);
        return NULL;
    }
    return gpu_compute_buffer(gpu, bytes, tag);
}

/* Both runs: every check first (so a refusal records nothing), then one
 * dispatch an axis; 'real_input' marks the first axis's load. */
static bool run(const GpuFft *f, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz,
                FftDirection dir, bool real_input)
{
    if (cmd == NULL) return false;   /* no GPU this frame: nothing to do, nothing to say */
    if (data == NULL || !gpu_fft_supports(f, nx, ny, nz)) {
        SDL_Log("gpu_fft_run: no transform made, no buffer, or a size it refuses on this GPU (%u x %u x %u)", nx, ny,
                nz);
        return false;
    }
    SDL_GPUBuffer *read[1] = { f->twiddles };
    SDL_GPUBuffer *written[1] = { data };
    bool first = true;
    for (int axis = 0; axis < 3; axis++) {
        GpuFftPass p;
        if (!gpu_fft_plan_axis(nx, ny, nz, axis, dir, &p)) continue;   /* an axis of one cell */
        GpuFftUniforms u;
        gpu_fft_uniforms(&p, real_input && first, &u);
        first = false;
        const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_buffers = written,
                                        .uniforms = { &u }, .uniform_sizes = { sizeof u } };
        const GpuCompute *shader = p.long_tile ? &f->long_lines : &f->lines;
        if (!gpu_compute_dispatch(cmd, shader, &binds, p.groups_x, p.groups_y, 1)) return false;
    }
    return true;
}

bool gpu_fft_run(const GpuFft *f, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz,
                 FftDirection dir)
{
    return run(f, cmd, data, nx, ny, nz, dir, false);
}

bool gpu_fft_run_real(const GpuFft *f, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz)
{
    return run(f, cmd, data, nx, ny, nz, FFT_FORWARD, true);
}
