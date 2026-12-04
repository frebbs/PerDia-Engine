/* =============================================================================
 * render3d/depth3d_surface_load.c: the surfaces' pictures decoded, packed and
 * given their mipmaps on worker threads (see depth3d_surface_internal.h)
 *
 * A JOB a surface (surface_job): its files decoded (or its copy of the
 * pictures in memory taken), packed into its two layers, the mipmaps made,
 * the decoded pictures freed. Only the job's own Depth3SurfaceJob and its
 * own layers are touched, so the jobs need no lock;
 * the queue's atomic slot states (core/jobs.h) are what tell the owner that
 * a job's bytes are all written.
 * ============================================================================= */
#include "render3d/depth3d_surface_internal.h"
#include "render/texture_array.h"   /* texture_array_layer_bytes, texture_array_mipmaps */

#include <SDL3/SDL.h>

static const Uint8 FLAT_COLOUR[4]  = { 255, 255, 255, 255 };   /* as depth3d_surface.c's: no picture */
static const Uint8 FLAT_SURFACE[4] = { 128, 128, 0, 0 };       /* no lean, no shine, no glow */

int depth3_surface_load_workers(int count)
{
    if (count <= 0) return 0;
    const int spare = SDL_GetNumLogicalCPUCores() - 1;   /* one core left to the frame */
    return SDL_clamp(SDL_min(count, spare), 1, JOBS_WORKERS_MAX);
}

/* Every level of a layer filled with one texel (a surface that did not load). */
static void fill_flat(Uint8 *layer, size_t bytes, const Uint8 texel[4])
{
    for (size_t t = 0; t < bytes; t += 4) SDL_memcpy(&layer[t], texel, 4);
}

/* One optional file of a surface into 'out' (zeroed if there is no path or
 * it cannot be read: texture_decode logs the reason). */
static void decode_optional(TexturePixels *out, const char *path)
{
    SDL_memset(out, 0, sizeof *out);
    if (path != NULL) (void)texture_decode(out, path);
}

/* Level 0 of a surface from its files: decoded, packed, freed. */
static void pack_files(Depth3SurfaceJob *job)
{
    Depth3SurfacePictures in = { .relief_green_up = job->relief_green_up, .shine_is_roughness = job->shine_is_roughness };
    decode_optional(&in.colour, job->colour);
    job->ok = in.colour.pixels != NULL;
    if (job->ok) {
        decode_optional(&in.relief, job->relief);
        decode_optional(&in.shine, job->shine);
        decode_optional(&in.glow, job->glow);
        job->ok = depth3_surface_pack(&in, job->size, job->colour_out, job->surface_out);
    } else {
        /* SDL_Log is safe on any thread; this is once a surface, not in a loop. */
        SDL_Log("depth3: surface %d has no colour picture (%s): drawn with its faces' colour and pattern", job->number,
                job->colour != NULL ? job->colour : "no path");
    }
    texture_pixels_free(&in.colour);   /* safe on a zeroed one */
    texture_pixels_free(&in.relief);
    texture_pixels_free(&in.shine);
    texture_pixels_free(&in.glow);
}

/* Level 0 of a surface from memory (the job's own copy of the pictures). */
static void pack_memory(Depth3SurfaceJob *job)
{
    job->ok = depth3_surface_pack_pixels(&job->pixels, job->size, job->colour_out, job->surface_out);
    if (!job->ok) {
        SDL_Log("depth3: surface %d has no colour picture in memory: drawn with its faces' colour and pattern",
                job->number);
    }
}

/* A JobFn (core/jobs.h): one surface from its files (or its copy of the
 * pictures in memory) into its two layers, level 0 packed and the mipmaps
 * after it; flat layers if its colour picture is missing. 'data' is its
 * Depth3SurfaceJob; 'worker' is unused (no scratch: the decoded pictures
 * are allocated and freed here). */
static void surface_job(void *data, int worker)
{
    (void)worker;
    Depth3SurfaceJob *job = data;
    const size_t per_layer = texture_array_layer_bytes(job->size);
    if (job->memory) {
        pack_memory(job);
    } else {
        pack_files(job);
    }
    if (job->ok) {
        texture_array_mipmaps(job->colour_out, job->size);
        texture_array_mipmaps(job->surface_out, job->size);
    } else {
        fill_flat(job->colour_out, per_layer, FLAT_COLOUR);
        fill_flat(job->surface_out, per_layer, FLAT_SURFACE);
    }
}

/* A COPY of pictures in memory into job->pixels (OWNED by the job: the
 * caller's are borrowed for the starting call only). No colour picture: an
 * empty one, which the job logs and leaves flat. False: no memory. */
