/* =============================================================================
 * render3d/depth3d_blocks.c: a block world's meshes kept up to date, the CPU
 *                            side (see depth3d_blocks.h)
 *
 * Each frame (depth3_blocks_draw): the column slots are compared with what
 * they held (a column gone gives its meshes back; one come is put on the
 * list), the change list is read from just before the last frame's epoch,
 * each section it names is meshed again only if its NEIGHBOURHOOD HASH (its
 * own and its 26 neighbours' Block3Section.hash, mixed with their places in
 * the 3 x 3 x 3) differs from the one it was meshed from, the nearest of the
 * waiting sections are meshed on the jobs, and their vertices go into the
 * frame's upload and a range of the pool.
 *
 * THE POOL is a bit a 4 KB block; a mesh takes a run of whole blocks, the
 * first run that fits (first fit, from the bottom). Freed at once when the
 * section is meshed again or its column goes: the GPU reads the old range
 * only in frames already submitted, and an upload into it in a later frame's
 * command buffer is ordered after them (SDL_GPU puts a barrier between).
 * ============================================================================= */
#include "render3d/depth3d_blocks.h"
#include "render3d/depth3d_blocks_internal.h"

/* ---- Sizes ------------------------------------------------------------------------------------------ */

Depth3BlocksConfig depth3_blocks_config_default(void)
{
    const Depth3BlocksConfig c = { .max_meshes = 8192, .pool_megabytes = 96, .sections_a_frame = 48, .upload_kilobytes = 8192 };
    return c;
}

/* A config kept inside what the pass can hold. */
static Depth3BlocksConfig clamp_config(Depth3BlocksConfig c)
{
    c.max_meshes = SDL_clamp(c.max_meshes, 16u, 1u << 20);
    c.pool_megabytes = SDL_clamp(c.pool_megabytes, 1u, 2048u);
    c.sections_a_frame = SDL_clamp(c.sections_a_frame, 1u, (Uint32)JOBS_MAX);
    c.upload_kilobytes = SDL_clamp(c.upload_kilobytes, 1024u, 1u << 20);   /* at least a worst-case section (768 KB) */
    return c;
}

/* ---- The CPU arrays ---------------------------------------------------------------------------------- */

void depth3_blocks_free_cpu(struct Depth3BlockPass *p)
{
    SDL_free(p->col_cx);
    SDL_free(p->col_cz);
    SDL_free(p->col_live);
    SDL_free(p->sections);
    SDL_free(p->pending);
    SDL_free(p->order);
    SDL_free(p->col_gate);
    SDL_free(p->meshes);
    SDL_free(p->free_meshes);
    SDL_free(p->pool_bits);
    for (Uint32 i = 0; p->jobs != NULL && i < p->config.sections_a_frame; i++) SDL_free(p->jobs[i].verts);
    SDL_free(p->jobs);
    SDL_free(p->scratch);
    SDL_free(p->out);
    SDL_free(p->copies);
    SDL_free(p->place_dirty);
    SDL_free(p->clear_order);
    SDL_free(p->clear_distance2);
    SDL_free(p->cmds);
    p->cmds = NULL;
    p->col_cx = p->col_cz = NULL;
    p->col_live = NULL;
    p->sections = NULL;
    p->pending = p->free_meshes = p->place_dirty = p->clear_order = NULL;
    p->pool_bits = NULL;
    p->order = NULL;
    p->col_gate = NULL;
    p->meshes = NULL;
    p->jobs = NULL;
    p->scratch = NULL;
    p->out = NULL;
    p->copies = NULL;
    p->clear_distance2 = NULL;
    p->workers = 0;
}

