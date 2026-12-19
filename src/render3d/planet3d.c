/* =============================================================================
 * render3d/planet3d.c: a whole planet, finer where the eye is (see
 * planet3d.h): its set-up, its jobs, the choice of patches, drawing
 *
 * Building one patch, the cube sphere and the index of patches are in
 * planet3d_build.c; the keys and the work area in planet3d_internal.h.
 *
 * ONE UPDATE, IN ORDER:
 *   1. choose: walk the quadtree from the six roots, list this frame's
 *      patches to draw and the missing ones to ask for (the most needed
 *      PLANET3_ASK_MAX), most needed first;
 *   2. collect: every job of the planet's whose queue slot is DONE is
 *      released from the queue (jobs_release) and becomes READY: its output
 *      now waits in the planet's own work area, so the shared queue's slot
 *      is free for other users at once;
 *   3. cancel: every job still WAITING in the queue whose patch is no longer
 *      asked for is taken back (jobs_cancel; one that a worker has just
 *      claimed runs on and is collected later);
 *   4. dispatch: each patch asked for, not built and not in a job, gets a
 *      free job of the planet's and is added to the queue (jobs_add); a full
 *      queue (-1) ends the dispatch: the rest are asked for next update.
 *      With no worker threads (no queue, or a queue of 0 workers) a job is
 *      built right there, so at most v->builds are dispatched;
 *   5. collect again (the jobs just built inline are DONE), then install:
 *      the READY jobs, in the order of the planet's list, at most v->builds,
 *      each refilling a slot of the pool.
 * With worker threads, which jobs are DONE at step 2 depends on the
 * threads' timing; with none, every step depends only on the views given,
 * so the same views give the same patches on every run.
 * ============================================================================= */

#include "render3d/planet3d_internal.h"

#include <SDL3/SDL.h>

enum { STACK_MAX = 4 * PLANET3_LEVELS + 8 };   /* the walk keeps at most 3 siblings a level waiting, and the 6 roots */

/* True when the planet's jobs run on worker threads (else inside the update). */
static bool threaded(const Planet3 *p)
{
    return p->desc.jobs != NULL && jobs_workers(p->desc.jobs) > 0;
}

/* ---- Set-up --------------------------------------------------------------------------- */

/* A built patch into slot 'slot' (whatever it held is taken out of the index). */
static bool install(Planet3 *p, Depth3 *d, int slot, Uint64 k, DVec3 centre, const Depth3Vertex *vertices)
{
    Planet3Patch *q = &p->patch[slot];
    if (q->key != 0) planet3_index_remove(p, q->key);
    q->key = 0;
    if (!depth3_mesh_refill(&q->mesh, d, vertices, PLANET3_PATCH_VERTICES)) return false;
    q->key = k;
    q->centre = centre;
    q->last_used = p->frame;
    planet3_index_add(p, k, slot);
    return true;
}

/* A root (slot 'face'), built here, on the caller's thread. Its job's
 * output is the buffer: no job of the planet's is in flight yet, and
 * scratch 0 is free for the same reason. */
static bool build_root(Planet3 *p, Depth3 *d, int face)
{
    Planet3Job *job = &p->work->jobs[0];
    const Uint64 k = planet3_make_key(face, 0, 0, 0);
    planet3_make_patch(&p->desc, &p->work->scratch[0], k, job->vertices, &job->centre);
    return install(p, d, face, k, job->centre, job->vertices);
}

bool planet3_init(Planet3 *p, Depth3 *d, const Planet3Desc *desc)
{
    SDL_memset(p, 0, sizeof *p);
    if (d == NULL || desc == NULL || desc->surface == NULL || desc->radius <= 0.0 || desc->relief < 0.0f ||
        desc->slots < 6 || desc->slots > PLANET3_SLOTS_MAX) {
        SDL_Log("planet3: a planet needs a pass, a surface, a radius and 6 to %d slots", PLANET3_SLOTS_MAX);
        return false;
    }
    p->desc = *desc;
    p->work = SDL_calloc(1, sizeof *p->work);   /* sizeof *p->work: the whole struct the pointer points at */
    bool ok = p->work != NULL;
    for (int j = 0; ok && j < PLANET3_JOBS; j++) {
        p->work->jobs[j].planet = p;   /* the address the queue's workers reach the desc and scratch by */
        p->work->jobs[j].slot = -1;
    }
    if (ok) {
        static Uint16 numbers[PLANET3_PATCH_INDICES];   /* the same for every planet: only read once made */
        planet3_patch_numbers(numbers);
        ok = depth3_indices_init(&p->numbers, d, numbers, PLANET3_PATCH_INDICES);
    }
    for (int s = 0; ok && s < desc->slots; s++) {
        ok = depth3_mesh_init_room_indexed(&p->patch[s].mesh, d, PLANET3_PATCH_VERTICES, &p->numbers);
    }
    for (int f = 0; ok && f < 6; f++) ok = build_root(p, d, f);   /* the roots: slots 0..5 */
    if (!ok) {
        SDL_Log("planet3: the planet could not be made");
        planet3_release(p);
        return false;
    }
    p->made = true;
    return true;
}

