/* =============================================================================
 * render3d/flora3d.c: making the flora, streaming its cells, releasing it
 * (see render3d/flora3d.h)
 *
 * EACH UPDATE, IN ORDER:
 *   1. TAKE: finished jobs are taken: a wood or cover cell's items are
 *      already in its slot; a far cell's crowns are copied into a free room
 *      of the far pool (the smallest that holds them; a farther cell's room
 *      is taken back when none is free), at most upload_vertices an update.
 *   2. GATHER: for each layer, a walk out from the eye's cell across the
 *      faces, cell to neighbouring cell, while a cell's nearest point is
 *      within the layer's reach (its distance, its band and the
 *      hysteresis): the cells it wants, each with how near and how far it
 *      is, and a priority (nearer first, those in view before those behind).
 *   3. MATCH: a record (Flora3Cell) for every cell still wanted; the
 *      others are let go (a waiting job cancelled, a running one left to
 *      finish: its record is DYING until it is taken). A cell is ASKED FOR
 *      only within its reach without the hysteresis, so one at the edge is
 *      not let go and asked for again every frame.
 *   4. SUBMIT: the new cells, by priority, become records and jobs, while
 *      the flora has jobs, records and slots free (and with no queue, at
 *      most inline_builds of them are built here and now).
 *   5. ORDER: the records, nearest first, for the draw.
 * The update allocates nothing: the records, the index, the walk's lists
 * and the jobs' buffers are fixed arrays, in the Flora3 or its work area.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"

static const float CELL_MIN = 32.0f, CELL_MAX = 1024.0f;
static const float BEHIND = 3.0f;    /* a cell out of view waits as if this many times farther */
static const float THIN_LATE = 1.5f; /* a THIN cell waits as if this many times farther */
static const float EVICT = 1.25f;    /* a far cell's room is taken back for one at least this many times nearer */

Flora3Desc flora3_desc_default(void)
{
    return (Flora3Desc){
        .seed = 1u,
        .cell = 128.0f,
        .levels = { .near = 50.0f, .items = 350.0f, .full = 1100.0f, .far = 4500.0f, .cover = 25.0f, .band = 0.15f, .hysteresis = 0.1f },
        .thin_keep = 0.2f,
        .sink = 0.5f,
        .item_slots = 128,
        .cover_slots = 96,
        .far_big = 384,
        .far_small = 768,
        .upload_vertices = 120000,
        .max_copies = 16000,
        .inline_builds = 6,
    };
}

float flora3i_edge(const Flora3Levels *lv, Flora3Layer layer)
{
    switch (layer) {
    case FLORA3_LAYER_ITEMS: return lv->items;
    case FLORA3_LAYER_FULL:  return lv->full;
    case FLORA3_LAYER_THIN:  return lv->far;
    default:                 return lv->cover;
    }
}

/* ---- The index: key -> record ------------------------------------------------------- */

enum { INDEX_SIZE = FLORA3_MAX_CELLS * 2 };   /* a power of two: a slot is (hash & (size - 1)) */

static void index_rebuild(Flora3 *f)
{
    SDL_zeroa(f->index);
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) {
        if (f->cells[r].key == 0) continue;
        Uint32 s = (Uint32)flora3i_mix(f->cells[r].key) & (INDEX_SIZE - 1);
        while (f->index[s] != 0) s = (s + 1) & (INDEX_SIZE - 1);
        f->index[s] = (Uint16)(r + 1);
    }
}

int flora3i_find(const Flora3 *f, Uint64 key)
{
    Uint32 s = (Uint32)flora3i_mix(key) & (INDEX_SIZE - 1);
    while (f->index[s] != 0) {
        const int r = f->index[s] - 1;
        if (f->cells[r].key == key) return r;
        s = (s + 1) & (INDEX_SIZE - 1);
    }
    return -1;
}

/* ---- Making and releasing ------------------------------------------------------------- */