bool depth3_blocks_make(struct Depth3BlockPass *p, const Block3Config *cfg)
{
    depth3_blocks_free_cpu(p);
    const Uint32 columns = cfg->columns, total = cfg->columns * cfg->sections, meshes = p->config.max_meshes;
    p->pool_blocks = (Uint32)((Uint64)p->config.pool_megabytes * 1024u * 1024u / BLOCK3_POOL_BLOCK_BYTES);
    p->col_cx = SDL_calloc(columns, sizeof *p->col_cx);
    p->col_cz = SDL_calloc(columns, sizeof *p->col_cz);
    p->col_live = SDL_calloc(columns, 1);
    p->sections = SDL_calloc(total, sizeof *p->sections);
    p->pending = SDL_calloc(total, sizeof *p->pending);
    p->order = SDL_calloc(total, sizeof *p->order);
    p->col_gate = SDL_calloc(columns, 1);
    p->meshes = SDL_calloc(meshes, sizeof *p->meshes);
    p->free_meshes = SDL_calloc(meshes, sizeof *p->free_meshes);
    p->pool_bits = SDL_calloc((p->pool_blocks + 63u) / 64u, sizeof *p->pool_bits);
    p->jobs = SDL_calloc(p->config.sections_a_frame, sizeof *p->jobs);
    p->copies = SDL_calloc(2u * p->config.sections_a_frame + 1u, sizeof *p->copies);   /* a mesh's vertices and its place each */
    p->place_dirty = SDL_calloc(p->config.sections_a_frame, sizeof *p->place_dirty);
    p->clear_order = SDL_calloc(meshes, sizeof *p->clear_order);
    p->clear_distance2 = SDL_calloc(meshes, sizeof *p->clear_distance2);
    p->cmds = SDL_calloc((size_t)BLOCK3_LISTS * meshes, sizeof *p->cmds);
    if (p->col_cx == NULL || p->col_cz == NULL || p->col_live == NULL || p->sections == NULL || p->pending == NULL ||
        p->order == NULL || p->col_gate == NULL || p->meshes == NULL || p->free_meshes == NULL || p->pool_bits == NULL || p->jobs == NULL ||
        p->copies == NULL || p->place_dirty == NULL || p->clear_order == NULL || p->clear_distance2 == NULL || p->cmds == NULL) {
        SDL_Log("depth3: a block world of %u sections could not be set up: out of memory", (unsigned)total);
        depth3_blocks_free_cpu(p);
        return false;
    }
    for (Uint32 i = 0; i < total; i++) p->sections[i].mesh = -1;
    p->cfg = *cfg;
    p->pending_count = p->free_count = p->mesh_high = p->live_meshes = p->pool_used = 0;
    p->copy_count = p->place_count = 0;
    p->place_all = true;
    return true;
}

/* One worker's scratch and output for each of 'workers' workers and the main thread (made again when more are needed). */
static bool ensure_workers(struct Depth3BlockPass *p, int workers)
{
    if (p->scratch != NULL && p->workers >= workers) return true;
    SDL_free(p->scratch);
    SDL_free(p->out);
    p->scratch = SDL_calloc((size_t)workers + 1u, sizeof *p->scratch);
    p->out = SDL_calloc(((size_t)workers + 1u) * BLOCK3_MESH_MAX_VERTICES, sizeof *p->out);
    p->workers = workers;
    if (p->scratch == NULL || p->out == NULL) {
        SDL_Log("depth3: the block world's meshing space for %d workers could not be made", workers);
        SDL_free(p->scratch);
        SDL_free(p->out);
        p->scratch = NULL;
        p->out = NULL;
        p->workers = 0;
        return false;
    }
    return true;
}

Vec3 depth3_blocks_place(const struct Depth3BlockPass *p, const Depth3BlockMesh *m)
{
    /* In Sint64: a column far out (up to 2^27 columns) times 16 less an origin as far the other way passes Sint32. */
    return block3_origin_place(p->origin, (Sint64)m->cx * BLOCK3_EDGE, (Sint64)p->cfg.y_min + (Sint64)m->sy * BLOCK3_EDGE,
                               (Sint64)m->cz * BLOCK3_EDGE);
}

