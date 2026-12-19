/* =============================================================================
 * render3d/depth3d_points.c: the point sets' CPU side (see depth3d_points.h)
 *
 * The frame's list of sets (copies, in the order they were added), the
 * buffers (made, filled, released) and the pure pieces the tests check: the
 * uniform block's packing and the arithmetic of a point's size on the
 * screen (the vertex shader does the same sums). No drawing here:
 * depth3d_points_gpu.c draws what this file keeps, and a collecting Depth3
 * keeps the list all the same.
 *
 * The list is allocated ONCE, by the first set a pass is given (a game with
 * no points never pays for it), and freed by depth3_shutdown.
 * ============================================================================= */
#include "render3d/depth3d_points.h"
#include "render3d/depth3d_points_internal.h"

#include "render/gpu_compute.h"   /* gpu_compute_buffer: a buffer compute shaders write and graphics shaders read */
#include "render/gpu_ledger.h"    /* gpu_release_buffer: every GPU object counted */

/* ---- The list ------------------------------------------------------------------ */

void depth3_points_begin_frame(Depth3 *d)
{
    d->points_count = 0;
    d->points_dropped = 0;
    if (d->points != NULL) {
        d->points->ready = false;
        d->points->chunk_used = 0;
        d->points->chunk_ready = false;
    }
}

bool depth3_points(Depth3 *d, const Depth3Points *set)
{
    if (!d->in_frame) {
        d->points_dropped++;
        return false;
    }
    if (set->count == 0) return false;   /* nothing to see: not an error, not counted */
    if (d->points == NULL) {
        /* The first set of the pass: the list, once (SDL_calloc: zeroed, so
         * the pipeline in it starts as NULL). */
        d->points = SDL_calloc(1, sizeof *d->points);
        if (d->points == NULL) {
            d->points_dropped++;
            return false;
        }
    }
    if (d->points_count >= DEPTH3_MAX_POINT_SETS) {
        d->points_dropped++;
        return false;
    }
    if (set->strip >= 2 && depth3_points_segments(set) == 0) {   /* lines, but not a whole number of runs */
        d->points_dropped++;
        return false;
    }
    struct Depth3PointsPass *p = d->points;
    Depth3Points copy = *set;   /* a copy: the caller's may go (its buffer is borrowed) */
    if (set->chunks != NULL) {
        /* Its table into the frame's, if it fits and covers every point. */
        const Uint32 n = set->chunk_count;
        const bool covers = set->chunk_points > 0 && n > 0 && (Uint64)n * set->chunk_points >= set->count;
        if (!covers || n > DEPTH3_POINTS_MAX_CHUNKS - p->chunk_used) {
            d->points_dropped++;
            return false;
        }
        SDL_memcpy(&p->chunk_copy[p->chunk_used], set->chunks, n * sizeof *set->chunks);
        p->chunk_row[d->points_count] = p->chunk_used;
        copy.chunks = &p->chunk_copy[p->chunk_used];   /* the frame's copy: valid until the next frame */
        p->chunk_used += n;
    } else {
        p->chunk_row[d->points_count] = 0;
    }
    p->list[d->points_count++] = copy;
    return true;
}

const Depth3Points *depth3_point_sets(const Depth3 *d)
{
    return d->points != NULL && d->points_count > 0 ? d->points->list : NULL;
}

/* ---- The buffers ----------------------------------------------------------------- */

SDL_GPUBuffer *depth3_points_buffer_create(Depth3 *d, Uint32 count)
{
    if (d->gpu == NULL || d->collecting || count == 0 || count > DEPTH3_POINTS_MAX) return NULL;
    return gpu_compute_buffer(d->gpu, count * (Uint32)sizeof(Depth3Point), "points.buffer");
}

void depth3_points_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer)
{
    if (buffer != NULL && d->gpu != NULL) gpu_release_buffer(d->gpu, buffer);
}

bool depth3_points_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const Depth3Point *points)
{
    if (d->gpu == NULL || d->collecting || buffer == NULL || points == NULL || count == 0 || count > DEPTH3_POINTS_MAX) return false;
    return depth3_upload_buffer(d, buffer, 0, points, count * (Uint32)sizeof(Depth3Point), true);
}

/* ---- Pure ------------------------------------------------------------------------ */

