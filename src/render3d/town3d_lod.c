/* =============================================================================
 * render3d/town3d_lod.c: the town's UPDATE: which chunks are open, which
 * buildings have a NEAR mesh, the jobs that build them, the uploads, the
 * lamps lit (see render3d/town3d.h, section 3)
 *
 * ONE UPDATE, IN ORDER:
 *   1. collect: the town's jobs the queue has finished become READY (their
 *      queue slots released at once: the output is in the town's work area);
 *   2. distances: every chunk's from the eye (to its box), scaled to the
 *      reference pixels;
 *   3. chunks: those town3_level_choose keeps at MID or finer, nearest
 *      first, while the MID pool can hold all their buildings, are WANTED
 *      open; open chunks not wanted close (their slots given back), wanted
 *      closed ones open (a MID slot taken for each of their buildings: the
 *      chunk is OPENING until every one is filled);
 *   4. buildings: in the open chunks, those town3_level_choose puts at NEAR,
 *      nearest first, while the NEAR pool can hold them, get a NEAR slot;
 *      the others give theirs back;
 *   5. dispatch: each slot not yet filled and not in a job gets a job,
 *      nearest (and what is ahead) first, while the town has free jobs and
 *      the queue takes them; with no worker threads a job is built right
 *      there, at most an upload budget's worth;
 *   6. install: the READY jobs, nearest first, refill their slots' meshes,
 *      at most desc.upload_vertices (one always may); a job whose building
 *      gave its slot back meanwhile (its stamp changed) is dropped;
 *   7. the lamps lit: the desc.lights nearest; then the stats.
 *
 * THE POOLS' ROOMS come in TOWN3_CLASSES sizes (most small, a few large:
 * most buildings' meshes are small, a terrace's or a works' large). Every
 * building's mesh sizes are known from town3_init, so a slot is taken
 * BEFORE its mesh is built, of the smallest class that holds it, and a
 * pool is never overrun: a chunk opens (a building gets a NEAR slot) only
 * when the slots it needs are free. "Can the pool hold these?" is the
 * nested-sizes test: for each class, what needs that class or a larger one
 * is no more than the slots of that class and larger.
 * ============================================================================= */

#include "render3d/town3d_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"
#include "render3d/depth3d_lights.h"

/* The rooms of each pool's classes, vertices (multiples of 3: whole
 * triangles), and the share of its slots each class gets (32nds; the last
 * class, the rest). Measured on a town of 2000 lots: 94 % of the
 * buildings' NEAR meshes fit 9,216 vertices and their MID meshes 576; a
 * terraced row, a parade or a block of flats needs the middle class; a
 * works or a school the largest. */
static const int ROOMS[TOWN3_POOLS][TOWN3_CLASSES] = {
    { 9216, 24576, BUILDING3_NEAR_BUDGET },
    { 576, 2304, BUILDING3_MID_BUDGET },
};
static const int SHARES[TOWN3_POOLS][TOWN3_CLASSES - 1] = { { 26, 5 }, { 28, 3 } };
static const float BEHIND = 2.0f;   /* a job for what is behind the eye waits as if this many times as far */

int town3_class_room(int pool, int c)
{
    return ROOMS[pool][c];
}

int town3_class_slots(int pool, int slots, int c)
{
    const int a = slots * SHARES[pool][0] / 32, b = slots * SHARES[pool][1] / 32;
    return c == 0 ? a : (c == 1 ? b : slots - a - b);
}

int town3_class_of(int pool, int vertices)
{
    for (int c = 0; c < TOWN3_CLASSES - 1; c++) {
        if (vertices <= ROOMS[pool][c]) return c;
    }
    return TOWN3_CLASSES - 1;
}

Building3Level town3_level_choose(Building3Level current, float distance, const Town3Levels *lv)
{
    const float keep = 1.0f + SDL_max(lv->hysteresis, 0.0f);
    const float near_to = current == BUILDING3_NEAR ? lv->near * keep : lv->near;
    if (distance < near_to) return BUILDING3_NEAR;
    const float mid_to = current != BUILDING3_FAR ? lv->mid * keep : lv->mid;
    return distance < mid_to ? BUILDING3_MID : BUILDING3_FAR;
}

/* ---- Pools ------------------------------------------------------------------------- */