/* ---- The pool ---------------------------------------------------------------------------------------- */

static bool pool_used_at(const struct Depth3BlockPass *p, Uint32 b) { return (p->pool_bits[b >> 6] >> (b & 63u)) & 1u; }

static void pool_mark(struct Depth3BlockPass *p, Uint32 first, Uint32 count, bool used)
{
    for (Uint32 b = first; b < first + count; b++) {
        if (used) p->pool_bits[b >> 6] |= 1ull << (b & 63u);
        else p->pool_bits[b >> 6] &= ~(1ull << (b & 63u));
    }
    p->pool_used = used ? p->pool_used + count : p->pool_used - count;
}

/* The first run of 'count' free blocks (first fit), or -1 when none is long enough. Whole free words are
 * stepped over 64 blocks at a time. */
static Sint64 pool_find(const struct Depth3BlockPass *p, Uint32 count)
{
    Uint32 run = 0;
    for (Uint32 b = 0; b < p->pool_blocks;) {
        if ((b & 63u) == 0 && b + 64u <= p->pool_blocks && p->pool_bits[b >> 6] == 0) {
            run += 64u;
            b += 64u;
        } else if (pool_used_at(p, b)) {
            run = 0;
            b++;
        } else {
            run++;
            b++;
        }
        if (run >= count) return (Sint64)(b - run);
    }
    return -1;
}

/* ---- Meshes ----------------------------------------------------------------------------------------- */

/* Gives back section 'gsec''s mesh, if it has one: its blocks and its slot. */
void depth3_blocks_drop_mesh(struct Depth3BlockPass *p, Uint32 gsec)
{
    Depth3BlockSection *s = &p->sections[gsec];
    if (s->mesh < 0) return;
    Depth3BlockMesh *m = &p->meshes[s->mesh];
    pool_mark(p, m->first / (BLOCK3_POOL_BLOCK_BYTES / 8u), m->blocks, false);
    p->room_freed = true;
    m->live = false;
    p->free_meshes[p->free_count++] = (Uint32)s->mesh;
    p->live_meshes--;
    s->mesh = -1;
}

/* Section 'gsec' forgotten: no mesh, not waiting, never meshed. */
void depth3_blocks_forget(struct Depth3BlockPass *p, Uint32 gsec)
{
    depth3_blocks_drop_mesh(p, gsec);
    p->sections[gsec].hash = 0;
    p->sections[gsec].light_hash = 0;
    p->sections[gsec].pending = false;
    p->sections[gsec].refused = false;
}

/* Puts section 'gsec' on the list of sections to mesh (once). */
void depth3_blocks_pend(struct Depth3BlockPass *p, Uint32 gsec)
{
    if (p->sections[gsec].pending) return;
    p->sections[gsec].pending = true;
    p->pending[p->pending_count++] = gsec;
}

/* Every mesh dropped and every live section waiting again (a new grid, new flags, new kinds). */
static void drop_all(struct Depth3BlockPass *p)
{
    const Uint32 total = p->cfg.columns * p->cfg.sections;
    for (Uint32 i = 0; i < total; i++) depth3_blocks_forget(p, i);
    p->pending_count = 0;
    SDL_memset(p->col_live, 0, p->cfg.columns);   /* every live column is seen as new: all its sections wait */
    p->copy_count = 0;
}

/* ---- Meshing ---------------------------------------------------------------------------------------- */

/* A job: the mesher on its copy of the padded section (and its light), its vertices then copied out of the
 * worker's buffer into the job's own (grown as needed: SDL_realloc is safe on any thread), so the main thread
 * can take the jobs in a fixed order whatever order they finished in. */