float depth3_points_pixels_per_unit(Uint32 width, float fov_x)
{
    /* Half the picture's width is tan(fov_x / 2) units wide, one unit ahead. */
    const float half = SDL_tanf(SDL_clamp(fov_x, 0.01f, 3.0f) * 0.5f);
    return (float)width * 0.5f / half;
}

float depth3_points_shown(float pixels, float min_pixels, float max_pixels, float *dim)
{
    float k = 1.0f;
    if (pixels < min_pixels && min_pixels > 0.0f) {
        const float share = SDL_max(pixels, 0.0f) / min_pixels;   /* a disc's light goes as its area */
        k = share * share;
    }
    if (dim != NULL) *dim = k;
    return SDL_clamp(pixels, min_pixels, SDL_max(max_pixels, min_pixels));
}

static void set4(float row[4], Vec3 xyz, float w)
{
    row[0] = xyz.x; row[1] = xyz.y; row[2] = xyz.z; row[3] = w;
}

void depth3_points_pack(const Depth3Points *set, const Basis3 *view, float fov_x, Uint32 width, Uint32 height,
                        Depth3PointsUniforms *out)
{
    SDL_memset(out, 0, sizeof *out);   /* sizeof *out: the struct's size, not the pointer's */
    /* '> 0' is false for a NaN too: the defaults then. */
    const float min_px = set->min_pixels > 0.0f ? set->min_pixels : DEPTH3_POINTS_MIN_PIXELS;
    const float max_px = set->max_pixels > 0.0f ? set->max_pixels : DEPTH3_POINTS_MAX_PIXELS;
    set4(out->right_ppu, vec3_normalise(view->right, vec3(1.0f, 0.0f, 0.0f)), depth3_points_pixels_per_unit(width, fov_x));
    set4(out->up_min, vec3_normalise(view->up, vec3(0.0f, 1.0f, 0.0f)), min_px);
    set4(out->offset_scale, set->offset, set->scale > 0.0f ? set->scale : 1.0f);
    out->gain[0] = set->brightness > 0.0f ? set->brightness : 0.0f;
    out->gain[1] = set->size > 0.0f ? set->size : 1.0f;
    out->gain[2] = SDL_max(max_px, min_px);
    if (set->chunks != NULL && set->chunk_points > 0) {
        out->chunk[0] = set->chunk_points;
        out->chunk[2] = set->chunk_count;
        out->chunk[3] = set->first;   /* chunk[1], the set's first row, is the pass's to fill */
    }
    out->screen[0] = (float)width * 0.5f;
    out->screen[1] = (float)height * 0.5f;
    const Uint32 pieces = depth3_points_segments(set);
    if (pieces > 0) {
        out->strip[0] = set->strip;
        out->strip[1] = pieces / (set->count / set->strip);   /* pieces a run */
        out->strip[2] = set->closed ? 1u : 0u;
        out->strip[3] = set->first;
    }
}

Uint32 depth3_points_segments(const Depth3Points *set)
{
    if (set->strip < 2 || set->count == 0 || set->count % set->strip != 0) return 0;
    const Uint32 runs = set->count / set->strip;
    return runs * (set->closed ? set->strip : set->strip - 1u);
}

bool depth3_points_segment(const Depth3Points *set, Uint32 s, Uint32 *a, Uint32 *b)
{
    *a = *b = 0;
    if (s >= depth3_points_segments(set)) return false;
    /* engine_lines3d.vert's sums, in the same whole numbers: which run, which
     * piece of it, and its next point (the run's first again past its last). */
    const Uint32 per_run = set->closed ? set->strip : set->strip - 1u;
    const Uint32 run = s / per_run, j = s % per_run;
    const Uint32 start = set->first + run * set->strip;
    *a = start + j;
    *b = start + (j + 1u == set->strip ? 0u : j + 1u);
    return true;
}

Uint32 depth3_points_chunk_row(const Depth3Points *set, Uint32 row, Uint32 k)
{
    /* The shader's sum, in the same whole numbers: the run k falls in, kept to
     * the set's own rows. */
    const Uint32 c = set->chunk_points > 0 ? k / set->chunk_points : 0;
    return row + SDL_min(c, set->chunk_count > 0 ? set->chunk_count - 1 : 0);
}
