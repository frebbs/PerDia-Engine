/* =============================================================================
 * render3d/town3d.c: making a town, placing it, drawing it, releasing it
 * (see render3d/town3d.h)
 *
 * town3_init IN ORDER: the join (town3d_join.c); the chunks' grid over the
 * plan; the buildings sorted chunk by chunk (Town3.order); the kerb corners
 * and the furniture (town3d_ground.c); the work area and the solids
 * (town3d_solids.c, planning every building once more); every chunk's ground
 * and FAR mesh, built as jobs (town3d_build.c) and uploaded here as each
 * finishes; the furniture's meshes; the pools' meshes, each made once at
 * its room's full size. The chunks' jobs need large buffers (a chunk's
 * ground and FAR mesh) only while the town is made: those, the kerb
 * corners and the collecting pass are one temporary allocation (Town3Init),
 * freed before town3_init returns.
 *
 * The update is in town3d_lod.c.
 * ============================================================================= */

#include "render3d/town3d_internal.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_lights.h"

enum {
    CHUNK_JOBS = 4,                /* chunks built at once while the town is made */
    PROTO_VERTICES = 65536,        /* room for one lamp's or tree's mesh while it is made */
    MAX_FURNITURE_DRAWN = 12000,   /* lamps and trees a draw adds at most (the pass's copies are shared) */
};
static const float CHUNK_MIN = 50.0f, CHUNK_MAX = 1000.0f;
static const float GRID_MARGIN = 20.0f;   /* metres round the plan's outermost lot or junction */
static const float TREE_FULL = 0.3f;      /* trees nearer than this share of the furniture's reach get the full mesh */

/* What town3_init needs only while it makes the town. */
typedef struct Town3Init {
    Town3Corners  corners;
    Town3ChunkJob jobs[CHUNK_JOBS];
    Depth3Vertex  ground[CHUNK_JOBS][TOWN3_CHUNK_VERTICES];
    Depth3Vertex  far[CHUNK_JOBS][TOWN3_CHUNK_VERTICES];
    Depth3        collect;
    Depth3Vertex  proto[PROTO_VERTICES];
} Town3Init;

Town3Desc town3_desc_default(void)
{
    return (Town3Desc){
        .jobs = NULL,
        .origin = { 0.0f, 0.0f, 0.0f },
        .yaw = 0.0f,
        .drop = 0.0f,
        .levels = { .near = 110.0f, .mid = 380.0f, .hysteresis = 0.15f },
        .chunk = 200.0f,
        .near_slots = 96,
        .mid_slots = 512,
        .upload_vertices = 98304,
        .lights = 192,
        .furniture = 700.0f,
    };
}

void town3_place(Town3 *t, Vec3 origin, float yaw)
{
    t->desc.origin = origin;
    t->desc.yaw = yaw;
    const Depth3Instance turn = depth3_instance(origin, yaw, 1.0f);   /* the engine's own turn, so the two agree */
    t->axis_x = turn.x;
    t->axis_z = turn.z;
}

Vec3 town3_to_town(const Town3 *t, Vec3 world)
{
    const Vec3 d = vec3_sub(world, t->desc.origin);
    return vec3(vec3_dot(d, t->axis_x), d.y, vec3_dot(d, t->axis_z));   /* the axes are at right angles, length 1 */
}

Vec3 town3_to_world(const Town3 *t, Vec3 p)
{
    const float y = p.y - town3_drop_at(t->desc.drop, p.x, p.z);
    return vec3_add(t->desc.origin, vec3_add(vec3_add(vec3_scale(t->axis_x, p.x), vec3(0.0f, y, 0.0f)), vec3_scale(t->axis_z, p.z)));
}

/* ---- Making the town ------------------------------------------------------------- */