static void mesh_job(void *data, int worker)
{
    Depth3BlockJob *j = data;
    struct Depth3BlockPass *p = j->pass;
    const int w = worker < 0 ? p->workers : SDL_min(worker, p->workers - 1);
    Block3MeshVertex *out = &p->out[(size_t)w * BLOCK3_MESH_MAX_VERTICES];
    const Block3MeshInput in = { .cells = j->cells, .light = j->lit ? j->light : NULL, .kinds = p->kinds,
                                 .kind_count = p->kind_count, .flags = p->mesh_flags };
    j->counts = block3_mesh_section(&in, out, &p->scratch[w]);
    const Uint32 count = block3_mesh_total(&j->counts) * 4u;
    j->made = true;
    if (count > j->cap) {
        Block3MeshVertex *grown = SDL_realloc(j->verts, count * sizeof *grown);
        if (grown == NULL) {
            j->made = false;
            return;
        }
        j->verts = grown;
        j->cap = count;
    }
    if (count > 0) SDL_memcpy(j->verts, out, count * sizeof *out);
}

/* Waits for this frame's 'n' jobs ONLY (the queue may be shared: another's long jobs are not waited for): each of
 * ours still waiting is taken back and meshed here (this thread works too), then the running ones are waited
 * for (a short sleep between looks: they take tens of microseconds to milliseconds), then their slots released. */
static void wait_own(struct Depth3BlockPass *p, Jobs *jobs, Uint32 n)
{
    for (Uint32 i = 0; i < n; i++) {
        Depth3BlockJob *j = &p->jobs[i];
        if (j->slot >= 0 && jobs_cancel(jobs, j->slot)) {
            j->slot = -1;
            mesh_job(j, -1);
        }
    }
    for (bool busy = true; busy;) {
        busy = false;
        for (Uint32 i = 0; i < n && !busy; i++) busy = p->jobs[i].slot >= 0 && jobs_state(jobs, p->jobs[i].slot) != JOB_DONE;
        if (busy) SDL_DelayNS(20000);
    }
    for (Uint32 i = 0; i < n; i++) {
        if (p->jobs[i].slot >= 0) jobs_release(jobs, p->jobs[i].slot);
    }
}

/* Up to sections_a_frame of the nearest waiting sections: copied out on this thread, meshed on 'jobs'
 * (waited for), or here. Returns how many. */
static Uint32 run_jobs(struct Depth3BlockPass *p, const Block3Grid *g, Jobs *jobs)
{
    const Uint32 n = SDL_min(p->pending_ready, p->config.sections_a_frame);
    for (Uint32 i = 0; i < n; i++) {
        Depth3BlockJob *j = &p->jobs[i];
        j->pass = p;
        j->gsec = p->pending[i];
        const Uint32 slot = j->gsec / p->cfg.sections, sy = j->gsec % p->cfg.sections;
        j->cx = p->col_cx[slot];
        j->cz = p->col_cz[slot];
        j->sy = (Sint32)sy;
        p->sections[j->gsec].pending = false;
        const Block3Near near = block3_near(g, j->cx, j->cz);
        j->hash = depth3_blocks_neighbourhood(g, &near, sy);
        block3_near_padded(g, &near, sy, j->cells);
        j->lit = p->light != NULL;
        j->light_hash = 0;
        if (j->lit) {   /* the light changes on ticks, on the main thread: copied here, as the cells */
            blocklight3_near_padded(p->light, &near, sy, j->light);
            j->light_hash = depth3_blocks_light_hash(j->light);
        }
        j->slot = jobs != NULL ? jobs_add(jobs, mesh_job, j) : -1;
        if (j->slot < 0) mesh_job(j, -1);   /* no queue, or every slot taken: here */
    }
    if (jobs != NULL) wait_own(p, jobs, n);
    SDL_memmove(p->pending, p->pending + n, (p->pending_count - n) * sizeof *p->pending);
    p->pending_count -= n;
    return n;
}