static Town3Slot *pool_slots(Town3 *t, int pool, int *count)
{
    *count = pool == TOWN3_POOL_NEAR ? t->desc.near_slots : t->desc.mid_slots;
    return pool == TOWN3_POOL_NEAR ? t->near : t->mid;
}

/* True when slots holding 'need' (per class: what needs that class at the
 * least) fit a pool of 'slots' (the nested-sizes test above). */
static bool pool_holds(int pool, int slots, const int need[TOWN3_CLASSES])
{
    int wanted = 0, have = 0;
    for (int c = TOWN3_CLASSES - 1; c >= 0; c--) {
        wanted += need[c];
        have += town3_class_slots(pool, slots, c);
        if (wanted > have) return false;
    }
    return true;
}

/* Gives building b's slot of 'pool' back (its job, if waiting, cancelled). */
static void give_back(Town3 *t, int b, int pool)
{
    Town3Place *p = &t->place[b];
    if (p->slot[pool] < 0) return;
    int count;
    Town3Slot *slots = pool_slots(t, pool, &count);
    slots[p->slot[pool]].building = -1;
    p->slot[pool] = -1;
    p->ready[pool] = false;
    p->stamp++;   /* a job still running for it will be dropped */
    if (!p->in_job[pool] || t->desc.jobs == NULL) return;
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) {
        Town3Job *job = &t->work->jobs[j];
        if (job->state != TOWN3_JOB_QUEUED || job->building != b || job->pool != pool) continue;
        if (jobs_cancel(t->desc.jobs, job->slot)) {
            job->state = TOWN3_JOB_FREE;
            job->slot = -1;
            p->in_job[pool] = false;
        }
    }
}

/* Takes a slot of 'pool' for building b: the smallest class that holds its
 * mesh and has one free. False when none. A mesh of fewer than 3 vertices
 * (a building with nothing to draw at that level) is ready at once. */
static bool take(Town3 *t, int b, int pool)
{
    Town3Place *p = &t->place[b];
    const int level = pool == TOWN3_POOL_NEAR ? BUILDING3_NEAR : BUILDING3_MID;
    int count, first = 0;
    Town3Slot *slots = pool_slots(t, pool, &count);
    const int need = town3_class_of(pool, p->size[level]);
    for (int c = 0; c < TOWN3_CLASSES; c++) {
        const int n = town3_class_slots(pool, count, c);
        for (int s = first; c >= need && s < first + n; s++) {
            if (slots[s].building >= 0) continue;
            slots[s].building = b;
            p->slot[pool] = s;
            p->ready[pool] = p->size[level] < 3;
            return true;
        }
        first += n;
    }
    return false;
}

/* ---- Distances ----------------------------------------------------------------------- */

/* From the eye to the box (lo, hi), metres. */
static float box_distance(Vec3 eye, Vec3 lo, Vec3 hi)
{
    const float dx = SDL_max(SDL_max(lo.x - eye.x, eye.x - hi.x), 0.0f);
    const float dy = SDL_max(SDL_max(lo.y - eye.y, eye.y - hi.y), 0.0f);
    const float dz = SDL_max(SDL_max(lo.z - eye.z, eye.z - hi.z), 0.0f);
    return SDL_sqrtf(dx * dx + dy * dy + dz * dz);
}

/* From the eye to building b (an upright cylinder round it), metres. */
static float building_distance(const Town3 *t, const Town3Place *p)
{
    const Vec3 e = t->eye;
    const float floor_y = -town3_drop_at(t->desc.drop, p->cx, p->cz);
    const float across = SDL_max(SDL_sqrtf((e.x - p->cx) * (e.x - p->cx) + (e.z - p->cz) * (e.z - p->cz)) - p->radius, 0.0f);
    const float up = e.y > floor_y + p->top ? e.y - floor_y - p->top : (e.y < floor_y ? floor_y - e.y : 0.0f);
    return SDL_sqrtf(across * across + up * up);
}

static int compare_keys(const void *a, const void *b)
{
    const Town3Key *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->id < y->id ? -1 : (x->id > y->id ? 1 : 0);   /* equal distances: by number, the same every time */
}

/* ---- Steps 1, 3 and 4: jobs collected, chunks opened, NEAR slots ---------------------- */

