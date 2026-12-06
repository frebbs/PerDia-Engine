/* =============================================================================
 * render3d/town3d_build.c: the town's JOBS (a chunk's ground and FAR mesh,
 * one building's NEAR or MID mesh) and its furniture's meshes (see
 * render3d/town3d.h)
 *
 * A job function runs on a worker thread of the caller's queue
 * (core/jobs.h): it reads only what its job struct reaches and writes only
 * its own outputs, and calls no GPU function (the owner uploads what it
 * made). Each is a pure function of its inputs, so a job built on any
 * thread, at any time, gives the same bytes.
 *
 * A BUILDING'S MESH is building3_mesh's, moved so that the building's
 * middle (Town3Place.cx, cz) is its origin, and each vertex drawn down by
 * the drop at its own place in the town. A CHUNK'S FAR mesh is all its
 * buildings' FAR meshes, one after another, moved to the chunk's middle the
 * same way.
 * ============================================================================= */

#include "render3d/town3d_internal.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"

/* Moves 'n' vertices of the town's frame to be round (cx, cz), each drawn
 * down by the drop at its own place. */
static void shift(Depth3Vertex *v, int n, float cx, float cz, float drop)
{
    for (int i = 0; i < n; i++) {
        v[i].y -= town3_drop_at(drop, v[i].x, v[i].z);   /* first: the drop is the town's, at the absolute place */
        v[i].x -= cx;
        v[i].z -= cz;
    }
}

void town3_building_job(void *data, int worker)
{
    (void)worker;   /* no scratch of the worker's: the job holds its own */
    Town3Job *j = data;
    building3_plan(&j->lot, &j->spec);
    const Building3Level level = j->pool == TOWN3_POOL_NEAR ? BUILDING3_NEAR : BUILDING3_MID;
    const int n = building3_mesh(&j->spec, level, j->out, j->capacity);
    shift(j->out, n, j->cx, j->cz, j->drop);
    j->count = n;
}

/* Grows the box (lo, hi) to hold 'n' vertices placed round (cx, cz). */
static void grow_box(Vec3 *lo, Vec3 *hi, const Depth3Vertex *v, int n, float cx, float cz)
{
    for (int i = 0; i < n; i++) {
        lo->x = SDL_min(lo->x, v[i].x + cx); hi->x = SDL_max(hi->x, v[i].x + cx);
        lo->y = SDL_min(lo->y, v[i].y);      hi->y = SDL_max(hi->y, v[i].y);
        lo->z = SDL_min(lo->z, v[i].z + cz); hi->z = SDL_max(hi->z, v[i].z + cz);
    }
}

/* Plans building b, works out what the town keeps of it (its middle, its
 * size, its meshes' sizes) and writes its FAR mesh at 'out' (room for
 * 'room'), round the chunk's middle. Returns the vertices written. */
static int one_building(Town3ChunkJob *j, int b, Depth3Vertex *out, int room)
{
    Town3 *t = j->town;
    const Town3Chunk *ch = &t->chunks[j->chunk];
    Town3Place *p = &t->place[b];
    building3_plan(&t->join.buildings[b].lot, &j->spec);
    Vec3 lo, hi;
    building3_bounds(&j->spec, &lo, &hi);
    p->cx = (lo.x + hi.x) * 0.5f;
    p->cz = (lo.z + hi.z) * 0.5f;
    p->radius = 0.5f * SDL_sqrtf((hi.x - lo.x) * (hi.x - lo.x) + (hi.z - lo.z) * (hi.z - lo.z));
    p->top = hi.y;
    p->size[BUILDING3_NEAR] = SDL_min(building3_mesh_size(&j->spec, BUILDING3_NEAR), (int)BUILDING3_NEAR_BUDGET);
    p->size[BUILDING3_MID] = SDL_min(building3_mesh_size(&j->spec, BUILDING3_MID), (int)BUILDING3_MID_BUDGET);
    const int want = building3_mesh_size(&j->spec, BUILDING3_FAR);
    const int n = building3_mesh(&j->spec, BUILDING3_FAR, out, room);
    p->size[BUILDING3_FAR] = n;
    j->dropped += SDL_min(want, (int)BUILDING3_FAR_BUDGET) - n;
    shift(out, n, ch->cx, ch->cz, t->desc.drop);
    return n;
}

