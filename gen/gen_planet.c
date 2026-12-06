/* =============================================================================
 * gen/gen_planet.c: a whole planet to a glTF file (see gen_planet.h)
 *
 * The export, which any host may call (perdia_gen's "planet" command, the
 * viewer's X key); the command line is read in gen/gen_planet_cli.c. Two
 * parts: the BUILD (rounds of patch jobs, each round written in the
 * patches' order) and the FILE (systems/gltf_write.h: all the vertices,
 * patch by patch, then all the triangles, patch by patch: a patch's numbers
 * are the shared grid's, plus the number of its first vertex).
 * ============================================================================= */

#include "gen_planet.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "render3d/planet_surface3d.h"
#include "render3d/planet3d.h"
#include "systems/gltf_write.h"

#define GEN_GENERATOR "PerDia Engine perdia_gen planet"

/* ---- Sizes ------------------------------------------------------------------------------- */

static Uint32 patches_at(int level)
{
    return 6u << (2 * level);   /* 6 x 4^level */
}

Uint32 gen_planet_patches(int level)
{
    return level < 0 || level > GEN_PLANET_LEVEL_MAX ? 0u : patches_at(level);
}

/* The file's counts at 'level': one primitive, every patch's grid. */
static GltfDesc desc_at(int level, bool color)
{
    GltfDesc d = { .generator = GEN_GENERATOR, .color = color, .primitives = 1 };
    const Uint64 patches = patches_at(level);
    const Uint64 vertices = patches * PLANET3_GRID_VERTICES, indices = patches * PLANET3_GRID_INDICES;
    d.vertices[0] = vertices > SDL_MAX_UINT32 ? 0 : (Uint32)vertices;   /* 0: refused by gltf_file_size */
    d.indices[0] = indices > SDL_MAX_UINT32 ? 0 : (Uint32)indices;
    return d;
}

Uint64 gen_planet_file_bytes(int level, bool color)
{
    if (level < 0 || level > GEN_PLANET_LEVEL_MAX) return 0;
    const GltfDesc d = desc_at(level, color);
    return gltf_file_size(&d);
}

/* ---- The build --------------------------------------------------------------------------- */

/* One patch being built: the job's 'data'. The worker writes 'centre',
 * 'out' and 'written'; the main thread reads them after jobs_wait. */
typedef struct PatchJob {
    const Planet3Desc *desc;      /* BORROWED: the planet */
    Planet3Scratch    *scratch;   /* BORROWED: the array of one a worker number */
    int                face, level;
    Uint32             i, j;
    int                written;
    DVec3              centre;
    Depth3Vertex       out[PLANET3_GRID_VERTICES];
} PatchJob;

/* A JobFn: the patch, in the scratch of the worker running it. */
static void build_job(void *data, int worker)
{
    PatchJob *job = data;
    job->written = planet3_build_patch(job->desc, job->face, job->level, job->i, job->j, false,
                                       &job->scratch[SDL_clamp(worker, 0, JOBS_WORKERS_MAX - 1)], job->out, &job->centre);
}

/* Patch 'n' of the fixed order: face, then column i, then row j. */
static void patch_of(int level, Uint32 n, PatchJob *job)
{
    const Uint32 side = 1u << level, per_face = side * side;
    job->level = level;
    job->face = (int)(n / per_face);
    job->i = (n % per_face) / side;
    job->j = n % side;
}

/* A built patch's vertices to the file: the planet's frame, the patch's
 * centre added in doubles, made float at the end. */
static bool write_patch(GltfWriter *w, const PatchJob *job, GltfVertex *verts)
{
    if (job->written != PLANET3_GRID_VERTICES) return false;
    for (int v = 0; v < PLANET3_GRID_VERTICES; v++) {
        const Depth3Vertex *x = &job->out[v];
        GltfVertex *g = &verts[v];
        g->position[0] = (float)(job->centre.x + (double)x->x);
        g->position[1] = (float)(job->centre.y + (double)x->y);
        g->position[2] = (float)(job->centre.z + (double)x->z);
        g->normal[0] = x->nx; g->normal[1] = x->ny; g->normal[2] = x->nz;
        g->color[0] = x->r; g->color[1] = x->g; g->color[2] = x->b; g->color[3] = 1.0f;
    }
    return gltf_vertices(w, verts, PLANET3_GRID_VERTICES);
}