static bool desc_ok(const Flora3Desc *desc)
{
    const Flora3Levels *lv = &desc->levels;
    return desc->radius > 0.0 && desc->rule != NULL && desc->ground != NULL && desc->cell >= CELL_MIN && desc->cell <= CELL_MAX &&
           lv->near > 0.0f && lv->near < lv->items && lv->items < lv->full && lv->full < lv->far && lv->cover > 0.0f &&
           lv->band >= 0.0f && lv->band <= 1.0f && lv->hysteresis >= 0.0f && desc->thin_keep >= 0.05f && desc->thin_keep <= 1.0f &&
           desc->item_slots >= 1 && desc->item_slots <= FLORA3_MAX_ITEM_SLOTS && desc->cover_slots >= 1 &&
           desc->cover_slots <= FLORA3_MAX_COVER_SLOTS && desc->far_big >= 1 && desc->far_small >= 0 &&
           desc->far_big + desc->far_small <= FLORA3_MAX_ROOMS && desc->max_copies >= 0 && desc->inline_builds >= 1;
}

bool flora3_init(Flora3 *f, Depth3 *d, const Flora3Desc *desc)
{
    SDL_memset(f, 0, sizeof *f);
    if (d == NULL || desc == NULL || !desc_ok(desc)) {
        SDL_Log("flora3: bad desc (a radius, a rule and a ground; cell %.0f..%.0f m; levels rising; counts in range)", (double)CELL_MIN,
                (double)CELL_MAX);
        return false;
    }
    f->desc = *desc;
    for (int l = 0; l < FLORA3_LAYERS; l++) f->side[l] = flora3_cells_per_side(desc->radius, desc->cell, (Flora3Layer)l);
    flora3i_heights(f->height);
    f->scale = 1.0f;
    /* One allocation: the work area, then the item slots' items, then the cover slots'. */
    const size_t items = (size_t)desc->item_slots * FLORA3_CELL_ITEMS, cover = (size_t)desc->cover_slots * FLORA3_COVER_ITEMS;
    f->work = SDL_calloc(1, sizeof(Flora3Work) + (items + cover) * sizeof(Flora3Item));
    bool ok = f->work != NULL;
    if (ok) {
        f->work->items = (Flora3Item *)(f->work + 1);   /* just past the struct: the block was sized for it */
        f->work->cover = f->work->items + items;
        for (int j = 0; j < FLORA3_JOBS; j++) f->work->jobs[j].queue_slot = -1;
        ok = flora3i_make_meshes(f, d);
    }
    if (!ok) {
        SDL_Log("flora3: the flora could not be made (no memory, or the GPU refused)");
        flora3_release(f);
        return false;
    }
    f->made = true;
    return true;
}

/* Every job out of the queue: the waiting cancelled, the running finished. */
static void take_jobs_back(Flora3 *f)
{
    if (f->work == NULL) return;
    Jobs *q = f->desc.jobs;
    bool waited = false;
    for (int j = 0; j < FLORA3_JOBS; j++) {
        Flora3Job *job = &f->work->jobs[j];
        if (!job->active || job->queue_slot < 0) continue;
        if (!jobs_cancel(q, job->queue_slot)) {
            if (!waited) jobs_wait(q);   /* every running job finishes (other users' too: a few milliseconds) */
            waited = true;
            jobs_release(q, job->queue_slot);
        }
        job->active = false;
        job->queue_slot = -1;
    }
}

void flora3_release(Flora3 *f)
{
    take_jobs_back(f);   /* first: a running job writes into the work area */
    for (int k = 0; k < FLORA3_KINDS; k++) {
        for (int v = 0; v < FLORA3_VARIANTS; v++) {
            depth3_mesh_release(&f->mesh[k][v][0]);
            depth3_mesh_release(&f->mesh[k][v][1]);
        }
    }
    for (int r = 0; r < FLORA3_MAX_ROOMS; r++) depth3_mesh_release(&f->rooms[r].mesh);   /* safe on rooms never made */
    depth3_indices_release(&f->numbers[0]);   /* after every room drawn through them */
    depth3_indices_release(&f->numbers[1]);
    SDL_free(f->work);
    SDL_memset(f, 0, sizeof *f);
}

/* ---- Records and slots ------------------------------------------------------------------ */

/* Frees record r and what it holds. */
static void free_record(Flora3 *f, int r)
{
    Flora3Cell *c = &f->cells[r];
    if (c->slot >= 0) {
        if (c->layer == FLORA3_LAYER_ITEMS) f->work->item_used[c->slot] = 0;
        else if (c->layer == FLORA3_LAYER_COVER) f->work->cover_used[c->slot] = 0;
        else f->rooms[c->slot].cell = -1;
    }
    SDL_zerop(c);
    c->slot = -1;
    c->job = -1;
}

