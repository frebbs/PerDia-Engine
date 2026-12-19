/* =============================================================================
 * render3d/probe3d_bake.c: the CPU bake of the probes, the reference (see
 * render3d/probe3d.h)
 *
 * THE STAGES, each shared out over the job queue in runs of probes (a run
 * a job, at most JOBS_MAX runs; each run writes only its own probes):
 *   1. TRACE   each probe's place, its free distances along the axes and
 *              whether it is valid; then each of its rays traced once: the
 *              face it meets and how far (kept for all the layers).
 *   2. DIRECT  for one layer: the light of that layer's lamps and sun
 *              falling straight on each ray's hit point, shadows traced
 *              (kept for all that layer's passes).
 *   3. PASS    for one layer, (bounces + 1) times: each probe's rays see
 *              albedo x (direct + what the probes of the pass before hold
 *              there) + glow, or the sky; the probe's (a, b) are their
 *              average and twice their average times the direction
 *              (engine_probe3d.glsl). The pass reads 'prev' and writes
 *              'next' (JACOBI: never the array it writes), then they swap.
 * A layer is a source alone: the sky's layer sees the sky and nothing
 * lights its surfaces but what the probes hold; the sun's layer sees the
 * sun's light on surfaces; the static layer the glows and its lamps; a
 * group's layer its lamps. Layers are baked one after another, so the
 * DIRECT stage keeps one layer's numbers at a time.
 *
 * MEMORY while baking (besides the block): per probe and ray 8 bytes (the
 * hit) and 16 (one layer's direct light), per probe 96 (two passes).
 *
 * The same bytes with any number of workers: see "The same bytes every
 * time" in the header. The jobs are added in run order, waited for, and
 * their counters read back in run order.
 * ============================================================================= */
#include "render3d/probe3d_internal.h"

typedef enum Stage { STAGE_TRACE, STAGE_DIRECT, STAGE_PASS } Stage;

/* One job: a run of probes and the stage to do for them. */
typedef struct BakeJob {
    struct Bake *bake;
    Stage  stage;
    int    first, last;    /* probes first .. last - 1 */
    Sint64 traced;         /* rays it traced */
    float  change;         /* the largest change of a number it made (STAGE_PASS) */
} BakeJob;

/* One bake's working state: what the stages read and write. */
typedef struct Bake {
    const Probe3Scene    *sc;
    const Probe3Settings *set;
    Probe3Block          *out;
    int     rays;          /* a probe's */
    float  *hit_t;         /* OWNED: probe_count x rays, the distance to the hit */
    Sint32 *hit_plane;     /* OWNED: probe_count x rays, the plane row met (-1: the sky, -2: nothing, an invalid probe) */
    float  *direct;        /* OWNED: probe_count x rays x 4, this layer's direct light at the hit (rgb, 0) */
    float  *prev, *next;   /* OWNED: probe_count x 12 each, the pass before and this one */
    int     layer, pass;
    BakeJob runs[JOBS_MAX];   /* the runs of the stage under way (the jobs' data: kept here until they are released) */
} Bake;

static Vec3 ray_dir(const Bake *bk, int probe, int ray)
{
    const PR3Vec3 d = pr3_ray_dir(bk->set->seed, (Uint32)probe, (Uint32)ray);
    return vec3(d.x, d.y, d.z);
}

