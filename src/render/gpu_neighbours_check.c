/* =============================================================================
 * render/gpu_neighbours_check.c: the GPU's scan and neighbour grid checked
 * against the CPU's, and timed (see gpu_scan.h and gpu_neighbours.h,
 * "Checking and timing it on this GPU")
 *
 * A check makes its numbers or particles on the CPU from a seed, sends them
 * to a GPU buffer (render/gpu_staging.h), records the work on a command
 * buffer of its own, submits it and waits (gpu_compute_submit_wait), reads
 * every output back (gpu_compute_buffer_read) and compares it with
 * core/prefix_sum.h's or core/neighbours.h's. Everything made is released
 * before it returns: the GPU's buffers (and the GpuNeighbours a check or a
 * timing makes for itself) and the CPU's arrays (SDL_malloc'd here).
 * ============================================================================= */

#include "render/gpu_neighbours.h"
#include "render/gpu_scan.h"

#include "core/prefix_sum.h"
#include "render/gpu_ledger.h"    /* gpu_release_buffer */
#include "render/gpu_staging.h"   /* sending the numbers to the GPU */

/* A repeatable "random" 64-bit number (an LCG; good enough for test data). */
static Uint64 next(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return *state >> 11;
}

/* A repeatable "random" float in 0..1. */
static float rand01(Uint64 *state)
{
    return (float)((double)next(state) / (double)(1ull << 53));
}

/* 'bytes' from 'data' into the GPU buffer 'dst', at once. */
static bool send(SDL_GPUDevice *gpu, SDL_GPUBuffer *dst, const void *data, Uint32 bytes)
{
    GpuStaging staging;
    gpu_staging_init(&staging, gpu, "neighbours.check");
    const bool sent = gpu_staging_upload_buffer(&staging, dst, 0, data, bytes, false);
    gpu_staging_release(&staging);
    return sent;
}

/* Submits 'cmd' and waits; cancels it when 'recorded' is false. */
static bool finish(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd, bool recorded)
{
    if (cmd == NULL) return false;
    if (!recorded) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    return gpu_compute_submit_wait(gpu, cmd);
}

/* ---- The scan ------------------------------------------------------------------ */

bool gpu_scan_check(const GpuScan *s, SDL_GPUDevice *gpu, Uint32 n, Uint64 seed, GpuScanCheck *out)
{
    SDL_zerop(out);
    if (s == NULL || s->shader.pipeline == NULL || gpu == NULL || n < 1 || n > s->capacity) return false;
    const Uint32 bytes_in = n * (Uint32)sizeof(Uint32), bytes_out = bytes_in + (Uint32)sizeof(Uint32);
    /* OWNED here, freed below: the numbers, the CPU's sums, the GPU's sums read back. */
    Uint32 *in = SDL_malloc(bytes_in), *want = SDL_malloc(bytes_out), *got = SDL_malloc(bytes_out);
    SDL_GPUBuffer *gin = gpu_compute_buffer(gpu, bytes_in, "scan.check");
    SDL_GPUBuffer *gout = gpu_compute_buffer(gpu, bytes_out, "scan.check");
    bool ok = in != NULL && want != NULL && got != NULL && gin != NULL && gout != NULL;
    if (ok) {
        for (Uint32 i = 0; i < n; i++) {   /* small counts, and now and then a huge one: the sums wrap */
            const Uint64 r = next(&seed);
            in[i] = (r & 1023u) == 0 ? 0xffffff00u + (Uint32)(r >> 20 & 0xffu) : (Uint32)(r >> 20 & 15u);
        }
        (void)prefix_sum_exclusive(in, want, n);
        SDL_GPUCommandBuffer *cmd = NULL;
        ok = send(gpu, gin, in, bytes_in) && (cmd = SDL_AcquireGPUCommandBuffer(gpu)) != NULL &&
             finish(gpu, cmd, gpu_scan_run(s, cmd, gin, gout, n)) && gpu_compute_buffer_read(gpu, gout, 0, got, bytes_out);
    }
    if (ok) {
        out->count = n;
        for (Uint32 i = 0; i <= n; i++) out->wrong += got[i] != want[i] ? 1u : 0u;
        out->passed = out->wrong == 0;
    } else {
        SDL_Log("gpu_scan_check: %u numbers could not be run", n);
    }
    gpu_release_buffer(gpu, gin);
    gpu_release_buffer(gpu, gout);
    SDL_free(in);
    SDL_free(want);
    SDL_free(got);
    return ok;
}

