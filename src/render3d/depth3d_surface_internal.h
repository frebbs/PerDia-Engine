/* =============================================================================
 * render3d/depth3d_surface_internal.h: the surfaces' pictures made ready on
 * worker threads
 *
 * PRIVATE to the lit pass: depth3d_surface.c (which hands a load to the GPU
 * when it is ready) and its test include it; a game uses
 * render3d/depth3d_surface.h only (depth3_load_surfaces_begin).
 *
 * WHY. Making a surface ready is slow, and none of it needs the GPU: up to
 * four PNG files decoded, packed into two layers (depth3_surface_pack) and
 * given their mipmaps. Sixteen surfaces at 1024 texels took about 3 s in a
 * Debug build and 0.8 s in a Release one, on the first frame, which stayed
 * black that long. A Depth3SurfaceLoad does the work for each surface as a
 * JOB on a queue of worker threads (core/jobs.h), one job a surface, each
 * writing only its own layers of two shared buffers: no job touches
 * another's bytes, so no lock is needed. The pass asks each frame whether
 * every job is done (depth3_surface_load_ready, which never blocks), and
 * only then sends the layers to the GPU on the frame's own thread.
 *
 * WHAT A JOB OWNS. The source's paths are COPIED when the load starts, and
 * so are the pictures of a surface from MEMORY (Depth3SurfaceSource.pixels):
 * the caller's sources are borrowed for that call only, so a job reads only
 * its own Depth3SurfaceJob. Copying two pictures is quick beside packing
 * them and making their mipmaps. texture_decode is safe on any thread
 * (render/texture.h).
 *
 * THE SAME BYTES on any number of workers: a job's result depends on its
 * own job alone, never on the order the jobs end (core/jobs.h,
 * "DETERMINISM"); with 0 workers every job runs inside the starting call.
 * The test compares the two.
 *
 * OWNERSHIP AND LIFETIME: the caller owns the Depth3SurfaceLoad and must not
 * move it while it is started (the queue's threads hold its address: the
 * pass allocates it). It OWNS the two buffers, the path copies and the
 * queue's threads; depth3_surface_load_free finishes the jobs that are
 * running, drops those still waiting, and frees all of it.
 *
 * Example (from depth3d_surface.c, the pass's frame):
 *     if (set->pending != NULL && depth3_surface_load_ready(set->pending)) {
 *         install(d, set->pending);                    // the layers to the GPU
 *         depth3_surface_load_free(set->pending);      // the buffers and the threads
 *     }
 * ============================================================================= */
#pragma once

#include "core/jobs.h"
#include "render3d/depth3d_surface.h"

/* One surface's work: what the job reads, and the one thing it writes back. */
typedef struct Depth3SurfaceJob {
    char  *colour, *relief, *shine, *glow;   /* OWNED copies of the source's paths (NULL: not given) */
    bool   memory;                           /* from memory: 'pixels' (a copy) instead of the files */
    Depth3MaterialPixels pixels;             /* the copy's two pictures (pointers into pixel_copy) */
    Uint8 *pixel_copy;                       /* OWNED: the copy's bytes (NULL: none) */
    bool   relief_green_up, shine_is_roughness;
    int    number;                           /* the surface's number, 1.., for the log */
    Uint32 size;                             /* texels a side of level 0 */
    Uint8 *colour_out, *surface_out;         /* BORROWED: this surface's layers in the load's two buffers */
    bool   ok;                               /* written by the job: it had a colour picture */
} Depth3SurfaceJob;

/* A load of 'count' surfaces, started and not yet freed. Zeroed: none. */
typedef struct Depth3SurfaceLoad {
    Jobs              jobs;                          /* the worker threads (OWNED, made by the start) */
    int               count;                         /* surfaces in the load, 1..DEPTH3_MAX_SURFACES */
    Uint32            size;                          /* texels a side of every layer's level 0 */
    size_t            per_layer;                     /* bytes of one layer with its mipmaps */
    Uint8            *colour, *surface;              /* OWNED: 'count' layers each, as texture_array_from_texels takes them */
    Depth3SurfaceJob  job[DEPTH3_MAX_SURFACES];
    int               slot[DEPTH3_MAX_SURFACES];     /* the job's slot in 'jobs'; -1: done in the starting call */
    Depth3SurfaceLook look[DEPTH3_MAX_SURFACES];     /* each source's look, copied */
    Uint64            start_ns;                      /* SDL_GetTicksNS when it started, for the log */
} Depth3SurfaceLoad;

/* How many worker threads a load of 'count' surfaces is given: one a
 * surface, at most one less than the machine's logical cores and at most
 * JOBS_WORKERS_MAX; at least 1 when there is a surface at all. */
int depth3_surface_load_workers(int count);

/* Starts making 'count' surfaces ready (1..DEPTH3_MAX_SURFACES; 'size' a
 * power of two in DEPTH3_SURFACE_MIN_SIZE..DEPTH3_SURFACE_MAX_SIZE, the
 * caller has checked): allocates the buffers, copies the paths and the
 * looks and the pictures in memory, and gives each surface to one of
 * 'workers' threads (0: each runs here, before this returns).
 * 'sources' is BORROWED for this call only. '*l' must be zeroed (or freed)
 * before. False (logged; '*l' zeroed): no memory or no threads. */
bool depth3_surface_load_start(Depth3SurfaceLoad *l, const Depth3SurfaceSource *sources, int count, Uint32 size,
                               int workers);

/* True once every surface's job is done (their layers are written). Never
 * blocks: the pass asks it every frame. */
bool depth3_surface_load_ready(const Depth3SurfaceLoad *l);

/* Blocks until depth3_surface_load_ready would say true. */
void depth3_surface_load_wait(Depth3SurfaceLoad *l);

/* Once ready: bit i set when surface i + 1 had its colour picture (the
 * others' layers are flat). 0 before. */
Uint32 depth3_surface_load_bits(const Depth3SurfaceLoad *l);

/* Finishes the jobs running, drops the waiting ones, joins the threads and
 * frees the buffers and the path copies; '*l' is zeroed. Safe on a zeroed
 * one. */
void depth3_surface_load_free(Depth3SurfaceLoad *l);
