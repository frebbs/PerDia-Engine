/* =============================================================================
 * render3d/planet3d_build.c: the cube sphere, one patch built, and the index
 * of patches (see planet3d.h and planet3d_internal.h)
 *
 * Everything that builds a patch is here and is PURE: it reads the planet's
 * desc and the patch's key and writes only what it is handed (an output
 * buffer and a scratch area), so the job queue's workers run it on any
 * thread and get the same bits. planet3_build_patch is that work, public
 * (planet3d.h): the planet's jobs and a headless host (gen/perdia_gen) call
 * the same function.
 *
 * THE INDEX finds the slot holding a key: an open-addressing hash table
 * (a key's home is its hash; a taken place sends it on to the next), with
 * twice as many places as slots, so it is never more than half full and a
 * search ends in a step or two. A key taken out moves the keys after it
 * back ("backward shift"), so a search never stops early at a hole. The
 * index is the owner thread's alone: no job touches it.
 * ============================================================================= */

#include "render3d/planet3d_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"   /* hash_mix_u32: a key's home in the index */

enum { SIDE = PLANET3_SIDE, INDEX_SIZE = PLANET3_INDEX_SIZE };

/* ---- The cube sphere ------------------------------------------------------------- */

/* Each face's outward axis and the two axes across it (u and v). */
static const double FACE[6][3][3] = {
    { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },  { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
    { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },  { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
    { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },   { { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
};

DVec3 planet3_face_dir(int face, double u, double v)
{
    const double (*f)[3] = FACE[face];   /* a pointer to the face's three rows */
    const double x = f[0][0] + u * f[1][0] + v * f[2][0];
    const double y = f[0][1] + u * f[1][1] + v * f[2][1];
    const double z = f[0][2] + u * f[1][2] + v * f[2][2];
    /* The spherified cube: (x, y, z) on the cube to a point of the unit
     * sphere, spread so the face's squares stay close to one size (a plain
     * normalise would crowd them at the face's corners). Exact at |x| = 1
     * etc.; continuous across faces, so their edges meet. */
    const double x2 = x * x, y2 = y * y, z2 = z * z;
    const DVec3 s = dvec3(x * SDL_sqrt(1.0 - y2 * 0.5 - z2 * 0.5 + y2 * z2 / 3.0),
                          y * SDL_sqrt(1.0 - z2 * 0.5 - x2 * 0.5 + z2 * x2 / 3.0),
                          z * SDL_sqrt(1.0 - x2 * 0.5 - y2 * 0.5 + x2 * y2 / 3.0));
    return dvec3_normalise(s, dvec3(0.0, 1.0, 0.0));   /* beyond the face (a sample past its edge): still a direction */
}

/* ---- The index ---------------------------------------------------------------------- */

static int home(Uint64 k)
{
    return (int)(hash_mix_u32((Uint32)k ^ hash_mix_u32((Uint32)(k >> 32))) % INDEX_SIZE);
}

int planet3_find(const Planet3 *p, Uint64 k)
{
    for (int at = home(k);; at = (at + 1) % INDEX_SIZE) {
        const int s = (int)p->index[at] - 1;
        if (s < 0) return -1;
        if (p->patch[s].key == k) return s;
    }
}

void planet3_index_add(Planet3 *p, Uint64 k, int slot)
{
    int at = home(k);
    while (p->index[at] != 0) at = (at + 1) % INDEX_SIZE;
    p->index[at] = (Uint16)(slot + 1);
}

/* Takes 'k' out, moving back each key after it that would otherwise be
 * cut off from its home by the new hole. */
void planet3_index_remove(Planet3 *p, Uint64 k)
{
    int hole = home(k);
    while (p->index[hole] != 0 && p->patch[p->index[hole] - 1].key != k) hole = (hole + 1) % INDEX_SIZE;
    if (p->index[hole] == 0) return;
    p->index[hole] = 0;
    for (int at = (hole + 1) % INDEX_SIZE; p->index[at] != 0; at = (at + 1) % INDEX_SIZE) {
        const int h = home(p->patch[p->index[at] - 1].key);
        /* Its home lies cyclically in (hole, at]: it is still reachable; else it moves into the hole. */
        const bool reachable = hole <= at ? (h > hole && h <= at) : (h > hole || h <= at);
        if (reachable) continue;
        p->index[hole] = p->index[at];
        p->index[at] = 0;
        hole = at;
    }
}

/* ---- Building a patch --------------------------------------------------------------- */

/* Sample 's' of the scratch as a vertex at 'at' (its glow its emissive). */
static Depth3Vertex vertex(const Planet3Scratch *w, int s, Vec3 at, float pattern)
{
    Depth3Vertex v;
    SDL_memset(&v, 0, sizeof v);   /* solid */
    v.x = at.x; v.y = at.y; v.z = at.z;
    v.nx = w->normal[s].x; v.ny = w->normal[s].y; v.nz = w->normal[s].z;
    v.r = w->color[s].r; v.g = w->color[s].g; v.b = w->color[s].b;
    v.emissive = w->glow[s];
    v.pattern = pattern;
    v.see_through = w->ground[s];   /* the kind of ground (depth3_ground_code): 0 or below, solid either way */
    v.water = w->water[s];          /* the water's level over it (the sea's shading reads it) */
    return v;
}

/* The patch's samples: a SIDE x SIDE grid, one beyond each edge (for the
 * edge's normals), relative to 'centre'; then each grid point's normal
 * from its four neighbours. Reads only 'desc': any thread. */
static void sample_patch(const Planet3Desc *desc, Planet3Scratch *w, int face, double u0, double v0, double side,
                         DVec3 centre)
{
    const double step = side / (double)PLANET3_GRID;
    const double quad = desc->radius * (SDL_PI_D * 0.5) * step * 0.5;   /* metres a quad, roughly */
    for (int b = 0; b < SIDE; b++) {
        for (int a = 0; a < SIDE; a++) {
            const DVec3 dir = planet3_face_dir(face, u0 + step * (a - 1), v0 + step * (b - 1));
            Planet3Sample got = { .height = 0.0f, .albedo = { 0.5f, 0.5f, 0.5f, 1.0f }, .glow = 0.0f, .ground = 0.0f,
                                  .water = 0.0f };
            desc->surface(desc->ctx, dir, quad, &got);
            const int s = b * SIDE + a;
            w->pos[s] = dvec3_relative(dvec3_scale(dir, desc->radius + (double)got.height), centre);
            w->dir[s] = dvec3_to_vec3(dir);
            w->color[s] = got.albedo;
            w->glow[s] = SDL_max(got.glow, 0.0f);
            w->ground[s] = SDL_min(got.ground, 0.0f);   /* a ground code is 0 or below: never a see-through */
            w->water[s] = SDL_isnanf(got.water) ? 0.0f : got.water;   /* a NaN level would flood or dry a whole face */
        }
    }
    for (int b = 1; b < SIDE - 1; b++) {
        for (int a = 1; a < SIDE - 1; a++) {
            const int s = b * SIDE + a;
            const Vec3 du = vec3_sub(w->pos[s + 1], w->pos[s - 1]), dv = vec3_sub(w->pos[s + SIDE], w->pos[s - SIDE]);
            Vec3 n = vec3_normalise(vec3_cross(du, dv), w->dir[s]);
            if (vec3_dot(n, w->dir[s]) < 0.0f) n = vec3_scale(n, -1.0f);   /* out of the planet, whichever way the face runs */
            w->normal[s] = n;
        }
    }
}

/* THE PATCH'S VERTICES: the grid's (G + 1)^2 points, row by row (vertex
 * b * (G + 1) + a), then the skirt's foot along each edge in turn: G + 1
 * points under the bottom row, the top row, the left column, the right
 * column. The skirt's top is the grid's own edge. */
enum { POINTS = PLANET3_GRID + 1, TOP = PLANET3_GRID_VERTICES };

/* The grid point (a, b) of an edge: k along edge e. */
static int edge_point(int e, int k)
{
    const int g = PLANET3_GRID;
    const int a = e < 2 ? k : (e == 2 ? 0 : g), b = e < 2 ? (e == 0 ? 0 : g) : k;
    return b * POINTS + a;
}

void planet3_patch_numbers(Uint16 *out)
{
    Uint32 n = 0;
    for (int b = 0; b < PLANET3_GRID; b++) {
        for (int a = 0; a < PLANET3_GRID; a++) {
            const Uint16 v00 = (Uint16)(b * POINTS + a), v10 = (Uint16)(v00 + 1);
            const Uint16 v01 = (Uint16)(v00 + POINTS), v11 = (Uint16)(v01 + 1);
            out[n++] = v00; out[n++] = v10; out[n++] = v11;
            out[n++] = v00; out[n++] = v11; out[n++] = v01;
        }
    }
    for (int e = 0; e < 4; e++) {
        for (int k = 0; k < PLANET3_GRID; k++) {
            const Uint16 t0 = (Uint16)edge_point(e, k), t1 = (Uint16)edge_point(e, k + 1);
            const Uint16 f0 = (Uint16)(TOP + e * POINTS + k), f1 = (Uint16)(f0 + 1);
            out[n++] = t0; out[n++] = t1; out[n++] = f1;
            out[n++] = t0; out[n++] = f1; out[n++] = f0;
        }
    }
}

/* The skirt's foot under each edge point, after the grid in 'out'. Deep
 * enough for the gap to a patch a level coarser (its quads are twice as
 * wide; the gap is at most the rise over one of them, and the sphere's own
 * bulge under it). */
static void add_skirt(const Planet3Desc *desc, const Planet3Scratch *w, double side, Depth3Vertex *out)
{
    const double quad = desc->radius * (SDL_PI_D * 0.5) * side * 0.5 / (double)PLANET3_GRID;
    const float depth = (float)(SDL_min(quad * 2.0, (double)desc->relief * 2.0) + quad * quad / desc->radius + 1.0);
    for (int e = 0; e < 4; e++) {
        for (int k2 = 0; k2 < POINTS; k2++) {
            const int g = edge_point(e, k2), a = g % POINTS, b = g / POINTS;
            const int s = (b + 1) * SIDE + (a + 1);
            const Vec3 foot = vec3_sub(w->pos[s], vec3_scale(w->dir[s], depth));
            out[TOP + e * POINTS + k2] = vertex(w, s, foot, desc->pattern);
        }
    }
}

int planet3_build_patch(const Planet3Desc *desc, int face, int level, Uint32 i, Uint32 j, bool skirt,
                        Planet3Scratch *scratch, Depth3Vertex *out, DVec3 *centre)
{
    if (desc == NULL || desc->surface == NULL || !(desc->radius > 0.0) || face < 0 || face > 5 || level < 0 ||
        level >= PLANET3_LEVELS || i >= (1u << level) || j >= (1u << level)) {
        return 0;
    }
    double u0, v0, side;
    planet3_key_square(planet3_make_key(face, level, i, j), &u0, &v0, &side);
    *centre = dvec3_scale(planet3_face_dir(face, u0 + side * 0.5, v0 + side * 0.5), desc->radius);
    sample_patch(desc, scratch, face, u0, v0, side, *centre);
    for (int b = 0; b < POINTS; b++) {
        for (int a = 0; a < POINTS; a++) {
            const int s = (b + 1) * SIDE + (a + 1);
            out[b * POINTS + a] = vertex(scratch, s, scratch->pos[s], desc->pattern);
        }
    }
    if (!skirt) return PLANET3_GRID_VERTICES;
    add_skirt(desc, scratch, side, out);
    return PLANET3_PATCH_VERTICES;
}

void planet3_make_patch(const Planet3Desc *desc, Planet3Scratch *w, Uint64 k, Depth3Vertex *out, DVec3 *centre)
{
    (void)planet3_build_patch(desc, planet3_key_face(k), planet3_key_level(k), planet3_key_i(k), planet3_key_j(k), true,
                              w, out, centre);
}

void planet3_build_job(void *data, int worker)
{
    Planet3Job *job = data;   /* the void pointer back to what jobs_add was given */
    const Planet3 *p = job->planet;
    /* The scratch of this worker number: no other job runs on this worker
     * now, and no other planet uses this planet's scratch. */
    Planet3Scratch *w = &p->work->scratch[SDL_clamp(worker, 0, (int)JOBS_WORKERS_MAX - 1)];
    planet3_make_patch(&p->desc, w, job->key, job->vertices, &job->centre);
}