/* Takes every job of the planet's out of the queue: the waiting ones are
 * cancelled; a running one cannot be stopped, so it is waited for (a
 * patch takes about a millisecond), polling its own slot with a short
 * sleep. On purpose not jobs_wait: the queue is shared, and other users'
 * jobs (which may be many, and long) are not the planet's business. */
static void take_jobs_back(Planet3 *p)
{
    if (p->work == NULL || p->desc.jobs == NULL) return;
    Jobs *q = p->desc.jobs;
    for (int j = 0; j < PLANET3_JOBS; j++) {
        Planet3Job *job = &p->work->jobs[j];
        if (job->state != PLANET3_JOB_QUEUED) continue;
        if (!jobs_cancel(q, job->slot)) {
            /* Running (or done): wait until DONE. FREE means the queue was
             * shut down under the planet (against the rules): nothing to wait for. */
            JobState st;
            while ((st = jobs_state(q, job->slot)) != JOB_DONE && st != JOB_FREE) SDL_Delay(1);
            jobs_release(q, job->slot);
        }
        job->state = PLANET3_JOB_FREE;
        job->slot = -1;
    }
}

void planet3_release(Planet3 *p)
{
    take_jobs_back(p);   /* first: a running job reads the desc and the work area */
    for (int s = 0; s < PLANET3_SLOTS_MAX; s++) depth3_mesh_release(&p->patch[s].mesh);   /* safe on unmade ones */
    depth3_indices_release(&p->numbers);   /* after every mesh drawn through it */
    SDL_free(p->work);
    SDL_memset(p, 0, sizeof *p);
}

/* ---- Choosing the patches ------------------------------------------------------------- */

/* A patch asked for, and how much it is needed (the pixels a quad of its
 * parent spans: the coarsest places first). */
typedef struct Ask {
    Uint64 key;
    float  need;
} Ask;

typedef struct Asks {
    Ask items[PLANET3_ASK_MAX];
    int count;
    int dropped;   /* asked for with the list full and less needed than all in it */
} Asks;

/* Keeps the PLANET3_ASK_MAX most needed: a full list gives up its least. */
static void ask(Asks *a, Uint64 key, float need)
{
    if (a->count < PLANET3_ASK_MAX) {
        a->items[a->count++] = (Ask){ key, need };
        return;
    }
    int least = 0;
    for (int i = 1; i < a->count; i++) {
        if (a->items[i].need < a->items[least].need) least = i;
    }
    a->dropped++;
    if (need > a->items[least].need) a->items[least] = (Ask){ key, need };
}

/* What the walk works out about one patch. */
typedef struct Seen {
    bool  visible;   /* in front of the horizon */
    bool  in_view;   /* inside the view's cone (or no cone) */
    float quad_px;   /* pixels one of its quads spans, seen from the eye */
} Seen;

