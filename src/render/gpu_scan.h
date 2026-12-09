/* =============================================================================
 * render/gpu_scan.h: the exclusive prefix sum (a "scan") of a GPU buffer of
 * whole numbers, in compute shaders, for arrays of any length up to 2^26
 *
 * WHAT IT DOES. out[i] = in[0] + ... + in[i - 1] for i = 0 .. n, so out[0] = 0
 * and out[n] is the total (core/prefix_sum.h says why that is useful: where
 * each cell's particles start, where each kept item goes in a packed list).
 * The sums are unsigned 32-bit and wrap, as the CPU reference's do; the GPU
 * and the CPU agree number for number (gpu_scan_check).
 *
 * THE METHOD: REDUCE, THEN SCAN, on BLOCKS of 1024 numbers, one group of 256
 * threads a block (assets/shaders/engine_scan.comp):
 *   level 0 is the array: n + 1 numbers (the last read as 0, so its sum is
 *   the total). While a level has more than one block:
 *     REDUCE  each block's sum into the level above (one number a block);
 *   the top level (one block) is SCANNED in one group; then, going down:
 *     SCAN    each block of a level, starting from its sum's scanned value in
 *             the level above.
 * Inside a block: the group reads its 1024 numbers side by side into shared
 * memory, each thread adds up four, the 256 sums are scanned across the group
 * (Hillis and Steele: 8 rounds of "add the one 1, 2, 4 ... places back"),
 * and each thread writes its four running sums. The levels above the array
 * live in a SCRATCH buffer the GpuScan owns: n / 1024 + n / 1024^2 + ...
 * numbers. Reading the array twice and writing it once is the least memory
 * traffic a scan of more than one block can have without the look-back
 * tricks (Merrill and Garland's single pass) that need a GPU to promise its
 * groups make progress together, which Vulkan does not.
 *   n + 1 <= 1024: 1 dispatch; <= 2^20: 3; up to GPU_SCAN_MAX_COUNT + 1
 *   (2^26 + 1): 5 (gpu_scan_plan).
 *
 * THE GPU IT NEEDS. Groups of 256 threads (Vulkan guarantees 128 a group:
 * maxComputeWorkGroupInvocations; desktop GPUs and Metal allow 1024) and 5 KB
 * of shared memory a group (16 KB guaranteed). A storage buffer binding
 * Vulkan guarantees holds 128 MiB (maxStorageBufferRange): 2^25 numbers, so
 * an 'out' of 2^25 + 1 or more needs a device that allows more (RADV on AMD
 * allows 4 GiB). Dispatches of more than 32768 groups go in rows
 * (gpu_compute_split_groups): any length up to GPU_SCAN_MAX_COUNT.
 *
 * COST: a small part of a neighbour grid's build, which scans its cells
 * every time (gpu_neighbours.h, "COST"); gpu_scan_time measures it alone.
 *
 * WHEN IN THE FRAME. Like any compute work (render/gpu_compute.h): on a
 * command buffer, before anything that reads 'out' draws. Each dispatch is a
 * compute pass of its own, so each sees the one before. With no GPU the run
 * returns false and records nothing.
 *
 * OWNERSHIP. A GpuScan owns its pipeline and its scratch buffer (made by
 * gpu_scan_init for arrays of up to 'capacity' numbers, released by
 * gpu_scan_release before the device goes). 'in' and 'out' are the caller's,
 * borrowed by a run; they must be two different buffers.
 *
 * Example (from src/render/gpu_neighbours.c: the counts of the cells into
 * where each cell starts):
 *     ok = gpu_scan_init(&out->scan, gpu, max_slots);                       // at load time
 *     ...
 *     if (!gpu_scan_run(&nb->scan, cmd, nb->count, nb->start, slots)) return false;   // each build
 *     ...
 *     gpu_scan_release(&nb->scan, gpu);                                     // before the device goes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/gpu_compute.h"   /* GpuCompute */

/* The shader's numbers (engine_scan.comp holds the same; tests/test_neighbours.c
 * reads them there and compares). */
enum {
    GPU_SCAN_THREADS    = 256,                 /* threads in a group */
    GPU_SCAN_PER_THREAD = 4,                   /* numbers each thread adds up */
    GPU_SCAN_BLOCK      = 1024,                /* numbers a group takes: THREADS * PER_THREAD */
    GPU_SCAN_MAX_COUNT  = 1 << 26,             /* the longest 'in' a scan takes (n) */
    GPU_SCAN_MAX_LEVELS = 4,                   /* the array and its sums: 1024^3 > GPU_SCAN_MAX_COUNT + 1 */
    GPU_SCAN_MAX_PASSES = 2 * GPU_SCAN_MAX_LEVELS - 1,
};

/* The modes of engine_scan.comp, and its flags (GpuScanUniforms.where[2]). */
enum {
    GPU_SCAN_REDUCE = 0,        /* each block's sum into the level above */
    GPU_SCAN_SCAN   = 1,        /* each block scanned, from its scanned sum above */
    GPU_SCAN_FLAG_ARRAY = 1,    /* this level is the caller's array: read 'in', write 'out' (not the scratch) */
    GPU_SCAN_FLAG_ABOVE = 2,    /* SCAN: start each block from the level above (else from 0: the top) */
};