/* A free mesh slot, or -1 when every one is in use. */
static Sint32 new_slot(struct Depth3BlockPass *p)
{
    if (p->free_count > 0) return (Sint32)p->free_meshes[--p->free_count];
    if (p->mesh_high < p->config.max_meshes) return (Sint32)p->mesh_high++;
    return -1;
}

/* One finished job taken in: its range of the pool, its copy, its mesh. */
static void take_job(struct Depth3BlockPass *p, const Depth3BlockJob *j)
{
    Depth3BlockSection *s = &p->sections[j->gsec];
    if (!j->fits || !j->made) {   /* no room in this frame's upload: again next frame, the old mesh drawn meanwhile */
        depth3_blocks_pend(p, j->gsec);
        return;
    }
    const Uint32 quads = block3_mesh_total(&j->counts);
    s->hash = j->hash;
    s->light_hash = j->light_hash;
    s->refused = false;
    if (quads == 0) {
        depth3_blocks_drop_mesh(p, j->gsec);
        return;
    }
    const Uint32 bytes = quads * 4u * (Uint32)sizeof(Block3MeshVertex);
    const Uint32 blocks = (bytes + BLOCK3_POOL_BLOCK_BYTES - 1u) / BLOCK3_POOL_BLOCK_BYTES;
    const Sint64 first = pool_find(p, blocks);   /* found beside the old range: the old one stays if there is no room */
    Sint32 index = s->mesh;
    if (first >= 0 && index < 0) index = new_slot(p);
    if (first < 0 || index < 0) {   /* refused: the old mesh stays; tried again once blocks are given back */
        p->stats.refused++;
        s->refused = true;
        return;
    }
    Depth3BlockMesh *m = &p->meshes[index];
    if (s->mesh >= 0) {
        pool_mark(p, m->first / (BLOCK3_POOL_BLOCK_BYTES / 8u), m->blocks, false);   /* the old range given back */
    } else {
        p->live_meshes++;
    }
    pool_mark(p, (Uint32)first, blocks, true);
    const Uint32 generation = m->generation + 1u;
    *m = (Depth3BlockMesh){ .cx = j->cx, .cz = j->cz, .sy = j->sy, .gsec = j->gsec, .live = true, .blocks = blocks,
                            .first = (Uint32)first * (BLOCK3_POOL_BLOCK_BYTES / 8u), .generation = generation };
    for (int r = 0; r < BLOCK3_MESH_OUTPUTS; r++) {
        m->quads[r] = j->counts.quads[r];
        m->faces += j->counts.faces[r];
    }
    s->mesh = index;
    p->copies[p->copy_count++] = (Depth3BlockCopy){ .src = j->offset, .dst = (Uint32)first * BLOCK3_POOL_BLOCK_BYTES, .bytes = bytes };
    p->place_dirty[p->place_count++] = (Uint32)index;
}

/* Uploads made last frame that depth3_end never sent (it returned early): their transfer is gone, so their
 * meshes are not drawn and their sections are meshed again. */
static void recover_lost_uploads(struct Depth3BlockPass *p)
{
    for (Uint32 i = 0; i < p->place_count; i++) {
        Depth3BlockMesh *m = &p->meshes[p->place_dirty[i]];
        if (!m->live) continue;
        SDL_zeroa(m->quads);
        p->sections[m->gsec].hash = 0;
        depth3_blocks_pend(p, m->gsec);
    }
    p->copy_count = p->place_count = 0;
}


/* Every live section meshed again (new flags, new looks), each keeping its old mesh until then. */
static void remesh_all(struct Depth3BlockPass *p)
{
    if (p->sections == NULL) return;
    for (Uint32 slot = 0; slot < p->cfg.columns; slot++) {
        if (!p->col_live[slot]) continue;
        for (Uint32 sy = 0; sy < p->cfg.sections; sy++) {
            p->sections[slot * p->cfg.sections + sy].hash = 0;
            depth3_blocks_pend(p, slot * p->cfg.sections + sy);
        }
    }
}