/* A free item slot ('used' of 'count'), taken; -1 when none. */
static int take_slot(Uint8 *used, int count)
{
    for (int s = 0; s < count; s++) {
        if (!used[s]) {
            used[s] = 1;
            return s;
        }
    }
    return -1;
}

/* A slot of 'layer' (ITEMS or COVER) for a cell 'near' away (scaled):
 * a free one, else the one of the farthest built cell of that layer, if it
 * is much farther (that cell is let go: asked for again when it is
 * nearer). -1 when none. */
static int take_or_evict_slot(Flora3 *f, Flora3Layer layer, float near)
{
    Flora3Work *w = f->work;
    const bool items = layer == FLORA3_LAYER_ITEMS;
    const int s = take_slot(items ? w->item_used : w->cover_used, items ? f->desc.item_slots : f->desc.cover_slots);
    if (s >= 0) return s;
    int victim = -1;
    float farthest = near * EVICT;
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) {
        const Flora3Cell *c = &f->cells[r];
        if (c->key == 0 || c->layer != layer || c->state != FLORA3_CELL_READY || c->near <= farthest) continue;
        farthest = c->near;
        victim = r;
    }
    if (victim < 0) return -1;
    const int slot = f->cells[victim].slot;
    free_record(f, victim);   /* gives the slot back ... */
    (items ? w->item_used : w->cover_used)[slot] = 1;   /* ... and it is taken at once */
    return slot;
}

/* A free room for 'trees' crowns given to record r: the smallest that
 * holds them, else one taken back from a cell much farther; -1 when none. */
static int take_room(Flora3 *f, int trees, int r)
{
    const int rooms = f->desc.far_big + f->desc.far_small;
    int best = -1;
    for (int k = 0; k < rooms; k++) {
        const Flora3Room *room = &f->rooms[k];
        if (room->cell >= 0 || (!room->big && trees > FLORA3_ROOM_SMALL)) continue;
        if (best < 0 || (f->rooms[best].big && !room->big)) best = k;
    }
    if (best < 0) {   /* none free: the farthest cell holding a room that fits, if it is much farther */
        float farthest = f->cells[r].near * EVICT;
        for (int k = 0; k < rooms; k++) {
            const Flora3Room *room = &f->rooms[k];
            if (room->cell < 0 || (!room->big && trees > FLORA3_ROOM_SMALL) || f->cells[room->cell].near <= farthest) continue;
            farthest = f->cells[room->cell].near;
            best = k;
        }
        if (best < 0) return -1;
        Flora3Cell *victim = &f->cells[f->rooms[best].cell];
        victim->slot = -1;
        victim->count = 0;
        victim->state = FLORA3_CELL_STARVED;   /* built again when a room is free */
    }
    f->rooms[best].cell = r;
    return best;
}

/* ---- Jobs ----------------------------------------------------------------------------- */

/* Where the items of a built cell stand: their mean height above its
 * origin (along its up), and the sphere round them all. */
static void measure(Flora3Job *j, const Flora3Item *items, int count, float corner)
{
    const Vec3 up = dvec3_to_vec3(dvec3_normalise(j->origin, dvec3(0.0, 1.0, 0.0)));
    float sum = 0.0f, lo = 0.0f, hi = 0.0f;
    for (int i = 0; i < count; i++) {
        const float h = vec3_dot(items[i].pos, up), top = h + j->height[items[i].kind] * items[i].scale;
        sum += h;
        lo = i == 0 ? h : SDL_min(lo, h);
        hi = i == 0 ? top : SDL_max(hi, top);
    }
    j->lift = count > 0 ? sum / (float)count : 0.0f;
    const float tall = SDL_max(hi - j->lift, j->lift - lo);
    j->radius = SDL_sqrtf(corner * corner + tall * tall);
}

/* A job's work (a JobFn): its cell placed and, for a far cell, its crowns
 * written. Reads only the job, the flora's desc and heights (fixed while
 * the flora is made) and what the desc's callbacks read. */