double gpu_scan_time(const GpuScan *s, SDL_GPUDevice *gpu, Uint32 n, int repeats)
{
    if (s == NULL || s->shader.pipeline == NULL || gpu == NULL || n < 1 || n > s->capacity || repeats < 1) return -1.0;
    SDL_GPUBuffer *gin = gpu_compute_buffer(gpu, n * (Uint32)sizeof(Uint32), "scan.time");   /* OWNED here */
    SDL_GPUBuffer *gout = gpu_compute_buffer(gpu, (n + 1u) * (Uint32)sizeof(Uint32), "scan.time");
    double ms = -1.0;
    SDL_GPUCommandBuffer *cmd = gin != NULL && gout != NULL ? SDL_AcquireGPUCommandBuffer(gpu) : NULL;
    if (finish(gpu, cmd, cmd != NULL && gpu_scan_run(s, cmd, gin, gout, n))) {   /* the warm-up */
        cmd = SDL_AcquireGPUCommandBuffer(gpu);
        bool ok = cmd != NULL;
        for (int i = 0; i < repeats && ok; i++) ok = gpu_scan_run(s, cmd, gin, gout, n);
        const Uint64 begin = SDL_GetTicksNS();   /* from the submit: the recording is not timed */
        if (finish(gpu, cmd, ok)) ms = (double)(SDL_GetTicksNS() - begin) / 1e6 / repeats;
    }
    gpu_release_buffer(gpu, gin);
    gpu_release_buffer(gpu, gout);
    return ms;
}

/* ---- The grid ------------------------------------------------------------------ */

/* The trial's positions (vec4: x, y, z, the particle's number): even over
 * the box, or clumped (every 4th: eight clumps of a standard deviation of 3
 * cells, a few times the even density), or a little outside (every 50th) when
 * 'mixed'; all even when not. */
static void make_positions(const GpuNeighboursTrial *t, bool mixed, float *pos)
{
    Uint64 seed = t->seed;
    float clump[8][3];
    for (int c = 0; c < 8; c++) {
        for (int a = 0; a < 3; a++) clump[c][a] = t->lo[a] + (t->hi[a] - t->lo[a]) * rand01(&seed);
    }
    for (Uint32 i = 0; i < t->particles; i++) {
        float *p = &pos[4u * (size_t)i];
        for (int a = 0; a < 3; a++) {
            const float span = t->hi[a] - t->lo[a];
            if (mixed && i % 50 == 0) {
                p[a] = t->lo[a] + span * (rand01(&seed) * 1.2f - 0.1f);
            } else if (mixed && i % 4 == 1) {   /* about normal: three even numbers added */
                const float spread = (rand01(&seed) + rand01(&seed) + rand01(&seed) - 1.5f) * t->grid.cell * 6.0f;   /* sd 3 cells */
                p[a] = clump[i % 8][a] + spread;
            } else {
                p[a] = t->lo[a] + span * rand01(&seed);
            }
        }
        p[3] = (float)i;
    }
}

/* True if the trial can be run at all. */
static bool trial_ok(const GpuNeighboursTrial *t)
{
    return t != NULL && neighbour_grid_ok(&t->grid) && t->particles >= 1 && t->particles <= NEIGHBOUR_MAX_PARTICLES &&
           t->radius > 0.0f && t->radius <= neighbour_grid_reach(&t->grid);
}

/* The list a check keeps a particle: GPU_NEIGHBOURS_CHECK_KEEP, or fewer so
 * that particles * keep * 4 bytes stays within one guaranteed binding
 * (worked in 64 bits: the product passes 2^32 well inside the counts). */