/* The column slot that held column (cx, cz) at the last frame, or -1. */
static Sint32 slot_of(const struct Depth3BlockPass *p, Sint32 cx, Sint32 cz)
{
    if (p == NULL || p->col_live == NULL) return -1;
    for (Uint32 slot = 0; slot < p->cfg.columns; slot++) {
        if (p->col_live[slot] && p->col_cx[slot] == cx && p->col_cz[slot] == cz) return (Sint32)slot;
    }
    return -1;
}

/* ---- This frame's sections meshed and their uploads written ------------------------------------------ */

/* The meshing of a frame with sections waiting: the upload mapped, the jobs run and taken in, the places of
 * the meshes made (or of all, after the origin moved) written after their vertices. False (logged) if the
 * upload could not be mapped (nothing meshed: they wait). */
static bool mesh_frame(Depth3 *d, struct Depth3BlockPass *p, const Block3Grid *g, Jobs *jobs)
{
    p->upload_map = depth3_blocks_map_upload(d, p);
    if (p->upload_map == NULL) return false;
    const Uint64 t0 = SDL_GetPerformanceCounter();
    const Uint32 n = p->pending_ready > 0 && ensure_workers(p, jobs != NULL ? jobs_workers(jobs) : 0) ? run_jobs(p, g, jobs) : 0;
    p->stats.mesh_ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    /* The upload's budget given out in the jobs' order (nearest first): which sections wait a frame when it is
     * spent is the same on every run, whatever order the jobs finished in. */
    Uint32 used = 0;
    const Uint32 budget = p->config.upload_kilobytes * 1024u;
    for (Uint32 i = 0; i < n; i++) {
        Depth3BlockJob *j = &p->jobs[i];
        const Uint32 bytes = block3_mesh_total(&j->counts) * 4u * (Uint32)sizeof(Block3MeshVertex);
        j->fits = j->made && used + bytes <= budget;
        j->offset = used;
        if (j->fits && bytes > 0) {
            SDL_memcpy(p->upload_map + used, j->verts, bytes);
            used += bytes;
        }
        take_job(p, j);
    }
    p->stats.meshed = n;
    p->stats.meshed_ever += n;
    /* The places, after the vertices (room for every mesh's is kept beyond the vertices' budget). */
    float *places = (float *)(void *)(p->upload_map + used);
    const Uint32 count = p->place_all ? p->mesh_high : p->place_count;
    for (Uint32 i = 0; i < count; i++) {
        const Depth3BlockMesh *m = &p->meshes[p->place_all ? i : p->place_dirty[i]];
        const Vec3 at = depth3_blocks_place(p, m);
        places[i * 4 + 0] = at.x;
        places[i * 4 + 1] = at.y;
        places[i * 4 + 2] = at.z;
        places[i * 4 + 3] = 0.0f;
    }
    if (p->place_all) {   /* all of them in one copy */
        p->copies[p->copy_count++] = (Depth3BlockCopy){ .src = used, .dst = 0, .bytes = count * 16u, .places = true };
    } else {
        for (Uint32 i = 0; i < count; i++) {
            p->copies[p->copy_count++] = (Depth3BlockCopy){ .src = used + i * 16u, .dst = p->place_dirty[i] * 16u, .bytes = 16u, .places = true };
        }
    }
    depth3_blocks_unmap_upload(d, p);
    return true;
}

static struct Depth3BlockPass *ensure_pass(Depth3 *d)
{
    if (d->blocks == NULL) {
        d->blocks = SDL_calloc(1, sizeof *d->blocks);
        if (d->blocks == NULL) return NULL;
        d->blocks->config = depth3_blocks_config_default();
        d->blocks->sky_scale = 1.0f;
    }
    return d->blocks;
}

/* The pass ready for grid 'g' and its kinds: made anew for a new grid; every section meshed again for a new
 * kinds table. False when it cannot be made (logged once). */