static bool copy_pixels(Depth3SurfaceJob *job, const Depth3MaterialPixels *px)
{
    if (px->colour == NULL || px->size == 0) return true;
    const size_t bytes = (size_t)px->size * px->size * 4u;   /* one picture: size x size texels, 4 bytes each */
    Uint8 *copy = SDL_malloc(px->surface != NULL ? bytes * 2u : bytes);
    if (copy == NULL) return false;
    SDL_memcpy(copy, px->colour, bytes);
    if (px->surface != NULL) SDL_memcpy(copy + bytes, px->surface, bytes);
    job->pixels = (Depth3MaterialPixels){ .size = px->size, .colour = copy, .surface = px->surface != NULL ? copy + bytes : NULL };
    job->pixel_copy = copy;
    return true;
}

/* An OWNED copy of a path, or NULL for none. False: no memory for it. */
static bool copy_path(char **out, const char *path)
{
    *out = path != NULL ? SDL_strdup(path) : NULL;
    return path == NULL || *out != NULL;
}

bool depth3_surface_load_start(Depth3SurfaceLoad *l, const Depth3SurfaceSource *sources, int count, Uint32 size,
                               int workers)
{
    SDL_memset(l, 0, sizeof *l);
    l->start_ns = SDL_GetTicksNS();
    l->count = count;
    l->size = size;
    l->per_layer = texture_array_layer_bytes(size);
    const size_t total = l->per_layer * (size_t)count;
    l->colour = SDL_malloc(total);    /* OWNED: freed by depth3_surface_load_free */
    l->surface = SDL_malloc(total);
    bool ok = l->colour != NULL && l->surface != NULL && jobs_init(&l->jobs, workers, "depth3.surfaces");
    for (int i = 0; i < count; i++) {
        Depth3SurfaceJob *job = &l->job[i];
        const Depth3SurfaceSource *src = &sources[i];
        l->slot[i] = -1;
        l->look[i] = src->look;
        if (!ok) continue;
        job->number = i + 1;
        job->size = size;
        job->colour_out = l->colour + l->per_layer * (size_t)i;   /* this surface's layer in each buffer */
        job->surface_out = l->surface + l->per_layer * (size_t)i;
        job->relief_green_up = src->relief_green_up;
        job->shine_is_roughness = src->shine_is_roughness;
        if (src->pixels != NULL) {
            job->memory = true;
            ok = copy_pixels(job, src->pixels);
        } else {
            ok = copy_path(&job->colour, src->colour) && copy_path(&job->relief, src->relief) &&
                 copy_path(&job->shine, src->shine) && copy_path(&job->glow, src->glow);
        }
        if (ok) {
            l->slot[i] = jobs_add(&l->jobs, surface_job, job);   /* 32 surfaces at most: the 64 slots never run out */
            ok = l->slot[i] >= 0;
        }
    }
    if (!ok) {
        SDL_Log("depth3: the surfaces could not be started (no memory or no threads)");
        depth3_surface_load_free(l);
    }
    return ok;
}

bool depth3_surface_load_ready(const Depth3SurfaceLoad *l)
{
    if (l->count == 0) return false;
    for (int i = 0; i < l->count; i++) {
        if (l->slot[i] >= 0 && jobs_state(&l->jobs, l->slot[i]) != JOB_DONE) return false;
    }
    return true;
}

void depth3_surface_load_wait(Depth3SurfaceLoad *l)
{
    if (l->count > 0) jobs_wait(&l->jobs);   /* every slot DONE (or FREE) after it */
}

Uint32 depth3_surface_load_bits(const Depth3SurfaceLoad *l)
{
    if (!depth3_surface_load_ready(l)) return 0;
    Uint32 bits = 0;
    for (int i = 0; i < l->count; i++) {
        if (l->job[i].ok) bits |= 1u << i;
    }
    return bits;
}

void depth3_surface_load_free(Depth3SurfaceLoad *l)
{
    jobs_shutdown(&l->jobs);   /* first: no job may still be writing into what is freed below */
    for (int i = 0; i < DEPTH3_MAX_SURFACES; i++) {
        SDL_free(l->job[i].colour);   /* SDL_free(NULL) is safe */
        SDL_free(l->job[i].relief);
        SDL_free(l->job[i].shine);
        SDL_free(l->job[i].glow);
        SDL_free(l->job[i].pixel_copy);
    }
    SDL_free(l->colour);
    SDL_free(l->surface);
    SDL_memset(l, 0, sizeof *l);
}
