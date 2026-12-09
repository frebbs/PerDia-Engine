/* =============================================================================
 * render/gpu_neighbours.h: a NEIGHBOUR GRID built on the GPU every frame, for
 * particle methods with hundreds of thousands to millions of particles
 * (smoothed particle hydrodynamics, soft spheres, flocks, local queries)
 *
 * WHAT IT IS FOR. "Which particles are within h of this one?" asked of every
 * pair costs n * n tests (a million particles: 10^12); asked through a grid
 * of cells of side h it costs about n * 27 * (particles a cell). The grid is
 * core/neighbours.h's (read it first: the two kinds, uniform in a box or
 * hashed without bounds, which cell a point is in, why nothing is missed);
 * here it is BUILT IN COMPUTE SHADERS from particles already in a GPU buffer,
 * and SEARCHED from any compute shader through the GLSL include
 * assets/shaders/engine_neighbours.glsl. The CPU touches nothing per particle.
 *
 * THE BUILD (gpu_neighbours_build), a counting sort in six dispatches or so
 * (assets/shaders/engine_neighbours.comp and render/gpu_scan.h):
 *   CLEAR    the count of every slot to 0;
 *   COUNT    each particle's slot, and its rank in the slot from an atomic
 *            add on the slot's count;
 *   SCAN     start = the exclusive prefix sum of the counts (2 to 3 levels);
 *   SCATTER  each particle to start[slot] + rank: its number into 'order',
 *            its position's vec4 into 'sorted'.
 * What the build leaves in the GpuNeighbours, for the caller's shaders to read:
 *   count[slots]        particles in each slot (in a uniform grid a slot is a cell)
 *   start[slots + 1]    where each slot's particles begin in the sorted order;
 *                       start[slots] = the particles
 *   order[particles]    particle numbers, slot by slot
 *   sorted[particles]   their positions (vec4, the w as the source had it: a
 *                       radius, a mass), in the same order: a search reads its
 *                       neighbours side by side, not scattered over memory
 * Inside a slot the order is whatever the GPU's atomics gave: the same
 * particles as the CPU's sort, perhaps in another order, and perhaps another
 * order the next frame. A sum over neighbours in floats can then differ in its
 * last bits from frame to frame; a result that must repeat exactly sorts or
 * uses integers.
 *
 * A SEARCH, in the caller's compute shader (see engine_neighbours.glsl for
 * the declarations): bind 'sorted' and 'start' (and 'order' to know a
 * neighbour's number), put the GpuNeighbourUniforms of the same grid in the
 * uniform block, and loop:
 *     NB_FOR_EACH_NEIGHBOUR(grid, p, k, q) ... NB_END_FOR_EACH
 * Run one thread a particle IN THE SORTED ORDER (thread k takes sorted[k],
 * particle order[k]): neighbouring threads then read the same cells, which is
 * what makes the search fast (engine_neighbours_list.comp does so).
 *
 * POSITIONS come from the caller's buffer as vec4s: particle i's is vec4
 * number (first + i) * stride, x, y, z first (stride 1: a buffer of vec4;
 * stride 2: render3d/depth3d_points.h's Depth3Point, so a point set a
 * simulation writes is sorted as it is).
 *
 * THE GPU IT NEEDS. Groups of 256 threads (Vulkan guarantees 128:
 * maxComputeWorkGroupInvocations; desktop GPUs and Metal allow 1024), atomic
 * adds on a storage buffer (every Vulkan device), the scan's 5 KB of shared
 * memory, and no more than six storage buffers a dispatch (four written).
 * Storage buffer bindings: Vulkan guarantees 128 MiB (maxStorageBufferRange),
 * which 'sorted' passes at 8 million particles (16 bytes each), 'slot_rank'
 * at 16 million, and a source of Depth3Points at 4 million (32 bytes each):
 * beyond those the device must allow more (RADV on AMD allows 4 GiB; most
 * desktop drivers do). Memory: 32 bytes a particle (rank, slot, order,
 * sorted) and 8 a slot (count, start), beside the caller's positions.
 *
 * COST (measured on a Radeon RX 7900 XT under Vulkan; gpu_neighbours_time,
 * the NEIGHBOURS lab's ALT; particles at random in a box, 8 a cell on
 * average; a SEARCH counts the neighbours within the grid's reach of every
 * particle, about 33 of 216 met; milliseconds, build / search):
 *                   uniform grid      hashed, twice the cells' slots
 *     262,144       0.08 / 0.29       0.08 / 0.83
 *     1,048,576     0.22 / 0.82       0.24 / 1.73
 *     4,194,304     2.3  / 2.3        2.4  / 6.4
 * The build's jump from 1 to 4 million is memory: the scatter writes to
 * places all over 'sorted' and 'order' (80 MB at 4 million, more than the
 * GPU's 80 MB cache), in the random order of the particles' numbers. A
 * simulation whose particles stay near their numbers' neighbours (kept in
 * the last frame's sorted order) writes more nearly in order. The hashed
 * search is slower: a slot visited holds other cells' particles too, and the
 * search reads their places only to skip them.
 *
 * WHEN IN THE FRAME. Like any compute work (render/gpu_compute.h): on a
 * command buffer, after the shader that moved the particles and before the
 * one that searches; each dispatch is a pass of its own, so each sees the one
 * before. With no GPU the calls return false and record nothing.
 *
 * OWNERSHIP. A GpuNeighbours owns its pipelines, its scan and its buffers,
 * sized by gpu_neighbours_init for at most 'max_particles' particles and
 * 'max_slots' slots, given back by gpu_neighbours_release before the device
 * goes. The positions buffer is the CALLER's; a build borrows it. The output
 * buffers are lent to the caller's shaders, never released by them.
 *
 * Example (from labs/game/lab_neighbours.c: a quarter of a million soft
 * spheres in a box, their grid built before every step):
 *     made = gpu_neighbours_init(&g.nb, gpu, PARTICLES, neighbour_grid_slots(&GRID)) && ...
 *     ...   // each step, after the step before wrote the points:
 *     (void)gpu_neighbours_build(&g.nb, cmd, &GRID, g.points, 0, 2, PARTICLES);   // Depth3Points: stride 2
 *     GpuNeighbourUniforms grid;
 *     gpu_neighbours_uniforms(&GRID, PARTICLES, &grid);   // into the step shader's uniform block
 *     SDL_GPUBuffer *read[4] = { g.nb.sorted, g.nb.start, g.nb.order, g.velocity[g.now] };
 *     ...   // at the GPU's shutdown
 *     gpu_neighbours_release(&g.nb, g.gpu);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/neighbours.h"      /* NeighbourGrid */