static Seen look_at(const Planet3 *p, const Planet3View *v, Uint64 k)
{
    double u0, v0, side;
    planet3_key_square(k, &u0, &v0, &side);
    const int f = planet3_key_face(k);
    const DVec3 c = planet3_face_dir(f, u0 + side * 0.5, v0 + side * 0.5);
    /* Its angular radius: the farthest corner from its middle. */
    double cos_a = 1.0;
    for (int i = 0; i < 4; i++) {
        const DVec3 corner = planet3_face_dir(f, u0 + side * (double)(i & 1), v0 + side * (double)(i >> 1));
        cos_a = SDL_min(cos_a, dvec3_dot(corner, c));
    }
    const double alpha = SDL_acos(SDL_clamp(cos_a, -1.0, 1.0));
    const double R = p->desc.radius, relief = (double)p->desc.relief;
    const double bound = alpha * R + relief;   /* a sphere round the patch, about its middle on the ground */
    const DVec3 mid = dvec3_scale(c, R);
    const double eye_d = dvec3_length(v->eye);
    Seen s = { true, true, 0.0f };
    /* The horizon: a point of the ground at angle theta from below the eye
     * is in view while cos(theta) > (R - relief) / eye_d; a mountain behind
     * it may still show over it (the second term). */
    if (eye_d > R + relief) {
        const double low = R - relief;
        const double theta = SDL_acos(SDL_clamp(dvec3_dot(dvec3_scale(v->eye, 1.0 / eye_d), c), -1.0, 1.0));
        s.visible = theta - alpha < SDL_acos(low / eye_d) + SDL_acos(low / (R + relief));
    }
    const DVec3 to = dvec3_sub(mid, v->eye);
    const double dist = dvec3_length(to);
    if (v->cone > 0.0f && dist > bound) {
        const double off = SDL_acos(SDL_clamp(dvec3_dot(to, v->forward) / dist, -1.0, 1.0));
        s.in_view = off < (double)v->cone + SDL_asin(bound / dist);
    }
    const double near = SDL_max(dist - bound, 1.0);
    const double quad = R * (SDL_PI_D * 0.25) * side / (double)PLANET3_GRID;
    s.quad_px = (float)(quad / near * (double)v->pixels);
    return s;
}

/* Marks slot 's' needed this frame. */
static void touch(Planet3 *p, int s)
{
    p->patch[s].last_used = p->frame;
}

/* The walk from the six roots: each patch seen is drawn, or split into its
 * children when they are all built, or drawn while its children are asked for. */
static void choose(Planet3 *p, const Planet3View *v, Asks *asks)
{
    Uint64 stack[STACK_MAX];
    int top = 0;
    for (int f = 5; f >= 0; f--) stack[top++] = planet3_make_key(f, 0, 0, 0);
    while (top > 0) {
        const Uint64 k = stack[--top];
        const int slot = planet3_find(p, k);
        if (slot < 0) continue;   /* never: only built patches are pushed */
        touch(p, slot);
        const Seen s = look_at(p, v, k);
        if (!s.visible) continue;
        if (planet3_key_level(k) + 1 < PLANET3_LEVELS && s.in_view && s.quad_px > v->target) {
            bool all = true;
            for (int c = 0; c < 4; c++) {
                const Uint64 ck = planet3_child_key(k, c);
                const int cs = planet3_find(p, ck);
                if (cs >= 0) {
                    touch(p, cs);   /* kept for the split, even while a sibling is missing */
                } else {
                    all = false;
                    ask(asks, ck, s.quad_px);
                }
            }
            if (all && top + 4 <= STACK_MAX) {
                for (int c = 3; c >= 0; c--) stack[top++] = planet3_child_key(k, c);
                continue;
            }
        }
        if (p->draw_count < PLANET3_SLOTS_MAX) p->draw[p->draw_count++] = (Uint16)slot;
    }
}

/* A slot for a new patch: an empty one, or the one unused longest that
 * this frame does not need (never a root). -1 if every slot is needed. */
static int free_slot(const Planet3 *p)
{
    int best = -1;
    for (int s = 6; s < p->desc.slots; s++) {
        const Planet3Patch *q = &p->patch[s];
        if (q->key == 0) return s;
        if (q->last_used == p->frame) continue;
        if (best < 0 || q->last_used < p->patch[best].last_used) best = s;
    }
    return best;
}

/* The asks, most needed first: an insertion sort (fewer than a hundred). */
static void sort_asks(Asks *asks)
{
    for (int i = 1; i < asks->count; i++) {
        const Ask a = asks->items[i];
        int j = i - 1;
        for (; j >= 0 && asks->items[j].need < a.need; j--) asks->items[j + 1] = asks->items[j];
        asks->items[j + 1] = a;
    }
}

static bool asked_for(const Asks *asks, Uint64 key)
{
    for (int i = 0; i < asks->count; i++) {
        if (asks->items[i].key == key) return true;
    }
    return false;
}

/* ---- The jobs --------------------------------------------------------------------------- */

/* Step 2 (and 5): every QUEUED job the queue has finished becomes READY,
 * and its queue slot is released at once (the output is in the planet's
 * own job, not in the queue). */
