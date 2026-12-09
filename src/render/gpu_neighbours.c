/* =============================================================================
 * render/gpu_neighbours.c: the GPU's neighbour grid: its uniforms, its
 * buffers, the build's dispatches and the search (see gpu_neighbours.h; the
 * shaders are assets/shaders/engine_neighbours.comp and _list.comp)
 *
 * The uniforms are worked out by pure functions, so the tests check them with
 * no GPU: the grid's numbers as the GLSL reads them, the groups of each step.
 * ============================================================================= */

#include "render/gpu_neighbours.h"

#include "render/gpu_ledger.h"   /* gpu_release_buffer */

/* engine_neighbours_list.comp's uniform block 'Search' (std140). */
typedef struct SearchUniforms {
    GpuNeighbourUniforms grid;
    Uint32 job[4];     /* particles, numbers kept a particle, groups along x, 0 */
    float  reach[4];   /* radius^2, 0, 0, 0 */
} SearchUniforms;

void gpu_neighbours_uniforms(const NeighbourGrid *g, Uint32 particles, GpuNeighbourUniforms *out)
{
    SDL_zerop(out);
    if (!neighbour_grid_ok(g)) return;
    const Uint32 slots = neighbour_grid_slots(g);
    for (int a = 0; a < 3; a++) {
        out->origin[a] = g->origin[a];
        out->dims[a] = (Sint32)g->dims[a];
    }
    out->origin[3] = neighbour_grid_inverse(g);
    out->dims[3] = g->hash_bits > 0 ? 1 : 0;
    out->info[0] = slots;
    out->info[1] = slots - 1u;
    out->info[2] = particles;
}

void gpu_neighbours_build_uniforms(const NeighbourGrid *g, Uint32 particles, Uint32 step, Uint32 first, Uint32 stride,
                                   GpuNeighboursBuildUniforms *out, Uint32 *groups_x, Uint32 *groups_y)
{
    SDL_zerop(out);
    gpu_neighbours_uniforms(g, particles, &out->grid);
    const Uint32 items = step == GPU_NEIGHBOURS_CLEAR ? neighbour_grid_slots(g) : particles;
    gpu_compute_split_groups(gpu_compute_groups(items, GPU_NEIGHBOURS_THREADS), groups_x, groups_y);
    out->job[0] = step;
    out->job[1] = items;
    out->job[2] = *groups_x;
    out->source[0] = first;
    out->source[1] = stride;
}

bool gpu_neighbours_supports(const GpuNeighbours *nb, const NeighbourGrid *g, Uint32 particles)
{
    if (nb == NULL || nb->build.pipeline == NULL || !neighbour_grid_ok(g)) return false;
    return neighbour_grid_slots(g) <= nb->max_slots && particles >= 1 && particles <= nb->max_particles;
}

bool gpu_neighbours_init(GpuNeighbours *out, SDL_GPUDevice *gpu, Uint32 max_particles, Uint32 max_slots)
{
    SDL_zerop(out);
    if (gpu == NULL || max_particles < 1 || max_particles > NEIGHBOUR_MAX_PARTICLES || max_slots < 1 ||
        max_slots > NEIGHBOUR_MAX_SLOTS) {
        SDL_Log("gpu_neighbours_init: no GPU, or sizes it refuses (%u particles, %u slots)", max_particles, max_slots);
        return false;
    }
    /* The build: set 0 the positions and the starts (read-only); set 1 the
     * counts, the slots and ranks, the order, the sorted positions. */
    const GpuComputeDesc build = { .readonly_buffers = 2, .readwrite_buffers = 4, .uniform_buffers = 1,
                                   .threads_x = GPU_NEIGHBOURS_THREADS, .threads_y = 1, .threads_z = 1 };
    /* The search: set 0 the sorted positions, the starts, the order; set 1 the counts and the list. */
    const GpuComputeDesc list = { .readonly_buffers = 3, .readwrite_buffers = 2, .uniform_buffers = 1,
                                  .threads_x = GPU_NEIGHBOURS_THREADS, .threads_y = 1, .threads_z = 1 };
    const Uint32 n = max_particles, u32 = (Uint32)sizeof(Uint32);
    const bool ok = gpu_compute_load(&out->build, gpu, "engine_neighbours.comp.spv", &build, "neighbours") &&
                    gpu_compute_load(&out->list, gpu, "engine_neighbours_list.comp.spv", &list, "neighbours") &&
                    gpu_scan_init(&out->scan, gpu, max_slots) &&
                    (out->count = gpu_compute_buffer(gpu, max_slots * u32, "neighbours")) != NULL &&
                    (out->start = gpu_compute_buffer(gpu, (max_slots + 1u) * u32, "neighbours")) != NULL &&
                    (out->slot_rank = gpu_compute_buffer(gpu, n * 2u * u32, "neighbours")) != NULL &&
                    (out->order = gpu_compute_buffer(gpu, n * u32, "neighbours")) != NULL &&
                    (out->sorted = gpu_compute_buffer(gpu, n * 4u * (Uint32)sizeof(float), "neighbours")) != NULL;
    if (!ok) {
        SDL_Log("gpu_neighbours_init: could not make the shaders or the buffers (%u particles, %u slots)", n, max_slots);
        gpu_neighbours_release(out, gpu);
        return false;
    }
    out->max_particles = n;
    out->max_slots = max_slots;
    return true;
}