/* Step 1: the town's QUEUED jobs that are DONE become READY. */
static void collect(Town3 *t)
{
    Jobs *q = t->desc.jobs;
    if (q == NULL) return;
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) {
        Town3Job *job = &t->work->jobs[j];
        if (job->state != TOWN3_JOB_QUEUED) continue;
        const JobState st = jobs_state(q, job->slot);
        if (st == JOB_DONE) {
            jobs_release(q, job->slot);   /* DONE: the worker's writes to the output are visible now */
            job->state = TOWN3_JOB_READY;
            job->slot = -1;
        } else if (st == JOB_FREE) {   /* the queue was shut down under the town: the job is lost */
            job->state = TOWN3_JOB_FREE;
            job->slot = -1;
            t->place[job->building].in_job[job->pool] = false;
        }
    }
}

/* Closes chunk c: its buildings' slots go back; its FAR mesh is drawn again. */
static void close_chunk(Town3 *t, int c)
{
    Town3Chunk *ch = &t->chunks[c];
    for (int k = ch->first; k < ch->first + ch->count; k++) {
        give_back(t, t->order[k], TOWN3_POOL_NEAR);
        give_back(t, t->order[k], TOWN3_POOL_MID);
    }
    ch->state = TOWN3_CLOSED;
    ch->missing = 0;
}

/* Opens chunk c: a MID slot for each of its buildings (all or none). */
static bool open_chunk(Town3 *t, int c)
{
    Town3Chunk *ch = &t->chunks[c];
    ch->missing = 0;
    for (int k = ch->first; k < ch->first + ch->count; k++) {
        const int b = t->order[k];
        if (!take(t, b, TOWN3_POOL_MID)) {
            close_chunk(t, c);   /* the slots it took go back */
            return false;
        }
        ch->missing += t->place[b].ready[TOWN3_POOL_MID] ? 0 : 1;
    }
    ch->state = ch->missing == 0 ? TOWN3_OPEN : TOWN3_OPENING;
    return true;
}

/* Step 3: the chunks to open, nearest first while the MID pool holds them. */
static void choose_chunks(Town3 *t)
{
    Town3Key *keys = t->work->keys;
    int n = 0;
    const float favour = 1.0f / (1.0f + t->desc.levels.hysteresis);   /* an open chunk keeps its place a little */
    for (int c = 0; c < t->chunk_count; c++) {
        Town3Chunk *ch = &t->chunks[c];
        ch->distance = box_distance(t->eye, ch->lo, ch->hi) * t->scale;
        if (ch->count == 0) continue;
        const Building3Level now = ch->state == TOWN3_CLOSED ? BUILDING3_FAR : BUILDING3_MID;
        if (town3_level_choose(now, ch->distance, &t->desc.levels) == BUILDING3_FAR) continue;
        keys[n++] = (Town3Key){ ch->distance * (ch->state == TOWN3_CLOSED ? 1.0f : favour), c };
    }
    sort_array(keys, (size_t)n, sizeof keys[0], compare_keys);
    int need[TOWN3_CLASSES] = { 0 }, kept = 0;
    for (int i = 0; i < n; i++) {
        const Town3Chunk *ch = &t->chunks[keys[i].id];
        int with[TOWN3_CLASSES];
        for (int k = 0; k < TOWN3_CLASSES; k++) with[k] = need[k] + ch->need[k];
        if (!pool_holds(TOWN3_POOL_MID, t->desc.mid_slots, with)) continue;
        SDL_memcpy(need, with, sizeof need);
        keys[kept++] = keys[i];   /* wanted: kept in the list, in order */
    }
    for (int c = 0; c < t->chunk_count; c++) {   /* close the open chunks not wanted, first: their slots free */
        bool wanted = false;
        for (int i = 0; i < kept && !wanted; i++) wanted = keys[i].id == c;
        if (!wanted && t->chunks[c].state != TOWN3_CLOSED) close_chunk(t, c);
    }
    for (int i = 0; i < kept; i++) {
        if (t->chunks[keys[i].id].state == TOWN3_CLOSED) (void)open_chunk(t, keys[i].id);
    }
}