void town3_chunk_job(void *data, int worker)
{
    (void)worker;
    Town3ChunkJob *j = data;
    Town3 *t = j->town;
    Town3Chunk *ch = &t->chunks[j->chunk];
    j->dropped = 0;
    j->ground_count = town3_ground_chunk(t, j->plan, j->corners, j->chunk, j->ground, TOWN3_CHUNK_VERTICES, &j->dropped);
    int n = 0;
    for (int k = ch->first; k < ch->first + ch->count; k++) {
        n += one_building(j, t->order[k], j->far + n, TOWN3_CHUNK_VERTICES - n);
    }
    j->far_count = n;
    Vec3 lo = vec3(ch->cx, 0.0f, ch->cz), hi = lo;
    grow_box(&lo, &hi, j->ground, j->ground_count, ch->cx, ch->cz);
    grow_box(&lo, &hi, j->far, n, ch->cx, ch->cz);
    for (int k = ch->first; k < ch->first + ch->count; k++) {   /* NEAR reaches higher than FAR (chimneys, plant) */
        const Town3Place *p = &t->place[t->order[k]];
        hi.y = SDL_max(hi.y, p->top);
    }
    ch->lo = lo;
    ch->hi = hi;
}

/* ---- The furniture's meshes ----------------------------------------------------- */

/* The trees' looks: two broadleaves, a small one, a pine (TOWN3_TREE_KINDS). */
static Props3Tree tree_kind(int kind, Uint32 *seed)
{
    static const Props3TreeKind KINDS[TOWN3_TREE_KINDS] = { PROPS3_TREE_BROADLEAF, PROPS3_TREE_BROADLEAF, PROPS3_TREE_BROADLEAF, PROPS3_TREE_PINE };
    static const float HEIGHTS[TOWN3_TREE_KINDS] = { 9.0f, 7.5f, 5.0f, 11.0f };
    static const Uint32 SEEDS[TOWN3_TREE_KINDS] = { 11u, 23u, 37u, 41u };
    Props3Tree tree = props3_tree_default(KINDS[kind]);
    tree.height = HEIGHTS[kind];
    *seed = SEEDS[kind];
    return tree;
}

/* Draws through 'collect' with 'draw' and makes 'm' of what it wrote. */
static bool collect_mesh(Depth3 *collect, Depth3Vertex *scratch, int capacity, Depth3Mesh *m, Depth3 *d, int what, bool low,
                         Town3 *t)
{
    depth3_begin_collect(collect, scratch, (Uint32)capacity);
    (void)depth3_begin(collect, NULL);
    if (what < 0) {
        Props3Lamp lamp = props3_lamp_default();
        lamp.height = 6.5f;            /* a street lamp, not a garden one */
        lamp.pole_radius = 0.09f;
        lamp.arm = 1.2f;
        lamp.light_radius = 20.0f;
        lamp.light_strength = 2.4f;
        t->lamp_light = props3_lamp_post(collect, vec3(0.0f, 0.0f, 0.0f), 0.0f, &lamp);
    } else {
        Props3View view = props3_view_default();
        view.wind = vec3(0.0f, 0.0f, 0.0f);   /* still: the mesh is made once */
        view.flutter = 0.0f;
        view.low = low;
        Uint32 seed;
        const Props3Tree tree = tree_kind(what, &seed);
        props3_tree(collect, &view, vec3(0.0f, 0.0f, 0.0f), &tree, seed);
    }
    depth3_end(collect, NULL, NULL);
    const Uint32 n = collect->count - collect->count % 3u;
    return n >= 3 && depth3_mesh_init(m, d, scratch, n);
}

bool town3_make_furniture_meshes(Town3 *t, Depth3 *d, Depth3 *collect, Depth3Vertex *scratch, int capacity)
{
    bool ok = collect_mesh(collect, scratch, capacity, &t->lamp_mesh, d, -1, false, t);
    for (int k = 0; ok && k < TOWN3_TREE_KINDS; k++) {
        ok = collect_mesh(collect, scratch, capacity, &t->tree_mesh[k][0], d, k, false, t) &&
             collect_mesh(collect, scratch, capacity, &t->tree_mesh[k][1], d, k, true, t);
    }
    return ok;
}