static void run_job(void *data, int worker)
{
    (void)worker;   /* no scratch a worker: each job has its own buffers */
    Flora3Job *j = data;
    const Flora3Layer layer = flora3i_key_split(j->key).layer;
    const float corner = j->radius;   /* handed in: the cell's corner distance */
    j->dropped = 0;
    j->trees = 0;
    j->item_count = flora3_place(j->desc, j->key, j->keep, j->items, j->item_room, &j->origin, &j->dropped);
    if (layer == FLORA3_LAYER_FULL || layer == FLORA3_LAYER_THIN) {
        const float grow = layer == FLORA3_LAYER_THIN ? SDL_clamp(0.8f / SDL_sqrtf(j->keep), 1.0f, 3.0f) : 1.0f;
        j->trees = flora3i_crowns(j->items, j->item_count, vec3(0.0f, 0.0f, 0.0f), grow, j->height, j->vertices, 0, FLORA3_ROOM_BIG);
    }
    measure(j, j->items, j->item_count, corner);
}

/* True when job 'job' has finished. */
static bool job_done(const Flora3 *f, const Flora3Job *job)
{
    return job->queue_slot >= 0 ? jobs_state(f->desc.jobs, job->queue_slot) == JOB_DONE : job->done;
}

/* Gives job 'job' back (its queue slot released). */
static void job_free(Flora3 *f, Flora3Job *job)
{
    if (job->queue_slot >= 0) jobs_release(f->desc.jobs, job->queue_slot);
    job->queue_slot = -1;
    job->active = false;
    job->done = false;
}

/* A far cell's crowns into a room (padded to the room's whole size with
 * flattened crowns); false (nothing changed) when no room is free or the
 * upload failed. */
static bool upload(Flora3 *f, Depth3 *d, int r, Flora3Job *job)
{
    const int room = take_room(f, job->trees, r);
    if (room < 0) return false;
    Flora3Room *rm = &f->rooms[room];
    const int whole = (rm->big ? FLORA3_ROOM_BIG : FLORA3_ROOM_SMALL) * FLORA3_PROXY_VERTICES;
    for (int v = job->trees * FLORA3_PROXY_VERTICES; v < whole; v++) job->vertices[v] = job->vertices[0];   /* a point: no area */
    if (!depth3_mesh_refill(&rm->mesh, d, job->vertices, (Uint32)whole)) {
        rm->cell = -1;
        return false;
    }
    f->cells[r].slot = room;
    return true;
}

/* 1. TAKE: the finished jobs' cells become ready. */
static void take_finished(Flora3 *f, Depth3 *d)
{
    int vertices = 0;
    for (int j = 0; j < FLORA3_JOBS; j++) {
        Flora3Job *job = &f->work->jobs[j];
        if (!job->active || !job_done(f, job)) continue;
        Flora3Cell *c = &f->cells[job->cell];
        if (c->state == FLORA3_CELL_DYING) {
            job_free(f, job);
            free_record(f, job->cell);
            continue;
        }
        const bool far = c->layer == FLORA3_LAYER_FULL || c->layer == FLORA3_LAYER_THIN;
        if (far && job->trees > 0 && vertices > 0 && vertices + job->trees * FLORA3_PROXY_VERTICES > f->desc.upload_vertices) continue;
        f->stats.items_dropped += job->dropped;
        c->origin = job->origin;
        c->up = dvec3_to_vec3(dvec3_normalise(job->origin, dvec3(0.0, 1.0, 0.0)));
        c->lift = job->lift;
        c->radius = job->radius;
        c->count = far ? job->trees : job->item_count;
        c->state = FLORA3_CELL_READY;
        if (far && job->trees > 0) {
            if (upload(f, d, job->cell, job)) {
                vertices += job->trees * FLORA3_PROXY_VERTICES;
                f->stats.uploaded++;
            } else {
                c->state = FLORA3_CELL_STARVED;
                c->count = 0;
            }
        }
        c->job = -1;
        f->stats.built++;
        job_free(f, job);
    }
}

/* ---- The walk round the eye ---------------------------------------------------------------- */

/* Marks 'key' seen; false when it was already. */
static bool see(Flora3Work *w, Uint64 key)
{
    Uint32 s = (Uint32)flora3i_mix(key) & (FLORA3_SEEN - 1);
    while (w->seen[s] != 0) {
        if (w->seen[s] == key) return false;
        s = (s + 1) & (FLORA3_SEEN - 1);
    }
    w->seen[s] = key;
    return true;
}