/* Step 4: the NEAR slots, for the nearest buildings of the open chunks. */
static void choose_near(Town3 *t)
{
    Town3Key *keys = t->work->keys;
    int n = 0;
    const float favour = 1.0f / (1.0f + t->desc.levels.hysteresis);
    for (int c = 0; c < t->chunk_count; c++) {
        const Town3Chunk *ch = &t->chunks[c];
        for (int k = ch->first; k < ch->first + ch->count; k++) {
            const int b = t->order[k];
            Town3Place *p = &t->place[b];
            p->distance = building_distance(t, p) * t->scale;
            if (ch->state == TOWN3_CLOSED) continue;
            const bool has = p->slot[TOWN3_POOL_NEAR] >= 0;
            if (town3_level_choose(has ? BUILDING3_NEAR : BUILDING3_MID, p->distance, &t->desc.levels) != BUILDING3_NEAR) continue;
            keys[n++] = (Town3Key){ p->distance * (has ? favour : 1.0f), b };
        }
    }
    sort_array(keys, (size_t)n, sizeof keys[0], compare_keys);
    int need[TOWN3_CLASSES] = { 0 }, kept = 0;
    for (int i = 0; i < n; i++) {
        const int cls = town3_class_of(TOWN3_POOL_NEAR, t->place[keys[i].id].size[BUILDING3_NEAR]);
        need[cls]++;
        if (!pool_holds(TOWN3_POOL_NEAR, t->desc.near_slots, need)) {
            need[cls]--;
            continue;
        }
        keys[kept++] = keys[i];
    }
    int count;
    Town3Slot *slots = pool_slots(t, TOWN3_POOL_NEAR, &count);
    for (int s = 0; s < count; s++) {   /* give back the NEAR slots of buildings no longer wanted */
        const int b = slots[s].building;
        bool wanted = false;
        for (int i = 0; b >= 0 && i < kept && !wanted; i++) wanted = keys[i].id == b;
        if (b >= 0 && !wanted) give_back(t, b, TOWN3_POOL_NEAR);
    }
    for (int i = 0; i < kept; i++) {
        if (t->place[keys[i].id].slot[TOWN3_POOL_NEAR] < 0) (void)take(t, keys[i].id, TOWN3_POOL_NEAR);
    }
}

/* ---- Steps 5 and 6: jobs dispatched, meshes installed --------------------------------- */

/* True when the town's jobs run on worker threads (else inside the update). */
static bool threaded(const Town3 *t)
{
    return t->desc.jobs != NULL && jobs_workers(t->desc.jobs) > 0;
}

/* A free job of 'pool', or NULL. */
static Town3Job *free_job(Town3 *t, int pool)
{
    const int first = pool == TOWN3_POOL_NEAR ? 0 : TOWN3_NEAR_JOBS;
    const int n = pool == TOWN3_POOL_NEAR ? TOWN3_NEAR_JOBS : TOWN3_MID_JOBS;
    for (int j = first; j < first + n; j++) {
        if (t->work->jobs[j].state == TOWN3_JOB_FREE) return &t->work->jobs[j];
    }
    return NULL;
}

/* How much a job for building b is wanted (lower first): its distance,
 * times BEHIND when it is behind the eye. */
static float urgency(const Town3 *t, int b, Vec3 forward)
{
    const Town3Place *p = &t->place[b];
    const float ahead = (p->cx - t->eye.x) * forward.x + (p->cz - t->eye.z) * forward.z;
    return p->distance * (ahead >= -p->radius ? 1.0f : BEHIND);
}

/* Step 5: a job for each slot not filled and not in one. Returns the
 * vertices built inline (no worker threads), for step 6's budget. */