#include "render/gpu_compute.h"   /* GpuCompute */
#include "render/gpu_scan.h"      /* GpuScan */

/* The shaders' numbers (engine_neighbours.comp and _list.comp hold the same;
 * tests/test_neighbours.c reads them there). */
enum {
    GPU_NEIGHBOURS_THREADS = 256,
    GPU_NEIGHBOURS_CLEAR   = 0,   /* the build's steps (its uniform job.x) */
    GPU_NEIGHBOURS_COUNT   = 1,
    GPU_NEIGHBOURS_SCATTER = 2,
};

/* The grid as the GLSL's struct NeighbourGrid holds it (std140: three
 * 16-byte rows). gpu_neighbours_uniforms fills it. */
typedef struct GpuNeighbourUniforms {
    float  origin[4];   /* xyz: the corner; w: neighbour_grid_inverse */
    Sint32 dims[4];     /* xyz: cells along x, y, z (uniform); w: 1 hashed, 0 uniform */
    Uint32 info[4];     /* x: slots; y: slots - 1; z: particles; w: 0 */
} GpuNeighbourUniforms;

/* engine_neighbours.comp's uniform block 'Build'. */
typedef struct GpuNeighboursBuildUniforms {
    GpuNeighbourUniforms grid;
    Uint32 job[4];      /* step, items, groups along x, 0 */
    Uint32 source[4];   /* first particle, vec4s a particle, 0, 0 */
} GpuNeighboursBuildUniforms;