/* The levels of a scan of n numbers: level 0 the array (n + 1 numbers),
 * level k + 1 one number for each block of level k, up to a level of one
 * block. gpu_scan_plan works it out; the tests check it. */
typedef struct GpuScanPlan {
    Uint32 levels;                         /* 1 to GPU_SCAN_MAX_LEVELS */
    Uint32 size[GPU_SCAN_MAX_LEVELS];      /* numbers at each level */
    Uint32 offset[GPU_SCAN_MAX_LEVELS];    /* where level k (k >= 1) starts in the scratch (level 0: 0, unused) */
    Uint32 scratch;                        /* the scratch's numbers: the levels above the array (at least 1) */
} GpuScanPlan;

/* What engine_scan.comp's uniform block 'Pass' holds (std140: two uvec4). */
typedef struct GpuScanUniforms {
    Uint32 job[4];     /* mode, numbers at this level, groups along x, numbers 'in' holds (n) */
    Uint32 where[4];   /* this level's start in the scratch, the level above's start, flags, 0 */
} GpuScanUniforms;

/* One dispatch of a scan: its uniforms and its groups (x * y, in rows). */
typedef struct GpuScanPass {
    GpuScanUniforms uniforms;
    Uint32          groups_x, groups_y;
} GpuScanPass;

/* The scan's GPU objects. Zero it, then gpu_scan_init. */
typedef struct GpuScan {
    GpuCompute     shader;     /* engine_scan.comp; OWNED */
    SDL_GPUBuffer *scratch;    /* OWNED: the levels above the array, for 'capacity' */
    Uint32         capacity;   /* the longest 'in' it was made for */
} GpuScan;

/* The levels of a scan of n numbers into '*out': false ('*out' zeroed) if
 * n is above GPU_SCAN_MAX_COUNT. Pure. */
bool gpu_scan_plan(Uint32 n, GpuScanPlan *out);

/* The dispatches of a scan of n numbers, in order, into 'out' (room for
 * GPU_SCAN_MAX_PASSES); returns how many (0 if gpu_scan_plan refuses n).
 * Pure: what gpu_scan_run records, and what the tests' copy of the shader runs. */
Uint32 gpu_scan_passes(Uint32 n, GpuScanPass out[GPU_SCAN_MAX_PASSES]);

/* Zeroes '*out', loads the shader and makes the scratch for scans of up to
 * 'capacity' numbers (1 to GPU_SCAN_MAX_COUNT). False (logged; nothing kept)
 * if 'gpu' is NULL, the capacity is refused or the GPU refused. */
bool gpu_scan_init(GpuScan *out, SDL_GPUDevice *gpu, Uint32 capacity);

/* Releases what gpu_scan_init made and zeroes '*s'. Safe on a zeroed one. */
void gpu_scan_release(GpuScan *s, SDL_GPUDevice *gpu);

/* Records the scan of the n numbers of 'in' (BORROWED: at least n Uint32s)
 * into 'out' (BORROWED: at least n + 1), on 'cmd': out[i] = in[0] + ... +
 * in[i - 1], out[n] the total. False and nothing recorded if 'cmd' is NULL
 * (quietly), or (logged) if 's' is not made, 'in' or 'out' is NULL, they are
 * the same buffer, or n is above the capacity. False after recording some
 * dispatches only if SDL refused one (logged): cancel 'cmd' then. */
bool gpu_scan_run(const GpuScan *s, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *in, SDL_GPUBuffer *out, Uint32 n);

/* ---- Checking and timing it on this GPU (render/gpu_neighbours_check.c) -----
 * Both WAIT for the GPU (render/gpu_compute.h, "WAITING FOR THE GPU"). */

/* What gpu_scan_check found. */
typedef struct GpuScanCheck {
    Uint32 count;     /* n */
    Uint32 wrong;     /* outputs that differ from the CPU's (of n + 1) */
    bool   passed;    /* none */
} GpuScanCheck;

/* Scans n "random" numbers (from 'seed': mostly small, a few near 2^32 so the
 * sums wrap) on the GPU and compares every output with core/prefix_sum.h's.
 * False ('*out' zeroed) if n is above the capacity, or (logged) a buffer, the
 * memory or the GPU failed: no verdict. True: '*out' has it. */
bool gpu_scan_check(const GpuScan *s, SDL_GPUDevice *gpu, Uint32 n, Uint64 seed, GpuScanCheck *out);

/* The milliseconds one scan of n numbers takes on this GPU: the mean of
 * 'repeats' in one command buffer after one to warm up (from the submit to
 * the fence). -1 if n is above the capacity or the buffers could not be made. */
double gpu_scan_time(const GpuScan *s, SDL_GPUDevice *gpu, Uint32 n, int repeats);
