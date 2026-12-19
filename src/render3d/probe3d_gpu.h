/* =============================================================================
 * render3d/probe3d_gpu.h: the probe bake on the GPU (see render3d/probe3d.h)
 *
 * WHY. The CPU bake (probe3_bake) is the reference: the headless tests hold
 * it to closed forms, and it gives the same bytes everywhere. It is also
 * slow for a large level (millions of rays, each tried against every
 * brush). The GPU runs the same sums (assets/shaders/engine_probe3d.glsl,
 * compiled by the CPU bake as C) on thousands of threads: three compute
 * shaders, one thread a ray or a probe:
 *   engine_probe3d_trace.comp    every probe's rays traced once (the hits);
 *   engine_probe3d_direct.comp   a layer's lamps and sun on each hit;
 *   engine_probe3d_pass.comp     a pass of a layer: each probe from its rays.
 * And for the readers, engine_probe3d_mix.comp: the layers times their
 * weights into the one block the lit pass reads (Probe3GpuBlock), each
 * frame a weight changes, so a flickering lamp costs no CPU work and no
 * upload (render3d/depth3d_probes.h does it for a Depth3). The CPU still lays out the grids and finds each probe's free
 * distances and validity (six rays a probe: nothing to send to the GPU).
 *
 * WHEN. When a level changes while a game runs (a wall knocked down, a door
 * the light should no longer pass), and for a level too large to bake on
 * the CPU while a player waits. probe3_bake_gpu WAITS for the GPU (its own
 * command buffers, submitted and waited for, then read back): a pause of a
 * few milliseconds for a room, never something to do every frame.
 *
 * NOT BIT FOR BIT. A GPU's division and sqrt may be a few units in the last
 * place off IEEE's rounding (Vulkan allows it), so a ray grazing the edge of
 * a brush can meet the other face, and a probe's numbers differ a little.
 * probe3_compare measures it; the lab holds a bake to PROBE3_GPU_TOLERANCE.
 *
 * OWNERSHIP. A Probe3Gpu (the three pipelines) is the caller's, made once
 * with probe3_gpu_load on a device and released with probe3_gpu_release
 * before the device goes (the caller's GPU shutdown). The buffers of a bake
 * are made and released inside probe3_bake_gpu; the block it fills is the
 * caller's (probe3_free).
 *
 * Example (from labs/game/lab_probes.c):
 *     if (!probe3_gpu_load(&g_bake.gpu, gpu)) return;
 *     (void)lab_gpu_on_release(release_gpu_bake);   // which calls probe3_gpu_release(&g_bake.gpu, gpu)
 *     g_bake.gpu_ok = probe3_bake_gpu(&g_bake.gpu, gpu, &level, &set, &baked, NULL);
 *     if (g_bake.gpu_ok) g_bake.diff = probe3_compare(&g_bake.bounced, &baked, PROBE3_GPU_TOLERANCE);
 *     probe3_free(&baked);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/gpu_compute.h"
#include "render3d/probe3d.h"

/* The share of a probe's light a GPU bake's numbers may differ from the
 * CPU's for the probe to count as the same (probe3_compare), and the share
 * of probes that must (measured: 99.95 % on the halls' level, the rest a
 * ray or two meeting another face). */
#define PROBE3_GPU_TOLERANCE 0.02f
#define PROBE3_GPU_SAME_SHARE 0.999f

/* The bake's three pipelines and the mix's. Zeroed: not made. */
typedef struct Probe3Gpu {
    GpuCompute trace, direct, pass, mix;   /* OWNED */
    bool       made;
} Probe3Gpu;

/* The vec4 row of a readers' block where the free rows start: after room
 * for every grid's two rows (PROBE3_MAX_GRIDS of them), whatever the bake's
 * count, so a shader finds them at a fixed place. */
#define PROBE3_GPU_FREE_ROW 8u

/* A bake on the GPU for its readers: its layers uploaded once, and ONE
 * buffer a shader reads it all from, so a reader binds one storage buffer,
 * not three. 'read' holds, in vec4 rows: the grids' rows (two a grid) from
 * row 0; the free rows (two a probe) from PROBE3_GPU_FREE_ROW; then the
 * MIXED light (three rows a probe: R, G, B) from 'light_row', which
 * probe3_gpu_mix writes whenever a weight changes. Zeroed: not made. The
 * buffers are OWNED (probe3_gpu_block_release). */
typedef struct Probe3GpuBlock {
    SDL_GPUBuffer *layers;      /* layer_count x probe_count x 3 vec4, layer by layer */
    SDL_GPUBuffer *read;        /* grids, free rows, mixed light: what the lit pass binds */
    int            probe_count, layer_count, grid_count;
    float          bias_share;
    Uint32         light_row;   /* the mixed light's first row in 'read': PROBE3_GPU_FREE_ROW + 2 x probe_count */
    Uint64         bytes;       /* both buffers' bytes, for stats */
} Probe3GpuBlock;

/* Makes the three pipelines on 'gpu'. False (logged; '*g' zeroed) if one
 * could not be made. */
bool probe3_gpu_load(Probe3Gpu *g, SDL_GPUDevice *gpu);

/* Makes the mix's pipeline alone (all a reader that never bakes needs):
 * '*g' zeroed first, 'made' left false (probe3_bake_gpu refuses it). False
 * (logged) if it could not be made. Released by probe3_gpu_release. */
bool probe3_gpu_load_mix(Probe3Gpu *g, SDL_GPUDevice *gpu);

/* Releases them and zeroes '*g'. Safe on a zeroed one. */
void probe3_gpu_release(Probe3Gpu *g, SDL_GPUDevice *gpu);

/* Bakes as probe3_bake does, the rays and the passes on the GPU, waiting
 * for it; '*out' (zeroed first) gets the same layout and hash. '*stats'
 * (may be NULL): the counts (no pass_change: the GPU does not measure it).
 * False (and '*out' zeroed) when the CPU's layout refuses the settings, a
 * buffer could not be made or the GPU failed (logged). */
bool probe3_bake_gpu(Probe3Gpu *g, SDL_GPUDevice *gpu, const Probe3Level *level, const Probe3Settings *s, Probe3Block *out,
                     Probe3Stats *stats);

/* Uploads block 'b' into '*out' (zeroed first): its layers, and its grids
 * and free rows into 'read', whose light rows stay undefined until the
 * first probe3_gpu_mix. False (logged; '*out' zeroed) if a buffer could not
 * be made. */
bool probe3_gpu_upload(Probe3GpuBlock *out, SDL_GPUDevice *gpu, const Probe3Block *b);

/* Releases the block's buffers and zeroes it. Safe on a zeroed one. */
void probe3_gpu_block_release(Probe3GpuBlock *b, SDL_GPUDevice *gpu);

/* Records on 'cmd' (a frame's, before the pass that reads it, or one of
 * the caller's) the mix of 'b''s layers times 'weights' (rgb, layer_count
 * of them) into b->read from row b->light_row: probe3_mix on the GPU.
 * False if 'cmd' is NULL or the mix's pipeline is not made. */
bool probe3_gpu_mix(const Probe3Gpu *g, SDL_GPUCommandBuffer *cmd, const Probe3GpuBlock *b, const Color *weights);