static void collect(Planet3 *p)
{
    Jobs *q = p->desc.jobs;
    if (q == NULL) return;
    for (int j = 0; j < PLANET3_JOBS; j++) {
        Planet3Job *job = &p->work->jobs[j];
        if (job->state != PLANET3_JOB_QUEUED) continue;
        const JobState st = jobs_state(q, job->slot);
        if (st == JOB_DONE) {
            jobs_release(q, job->slot);   /* DONE: the worker's writes to the output are visible now */
            job->state = PLANET3_JOB_READY;
            job->slot = -1;
        } else if (st == JOB_FREE) {
            job->state = PLANET3_JOB_FREE;   /* the queue was shut down under the planet: the job is lost */
            job->slot = -1;
        }
    }
}

/* Step 3: the jobs still waiting whose patch is no longer asked for are
 * taken back (a worker may just have claimed one: then it runs on). */
static void cancel_unasked(Planet3 *p, const Asks *asks)
{
    for (int j = 0; j < PLANET3_JOBS; j++) {
        Planet3Job *job = &p->work->jobs[j];
        if (job->state != PLANET3_JOB_QUEUED || asked_for(asks, job->key)) continue;
        if (jobs_cancel(p->desc.jobs, job->slot)) {
            job->state = PLANET3_JOB_FREE;
            job->slot = -1;
        }
    }
}

/* True when a job of the planet's (queued or ready) is for 'key'. */
static bool in_a_job(const Planet3 *p, Uint64 key)
{
    for (int j = 0; j < PLANET3_JOBS; j++) {
        const Planet3Job *job = &p->work->jobs[j];
        if (job->state != PLANET3_JOB_FREE && job->key == key) return true;
    }
    return false;
}

/* Step 4: a job for each patch asked for, not built and not in a job,
 * most needed first; at most 'most' of them. With no queue the job is
 * built here and is READY at once. */
static void dispatch(Planet3 *p, const Asks *asks, int most)
{
    int next = 0, added = 0;
    for (int i = 0; i < asks->count && added < most; i++) {
        const Uint64 key = asks->items[i].key;
        if (planet3_find(p, key) >= 0 || in_a_job(p, key)) continue;
        while (next < PLANET3_JOBS && p->work->jobs[next].state != PLANET3_JOB_FREE) next++;
        if (next == PLANET3_JOBS) return;   /* every job of the planet's busy: the rest wait for the next update */
        Planet3Job *job = &p->work->jobs[next];
        job->key = key;   /* written while the job is the owner's alone: jobs_add publishes it */
        if (p->desc.jobs == NULL) {
            planet3_build_job(job, 0);
            job->state = PLANET3_JOB_READY;
        } else {
            const int slot = jobs_add(p->desc.jobs, planet3_build_job, job);
            if (slot < 0) return;   /* the queue is full (it is shared): ask again next update */
            job->slot = slot;
            job->state = PLANET3_JOB_QUEUED;
        }
        added++;
    }
}

/* Step 5: the READY jobs into slots of the pool, in the list's order, at
 * most 'builds'. A patch built meanwhile by another job is dropped; a
 * full pool leaves the job READY until a slot frees. */
static int install_ready(Planet3 *p, Depth3 *d, int builds)
{
    int built = 0;
    for (int j = 0; j < PLANET3_JOBS && built < builds; j++) {
        Planet3Job *job = &p->work->jobs[j];
        if (job->state != PLANET3_JOB_READY) continue;
        if (planet3_find(p, job->key) < 0) {
            const int s = free_slot(p);
            if (s < 0) return built;   /* the pool is full of needed patches */
            if (!install(p, d, s, job->key, job->centre, job->vertices)) return built;
            built++;
        }
        job->state = PLANET3_JOB_FREE;
    }
    return built;
}

/* ---- The update ---------------------------------------------------------------------- */

/* The stats of the update just done: 'built' patches installed. */
static Planet3Stats stats_of(const Planet3 *p, const Asks *asks, int built)
{
    Planet3Stats st = { 0 };
    st.built = built;
    for (int j = 0; j < PLANET3_JOBS; j++) st.building += p->work->jobs[j].state != PLANET3_JOB_FREE ? 1 : 0;
    st.asked = asks->dropped;
    for (int i = 0; i < asks->count; i++) {
        st.asked += planet3_find(p, asks->items[i].key) < 0 && !in_a_job(p, asks->items[i].key) ? 1 : 0;
    }
    st.drawn = p->draw_count;
    for (int i = 0; i < p->draw_count; i++) {
        st.triangles += (int)(p->numbers.count / 3u);
        st.deepest = SDL_max(st.deepest, planet3_key_level(p->patch[p->draw[i]].key));
    }
    for (int s = 0; s < p->desc.slots; s++) st.used += p->patch[s].key != 0 ? 1 : 0;
    return st;
}