/* The build's GPU objects and outputs. Zero it, then gpu_neighbours_init. */
typedef struct GpuNeighbours {
    GpuCompute     build;       /* engine_neighbours.comp: clear, count, scatter; OWNED */
    GpuCompute     list;        /* engine_neighbours_list.comp: the check's and the timing's search; OWNED */
    GpuScan        scan;        /* the counts into the starts; OWNED */
    SDL_GPUBuffer *count;       /* OWNED: max_slots Uint32 */
    SDL_GPUBuffer *start;       /* OWNED: max_slots + 1 Uint32 */
    SDL_GPUBuffer *slot_rank;   /* OWNED: max_particles pairs of Uint32 (slot, rank): the build's own */
    SDL_GPUBuffer *order;       /* OWNED: max_particles Uint32 */
    SDL_GPUBuffer *sorted;      /* OWNED: max_particles vec4 */
    Uint32         max_particles, max_slots;
} GpuNeighbours;

/* The uniforms of grid 'g' for 'particles' particles (what a searching
 * shader's NeighbourGrid holds). Zeroed if the grid is not neighbour_grid_ok. Pure. */
void gpu_neighbours_uniforms(const NeighbourGrid *g, Uint32 particles, GpuNeighbourUniforms *out);

/* The uniforms of one build step over 'items' items (slots for CLEAR,
 * particles for COUNT and SCATTER), and its groups: what
 * gpu_neighbours_build pushes. Pure. */
void gpu_neighbours_build_uniforms(const NeighbourGrid *g, Uint32 particles, Uint32 step, Uint32 first, Uint32 stride,
                                   GpuNeighboursBuildUniforms *out, Uint32 *groups_x, Uint32 *groups_y);

/* True if 'nb' (made) can build grid 'g' over 'particles' particles: the grid
 * is neighbour_grid_ok with at most max_slots slots, and 1 to max_particles
 * particles. Pure. */
bool gpu_neighbours_supports(const GpuNeighbours *nb, const NeighbourGrid *g, Uint32 particles);

/* Zeroes '*out', loads the two shaders, makes the scan and the buffers for at
 * most 'max_particles' (1 to NEIGHBOUR_MAX_PARTICLES) and 'max_slots' (1 to
 * NEIGHBOUR_MAX_SLOTS). The buffers start undefined: a build fills them.
 * False (logged; nothing kept) if 'gpu' is NULL, a size is refused or the
 * GPU refused (a buffer too big for it). */
bool gpu_neighbours_init(GpuNeighbours *out, SDL_GPUDevice *gpu, Uint32 max_particles, Uint32 max_slots);

/* Releases what gpu_neighbours_init made and zeroes '*nb'. Safe on a zeroed one. */
void gpu_neighbours_release(GpuNeighbours *nb, SDL_GPUDevice *gpu);

/* Records the build of grid 'g' over 'particles' particles of 'positions'
 * (BORROWED; particle i at vec4 number (first + i) * stride, stride 1 or
 * more) on 'cmd'. False and nothing recorded if 'cmd' is NULL (quietly), or
 * (logged) if 'positions' is NULL, stride is 0 or gpu_neighbours_supports
 * refuses: all checked before the first dispatch. False after recording
 * some only if SDL refused a dispatch (logged): cancel 'cmd' then. Refused
 * too (logged): 'positions' one of the grid's own buffers (the scatter would
 * read it while writing it). */
bool gpu_neighbours_build(const GpuNeighbours *nb, SDL_GPUCommandBuffer *cmd, const NeighbourGrid *g,
                          SDL_GPUBuffer *positions, Uint32 first, Uint32 stride, Uint32 particles);

/* Records a search through the last build of the same grid: every
 * particle's count of neighbours within 'radius' (<= neighbour_grid_reach; itself
 * among them) into 'counts' (BORROWED: at least 'particles' Uint32, by
 * particle number), and the first 'keep' of their numbers into 'list'
 * (BORROWED: particles * keep Uint32; any buffer when keep is 0). The
 * search the check compares and the timing times; a host's own shader
 * does its own (engine_neighbours.glsl). False as gpu_neighbours_build,
 * and (logged) for 'counts' and 'list' the same buffer or one of the grid's own. */