/* STAGE_TRACE for one probe. */
static void trace_probe(Bake *bk, int p, Sint64 *traced)
{
    const Vec3 pos = probe3_grid_place(bk->out->grids, bk->out->grid_count, p);
    float *free_rows = &bk->out->free[(size_t)p * PROBE3_FREE_FLOATS];
    probe3_probe_free(bk->sc, pos, probe3_probe_spacing(bk->out, p), free_rows);
    const bool valid = free_rows[3] > 0.5f;
    const PR3Ctx ctx = probe3_scene_ctx(bk->sc);
    for (int i = 0; i < bk->rays; i++) {
        const size_t at = (size_t)p * (size_t)bk->rays + (size_t)i;
        PR3Vec4 hit = { 0.0f, -2.0f, 0.0f, 0.0f };
        if (valid) {
            const Vec3 d = ray_dir(bk, p, i);
            hit = pr3_trace(&ctx, bk->sc->brush_count, (PR3Vec3){ pos.x, pos.y, pos.z }, (PR3Vec3){ d.x, d.y, d.z },
                            bk->set->max_distance);
            (*traced)++;
        }
        bk->hit_t[at] = hit.x;
        bk->hit_plane[at] = (Sint32)hit.y;
    }
    *traced += valid ? 6 : 0;
}

/* STAGE_DIRECT for one probe. */
static void direct_probe(Bake *bk, int p, Sint64 *traced)
{
    const Vec3 pos = probe3_grid_place(bk->out->grids, bk->out->grid_count, p);
    const PR3Ctx ctx = probe3_scene_ctx(bk->sc);
    const Probe3Scene *sc = bk->sc;
    const PR3Vec4 sun = probe3_layer_sun(sc, bk->layer);
    const PR3Vec3 sun_dir = { sc->sun_dir.x, sc->sun_dir.y, sc->sun_dir.z };
    for (int i = 0; i < bk->rays; i++) {
        const size_t at = (size_t)p * (size_t)bk->rays + (size_t)i;
        float *d = &bk->direct[at * 4u];
        PR3Vec4 c = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (bk->hit_plane[at] >= 0) {
            const Vec3 x = vec3_add(pos, vec3_scale(ray_dir(bk, p, i), bk->hit_t[at]));
            c = pr3_direct(&ctx, sc->brush_count, sc->lamp_first[bk->layer], sc->lamp_count_of[bk->layer], sun, sun_dir,
                           bk->hit_plane[at], (PR3Vec3){ x.x, x.y, x.z }, PROBE3_SURFACE_LIFT);
            *traced += (Sint64)c.w;
        }
        d[0] = c.x; d[1] = c.y; d[2] = c.z; d[3] = 0.0f;
    }
}

/* STAGE_PASS for one probe (pr3_ray_light for each ray, then the probe's
 * a = mean(L) and b = 2 mean(L d)); returns the largest change of its numbers. */
static float pass_probe(Bake *bk, int p)
{
    float *out = &bk->next[(size_t)p * PROBE3_LIGHT_FLOATS];
    const float *before = &bk->prev[(size_t)p * PROBE3_LIGHT_FLOATS];
    float sum[3][4] = { { 0 } };   /* per channel: L dx, L dy, L dz, L */
    if (bk->out->free[(size_t)p * PROBE3_FREE_FLOATS + 3u] > 0.5f) {
        PR3Ctx ctx = probe3_scene_ctx(bk->sc);
        const PR3Ctx reads = probe3_ctx(bk->out, bk->prev);
        ctx.light = reads.light;
        ctx.free = reads.free;
        ctx.grids = reads.grids;
        const Probe3Scene *sc = bk->sc;
        const PR3Vec4 kind = probe3_layer_kind(bk->layer, bk->pass, bk->set->bias_share);
        const PR3Vec4 sky_a = { sc->sky_ambient.r, sc->sky_ambient.g, sc->sky_ambient.b, 0.0f };
        const PR3Vec4 sky_u = { sc->sky_up.r, sc->sky_up.g, sc->sky_up.b, 0.0f };
        const Vec3 pos = probe3_grid_place(bk->out->grids, bk->out->grid_count, p);
        for (int i = 0; i < bk->rays; i++) {
            const size_t at = (size_t)p * (size_t)bk->rays + (size_t)i;
            const Vec3 dir = ray_dir(bk, p, i);
            const float *dr = &bk->direct[at * 4u];
            const PR3Vec4 L = pr3_ray_light(&ctx, bk->out->grid_count, (float)bk->hit_plane[at], bk->hit_t[at],
                                            (PR3Vec4){ dr[0], dr[1], dr[2], 0.0f }, (PR3Vec3){ pos.x, pos.y, pos.z },
                                            (PR3Vec3){ dir.x, dir.y, dir.z }, kind, sky_a, sky_u);
            const float l[3] = { L.x, L.y, L.z };
            for (int c = 0; c < 3; c++) {
                sum[c][0] += l[c] * dir.x;
                sum[c][1] += l[c] * dir.y;
                sum[c][2] += l[c] * dir.z;
                sum[c][3] += l[c];
            }
        }
    }
    const float n = (float)bk->rays;
    float change = 0.0f;
    for (int c = 0; c < 3; c++) {
        for (int k = 0; k < 4; k++) {
            const float v = k < 3 ? 2.0f * sum[c][k] / n : sum[c][3] / n;   /* b = 2 mean(L d), a = mean(L) */
            out[c * 4 + k] = v;
            change = SDL_max(change, SDL_fabsf(v - before[c * 4 + k]));
        }
    }
    return change;
}