void planet3_update(Planet3 *p, Depth3 *d, const Planet3View *v)
{
    if (!p->made) return;
    p->frame++;
    p->draw_count = 0;
    Asks asks;
    asks.count = 0;
    asks.dropped = 0;
    choose(p, v, &asks);
    sort_asks(&asks);
    collect(p);
    if (p->desc.jobs != NULL) cancel_unasked(p, &asks);
    /* With threads the queue's workers bear the cost, so every free job of
     * the planet's may be handed out; without, the update builds them
     * itself, so no more than it may install. */
    dispatch(p, &asks, threaded(p) ? PLANET3_JOBS : v->builds);
    collect(p);
    const int built = install_ready(p, d, v->builds);
    p->stats = stats_of(p, &asks, built);
}

void planet3_settle(Planet3 *p, Depth3 *d, const Planet3View *v, int most)
{
    Planet3View all = *v;
    int built = 0, idle = 0;
    while (p->made && built < most && idle < 400) {
        all.builds = most - built;
        planet3_update(p, d, &all);
        built += p->stats.built;
        /* Complete when an update built nothing and wants nothing: what it
         * chose was then chosen from every patch there will be. */
        if (p->stats.built == 0 && p->stats.asked == 0 && p->stats.building == 0) break;
        if (!threaded(p)) {
            if (p->stats.built == 0) break;   /* asks it cannot build: the pool is full */
            continue;
        }
        /* The planet's own jobs only are waited for, by polling them in the
         * next update: never jobs_wait (other users' jobs are not its business). */
        idle = p->stats.built == 0 ? idle + 1 : 0;   /* nothing finished for a long while: the pool is full */
        SDL_Delay(1);
    }
}

/* ---- Drawing --------------------------------------------------------------------------- */

static DVec3 turned(const Planet3Turn *t, DVec3 v)
{
    return dvec3_add(dvec3_add(dvec3_scale(t->x, v.x), dvec3_scale(t->y, v.y)), dvec3_scale(t->z, v.z));
}

void planet3_draw(const Planet3 *p, Depth3 *d, DVec3 centre, const Planet3Turn *t)
{
    if (!p->made) return;
    /* The glow's colour (0: the albedo's): one for every patch. */
    const Depth3InstanceLook look = { .glow_color = p->desc.glow, .see_through = 0.0f };
    depth3_ground_place(d, centre, p->desc.radius, t->x, t->y, t->z);   /* the ground's detail anchored to the planet (depth3d_ground.h) */
    for (int i = 0; i < p->draw_count; i++) {
        const Planet3Patch *q = &p->patch[p->draw[i]];
        /* In doubles until the sum is short: the patch's place from the eye. */
        const DVec3 at = dvec3_add(centre, turned(t, q->centre));
        const Depth3Instance in = {
            .pos = dvec3_to_vec3(at),
            .x = dvec3_to_vec3(t->x), .y = dvec3_to_vec3(t->y), .z = dvec3_to_vec3(t->z),
            .tint = { 1.0f, 1.0f, 1.0f, 1.0f },
            .glow = 1.0f,
        };
        depth3_mesh_draw_look(d, &q->mesh, &in, &look);
    }
}

DVec3 planet3_dir_in_planet(const Planet3Turn *t, DVec3 dir)
{
    /* The turn's axes are at right angles and length 1: undone by dotting with each. */
    return dvec3(dvec3_dot(dir, t->x), dvec3_dot(dir, t->y), dvec3_dot(dir, t->z));
}

DVec3 planet3_eye_in_planet(const Planet3Turn *t, DVec3 centre, DVec3 eye)
{
    return planet3_dir_in_planet(t, dvec3_sub(eye, centre));
}

Planet3Turn planet3_turn_below(double lat, double lon)
{
    const double cl = SDL_cos(lat), sl = SDL_sin(lat), co = SDL_cos(lon), so = SDL_sin(lon);
    const DVec3 up = dvec3(cl * so, sl, cl * co);           /* the point below, from the centre */
    const DVec3 east = dvec3(co, 0.0, -so);
    const DVec3 north = dvec3(-sl * so, cl, -sl * co);
    /* The planet's (east, up, north) there go to the world's (x, y, z):
     * axis j of the planet goes to (east_j, up_j, north_j). */
    return (Planet3Turn){
        .x = dvec3(east.x, up.x, north.x),
        .y = dvec3(east.y, up.y, north.y),
        .z = dvec3(east.z, up.z, north.z),
    };
}