/* Every patch, built in rounds of at most JOBS_MAX on 'q', written in order. */
static bool build_all(GltfWriter *w, Jobs *q, const Planet3Desc *desc, int level, PatchJob *jobs, Planet3Scratch *scratch,
                      GltfVertex *verts)
{
    const Uint32 total = patches_at(level);
    for (Uint32 first = 0; first < total; first += JOBS_MAX) {
        const int round = (int)SDL_min((Uint32)JOBS_MAX, total - first);
        int slots[JOBS_MAX];
        for (int r = 0; r < round; r++) {
            jobs[r].desc = desc;
            jobs[r].scratch = scratch;
            jobs[r].written = 0;
            patch_of(level, first + (Uint32)r, &jobs[r]);
            slots[r] = jobs_add(q, build_job, &jobs[r]);
            if (slots[r] < 0) return false;   /* never: the queue is this command's alone and emptied each round */
        }
        jobs_wait(q);
        bool ok = true;
        for (int r = 0; r < round; r++) {   /* the round's order: the patches' */
            ok = ok && write_patch(w, &jobs[r], verts);
            jobs_release(q, slots[r]);
        }
        if (!ok) return false;
    }
    return true;
}

/* Every patch's triangles: the shared grid's numbers, moved to the patch's first vertex. */
static bool write_indices(GltfWriter *w, int level)
{
    static Uint16 grid[PLANET3_PATCH_INDICES];
    static Uint32 numbers[PLANET3_GRID_INDICES];
    planet3_patch_numbers(grid);
    const Uint32 total = patches_at(level);
    for (Uint32 p = 0; p < total; p++) {
        for (int n = 0; n < PLANET3_GRID_INDICES; n++) numbers[n] = p * PLANET3_GRID_VERTICES + grid[n];
        if (!gltf_indices(w, numbers, PLANET3_GRID_INDICES)) return false;
    }
    return true;
}

bool gen_planet_write(const GenPlanetOptions *o)
{
    PlanetSurface3 surface;
    planet_surface3_init(&surface, o->seed, o->radius, o->relief);
    const Planet3Desc desc = { .radius = o->radius, .relief = (float)o->relief, .surface = planet_surface3_sample,
                               .ctx = &surface };
    const GltfDesc gd = desc_at(o->level, o->color);
    /* The big pieces on the heap, not the stack: */
    GltfWriter *w = SDL_calloc(1, sizeof *w);                                        /* about 82 KB */
    PatchJob *jobs = SDL_calloc(JOBS_MAX, sizeof *jobs);                             /* about 3.4 MB */
    Planet3Scratch *scratch = SDL_calloc(JOBS_WORKERS_MAX, sizeof *scratch);         /* about 470 KB */
    GltfVertex *verts = SDL_calloc(PLANET3_GRID_VERTICES, sizeof *verts);            /* one patch's, 44 KB */
    static Jobs q;   /* must not move while made: its threads hold its address */
    bool ok = w != NULL && jobs != NULL && scratch != NULL && verts != NULL;
    if (ok && !jobs_init(&q, o->workers, "perdia_gen")) ok = jobs_init(&q, 0, "perdia_gen");   /* no threads: build inline */
    ok = ok && gltf_begin(w, o->out, &gd);
    if (ok && (!build_all(w, &q, &desc, o->level, jobs, scratch, verts) || !write_indices(w, o->level))) {
        gltf_abandon(w);
        ok = false;
    }
    ok = ok && gltf_end(w);
    jobs_shutdown(&q);   /* after the last job: 'jobs' and 'scratch' are freed next */
    SDL_free(verts);
    SDL_free(scratch);
    SDL_free(jobs);
    SDL_free(w);
    return ok;
}


bool gen_planet_export(const GenPlanetOptions *o, char *summary, int summary_size)
{
    const Uint64 bytes = gen_planet_file_bytes(o->level, o->color);
    if (bytes == 0) {
        SDL_snprintf(summary, (size_t)summary_size, "level %d makes a file past 4 GiB, the most a glTF binary file can hold",
                     o->level);
        return false;
    }
    const GltfDesc gd = desc_at(o->level, o->color);   /* (after the check: the level is one desc_at takes) */
    const Uint64 start = SDL_GetTicksNS();
    if (!gen_planet_write(o)) {
        SDL_snprintf(summary, (size_t)summary_size, "could not write %s (see the log above)", o->out);
        return false;
    }
    const double seconds = (double)(SDL_GetTicksNS() - start) * 1e-9;
    SDL_snprintf(summary, (size_t)summary_size,
                 "seed %llu, level %d, %u patches, %u vertices, %u triangles, %llu bytes, %.2f s -> %s",
                 (unsigned long long)o->seed, o->level, (unsigned)patches_at(o->level), (unsigned)gd.vertices[0],
                 (unsigned)(gd.indices[0] / 3u), (unsigned long long)bytes, seconds, o->out);
    return true;
}
