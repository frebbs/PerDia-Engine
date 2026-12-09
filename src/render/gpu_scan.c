/* =============================================================================
 * render/gpu_scan.c: the GPU's prefix sum: the plan of its levels, its
 * dispatches (see gpu_scan.h; the shader is assets/shaders/engine_scan.comp)
 *
 * The plan and the list of dispatches are pure, so the tests run them on the
 * CPU with a C copy of the shader (tests/test_neighbours.c) and check every
 * level and offset with no GPU.
 * ============================================================================= */

#include "render/gpu_scan.h"

#include "render/gpu_ledger.h"   /* gpu_release_buffer */

bool gpu_scan_plan(Uint32 n, GpuScanPlan *out)
{
    SDL_zerop(out);
    if (n > GPU_SCAN_MAX_COUNT) return false;
    out->size[0] = n + 1;   /* the last number read as 0: its running sum is the total */
    out->levels = 1;
    Uint32 used = 0;
    while (out->size[out->levels - 1] > GPU_SCAN_BLOCK) {
        const Uint32 k = out->levels;
        out->size[k] = gpu_compute_groups(out->size[k - 1], GPU_SCAN_BLOCK);   /* a sum for each block below */
        out->offset[k] = used;
        used += out->size[k];
        out->levels++;
    }
    out->scratch = used > 0 ? used : 1;   /* never a buffer of 0 bytes */
    return true;
}

/* One pass over level k of plan 'p'. */
static GpuScanPass pass(const GpuScanPlan *p, Uint32 n, Uint32 k, Uint32 mode)
{
    GpuScanPass out;
    SDL_zero(out);
    gpu_compute_split_groups(gpu_compute_groups(p->size[k], GPU_SCAN_BLOCK), &out.groups_x, &out.groups_y);
    const bool top = k + 1 == p->levels;
    out.uniforms.job[0] = mode;
    out.uniforms.job[1] = p->size[k];
    out.uniforms.job[2] = out.groups_x;
    out.uniforms.job[3] = n;
    out.uniforms.where[0] = p->offset[k];
    out.uniforms.where[1] = top ? 0 : p->offset[k + 1];
    out.uniforms.where[2] = (k == 0 ? GPU_SCAN_FLAG_ARRAY : 0u) | (mode == GPU_SCAN_SCAN && !top ? GPU_SCAN_FLAG_ABOVE : 0u);
    return out;
}

Uint32 gpu_scan_passes(Uint32 n, GpuScanPass out[GPU_SCAN_MAX_PASSES])
{
    GpuScanPlan p;
    if (!gpu_scan_plan(n, &p)) return 0;
    Uint32 count = 0;
    for (Uint32 k = 0; k + 1 < p.levels; k++) out[count++] = pass(&p, n, k, GPU_SCAN_REDUCE);   /* up: the sums */
    for (Uint32 k = p.levels; k-- > 0;) out[count++] = pass(&p, n, k, GPU_SCAN_SCAN);          /* down: the top first */
    return count;
}

bool gpu_scan_init(GpuScan *out, SDL_GPUDevice *gpu, Uint32 capacity)
{
    SDL_zerop(out);
    GpuScanPlan plan;
    if (gpu == NULL || capacity < 1 || !gpu_scan_plan(capacity, &plan)) {
        SDL_Log("gpu_scan_init: no GPU, or a capacity it refuses (%u; 1 to %d)", capacity, GPU_SCAN_MAX_COUNT);
        return false;
    }
    /* Set 0: 'in' (read-only); set 1: 'out', the scratch (read-write); set 2: the uniforms. */
    const GpuComputeDesc desc = { .readonly_buffers = 1, .readwrite_buffers = 2, .uniform_buffers = 1,
                                  .threads_x = GPU_SCAN_THREADS, .threads_y = 1, .threads_z = 1 };
    const bool ok = gpu_compute_load(&out->shader, gpu, "engine_scan.comp.spv", &desc, "scan") &&
                    (out->scratch = gpu_compute_buffer(gpu, plan.scratch * (Uint32)sizeof(Uint32), "scan")) != NULL;
    if (!ok) {
        gpu_scan_release(out, gpu);
        return false;
    }
    out->capacity = capacity;
    return true;
}

void gpu_scan_release(GpuScan *s, SDL_GPUDevice *gpu)
{
    if (s == NULL) return;
    gpu_compute_release(&s->shader, gpu);
    gpu_release_buffer(gpu, s->scratch);   /* safe on NULL */
    SDL_zerop(s);
}

bool gpu_scan_run(const GpuScan *s, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *in, SDL_GPUBuffer *out, Uint32 n)
{
    if (cmd == NULL) return false;   /* no GPU this frame */
    if (s == NULL || s->shader.pipeline == NULL || in == NULL || out == NULL || in == out || n > s->capacity) {
        SDL_Log("gpu_scan_run: no scan made, no buffers, one buffer as both, or %u numbers past its capacity", n);
        return false;
    }
    GpuScanPass passes[GPU_SCAN_MAX_PASSES];
    const Uint32 count = gpu_scan_passes(n, passes);
    SDL_GPUBuffer *read[1] = { in };
    SDL_GPUBuffer *written[2] = { out, s->scratch };
    for (Uint32 i = 0; i < count; i++) {
        const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_buffers = written,
                                        .uniforms = { &passes[i].uniforms },
                                        .uniform_sizes = { sizeof passes[i].uniforms } };
        if (!gpu_compute_dispatch(cmd, &s->shader, &binds, passes[i].groups_x, passes[i].groups_y, 1)) return false;
    }
    return true;
}