static int dispatch(Town3 *t, Vec3 forward)
{
    Town3Key *keys = t->work->keys;
    int n = 0;
    for (int pool = 0; pool < TOWN3_POOLS; pool++) {
        int count;
        const Town3Slot *slots = pool_slots(t, pool, &count);
        for (int s = 0; s < count; s++) {
            const int b = slots[s].building;
            if (b < 0 || t->place[b].ready[pool] || t->place[b].in_job[pool]) continue;
            /* NEAR first: the key's whole part is the pool (distances are far below 1e6). */
            keys[n++] = (Town3Key){ (float)pool * 1.0e6f + urgency(t, b, forward), b * TOWN3_POOLS + pool };
        }
    }
    sort_array(keys, (size_t)n, sizeof keys[0], compare_keys);
    int inline_vertices = 0;
    for (int i = 0; i < n; i++) {
        const int b = keys[i].id / TOWN3_POOLS, pool = keys[i].id % TOWN3_POOLS;
        Town3Job *job = free_job(t, pool);
        if (job == NULL) continue;   /* this pool's jobs all busy: the next update */
        Town3Place *p = &t->place[b];
        int count;
        const Town3Slot *slots = pool_slots(t, pool, &count);
        job->building = b;
        job->pool = pool;
        job->stamp = p->stamp;
        job->lot = t->join.buildings[b].lot;   /* copied: the worker reads nothing of the town's */
        job->cx = p->cx;
        job->cz = p->cz;
        job->drop = t->desc.drop;
        job->capacity = slots[p->slot[pool]].room;
        job->count = 0;
        if (!threaded(t)) {
            if (inline_vertices > 0 && inline_vertices >= t->desc.upload_vertices) break;
            town3_building_job(job, 0);
            inline_vertices += job->count;
            job->state = TOWN3_JOB_READY;
        } else {
            const int slot = jobs_add(t->desc.jobs, town3_building_job, job);
            if (slot < 0) break;   /* the queue is full (it is shared): the next update */
            job->slot = slot;
            job->state = TOWN3_JOB_QUEUED;
        }
        p->in_job[pool] = true;
    }
    return inline_vertices;
}

/* One READY job into its slot (or dropped, when its building gave the
 * slot back meanwhile). Returns the vertices handed to the GPU. */
static int install(Town3 *t, Depth3 *d, Town3Job *job)
{
    Town3Place *p = &t->place[job->building];
    const int pool = job->pool;
    job->state = TOWN3_JOB_FREE;
    p->in_job[pool] = false;
    if (p->stamp != job->stamp || p->slot[pool] < 0) return 0;   /* its slot went back: the result is stale */
    int count;
    Town3Slot *slots = pool_slots(t, pool, &count);
    Town3Slot *s = &slots[p->slot[pool]];
    if (job->count >= 3 && !depth3_mesh_refill(&s->mesh, d, job->out, (Uint32)job->count)) return 0;   /* asked again */
    p->ready[pool] = true;
    Town3Chunk *ch = &t->chunks[p->chunk];
    if (pool == TOWN3_POOL_MID && ch->state == TOWN3_OPENING && --ch->missing <= 0) ch->state = TOWN3_OPEN;
    return job->count;
}

/* Step 6: the READY jobs, nearest first, within the upload budget. */
static int install_ready(Town3 *t, Depth3 *d, int budget)
{
    Town3Key *keys = t->work->keys;
    int n = 0;
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) {
        const Town3Job *job = &t->work->jobs[j];
        if (job->state == TOWN3_JOB_READY) keys[n++] = (Town3Key){ t->place[job->building].distance, j };
    }
    sort_array(keys, (size_t)n, sizeof keys[0], compare_keys);
    int uploaded = 0, meshes = 0;
    for (int i = 0; i < n; i++) {
        Town3Job *job = &t->work->jobs[keys[i].id];
        if (meshes > 0 && uploaded + job->count > budget) break;   /* the rest wait for the next update */
        uploaded += install(t, d, job);
        meshes++;
    }
    return meshes;
}

/* ---- Step 7: the lamps lit, and the stats ----------------------------------------------- */

/* Sifts entry i of the max-heap 'lit' (by 'dist') down: the farthest lamp at the top. */
static void sift_down(int *lit, float *dist, int n, int i)
{
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int big = i;
        if (l < n && dist[l] > dist[big]) big = l;
        if (r < n && dist[r] > dist[big]) big = r;
        if (big == i) return;
        const int li = lit[i];
        const float di = dist[i];
        lit[i] = lit[big]; dist[i] = dist[big];
        lit[big] = li; dist[big] = di;
        i = big;
    }
}

/* The desc.lights lamps nearest the eye (within the furniture's reach),
 * kept in a heap: a nearer one replaces the farthest kept. */