/* 2. GATHER, one layer: the cells within 'reach' metres of the eye, walked
 * out from the eye's own cell. 'ground' is the ground's radius under the
 * eye: the cells are taken to lie at it until they are built. */
static void gather_layer(Flora3 *f, const Flora3View *v, Flora3Layer layer, double reach, double ground, float cos_cone)
{
    Flora3Work *w = f->work;
    const DVec3 eye = v->eye, eye_dir = dvec3_normalise(eye, dvec3(0.0, 1.0, 0.0));
    int head = 0, tail = 0;
    const Uint64 start = flora3_cell_at(f->desc.radius, f->desc.cell, layer, eye_dir);
    if (!see(w, start)) return;
    w->queue[tail++] = start;
    while (head < tail && w->want_count < FLORA3_MAX_CELLS) {
        const Uint64 key = w->queue[head++];
        double corner;
        const DVec3 mid = flora3_cell_middle(f->desc.radius, f->desc.cell, key, &corner);
        const DVec3 to = dvec3_sub(dvec3_scale(mid, ground), eye);
        const double dist = dvec3_length(to);
        const double near = SDL_max(dist - corner, 0.0);
        if (near > reach && key != start) continue;
        const bool in_view = v->cone <= 0.0f || dist <= corner || dvec3_dot(to, v->forward) >= dist * (double)cos_cone - corner;
        w->want[w->want_count++] = (Flora3Want){
            .key = key, .near = (float)near * f->scale, .far = (float)(dist + corner) * f->scale,
            .priority = (float)near * (in_view ? 1.0f : BEHIND) * (layer == FLORA3_LAYER_THIN ? THIN_LATE : 1.0f),
        };
        const Flora3Key k = flora3i_key_split(key);
        static const int STEP[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int s = 0; s < 4; s++) {
            const Uint64 n = flora3i_neighbour(&f->desc, f->side, k, STEP[s][0], STEP[s][1]);
            if (tail < FLORA3_MAX_CELLS && see(w, n)) w->queue[tail++] = n;
        }
    }
}

/* Sorts the wants, lowest priority number first. */
static int by_priority(const void *a, const void *b)
{
    const float pa = ((const Flora3Want *)a)->priority, pb = ((const Flora3Want *)b)->priority;
    return (pa > pb) - (pa < pb);
}

/* 2. GATHER: every layer's wanted cells, sorted by priority. */
static void gather(Flora3 *f, const Flora3View *v)
{
    Flora3Work *w = f->work;
    w->want_count = 0;
    SDL_zeroa(w->seen);
    const DVec3 eye_dir = dvec3_normalise(v->eye, dvec3(0.0, 1.0, 0.0));
    const double ground = f->desc.ground(f->desc.ground_ctx, eye_dir);
    const float cos_cone = SDL_cosf(SDL_min(v->cone, 3.0f));
    const Flora3Levels *lv = &f->desc.levels;
    /* The nearest layers first: if the list ever fills, the farthest go without. */
    static const Flora3Layer ORDER[FLORA3_LAYERS] = { FLORA3_LAYER_COVER, FLORA3_LAYER_ITEMS, FLORA3_LAYER_FULL, FLORA3_LAYER_THIN };
    for (int l = 0; l < FLORA3_LAYERS; l++) {
        const double reach = (double)(flora3i_edge(lv, ORDER[l]) * (1.0f + lv->band) * (1.0f + lv->hysteresis) / f->scale);
        gather_layer(f, v, ORDER[l], reach, ground, cos_cone);
    }
    sort_array(w->want, (size_t)w->want_count, sizeof w->want[0], by_priority);
}