static void run_job(void *data, int worker)
{
    (void)worker;
    BakeJob *job = data;
    for (int p = job->first; p < job->last; p++) {
        switch (job->stage) {
            case STAGE_TRACE: trace_probe(job->bake, p, &job->traced); break;
            case STAGE_DIRECT: direct_probe(job->bake, p, &job->traced); break;
            case STAGE_PASS: job->change = SDL_max(job->change, pass_probe(job->bake, p)); break;
        }
    }
}

/* Runs one stage over every probe in runs, on 'jobs' (or here), and adds
 * the runs' counters in run order. Returns the largest change. */
static float run_stage(Bake *bk, Stage stage, Jobs *jobs, Sint64 *traced)
{
    BakeJob *runs = bk->runs;
    int slots[JOBS_MAX];
    const int probes = bk->out->probe_count;
    const int count = SDL_min(JOBS_MAX, probes);
    for (int r = 0; r < count; r++) {
        runs[r] = (BakeJob){ .bake = bk, .stage = stage, .first = (int)((Sint64)probes * r / count),
                             .last = (int)((Sint64)probes * (r + 1) / count) };
        slots[r] = (jobs != NULL && jobs_workers(jobs) > 0) ? jobs_add(jobs, run_job, &runs[r]) : -1;
        if (slots[r] < 0) run_job(&runs[r], 0);   /* no queue, or no free slot: here and now */
    }
    if (jobs != NULL) jobs_wait(jobs);
    float change = 0.0f;
    for (int r = 0; r < count; r++) {
        if (slots[r] >= 0) jobs_release(jobs, slots[r]);
        *traced += runs[r].traced;
        change = SDL_max(change, runs[r].change);
    }
    return change;
}

/* Does 'layer' have a source that lights surfaces straight (a lamp, the sun)? */
static bool layer_lights(const Probe3Scene *sc, int layer)
{
    return probe3_layer_sun(sc, layer).w > 0.5f || sc->lamp_count_of[layer] > 0;
}

/* The passes of one layer, its result into the block. */
static void bake_layer(Bake *bk, Jobs *jobs, Probe3Stats *st)
{
    const size_t n = (size_t)bk->out->probe_count;
    const size_t floats = n * PROBE3_LIGHT_FLOATS;
    if (layer_lights(bk->sc, bk->layer)) {
        (void)run_stage(bk, STAGE_DIRECT, jobs, &st->traced);
    } else {
        SDL_memset(bk->direct, 0, sizeof(float) * 4u * n * (size_t)bk->rays);
    }
    SDL_memset(bk->prev, 0, sizeof(float) * floats);
    const int passes = SDL_clamp(bk->set->bounces, 0, PROBE3_MAX_PASSES - 1) + 1;
    for (bk->pass = 0; bk->pass < passes; bk->pass++) {
        const float change = run_stage(bk, STAGE_PASS, jobs, &st->traced);
        st->pass_change[bk->pass] = SDL_max(st->pass_change[bk->pass], change);
        float *swap = bk->prev;
        bk->prev = bk->next;
        bk->next = swap;
    }
    SDL_memcpy(bk->out->light + (size_t)bk->layer * floats, bk->prev, sizeof(float) * floats);
}