static Uint32 check_keep(Uint32 particles)
{
    const Uint64 fits = (Uint64)GPU_NEIGHBOURS_CHECK_LIST_BYTES / ((Uint64)particles * sizeof(Uint32));
    return fits < GPU_NEIGHBOURS_CHECK_KEEP ? (Uint32)fits : (Uint32)GPU_NEIGHBOURS_CHECK_KEEP;
}

/* What a check holds on the CPU: the CPU's sort, and what the GPU gave back. */
typedef struct CheckArrays {
    float *pos, *sorted;                          /* 4 floats a particle */
    Uint32 *count, *start, *order, *slot;         /* the CPU's sort */
    Uint32 *g_count, *g_start, *g_order;          /* the GPU's */
    Uint32 *g_found, *g_list, *list;              /* counts, lists (GPU), one list (CPU) */
} CheckArrays;

/* Allocates every array of 'a' (one block: freed with SDL_free(a->pos)). */
static bool alloc_arrays(CheckArrays *a, Uint32 n, Uint32 slots, Uint32 keep)
{
    /* positions and sorted 8n; four arrays of slots (+ 1); order, slot, the GPU's order and counts 4n; the lists */
    const size_t words = 8u * (size_t)n + 4u * ((size_t)slots + 1u) + 4u * (size_t)n +
                         (size_t)n * keep + GPU_NEIGHBOURS_CHECK_KEEP;
    Uint32 *block = SDL_malloc(words * sizeof(Uint32));
    if (block == NULL) return false;
    a->pos = (float *)(void *)block;
    a->sorted = a->pos + 4u * (size_t)n;
    a->count = block + 8u * (size_t)n;
    a->start = a->count + slots;
    a->g_count = a->start + slots + 1u;
    a->g_start = a->g_count + slots;
    a->order = a->g_start + slots + 1u;
    a->slot = a->order + n;
    a->g_order = a->slot + n;
    a->g_found = a->g_order + n;
    a->list = a->g_found + n;
    a->g_list = a->list + GPU_NEIGHBOURS_CHECK_KEEP;
    return true;
}