static void choose_lamps(Town3 *t)
{
    const int most = SDL_min(t->desc.lights, TOWN3_MAX_LAMPS);
    float *dist = t->work->lit_distance;
    int n = 0;
    for (int c = 0; c < t->chunk_count && most > 0; c++) {
        const Town3Chunk *ch = &t->chunks[c];
        if (ch->distance > t->desc.furniture) continue;
        for (int i = ch->lamp_first; i < ch->lamp_first + ch->lamp_count; i++) {
            const float dx = t->lamps[i].x - t->eye.x, dz = t->lamps[i].z - t->eye.z, dy = t->eye.y;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (n < most) {
                t->lit[n] = i;
                dist[n] = d2;
                n++;
                for (int k = n / 2 - 1; n == most && k >= 0; k--) sift_down(t->lit, dist, n, k);   /* full: make it a heap */
            } else if (d2 < dist[0]) {
                t->lit[0] = i;
                dist[0] = d2;
                sift_down(t->lit, dist, n, 0);
            }
        }
    }
    t->lit_count = n;
}

/* The stats of the update just done: 'uploaded' meshes handed over. */
static void make_stats(Town3 *t, int uploaded)
{
    Town3Stats *st = &t->stats;
    SDL_memset(st, 0, sizeof *st);
    st->buildings = t->join.building_count;
    st->chunks = t->chunk_count;
    st->uploaded = uploaded;
    st->lamps_lit = t->lit_count;
    for (int c = 0; c < t->chunk_count; c++) {
        const Town3Chunk *ch = &t->chunks[c];
        st->triangles += (int)ch->ground.count / 3;
        if (ch->state != TOWN3_OPEN) {
            st->at_level[BUILDING3_FAR] += ch->count;
            st->triangles += (int)ch->far.count / 3;
        } else {
            st->chunks_open++;
            for (int k = ch->first; k < ch->first + ch->count; k++) {
                const Town3Place *p = &t->place[t->order[k]];
                const bool near = p->ready[TOWN3_POOL_NEAR];
                st->at_level[near ? BUILDING3_NEAR : BUILDING3_MID]++;
                st->triangles += p->size[near ? BUILDING3_NEAR : BUILDING3_MID] / 3;
            }
        }
        if (ch->distance <= t->desc.furniture) {
            st->furniture += ch->lamp_count + ch->tree_count;
            st->triangles += ch->lamp_count * (int)t->lamp_mesh.count / 3 + ch->tree_count * (int)t->tree_mesh[0][1].count / 3;
        }
    }
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) st->jobs_pending += t->work->jobs[j].state != TOWN3_JOB_FREE;
    for (int s = 0; s < t->desc.near_slots; s++) st->near_used += t->near[s].building >= 0;
    for (int s = 0; s < t->desc.mid_slots; s++) st->mid_used += t->mid[s].building >= 0;
}

void town3_update(Town3 *t, Depth3 *d, Vec3 eye, Vec3 forward, float pixels)
{
    if (!t->made) return;
    t->frame++;
    t->eye = eye;
    t->scale = pixels > 0.0f ? TOWN3_REFERENCE_PIXELS / pixels : 1.0f;
    const Vec3 ahead = vec3(vec3_dot(forward, t->axis_x), 0.0f, vec3_dot(forward, t->axis_z));   /* the town's frame */
    collect(t);
    choose_chunks(t);
    choose_near(t);
    const int inline_vertices = dispatch(t, ahead);
    collect(t);
    const int budget = SDL_max(t->desc.upload_vertices, inline_vertices);
    const int uploaded = install_ready(t, d, budget);
    choose_lamps(t);
    make_stats(t, uploaded);
}

void town3_take_jobs_back(Town3 *t)
{
    if (t->work == NULL || t->desc.jobs == NULL) return;
    Jobs *q = t->desc.jobs;
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) {
        Town3Job *job = &t->work->jobs[j];
        if (job->state != TOWN3_JOB_QUEUED) continue;
        if (!jobs_cancel(q, job->slot)) {
            /* Running (or done): wait until DONE, polling this job's own slot
             * (a building takes a few milliseconds); on purpose not jobs_wait:
             * the queue is shared, and other users' jobs are not the town's
             * business. FREE: the queue was shut down under the town. */
            JobState st;
            while ((st = jobs_state(q, job->slot)) != JOB_DONE && st != JOB_FREE) SDL_Delay(1);
            jobs_release(q, job->slot);
        }
        job->state = TOWN3_JOB_FREE;
        job->slot = -1;
    }
}