static bool ready_for(Depth3 *d, struct Depth3BlockPass *p, const Block3Grid *g, const Block3Kind *kinds, Uint32 kind_count)
{
    const bool new_grid = p->sections == NULL || p->grid != g || p->grid_bytes != g->bytes ||
                          SDL_memcmp(&p->cfg, &g->cfg, sizeof p->cfg) != 0 || g->epoch < p->epoch_seen;
    if (new_grid) {
        if (p->sections != NULL) drop_all(p);
        if (!depth3_blocks_make(p, &g->cfg)) return false;
        p->grid = g;
        p->grid_bytes = g->bytes;
        p->epoch_seen = 0;
        p->light_world = 0;
    }
    if (p->kinds != kinds || p->kind_count != kind_count) {
        p->kinds = kinds;
        p->kind_count = kind_count;
        p->looks_stale = true;
        remesh_all(p);
    }
    return depth3_blocks_gpu_make(d, p);
}

bool depth3_blocks_draw(Depth3 *d, const Block3Grid *g, const Block3Kind *kinds, Uint32 kind_count, Vec3 focus, Jobs *jobs)
{
    if (d == NULL || g == NULL || kinds == NULL || kind_count == 0 || d->collecting || d->gpu == NULL || !d->in_frame ||
        g->magic != BLOCK3_MAGIC) {
        return false;
    }
    struct Depth3BlockPass *p = ensure_pass(d);
    if (p == NULL || p->failed) return false;
    if (!ready_for(d, p, g, kinds, kind_count)) {
        SDL_Log("depth3: the block world's pass could not be made; it is not drawn");
        p->failed = true;
        return false;
    }
    if (p->copy_count > 0 || p->place_count > 0) recover_lost_uploads(p);
    depth3_blocks_scan(p, g);
    depth3_blocks_sort(p, g, focus);
    p->stats.meshed = 0;
    p->stats.mesh_ms = 0.0;
    if ((p->pending_ready > 0 || p->place_all) && mesh_frame(d, p, g, jobs)) p->place_all = false;
    p->stats.pending = p->pending_count;
    p->focus = focus;
    p->active = true;
    return true;
}

/* ---- Settings and events ------------------------------------------------------------------------------ */

void depth3_blocks_set_config(Depth3 *d, const Depth3BlocksConfig *config)
{
    if (d == NULL || config == NULL) return;
    struct Depth3BlockPass *p = ensure_pass(d);
    if (p == NULL) return;
    const Depth3BlocksConfig c = clamp_config(*config);
    if (SDL_memcmp(&c, &p->config, sizeof c) == 0) return;
    depth3_blocks_gpu_release(d, p);   /* the pool's size may change: every object made again */
    depth3_blocks_free_cpu(p);
    p->sections = NULL;
    p->config = c;
    p->failed = false;
}

void depth3_blocks_set_mesh_flags(Depth3 *d, Uint32 flags)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p == NULL || p->mesh_flags == flags) return;
    p->mesh_flags = flags;
    remesh_all(p);
}

void depth3_blocks_set_wire(Depth3 *d, bool on)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p != NULL) p->wire = on;
}

void depth3_blocks_set_skip(Depth3 *d, Uint32 skip)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p != NULL) p->skip = skip;
}

void depth3_blocks_set_origin(Depth3 *d, Block3Pos origin)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p == NULL || (p->origin.x == origin.x && p->origin.y == origin.y && p->origin.z == origin.z)) return;
    p->origin = origin;
    p->place_all = true;   /* every section's place written again with its vertices' next upload (mesh_frame) */
}