static void bake_release(Bake *bk)
{
    SDL_free(bk->hit_t);
    SDL_free(bk->hit_plane);
    SDL_free(bk->direct);
    SDL_free(bk->prev);
    SDL_free(bk->next);
}

/* Lays the block out and allocates it and the work arrays. */
static bool bake_prepare(Bake *bk, const Probe3Scene *sc, const Probe3Settings *s, Probe3Block *out, Probe3Stats *st)
{
    out->grid_count = probe3_layout(s, sc, out->grids, &out->probe_count);
    if (out->grid_count == 0) return false;
    out->layer_count = sc->layer_count;
    out->bias_share = s->bias_share;
    bk->rays = PROBE3_SYMMETRIES * SDL_clamp(s->ray_sets, 1, PROBE3_MAX_RAY_SETS);
    const size_t n = (size_t)out->probe_count, rays = n * (size_t)bk->rays;
    out->free = SDL_malloc(sizeof(float) * PROBE3_FREE_FLOATS * n);
    out->light = SDL_malloc(sizeof(float) * PROBE3_LIGHT_FLOATS * n * (size_t)out->layer_count);
    bk->hit_t = SDL_malloc(sizeof(float) * rays);
    bk->hit_plane = SDL_malloc(sizeof(Sint32) * rays);
    bk->direct = SDL_malloc(sizeof(float) * 4u * rays);
    bk->prev = SDL_malloc(sizeof(float) * PROBE3_LIGHT_FLOATS * n);
    bk->next = SDL_malloc(sizeof(float) * PROBE3_LIGHT_FLOATS * n);
    st->bytes = sizeof(float) * (PROBE3_FREE_FLOATS + PROBE3_LIGHT_FLOATS * (size_t)out->layer_count) * n;
    st->work_bytes = (sizeof(float) * 5u + sizeof(Sint32)) * rays + sizeof(float) * PROBE3_LIGHT_FLOATS * 2u * n;
    return out->free != NULL && out->light != NULL && bk->hit_t != NULL && bk->hit_plane != NULL && bk->direct != NULL &&
           bk->prev != NULL && bk->next != NULL;
}

bool probe3_bake(const Probe3Level *level, const Probe3Settings *s, Jobs *jobs, Probe3Block *out, Probe3Stats *stats)
{
    SDL_zerop(out);
    Probe3Stats local;
    Probe3Stats *st = stats != NULL ? stats : &local;
    SDL_zerop(st);
    Probe3Scene sc;
    if (!probe3_scene_make(&sc, level)) return false;
    Bake bk = { .sc = &sc, .set = s, .out = out };
    const bool ok = bake_prepare(&bk, &sc, s, out, st);
    if (ok) {
        out->hash = probe3_hash(level, s);
        (void)run_stage(&bk, STAGE_TRACE, jobs, &st->traced);
        for (bk.layer = 0; bk.layer < out->layer_count; bk.layer++) bake_layer(&bk, jobs, st);
        st->probes = out->probe_count;
        st->rays = bk.rays;
        st->passes = SDL_clamp(s->bounces, 0, PROBE3_MAX_PASSES - 1) + 1;
        for (int p = 0; p < out->probe_count; p++) st->invalid += out->free[(size_t)p * PROBE3_FREE_FLOATS + 3u] > 0.5f ? 0 : 1;
    } else {
        probe3_free(out);
    }
    bake_release(&bk);
    probe3_scene_free(&sc);
    return ok;
}