/* Ascending Uint32s, for SDL_qsort. */
static int by_value(const void *a, const void *b)
{
    const Uint32 x = *(const Uint32 *)a, y = *(const Uint32 *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* The sort: the counts, the starts, each slot's particles as a set, and the
 * sorted positions against the particles they name. */
static void compare_sort(CheckArrays *a, Uint32 n, Uint32 slots, GpuNeighboursCheck *out)
{
    for (Uint32 s = 0; s < slots; s++) {
        out->bad_counts += a->g_count[s] != a->count[s] ? 1u : 0u;
        out->bad_starts += a->g_start[s] != a->start[s] ? 1u : 0u;
    }
    out->bad_starts += a->g_start[slots] != a->start[slots] ? 1u : 0u;
    for (Uint32 k = 0; k < n; k++) {   /* before the slots are sorted below: order[k] as the GPU left it */
        const Uint32 i = a->g_order[k];
        out->bad_sorted += i >= n || SDL_memcmp(&a->sorted[4u * (size_t)k], &a->pos[4u * (size_t)i], 16) != 0 ? 1u : 0u;
    }
    if (out->bad_counts > 0 || out->bad_starts > 0) {   /* the slots' places differ: no set to compare */
        out->bad_slots = slots;
        return;
    }
    for (Uint32 s = 0; s < slots; s++) {   /* the CPU's slot is ascending; the GPU's in its atomics' order */
        const Uint32 first = a->start[s], c = a->count[s];
        if (c > 1) SDL_qsort(&a->g_order[first], c, sizeof(Uint32), by_value);
        out->bad_slots += SDL_memcmp(&a->g_order[first], &a->order[first], c * sizeof(Uint32)) != 0 ? 1u : 0u;
    }
}

/* Every particle's neighbours: the GPU's count, and its list where it holds them all. */
static void compare_lists(const GpuNeighboursTrial *t, CheckArrays *a, GpuNeighboursCheck *out)
{
    const NeighbourSort sort = { a->count, a->start, a->order, a->slot };
    const Uint32 keep = check_keep(t->particles);
    for (Uint32 i = 0; i < t->particles; i++) {
        const Uint32 found = neighbour_find_cpu(&t->grid, &sort, a->pos, 4, &a->pos[4u * (size_t)i], t->radius,
                                                a->list, GPU_NEIGHBOURS_CHECK_KEEP);
        out->pairs += found;
        out->most = SDL_max(out->most, found);
        bool same = a->g_found[i] == found;
        if (same && found <= keep) {
            Uint32 *mine = &a->g_list[(size_t)i * keep];
            SDL_qsort(mine, found, sizeof(Uint32), by_value);
            SDL_qsort(a->list, found, sizeof(Uint32), by_value);
            same = SDL_memcmp(mine, a->list, found * sizeof(Uint32)) == 0;
        }
        out->bad_lists += same ? 0u : 1u;
    }
}

/* The GPU's half of a check: send, build, search, wait, read everything back. */
static bool run_on_gpu(SDL_GPUDevice *gpu, const GpuNeighboursTrial *t, CheckArrays *a, Uint32 slots)
{
    /* keep * n * 4 is at most GPU_NEIGHBOURS_CHECK_LIST_BYTES (check_keep): it fits a Uint32 */
    const Uint32 n = t->particles, keep = check_keep(n), u32 = (Uint32)sizeof(Uint32);
    const Uint32 list_bytes = keep > 0 ? n * keep * u32 : u32;   /* a buffer of one number when none is kept */
    GpuNeighbours nb;   /* OWNED here, released below */
    bool ok = gpu_neighbours_init(&nb, gpu, n, slots);
    SDL_GPUBuffer *pos = ok ? gpu_compute_buffer(gpu, n * 16u, "neighbours.check") : NULL;
    SDL_GPUBuffer *found = ok ? gpu_compute_buffer(gpu, n * u32, "neighbours.check") : NULL;
    SDL_GPUBuffer *list = ok ? gpu_compute_buffer(gpu, list_bytes, "neighbours.check") : NULL;
    ok = ok && pos != NULL && found != NULL && list != NULL && send(gpu, pos, a->pos, n * 16u);
    SDL_GPUCommandBuffer *cmd = ok ? SDL_AcquireGPUCommandBuffer(gpu) : NULL;
    ok = ok && finish(gpu, cmd, cmd != NULL && gpu_neighbours_build(&nb, cmd, &t->grid, pos, 0, 1, n) &&
                                    gpu_neighbours_search(&nb, cmd, &t->grid, n, t->radius, found, list, keep));
    ok = ok && gpu_compute_buffer_read(gpu, nb.count, 0, a->g_count, slots * u32) &&
         gpu_compute_buffer_read(gpu, nb.start, 0, a->g_start, (slots + 1u) * u32) &&
         gpu_compute_buffer_read(gpu, nb.order, 0, a->g_order, n * u32) &&
         gpu_compute_buffer_read(gpu, nb.sorted, 0, a->sorted, n * 16u) &&
         gpu_compute_buffer_read(gpu, found, 0, a->g_found, n * u32) &&
         (keep == 0 || gpu_compute_buffer_read(gpu, list, 0, a->g_list, list_bytes));
    gpu_release_buffer(gpu, pos);
    gpu_release_buffer(gpu, found);
    gpu_release_buffer(gpu, list);
    gpu_neighbours_release(&nb, gpu);
    return ok;
}

bool gpu_neighbours_check(SDL_GPUDevice *gpu, const GpuNeighboursTrial *trial, GpuNeighboursCheck *out)
{
    SDL_zerop(out);
    if (gpu == NULL || !trial_ok(trial) || trial->particles > GPU_NEIGHBOURS_CHECK_MOST) return false;
    const Uint32 n = trial->particles, slots = neighbour_grid_slots(&trial->grid);
    CheckArrays a;
    if (!alloc_arrays(&a, n, slots, check_keep(n))) return false;
    make_positions(trial, true, a.pos);
    const NeighbourSort sort = { a.count, a.start, a.order, a.slot };
    const bool ok = neighbour_sort_cpu(&trial->grid, a.pos, 4, n, &sort) && run_on_gpu(gpu, trial, &a, slots);
    if (ok) {
        out->slots = slots;
        out->keep = check_keep(n);
        compare_sort(&a, n, slots, out);
        compare_lists(trial, &a, out);
        out->passed = out->bad_counts == 0 && out->bad_starts == 0 && out->bad_slots == 0 && out->bad_sorted == 0 &&
                      out->bad_lists == 0;
    } else {
        SDL_Log("gpu_neighbours_check: %u particles could not be run", n);
    }
    SDL_free(a.pos);   /* the one block */
    return ok;
}

/* Times 'repeats' of one kind of work (a build when 'search' is false) on one command buffer. */
static double time_work(SDL_GPUDevice *gpu, const GpuNeighbours *nb, const GpuNeighboursTrial *t, SDL_GPUBuffer *pos,
                        SDL_GPUBuffer *const found[2], bool search, int repeats)
{
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    bool ok = cmd != NULL;
    for (int i = 0; i < repeats && ok; i++) {
        ok = search ? gpu_neighbours_search(nb, cmd, &t->grid, t->particles, t->radius, found[0], found[1], 0)
                    : gpu_neighbours_build(nb, cmd, &t->grid, pos, 0, 1, t->particles);
    }
    const Uint64 begin = SDL_GetTicksNS();   /* from the submit: the recording is not timed */
    return finish(gpu, cmd, ok) ? (double)(SDL_GetTicksNS() - begin) / 1e6 / repeats : -1.0;
}

bool gpu_neighbours_time(SDL_GPUDevice *gpu, const GpuNeighboursTrial *trial, int repeats, GpuNeighboursTiming *out)
{
    out->build_ms = out->search_ms = -1.0;
    if (gpu == NULL || !trial_ok(trial) || repeats < 1) return false;
    const Uint32 n = trial->particles;
    float *pos = SDL_malloc((size_t)n * 16u);   /* OWNED here, freed below */
    GpuNeighbours nb;
    bool ok = pos != NULL && gpu_neighbours_init(&nb, gpu, n, neighbour_grid_slots(&trial->grid));
    if (pos == NULL) SDL_zero(nb);
    SDL_GPUBuffer *gpos = ok ? gpu_compute_buffer(gpu, n * 16u, "neighbours.time") : NULL;
    /* The counts, and a list of none (a buffer of its own: never one bound twice in a dispatch). */
    SDL_GPUBuffer *found[2] = { ok ? gpu_compute_buffer(gpu, n * (Uint32)sizeof(Uint32), "neighbours.time") : NULL,
                                ok ? gpu_compute_buffer(gpu, 16u, "neighbours.time") : NULL };
    if (ok) make_positions(trial, false, pos);
    ok = ok && gpos != NULL && found[0] != NULL && found[1] != NULL && send(gpu, gpos, pos, n * 16u);
    /* The warm-up: the first use of the pipelines and the memory. */
    ok = ok && time_work(gpu, &nb, trial, gpos, found, false, 1) >= 0.0 &&
         time_work(gpu, &nb, trial, gpos, found, true, 1) >= 0.0;
    if (ok) {
        out->build_ms = time_work(gpu, &nb, trial, gpos, found, false, repeats);
        /* The search reads the last build, of the same positions. */
        out->search_ms = time_work(gpu, &nb, trial, gpos, found, true, repeats);
        ok = out->build_ms >= 0.0 && out->search_ms >= 0.0;
    }
    gpu_release_buffer(gpu, gpos);
    gpu_release_buffer(gpu, found[0]);
    gpu_release_buffer(gpu, found[1]);
    gpu_neighbours_release(&nb, gpu);
    SDL_free(pos);
    return ok;
}
