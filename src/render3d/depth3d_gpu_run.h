/* =============================================================================
 * render3d/depth3d_gpu_run.h: one RUN of a mesh's copies whose instances a
 * compute shader wrote, as the lit pass keeps it for a frame
 *
 * The record behind depth3_mesh_draw_gpu (render3d/depth3d_mesh.h, "WRITTEN
 * ON THE GPU"): which mesh, which buffer and range of it, the sphere round
 * every copy (the run is culled as a whole) and whether it casts shadows.
 * The pass holds this frame's runs in a fixed array (Depth3.gpu_runs, at
 * most DEPTH3_MAX_GPU_RUNS, emptied by depth3_begin); a collecting pass
 * keeps them too, so a test reads what a frame drew. A header of its own
 * only so that Depth3 (render3d/depth3d.h) can hold the array.
 *
 * Ownership: a run BORROWS its mesh until depth3_end and its buffer until
 * the frame is drawn; it owns nothing.
 *
 * Example (from labs/game/lab_gpu_written.c):
 *     (void)depth3_mesh_draw_gpu(d, crate, crates, 0, COUNTS[s->level], vec3(0, 0, 0), SEA_SIZE * 0.75f);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/math3d.h"   /* Vec3 */

/* Runs a frame; more are refused (counted in Depth3.instances_dropped). */
enum { DEPTH3_MAX_GPU_RUNS = 16 };

/* One run: drawn in ONE instanced draw in every pass its sphere can show in. */
typedef struct Depth3GpuRun {
    const struct Depth3Mesh *mesh;   /* BORROWED until depth3_end */
    SDL_GPUBuffer *instances;        /* BORROWED until the frame is drawn: Depth3GpuInstance after Depth3GpuInstance */
    Uint32 first, count;             /* which copies: 'count' from number 'first' */
    Vec3   centre;                   /* a sphere round every copy, in the world ... */
    float  radius;                   /* ... (the culling's) */
    bool   casts;                    /* added before depth3_end_casters: drawn into the shadow maps too */
    Uint32 passes;                   /* the passes it is drawn in (bit 0 main, 1 + c shadow map c): set by the culling */
} Depth3GpuRun;