void gpu_neighbours_release(GpuNeighbours *nb, SDL_GPUDevice *gpu)
{
    if (nb == NULL) return;
    gpu_compute_release(&nb->build, gpu);
    gpu_compute_release(&nb->list, gpu);
    gpu_scan_release(&nb->scan, gpu);
    gpu_release_buffer(gpu, nb->count);   /* each safe on NULL */
    gpu_release_buffer(gpu, nb->start);
    gpu_release_buffer(gpu, nb->slot_rank);
    gpu_release_buffer(gpu, nb->order);
    gpu_release_buffer(gpu, nb->sorted);
    SDL_zerop(nb);
}

/* True if 'b' is one of the grid's own buffers: bound read-only and
 * read-write in one dispatch, it would be read while it is written. */
static bool owned_by(const GpuNeighbours *nb, const SDL_GPUBuffer *b)
{
    return b == nb->count || b == nb->start || b == nb->slot_rank || b == nb->order || b == nb->sorted;
}

/* One step of the build (CLEAR, COUNT or SCATTER). */
static bool build_step(const GpuNeighbours *nb, SDL_GPUCommandBuffer *cmd, const NeighbourGrid *g,
                       SDL_GPUBuffer *positions, Uint32 first, Uint32 stride, Uint32 particles, Uint32 step)
{
    GpuNeighboursBuildUniforms u;
    Uint32 gx, gy;
    gpu_neighbours_build_uniforms(g, particles, step, first, stride, &u, &gx, &gy);
    SDL_GPUBuffer *read[2] = { positions, nb->start };
    SDL_GPUBuffer *written[4] = { nb->count, nb->slot_rank, nb->order, nb->sorted };
    const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_buffers = written,
                                    .uniforms = { &u }, .uniform_sizes = { sizeof u } };
    return gpu_compute_dispatch(cmd, &nb->build, &binds, gx, gy, 1);
}

bool gpu_neighbours_build(const GpuNeighbours *nb, SDL_GPUCommandBuffer *cmd, const NeighbourGrid *g,
                          SDL_GPUBuffer *positions, Uint32 first, Uint32 stride, Uint32 particles)
{
    if (cmd == NULL) return false;   /* no GPU this frame */
    if (positions == NULL || stride == 0 || !gpu_neighbours_supports(nb, g, particles) || owned_by(nb, positions)) {
        SDL_Log("gpu_neighbours_build: no grid made, no positions, a stride of 0, a grid or count it refuses, "
                "or positions in one of the grid's own buffers");
        return false;
    }
    return build_step(nb, cmd, g, positions, first, stride, particles, GPU_NEIGHBOURS_CLEAR) &&
           build_step(nb, cmd, g, positions, first, stride, particles, GPU_NEIGHBOURS_COUNT) &&
           gpu_scan_run(&nb->scan, cmd, nb->count, nb->start, neighbour_grid_slots(g)) &&
           build_step(nb, cmd, g, positions, first, stride, particles, GPU_NEIGHBOURS_SCATTER);
}

bool gpu_neighbours_search(const GpuNeighbours *nb, SDL_GPUCommandBuffer *cmd, const NeighbourGrid *g,
                           Uint32 particles, float radius, SDL_GPUBuffer *counts, SDL_GPUBuffer *list, Uint32 keep)
{
    if (cmd == NULL) return false;
    if (counts == NULL || list == NULL || counts == list || !gpu_neighbours_supports(nb, g, particles) ||
        nb->list.pipeline == NULL || owned_by(nb, counts) || owned_by(nb, list) || !(radius > 0.0f) ||
        radius > neighbour_grid_reach(g)) {
        SDL_Log("gpu_neighbours_search: no grid made, no buffers, one buffer as both, a grid's own buffer, "
                "or a grid, count or radius it refuses");
        return false;
    }
    SearchUniforms u;
    SDL_zero(u);
    gpu_neighbours_uniforms(g, particles, &u.grid);
    Uint32 gx, gy;
    gpu_compute_split_groups(gpu_compute_groups(particles, GPU_NEIGHBOURS_THREADS), &gx, &gy);
    u.job[0] = particles;
    u.job[1] = keep;
    u.job[2] = gx;
    u.reach[0] = radius * radius;   /* the CPU's float, so both compare with the same number */
    SDL_GPUBuffer *read[3] = { nb->sorted, nb->start, nb->order };
    SDL_GPUBuffer *written[2] = { counts, list };
    const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_buffers = written,
                                    .uniforms = { &u }, .uniform_sizes = { sizeof u } };
    return gpu_compute_dispatch(cmd, &nb->list, &binds, gx, gy, 1);
}