void depth3_blocks_column_loaded(Depth3 *d, Sint32 cx, Sint32 cz)
{
    struct Depth3BlockPass *p = d != NULL ? d->blocks : NULL;
    if (p == NULL || p->sections == NULL) return;
    for (Sint32 dz = -1; dz <= 1; dz++) {   /* its neighbours' border sections read it: theirs too */
        for (Sint32 dx = -1; dx <= 1; dx++) {
            const Sint32 slot = slot_of(p, cx + dx, cz + dz);
            if (slot < 0) continue;
            for (Uint32 sy = 0; sy < p->cfg.sections; sy++) depth3_blocks_pend(p, (Uint32)slot * p->cfg.sections + sy);
        }
    }
}

void depth3_blocks_column_unloading(Depth3 *d, Sint32 cx, Sint32 cz)
{
    struct Depth3BlockPass *p = d != NULL ? d->blocks : NULL;
    const Sint32 slot = slot_of(p, cx, cz);
    if (slot < 0) return;
    for (Uint32 sy = 0; sy < p->cfg.sections; sy++) depth3_blocks_forget(p, (Uint32)slot * p->cfg.sections + sy);
    p->col_live[slot] = 0;
}

void depth3_blocks_light_changed(Depth3 *d, Sint32 cx, Sint32 sy, Sint32 cz)
{
    struct Depth3BlockPass *p = d != NULL ? d->blocks : NULL;
    const Sint32 slot = slot_of(p, cx, cz);
    if (slot < 0 || sy < 0 || (Uint32)sy >= p->cfg.sections) return;
    const Uint32 gsec = (Uint32)slot * p->cfg.sections + (Uint32)sy;
    p->sections[gsec].hash = 0;
    depth3_blocks_pend(p, gsec);
}

void depth3_blocks_kinds_changed(Depth3 *d)
{
    struct Depth3BlockPass *p = d != NULL ? d->blocks : NULL;
    if (p == NULL) return;
    p->looks_stale = true;
    remesh_all(p);
}

Depth3BlocksStats depth3_blocks_stats(const Depth3 *d)
{
    const Depth3BlocksStats none = { 0 };
    return d != NULL && d->blocks != NULL ? d->blocks->stats : none;
}

void depth3_blocks_release(Depth3 *d)
{
    if (d == NULL || d->blocks == NULL) return;
    depth3_blocks_gpu_release(d, d->blocks);
    depth3_blocks_free_cpu(d->blocks);
    SDL_free(d->blocks);
    d->blocks = NULL;
}

/* ---- Light, the hour, the ring ------------------------------------------------------------------------ */

void depth3_blocks_set_light(Depth3 *d, const BlockLight3 *light)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p == NULL || p->light == light) return;
    p->light = light;
    p->light_world = 0;
    remesh_all(p);   /* every face's light changes source */
}

void depth3_blocks_set_daylight(Depth3 *d, float daylight)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (p != NULL) p->sky_scale = SDL_clamp(daylight, 0.0f, 1.0f);
}

/* The ring's hooks (main thread, during block3_stream_step): 'whole' puts the column's and its neighbours'
 * sections on the list (they read its cells now), 'unloading' gives its meshes back. Neither holds anything that
 * reads the grid: the pass's jobs never outlive the depth3_blocks_draw that made them, so nothing is pinned. */
static void ring_whole(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    (void)g;
    (void)slot;
    const Depth3BlocksRing *r = user;
    depth3_blocks_column_loaded(r->d, cx, cz);
}

static void ring_unloading(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    (void)g;
    (void)slot;
    const Depth3BlocksRing *r = user;
    depth3_blocks_column_unloading(r->d, cx, cz);
}

bool depth3_blocks_stream_attach(Block3Stream *s, Depth3BlocksRing *ring, Depth3 *d)
{
    struct Depth3BlockPass *p = d != NULL ? ensure_pass(d) : NULL;
    if (s == NULL || ring == NULL || p == NULL) return false;
    ring->d = d;
    p->ring = true;
    return block3_stream_hook(s, &(Block3StreamHooks){ .user = ring, .whole = ring_whole, .unloading = ring_unloading });
}