/* The grid of chunks over the plan. False when it needs more than TOWN3_MAX_CHUNKS. */
static bool make_grid(Town3 *t, const CityPlan *plan)
{
    Vec2 lo = vec2(0.0f, 0.0f), hi = lo;
    for (int i = 0; i < plan->junction_count; i++) {
        const Vec2 p = plan->junctions[i].pos;
        lo = vec2(SDL_min(lo.x, p.x), SDL_min(lo.y, p.y));
        hi = vec2(SDL_max(hi.x, p.x), SDL_max(hi.y, p.y));
    }
    for (int i = 0; i < plan->lot_count; i++) {
        for (int c = 0; c < plan->lots[i].corner_count; c++) {
            const Vec2 p = plan->lots[i].corners[c];
            lo = vec2(SDL_min(lo.x, p.x), SDL_min(lo.y, p.y));
            hi = vec2(SDL_max(hi.x, p.x), SDL_max(hi.y, p.y));
        }
    }
    const float size = t->desc.chunk;
    t->grid_x = lo.x - GRID_MARGIN;
    t->grid_z = lo.y - GRID_MARGIN;
    t->chunks_x = (int)SDL_ceilf((hi.x + GRID_MARGIN - t->grid_x) / size);
    t->chunks_z = (int)SDL_ceilf((hi.y + GRID_MARGIN - t->grid_z) / size);
    if (t->chunks_x * t->chunks_z > TOWN3_MAX_CHUNKS) {
        SDL_Log("town3: %d x %d chunks of %.0f m: more than %d (a larger Town3Desc.chunk)", t->chunks_x, t->chunks_z, (double)size,
                TOWN3_MAX_CHUNKS);
        return false;
    }
    t->chunk_count = t->chunks_x * t->chunks_z;
    for (int c = 0; c < t->chunk_count; c++) {
        Town3Chunk *ch = &t->chunks[c];
        ch->cx = t->grid_x + ((float)(c % t->chunks_x) + 0.5f) * size;
        ch->cz = t->grid_z + ((float)(int)(c / t->chunks_x) + 0.5f) * size;   /* (int): the row, a whole-number division on purpose */
        ch->lo = ch->hi = vec3(ch->cx, 0.0f, ch->cz);
    }
    return true;
}

/* Each building's chunk (by its lot's middle), and the buildings sorted
 * chunk by chunk into t->order (a counting sort: the same order every time). */
static void sort_buildings(Town3 *t)
{
    for (int b = 0; b < t->join.building_count; b++) {
        const Building3Lot *lot = &t->join.buildings[b].lot;
        float x = 0.0f, z = 0.0f;
        for (int c = 0; c < lot->corner_count; c++) {
            x += lot->corners[c].x;
            z += lot->corners[c].z;
        }
        Town3Place *p = &t->place[b];
        p->chunk = town3_chunk_at(t, x / (float)lot->corner_count, z / (float)lot->corner_count);
        p->slot[0] = p->slot[1] = -1;
        t->chunks[p->chunk].count++;
    }
    int at = 0;
    for (int c = 0; c < t->chunk_count; c++) {
        t->chunks[c].first = at;
        at += t->chunks[c].count;
        t->chunks[c].count = 0;   /* counted again as they are placed */
    }
    for (int b = 0; b < t->join.building_count; b++) {
        Town3Chunk *ch = &t->chunks[t->place[b].chunk];
        t->order[ch->first + ch->count++] = b;
    }
}

/* Uploads a finished chunk job's two meshes. False when the GPU refused. */
static bool upload_chunk(Town3 *t, Depth3 *d, const Town3ChunkJob *j)
{
    Town3Chunk *ch = &t->chunks[j->chunk];
    if (j->ground_count >= 3 && !depth3_mesh_init(&ch->ground, d, j->ground, (Uint32)j->ground_count)) return false;
    if (j->far_count >= 3 && !depth3_mesh_init(&ch->far, d, j->far, (Uint32)j->far_count)) return false;
    for (int k = ch->first; k < ch->first + ch->count; k++) {   /* what its MID meshes need of the pool */
        ch->need[town3_class_of(TOWN3_POOL_MID, t->place[t->order[k]].size[BUILDING3_MID])]++;
    }
    return true;
}

/* Builds every chunk's ground and FAR mesh as jobs (CHUNK_JOBS at once)
 * and uploads each as it finishes. With no worker threads each is built
 * inside the add. Waits for its own jobs only, polling them. */