/* 3. MATCH: the records still wanted, the others let go, the new ones listed. */
static void match(Flora3 *f)
{
    Flora3Work *w = f->work;
    index_rebuild(f);
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) f->cells[r].wanted = false;
    w->fresh_count = 0;
    const Flora3Levels *lv = &f->desc.levels;
    for (int i = 0; i < w->want_count; i++) {
        const Flora3Want *want = &w->want[i];
        const int r = flora3i_find(f, want->key);
        if (r >= 0 && f->cells[r].state != FLORA3_CELL_DYING) {
            f->cells[r].wanted = true;
            f->cells[r].near = want->near;
            f->cells[r].far = want->far;
        } else if (r < 0 && want->near <= flora3i_edge(lv, flora3i_key_split(want->key).layer) * (1.0f + lv->band)) {
            w->fresh[w->fresh_count++] = (Uint16)i;   /* asked for only inside the reach without the hysteresis */
        }
    }
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) {
        Flora3Cell *c = &f->cells[r];
        if (c->key == 0 || c->wanted || c->state == FLORA3_CELL_DYING) continue;
        if (c->job < 0) {
            free_record(f, r);
            continue;
        }
        Flora3Job *job = &w->jobs[c->job];
        if (job->queue_slot >= 0 && jobs_cancel(f->desc.jobs, job->queue_slot)) {   /* still waiting: it never runs */
            job->queue_slot = -1;
            job->active = false;
            free_record(f, r);
        } else {
            c->state = FLORA3_CELL_DYING;   /* running or done: freed when taken */
        }
    }
}

/* ---- Submitting ---------------------------------------------------------------------------- */

/* A free job, or -1. */
static int free_job(const Flora3 *f)
{
    for (int j = 0; j < FLORA3_JOBS; j++) {
        if (!f->work->jobs[j].active) return j;
    }
    return -1;
}

/* Starts job 'j' building record r: on the queue, or here with none.
 * False (nothing started) when the queue is full. */
static bool start_job(Flora3 *f, int j, int r)
{
    Flora3Work *w = f->work;
    Flora3Cell *c = &f->cells[r];
    Flora3Job *job = &w->jobs[j];
    const Flora3Layer layer = (Flora3Layer)c->layer;
    double corner;
    (void)flora3_cell_middle(f->desc.radius, f->desc.cell, c->key, &corner);
    *job = (Flora3Job){
        .active = true, .queue_slot = -1, .cell = r, .key = c->key, .desc = &f->desc, .height = f->height,
        .keep = layer == FLORA3_LAYER_THIN ? f->desc.thin_keep : 1.0f, .radius = (float)corner, .vertices = w->vertices[j],
    };
    if (layer == FLORA3_LAYER_ITEMS) {
        job->items = w->items + (size_t)c->slot * FLORA3_CELL_ITEMS;
        job->item_room = FLORA3_CELL_ITEMS;
    } else if (layer == FLORA3_LAYER_COVER) {
        job->items = w->cover + (size_t)c->slot * FLORA3_COVER_ITEMS;
        job->item_room = FLORA3_COVER_ITEMS;
    } else {
        job->items = w->scratch[j];
        job->item_room = FLORA3_SCRATCH_ITEMS;
    }
    if (f->desc.jobs != NULL && jobs_workers(f->desc.jobs) > 0) {
        job->queue_slot = jobs_add(f->desc.jobs, run_job, job);
        if (job->queue_slot < 0) {
            job->active = false;
            return false;
        }
    } else {
        run_job(job, 0);
        job->done = true;
    }
    c->job = (Sint16)j;
    c->state = FLORA3_CELL_BUILDING;
    return true;
}

/* A free record, from 'cursor' on; -1 when none. */
static int free_record_at(const Flora3 *f, int *cursor)
{
    for (; *cursor < FLORA3_MAX_CELLS; (*cursor)++) {
        if (f->cells[*cursor].key == 0) return (*cursor)++;
    }
    return -1;
}

/* How many far rooms are free. */
static int rooms_free(const Flora3 *f)
{
    int n = 0;
    for (int k = 0; k < f->desc.far_big + f->desc.far_small; k++) n += f->rooms[k].cell < 0 ? 1 : 0;
    return n;
}

