/* =============================================================================
 * render3d/planet3d_internal.h: what the planet's two files share
 *
 * PRIVATE to the planet: planet3d.c (set-up, the jobs, the choice of
 * patches, drawing) and planet3d_build.c (the cube sphere, building one
 * patch, the index of patches) include it; a caller uses planet3d.h only.
 *
 * A PATCH is named by a KEY, one 64-bit number: its cube face (0..5), its
 * level (0: the whole face) and its column and row at that level (0 to
 * 2^level - 1). Bit 63 is always set, so no patch's key is 0 (0 marks an
 * empty slot). The key of a child is its parent's with the level one more
 * and the column and row doubled, plus 0 or 1.
 *
 * THE WORK AREA (Planet3Work, allocated once by planet3_init) holds the
 * planet's JOBS and the SCRATCH they build in:
 *   - a Planet3Job a patch being built: which slot of the host's queue it
 *     is in, its key, and its OUTPUT (the patch's vertices and origin). Its
 *     'state' is the planet's own (the owner thread alone reads and writes
 *     it): FREE, QUEUED (in the queue: waiting, running or done there) or
 *     READY (taken from the queue, its output waiting for a slot of the pool).
 *   - one Planet3Scratch area (planet3d.h) for each WORKER NUMBER of the queue
 *     (JOBS_WORKERS_MAX of them, about 64 KB each): a worker runs one job at
 *     a time, so the job it runs may use the scratch of its number without
 *     a lock. Chosen over one scratch a job (PLANET3_JOBS of them, three
 *     times the memory) because the queue's workers are few. Two planets
 *     on one queue each have their own, so they never share one either.
 *
 * Example (from planet3d.c, a job handed to the queue):
 *     job->key = key;
 *     const int slot = jobs_add(p->desc.jobs, planet3_build_job, job);
 * ============================================================================= */
#pragma once

#include "render3d/planet3d.h"

/* Places in the index of patches: twice the slots, so it is never more than half full. */
enum {
    PLANET3_INDEX_SIZE = PLANET3_SLOTS_MAX * 2,
};

/* Where one of the planet's jobs stands, as the planet sees it. */
typedef enum Planet3JobState { PLANET3_JOB_FREE, PLANET3_JOB_QUEUED, PLANET3_JOB_READY } Planet3JobState;

/* One patch being built: the job's 'data'. While it is QUEUED the queue's
 * worker reads 'planet' and 'key' and writes 'centre' and 'vertices'; the
 * owner writes 'planet' and 'key' only BEFORE jobs_add, and reads the
 * output only AFTER jobs_state says DONE (the queue's atomics order the
 * memory round both). 'slot' and 'state' are the owner's alone. */
typedef struct Planet3Job {
    const Planet3  *planet;    /* BORROWED: the planet whose desc and scratch it uses */
    Uint64          key;       /* the patch */
    int             slot;      /* its slot in the queue while QUEUED (-1: none) */
    Planet3JobState state;
    DVec3           centre;    /* OUTPUT: the patch's origin */
    Depth3Vertex    vertices[PLANET3_PATCH_VERTICES];   /* OUTPUT: the patch */
} Planet3Job;

/* Everything a planet builds with, allocated once (about 3.3 MB). */
typedef struct Planet3Work {
    Planet3Scratch scratch[JOBS_WORKERS_MAX];   /* one a worker number: scratch[worker] */
    Planet3Job     jobs[PLANET3_JOBS];
} Planet3Work;

/* ---- Keys ---------------------------------------------------------------- */

/* The key of patch (i, j) at 'level' on cube face 'face' (bit 63 set). */
static inline Uint64 planet3_make_key(int face, int level, Uint32 i, Uint32 j)
{
    return ((Uint64)1 << 63) | ((Uint64)face << 56) | ((Uint64)level << 48) | ((Uint64)i << 24) | (Uint64)j;
}
/* A key's cube face, 0..5. */
static inline int planet3_key_face(Uint64 k) { return (int)((k >> 56) & 7u); }
/* A key's level, 0 (a whole face) to PLANET3_LEVELS - 1. */
static inline int planet3_key_level(Uint64 k) { return (int)((k >> 48) & 31u); }
/* A key's column at its level. */
static inline Uint32 planet3_key_i(Uint64 k) { return (Uint32)((k >> 24) & 0xFFFFFFu); }
/* A key's row at its level. */
static inline Uint32 planet3_key_j(Uint64 k) { return (Uint32)(k & 0xFFFFFFu); }

/* The key of child 'c' (0..3: bit 0 the column's half, bit 1 the row's) of 'k'. */
static inline Uint64 planet3_child_key(Uint64 k, int c)
{
    return planet3_make_key(planet3_key_face(k), planet3_key_level(k) + 1, planet3_key_i(k) * 2u + (Uint32)(c & 1),
                            planet3_key_j(k) * 2u + (Uint32)(c >> 1));
}

/* A patch's square on its face: the corner (u0, v0) and the side, in the face's -1..1. */
static inline void planet3_key_square(Uint64 k, double *u0, double *v0, double *side)
{
    *side = 2.0 / (double)(1u << planet3_key_level(k));
    *u0 = -1.0 + *side * (double)planet3_key_i(k);
    *v0 = -1.0 + *side * (double)planet3_key_j(k);
}

/* ---- Building (planet3d_build.c) ------------------------------------------- */

/* Patch 'k' with its skirt into 'out' (PLANET3_PATCH_VERTICES), its origin
 * into '*centre', sampled in 'w': planet3_build_patch (planet3d.h) for the
 * key's face, level, column and row. */
void planet3_make_patch(const Planet3Desc *desc, Planet3Scratch *w, Uint64 k, Depth3Vertex *out, DVec3 *centre);

/* A JobFn: builds the patch of the Planet3Job 'data' into its output, in
 * the scratch of 'worker'. Pure: reads the planet's desc and the job's key,
 * writes the job's output and that scratch. */
void planet3_build_job(void *data, int worker);

/* ---- The index (planet3d_build.c) --------------------------------------------- */

/* The slot holding 'k', or -1. */
int planet3_find(const Planet3 *p, Uint64 k);

/* Notes that slot 'slot' holds 'k' (not in the index yet). */
void planet3_index_add(Planet3 *p, Uint64 k, int slot);

/* Takes 'k' out of the index (nothing if it is not in it). */
void planet3_index_remove(Planet3 *p, Uint64 k);