bool gpu_neighbours_search(const GpuNeighbours *nb, SDL_GPUCommandBuffer *cmd, const NeighbourGrid *g,
                           Uint32 particles, float radius, SDL_GPUBuffer *counts, SDL_GPUBuffer *list, Uint32 keep);

/* ---- Checking and timing it on this GPU (render/gpu_neighbours_check.c) -----
 * Both WAIT for the GPU (render/gpu_compute.h, "WAITING FOR THE GPU"): for a
 * host's self-check at start-up, a lab, a measurement; never every frame. */

/* The numbers a neighbour list is kept to in the check (a particle with more
 * is compared by its count only), and the most particles a check takes (its
 * positions, 16 bytes each, within the 128 MiB binding Vulkan guarantees).
 * The lists are kept shorter for a big set: particles * keep * 4 bytes stays
 * within GPU_NEIGHBOURS_CHECK_LIST_BYTES (keep 0 above 209,715 particles: the
 * counts are still compared). */
enum {
    GPU_NEIGHBOURS_CHECK_KEEP = 160,
    GPU_NEIGHBOURS_CHECK_MOST = 1 << 23,
    GPU_NEIGHBOURS_CHECK_LIST_BYTES = 128 * 1024 * 1024,
};

/* A seeded set of particles for a check or a timing: 'particles' in the box
 * lo .. hi (and, for a check, a few just outside it), searched within 'radius'. */
typedef struct GpuNeighboursTrial {
    NeighbourGrid grid;
    Uint32        particles;
    float         radius;            /* the search's (<= neighbour_grid_reach) */
    float         lo[3], hi[3];      /* where the particles are */
    Uint64        seed;
} GpuNeighboursTrial;

/* What gpu_neighbours_check found against core/neighbours.h. */
typedef struct GpuNeighboursCheck {
    Uint32 slots;          /* the grid's */
    Uint32 bad_counts;     /* slots whose count differs */
    Uint32 bad_starts;     /* slots whose start differs */
    Uint32 bad_slots;      /* slots holding other particles than the CPU's (compared as sets) */
    Uint32 bad_sorted;     /* sorted[k] not bit for bit the position of particle order[k] */
    Uint32 bad_lists;      /* particles whose neighbour count or list differs */
    Uint64 pairs;          /* neighbour pairs found by the CPU (itself included) */
    Uint32 most;           /* the most neighbours one particle had */
    Uint32 keep;           /* the list kept a particle: lists of up to this many were compared number by number */
    bool   passed;         /* every bad_ 0 */
} GpuNeighboursCheck;

/* Builds and searches the trial's set on the GPU (a GpuNeighbours made and
 * released for the call) and compares every output with
 * neighbour_sort_cpu and neighbour_find_cpu. Positions: 3 in 4 spread evenly
 * over the box, 1 in 4 in tight clumps (full cells; in a hashed grid,
 * collisions), 1 in 50 up to a tenth of the box outside it (a uniform grid
 * clamps them). False ('*out' zeroed) if the grid, the radius or the count
 * (above GPU_NEIGHBOURS_CHECK_MOST) is refused, or (logged) memory or the GPU failed: no verdict. True: '*out'
 * has it. */
bool gpu_neighbours_check(SDL_GPUDevice *gpu, const GpuNeighboursTrial *trial, GpuNeighboursCheck *out);

/* What gpu_neighbours_time measured, milliseconds. */
typedef struct GpuNeighboursTiming {
    double build_ms;    /* one build (from the particles to 'sorted') */
    double search_ms;   /* one search of every particle within the trial's radius, counts only */
} GpuNeighboursTiming;

/* Times the build and the search of the trial's set (spread evenly over the
 * box): the mean of 'repeats' in one command buffer each, after one of each
 * to warm up, from the submit to the fence. False ('*out' at -1) if
 * refused or the buffers could not be made (too big for this GPU). */
bool gpu_neighbours_time(SDL_GPUDevice *gpu, const GpuNeighboursTrial *trial, int repeats, GpuNeighboursTiming *out);