static bool build_chunks(Town3 *t, Depth3 *d, const CityPlan *plan, Town3Init *init)
{
    Jobs *q = t->desc.jobs != NULL && jobs_workers(t->desc.jobs) > 0 ? t->desc.jobs : NULL;
    int next = 0, done = 0, dropped = 0;
    bool ok = true;
    for (int i = 0; i < CHUNK_JOBS; i++) init->jobs[i].state = TOWN3_JOB_FREE;
    while (done < next || (ok && next < t->chunk_count)) {   /* until every chunk is in (or, on a failure, none in flight) */
        bool moved = false;
        for (int i = 0; i < CHUNK_JOBS; i++) {
            Town3ChunkJob *j = &init->jobs[i];
            if (j->state == TOWN3_JOB_FREE && next < t->chunk_count && ok) {
                *j = (Town3ChunkJob){ .state = TOWN3_JOB_FREE, .slot = -1, .chunk = next, .town = t, .plan = plan, .corners = &init->corners,
                                      .ground = init->ground[i], .far = init->far[i] };
                if (q == NULL) {
                    town3_chunk_job(j, 0);
                    j->state = TOWN3_JOB_READY;
                } else if ((j->slot = jobs_add(q, town3_chunk_job, j)) >= 0) {
                    j->state = TOWN3_JOB_QUEUED;
                } else {
                    continue;   /* the queue is full: this record waits */
                }
                next++;
                moved = true;
            }
            if (j->state == TOWN3_JOB_QUEUED && jobs_state(q, j->slot) == JOB_DONE) {
                jobs_release(q, j->slot);
                j->state = TOWN3_JOB_READY;
            }
            if (j->state == TOWN3_JOB_READY) {
                ok = ok && upload_chunk(t, d, j);
                dropped += j->dropped;
                j->state = TOWN3_JOB_FREE;
                done++;
                moved = true;
            }
        }
        if (!moved) SDL_Delay(1);   /* the workers are busy: look again in a millisecond */
    }
    if (dropped > 0) SDL_Log("town3: %d vertices left out of chunks over %d (a smaller Town3Desc.chunk)", dropped, TOWN3_CHUNK_VERTICES);
    return ok;
}

/* The pools: each slot's mesh made once at its class's room. */
static bool make_pools(Town3 *t, Depth3 *d)
{
    for (int pool = 0; pool < TOWN3_POOLS; pool++) {
        const int count = pool == TOWN3_POOL_NEAR ? t->desc.near_slots : t->desc.mid_slots;
        Town3Slot *slots = pool == TOWN3_POOL_NEAR ? t->near : t->mid;
        int s = 0;
        for (int c = 0; c < TOWN3_CLASSES; c++) {
            const int n = town3_class_slots(pool, count, c), room = town3_class_room(pool, c);
            for (int k = 0; k < n; k++, s++) {
                slots[s].room = room;
                slots[s].building = -1;
                if (!depth3_mesh_init_room(&slots[s].mesh, d, (Uint32)room)) return false;
            }
        }
    }
    for (int j = 0; j < TOWN3_NEAR_JOBS + TOWN3_MID_JOBS; j++) {
        Town3Job *job = &t->work->jobs[j];
        job->state = TOWN3_JOB_FREE;
        job->slot = -1;
        const bool near = j < TOWN3_NEAR_JOBS;
        job->out = near ? t->work->near_out[j] : t->work->mid_out[j - TOWN3_NEAR_JOBS];
        job->capacity = near ? BUILDING3_NEAR_BUDGET : BUILDING3_MID_BUDGET;
    }
    return true;
}

/* True when 'desc' asks for what can be made (logged when not). */
static bool desc_ok(const Depth3 *d, const CityPlan *plan, const Town3Desc *desc)
{
    if (d != NULL && plan != NULL && desc != NULL && desc->chunk >= CHUNK_MIN && desc->chunk <= CHUNK_MAX &&
        desc->near_slots >= 1 && desc->near_slots <= TOWN3_MAX_NEAR_SLOTS && desc->mid_slots >= 1 &&
        desc->mid_slots <= TOWN3_MAX_MID_SLOTS && desc->levels.near >= 0.0f && desc->levels.mid >= desc->levels.near &&
        desc->drop >= 0.0f && desc->lights >= 0) {
        return true;
    }
    SDL_Log("town3: a town needs a pass, a plan, chunks of %.0f to %.0f m, 1 to %d NEAR and 1 to %d MID slots, near <= mid",
            (double)CHUNK_MIN, (double)CHUNK_MAX, TOWN3_MAX_NEAR_SLOTS, TOWN3_MAX_MID_SLOTS);
    return false;
}