/* 4. SUBMIT: the new cells by priority, then cells left without a room. */
static void submit(Flora3 *f)
{
    Flora3Work *w = f->work;
    const bool inline_only = f->desc.jobs == NULL || jobs_workers(f->desc.jobs) == 0;
    int budget = inline_only ? f->desc.inline_builds : FLORA3_JOBS, cursor = 0;
    for (int i = 0; i < w->fresh_count && budget > 0; i++) {
        const Flora3Want *want = &w->want[w->fresh[i]];
        const Flora3Layer layer = flora3i_key_split(want->key).layer;
        int slot = -1;
        if (layer == FLORA3_LAYER_ITEMS || layer == FLORA3_LAYER_COVER) slot = take_or_evict_slot(f, layer, want->near);
        if ((layer == FLORA3_LAYER_ITEMS || layer == FLORA3_LAYER_COVER) && slot < 0) continue;   /* the nearer ones have them */
        const int j = free_job(f), r = j < 0 ? -1 : free_record_at(f, &cursor);
        if (r < 0) {
            if (slot >= 0) (layer == FLORA3_LAYER_ITEMS ? w->item_used : w->cover_used)[slot] = 0;
            break;
        }
        f->cells[r] = (Flora3Cell){ .key = want->key, .layer = (Uint8)layer, .wanted = true, .job = -1, .slot = slot,
                                    .near = want->near, .far = want->far };
        if (!start_job(f, j, r)) {
            free_record(f, r);
            break;
        }
        budget--;
    }
    int free_rooms = rooms_free(f);   /* a starved cell is built again only while a room waits for it */
    for (int r = 0; r < FLORA3_MAX_CELLS && budget > 0 && free_rooms > 0; r++) {
        Flora3Cell *c = &f->cells[r];
        if (c->key == 0 || c->state != FLORA3_CELL_STARVED || !c->wanted) continue;
        const int j = free_job(f);
        if (j < 0 || !start_job(f, j, r)) break;
        budget--;
        free_rooms--;
    }
}

/* Sorts records, nearest first. */
static int by_near(const void *a, const void *b)
{
    const float na = ((const Flora3Near *)a)->near, nb = ((const Flora3Near *)b)->near;
    return (na > nb) - (na < nb);
}

/* 5. ORDER, and the stats. */
static void order_and_count(Flora3 *f)
{
    Flora3Work *w = f->work;
    Flora3Stats *st = &f->stats;
    SDL_zeroa(st->cells);
    SDL_zeroa(st->ready);
    st->rooms_used[0] = st->rooms_used[1] = st->starved = st->jobs_pending = 0;
    int n = 0;
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) {
        const Flora3Cell *c = &f->cells[r];
        if (c->key == 0) continue;
        st->cells[c->layer]++;
        if (c->state == FLORA3_CELL_READY) st->ready[c->layer]++;
        if (c->state == FLORA3_CELL_STARVED) st->starved++;
        if (c->state == FLORA3_CELL_READY && c->slot >= 0 && (c->layer == FLORA3_LAYER_FULL || c->layer == FLORA3_LAYER_THIN)) {
            st->rooms_used[f->rooms[c->slot].big ? 0 : 1]++;
        }
        w->sorting[n++] = (Flora3Near){ .near = c->near, .cell = (Uint16)r };
    }
    for (int j = 0; j < FLORA3_JOBS; j++) st->jobs_pending += w->jobs[j].active ? 1 : 0;
    sort_array(w->sorting, (size_t)n, sizeof w->sorting[0], by_near);
    for (int i = 0; i < n; i++) f->order[i] = w->sorting[i].cell;
    f->order_count = n;
}

void flora3_update(Flora3 *f, Depth3 *d, const Flora3View *v)
{
    if (!f->made || v == NULL) return;
    f->frame++;
    f->view = *v;
    f->view.forward = dvec3_normalise(v->forward, dvec3(0.0, 0.0, 1.0));
    f->scale = v->pixels > 0.0f ? FLORA3_REFERENCE_PIXELS / v->pixels : 1.0f;
    f->stats.built = f->stats.uploaded = 0;
    take_finished(f, d);
    gather(f, &f->view);
    match(f);
    submit(f);
    take_finished(f, d);   /* the ones built inline just now */
    index_rebuild(f);      /* the draw looks cells up */
    order_and_count(f);
}

void flora3_settle(Flora3 *f, Depth3 *d, const Flora3View *v, int most)
{
    for (int i = 0; i < most && f->made; i++) {
        flora3_update(f, d, v);
        if (f->stats.jobs_pending == 0 && f->work->fresh_count == 0) return;
        if (f->desc.jobs != NULL) jobs_wait(f->desc.jobs);
    }
}