bool town3_init(Town3 *t, Depth3 *d, const CityPlan *plan, const Town3Desc *desc)
{
    SDL_memset(t, 0, sizeof *t);
    if (!desc_ok(d, plan, desc)) return false;
    t->desc = *desc;
    town3_place(t, desc->origin, desc->yaw);
    t->scale = 1.0f;
    (void)town3_join(plan, &t->join);
    if (!make_grid(t, plan)) return false;
    sort_buildings(t);
    Town3Init *init = SDL_calloc(1, sizeof *init);   /* sizeof *init: the whole struct the pointer points at */
    t->work = SDL_calloc(1, sizeof *t->work);
    bool ok = init != NULL && t->work != NULL && town3_solids_make(&t->solids, &t->join);
    if (ok) {
        town3_corners(t, plan, &init->corners);
        town3_place_furniture(t, plan, &init->corners);
        ok = build_chunks(t, d, plan, init) && town3_make_furniture_meshes(t, d, &init->collect, init->proto, PROTO_VERTICES) &&
             make_pools(t, d);
    }
    SDL_free(init);
    if (!ok) {
        SDL_Log("town3: the town could not be made");
        town3_release(t);
        return false;
    }
    t->made = true;
    t->stats.buildings = t->join.building_count;
    t->stats.chunks = t->chunk_count;
    return true;
}

void town3_release(Town3 *t)
{
    town3_take_jobs_back(t);   /* first: a running job writes into the work area */
    for (int c = 0; c < TOWN3_MAX_CHUNKS; c++) {   /* safe on meshes never made */
        depth3_mesh_release(&t->chunks[c].ground);
        depth3_mesh_release(&t->chunks[c].far);
    }
    for (int s = 0; s < TOWN3_MAX_NEAR_SLOTS; s++) depth3_mesh_release(&t->near[s].mesh);
    for (int s = 0; s < TOWN3_MAX_MID_SLOTS; s++) depth3_mesh_release(&t->mid[s].mesh);
    depth3_mesh_release(&t->lamp_mesh);
    for (int k = 0; k < TOWN3_TREE_KINDS; k++) {
        depth3_mesh_release(&t->tree_mesh[k][0]);
        depth3_mesh_release(&t->tree_mesh[k][1]);
    }
    SDL_free(t->work);
    town3_solids_release(&t->solids);
    SDL_memset(t, 0, sizeof *t);
}

/* ---- Drawing ------------------------------------------------------------------------- */

/* A copy placed at (x, y, z) of the town's frame (y already dropped), its
 * mesh's +z along (dx, dz) of the town's, 'scale' times its size. */
static Depth3Instance at(const Town3 *t, float x, float y, float z, float dx, float dz, float scale)
{
    const Vec3 zw = vec3_add(vec3_scale(t->axis_x, dx), vec3_scale(t->axis_z, dz));
    const Vec3 xw = vec3_add(vec3_scale(t->axis_x, dz), vec3_scale(t->axis_z, -dx));   /* +x: +z turned a quarter clockwise */
    return (Depth3Instance){
        .pos = vec3_add(t->desc.origin, vec3_add(vec3_add(vec3_scale(t->axis_x, x), vec3(0.0f, y, 0.0f)), vec3_scale(t->axis_z, z))),
        .x = vec3_scale(xw, scale), .y = vec3(0.0f, scale, 0.0f), .z = vec3_scale(zw, scale),
        .tint = { 1.0f, 1.0f, 1.0f, 1.0f },
        .glow = 1.0f,
    };
}

/* A chunk's buildings, each at its level (an open chunk), or its FAR mesh. */
static void draw_buildings(const Town3 *t, Depth3 *d, const Town3Chunk *ch)
{
    if (ch->state != TOWN3_OPEN) {
        if (ch->far.count > 0) {
            const Depth3Instance in = at(t, ch->cx, 0.0f, ch->cz, 0.0f, 1.0f, 1.0f);
            depth3_mesh_draw(d, &ch->far, &in);
        }
        return;
    }
    for (int k = ch->first; k < ch->first + ch->count; k++) {
        const Town3Place *p = &t->place[t->order[k]];
        const bool near = p->ready[TOWN3_POOL_NEAR];
        const int s = p->slot[near ? TOWN3_POOL_NEAR : TOWN3_POOL_MID];
        if (s < 0) continue;
        const Depth3Mesh *m = near ? &t->near[s].mesh : &t->mid[s].mesh;
        if (m->count == 0 || p->size[near ? BUILDING3_NEAR : BUILDING3_MID] < 3) continue;
        const Depth3Instance in = at(t, p->cx, 0.0f, p->cz, 0.0f, 1.0f, 1.0f);   /* its vertices hold the drop already */
        depth3_mesh_draw(d, m, &in);
    }
}

/* A chunk's lamps (their heads glowing 'night') and trees; returns the copies added. */
static int draw_furniture(const Town3 *t, Depth3 *d, const Town3Chunk *ch, float night, int room)
{
    int added = 0;
    for (int i = ch->lamp_first; i < ch->lamp_first + ch->lamp_count && added < room; i++, added++) {
        const Town3Thing *l = &t->lamps[i];
        Depth3Instance in = at(t, l->x, -town3_drop_at(t->desc.drop, l->x, l->z), l->z, l->dx, l->dz, l->scale);
        in.glow = night;
        depth3_mesh_draw(d, &t->lamp_mesh, &in);
    }
    const float full = t->desc.furniture * TREE_FULL;
    for (int i = ch->tree_first; i < ch->tree_first + ch->tree_count && added < room; i++, added++) {
        const Town3Thing *tr = &t->trees[i];
        const float dx = tr->x - t->eye.x, dz = tr->z - t->eye.z;
        const float dist = SDL_sqrtf(dx * dx + dz * dz + t->eye.y * t->eye.y) * t->scale;
        const Depth3Instance in = at(t, tr->x, -town3_drop_at(t->desc.drop, tr->x, tr->z), tr->z, tr->dx, tr->dz, tr->scale);
        depth3_mesh_draw(d, &t->tree_mesh[tr->kind][dist < full ? 0 : 1], &in);
    }
    return added;
}

/* The chosen lamps' light, 'night' strong. */
static void add_lights(const Town3 *t, Depth3 *d, float night)
{
    const Vec3 o = t->lamp_light.pos;   /* from a post's foot, the post unturned (its arm along +z) */
    for (int i = 0; i < t->lit_count; i++) {
        const Town3Thing *l = &t->lamps[t->lit[i]];
        const float x = l->x + o.x * l->dz + o.z * l->dx, z = l->z - o.x * l->dx + o.z * l->dz;
        Depth3Lamp lamp = { 0 };
        lamp.light.pos = town3_to_world(t, vec3(x, o.y, z));
        lamp.light.radius = t->lamp_light.radius;
        lamp.light.color = (Color){ t->lamp_light.color.r * night, t->lamp_light.color.g * night, t->lamp_light.color.b * night, 1.0f };
        lamp.fade_distance = t->desc.furniture;
        depth3_add_light(d, &lamp);
    }
}

void town3_draw(const Town3 *t, Depth3 *d, float night)
{
    if (!t->made) return;
    night = SDL_clamp(night, 0.0f, 1.0f);
    int room = MAX_FURNITURE_DRAWN;
    for (int c = 0; c < t->chunk_count; c++) {
        const Town3Chunk *ch = &t->chunks[c];
        if (ch->ground.count > 0) {
            const Depth3Instance in = at(t, ch->cx, 0.0f, ch->cz, 0.0f, 1.0f, 1.0f);
            depth3_mesh_draw(d, &ch->ground, &in);
        }
        draw_buildings(t, d, ch);
        if (ch->distance <= t->desc.furniture) room -= draw_furniture(t, d, ch, night, room);
    }
    if (night > 0.0f) add_lights(t, d, night);
}
