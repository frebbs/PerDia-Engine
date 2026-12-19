/* =============================================================================
 * tests/test_planet3d.c: the planet (render3d/planet3d.h), run headless, and
 * its jobs on a shared queue (core/jobs.h)
 *
 * The planet is made on a COLLECTING pass (depth3_begin_collect): its
 * meshes are CPU copies only, so patches are built, chosen and drawn with
 * no GPU. A test planet has a flat surface (every height 0), so where its
 * vertices must lie is known exactly. Checked:
 *   - the cube sphere's map, and the turn below a place;
 *   - from far: the roots alone, every vertex on the sphere or under it;
 *   - near the ground: the deepest patch under the eye, no ground twice, the
 *     far side culled, the pool's slots reused round the planet;
 *   - a pool too small to refine, and bad descs refused;
 *   - the same views give the same frames, patch for patch, with no queue
 *     and with a queue of 0 workers (jobs run inside jobs_add);
 *   - after settling, no queue, 0 workers and 4 workers draw the same
 *     patches, with the same vertices bit for bit (threads change when a
 *     patch arrives, never what it is);
 *   - a planet released with its jobs in flight leaves its queue empty;
 *   - two planets on one queue each settle on their own patches, and never
 *     touch a slot of the queue that is not theirs;
 *   - the generator alone (planet3_build_patch, no planet, no pass): the
 *     same patch twice is the same bytes; with and without its skirt the
 *     grid is the same; two neighbours agree along their shared edge, on
 *     one face and across two; a patch that does not exist is refused;
 *   - the surface's glow: each vertex's emissive, the skirt's too, and the
 *     desc's material code (the night flag in it) on every vertex;
 *   - the water's level (a lake): each vertex's as its sample gave it, the
 *     skirt's too, the sea's (0) where the surface gives none, never a NaN.
 * 'static' arrays and planets: a patch drawn out in full is about 7,000
 * vertices, and a Planet3 about 450 KB, too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "render3d/planet3d.h"

enum { COLLECT = 8 * PLANET3_PATCH_INDICES };   /* a patch drawn into a collecting pass writes its triangles out in full */
static Depth3Vertex g_buf[COLLECT];
static Planet3 g_planet;
static Planet3 g_other;   /* the second planet on a shared queue */
static Jobs g_jobs;
static const double RADIUS = 1000.0;

/* A smooth sphere of plain grey. */
static void flat_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx; (void)dir; (void)detail;
    out->height = 0.0f;
    out->albedo = (Color){ 0.5f, 0.5f, 0.5f, 1.0f };
}

/* Gentle waves, 20 m at most: a second planet that differs from the first. */
static void wavy_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx; (void)detail;
    out->height = (float)(20.0 * SDL_sin(dir.x * 5.0) * SDL_cos(dir.z * 7.0));
    out->albedo = (Color){ 0.6f, 0.4f, 0.3f, 1.0f };
}

/* A sphere whose glow is its direction's y over 0 (city lights, say, on its
 * northern half), and below 0 asks for a glow of -1 (refused: kept at 0). */
static void glowing_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx; (void)detail;
    out->glow = (float)dir.y;   /* the height and colour left as the planet filled them: 0, grey */
}

/* The waves again, the long way round (a few milliseconds a patch), so
 * jobs are surely still in the queue a moment after they are added. */
static void slow_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    double spin = 0.0;
    for (int i = 0; i < 400; i++) spin += SDL_sin(dir.y * (double)i);
    wavy_surface(ctx, dir, detail, out);
    out->height += (float)(spin * 1e-12);   /* far below a float's step here: the same waves */
}

/* A lake: where the direction's x is above 0.5 the water stands 30 m above the
 * sea, over a bed 30 m deep there (100 m * (x - 0.5) lower still); a NaN
 * level asked for where z is above 0.9 (refused: the sea's level kept). */
static void lake_surface(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    (void)ctx; (void)detail;
    if (dir.x > 0.5) {
        out->water = 30.0f;
        out->height = (float)(-100.0 * (dir.x - 0.5));
    }
    if (dir.z > 0.9) out->water = SDL_sqrtf(-1.0f);   /* a NaN */
}

/* Another user's job on the shared queue: writes 42 into its int. */
static void row_of_other_user(void *data, int worker)
{
    (void)worker;
    *(int *)data = 42;
}

static bool make_on(Planet3 *p, Depth3 *d, Planet3Surface surface, int slots, Jobs *jobs)
{
    const Planet3Desc desc = { .radius = RADIUS, .relief = surface == flat_surface ? 0.0f : 20.0f, .surface = surface,
                               .ctx = NULL, .slots = slots, .jobs = jobs };
    return planet3_init(p, d, &desc);
}

static bool make_flat(Depth3 *d, int slots)
{
    depth3_begin_collect(d, g_buf, COLLECT);
    return make_on(&g_planet, d, flat_surface, slots, NULL);
}

/* A view from 'eye' (planet frame), looking at the centre, no cone. */
static Planet3View view_from(DVec3 eye, int builds)
{
    return (Planet3View){ .eye = eye, .forward = dvec3_normalise(dvec3_scale(eye, -1.0), dvec3(0, -1, 0)), .cone = 0.0f,
                          .pixels = 1000.0f, .target = 10.0f, .builds = builds };
}

/* Updates planet 'p' until the view is complete. */
static void settle(Planet3 *p, Depth3 *d, DVec3 eye)
{
    const Planet3View v = view_from(eye, 8);
    planet3_settle(p, d, &v, 100000);
}

/* This frame's drawn patches of 'p', as a sorted list of keys (sorted, so
 * the comparison says only WHICH patches). Returns how many. */
static int drawn_keys(const Planet3 *p, Uint64 *out)
{
    for (int i = 0; i < p->draw_count; i++) out[i] = p->patch[p->draw[i]].key;
    for (int i = 1; i < p->draw_count; i++) {
        const Uint64 k = out[i];
        int j = i - 1;
        for (; j >= 0 && out[j] > k; j--) out[j + 1] = out[j];
        out[j + 1] = k;
    }
    return p->draw_count;
}

/* The slot of 'p' holding 'key' (it is there: it was drawn). */
static int slot_of(const Planet3 *p, Uint64 key)
{
    for (int s = 0; s < p->desc.slots; s++) {
        if (p->patch[s].key == key) return s;
    }
    return 0;
}

/* Patch 'a' holds patch 'b' (or is it): same face, and b's square inside a's. */
static bool holds(Uint64 a, Uint64 b)
{
    const int la = (int)((a >> 48) & 31u), lb = (int)((b >> 48) & 31u);
    if (((a >> 56) & 7u) != ((b >> 56) & 7u) || lb < la) return false;
    const Uint32 ia = (Uint32)((a >> 24) & 0xFFFFFFu), ja = (Uint32)(a & 0xFFFFFFu);
    const Uint32 ib = (Uint32)((b >> 24) & 0xFFFFFFu), jb = (Uint32)(b & 0xFFFFFFu);
    return (ib >> (lb - la)) == ia && (jb >> (lb - la)) == ja;
}

/* No patch drawn this frame holds another drawn patch: no ground twice. */
static bool no_overlap(void)
{
    for (int i = 0; i < g_planet.draw_count; i++) {
        for (int j = 0; j < g_planet.draw_count; j++) {
            if (i != j && holds(g_planet.patch[g_planet.draw[i]].key, g_planet.patch[g_planet.draw[j]].key)) return false;
        }
    }
    return true;
}

/* The cube sphere: every direction has length 1, and two faces meet where they share an edge. */
static void test_cube_sphere(void)
{
    bool unit = true;
    for (int f = 0; f < 6; f++) {
        for (int k = 0; k <= 8; k++) {
            const DVec3 d = planet3_face_dir(f, -1.0 + 0.25 * k, 0.3);
            unit = unit && SDL_fabs(dvec3_length(d) - 1.0) < 1e-12;
        }
    }
    CHECK(unit);
    const DVec3 a = planet3_face_dir(0, -1.0, 0.4), b = planet3_face_dir(4, 1.0, 0.4);   /* +x's and +z's shared edge */
    CHECK(dvec3_distance(a, b) < 1e-12);
    /* The turn below: the place at (lat, lon) is straight down the world's y axis. */
    const Planet3Turn t = planet3_turn_below(-0.2, 1.1);
    const DVec3 up = planet3_dir_in_planet(&t, dvec3(0.0, 1.0, 0.0));
    CHECK(dvec3_distance(up, dvec3(SDL_cos(-0.2) * SDL_sin(1.1), SDL_sin(-0.2), SDL_cos(-0.2) * SDL_cos(1.1))) < 1e-12);
}

/* From far away: the roots alone, drawn whole, but the far side's (face
 * -y, wholly behind the horizon seen from far above +y); every vertex of a
 * patch's top on the sphere, the skirt's below it. */
static void test_far(void)
{
    Depth3 d;
    REQUIRE(make_flat(&d, 32));
    CHECK(g_planet.stats.used == 0 && g_planet.patch[5].key != 0 && g_planet.patch[6].key == 0);
    planet3_update(&g_planet, &d, &(Planet3View){ .eye = dvec3(0.0, 100.0 * RADIUS, 0.0), .pixels = 1000.0f,
                                                   .target = 10.0f, .builds = 8 });
    CHECK(g_planet.draw_count == 5 && g_planet.stats.built == 0 && g_planet.stats.deepest == 0);
    CHECK(g_planet.stats.triangles == 5 * PLANET3_PATCH_INDICES / 3);
    /* Drawn with the centre at the origin, unturned: the vertices are where they are on the planet. */
    REQUIRE(depth3_begin(&d, NULL));
    const Planet3Turn none = { dvec3(1, 0, 0), dvec3(0, 1, 0), dvec3(0, 0, 1) };
    planet3_draw(&g_planet, &d, dvec3(0.0, 0.0, 0.0), &none);
    depth3_end(&d, NULL, NULL);
    CHECK(d.count == 5u * PLANET3_PATCH_INDICES);
    int on = 0, below = 0, wrong = 0;
    for (Uint32 i = 0; i < d.count; i++) {
        const Depth3Vertex *v = &g_buf[i];
        const double r = SDL_sqrt((double)v->x * v->x + (double)v->y * v->y + (double)v->z * v->z);
        const double n = SDL_sqrt((double)v->nx * v->nx + (double)v->ny * v->ny + (double)v->nz * v->nz);
        const double out = ((double)v->x * v->nx + (double)v->y * v->ny + (double)v->z * v->nz) / r;
        if (SDL_fabs(n - 1.0) > 1e-3 || out < 0.9) wrong++;   /* length 1, and out of a smooth sphere */
        if (SDL_fabs(r - RADIUS) < 0.01) on++;
        else if (r < RADIUS) below++;
        else wrong++;
    }
    CHECK(wrong == 0 && on >= 5 * PLANET3_GRID * PLANET3_GRID * 6 && below > 0);
    planet3_release(&g_planet);
    CHECK(!g_planet.made && g_planet.work == NULL);
    planet3_release(&g_planet);   /* twice: safe */
}

/* Close to the ground: the patch below the eye is the finest; no ground is
 * drawn twice; moving round the planet reuses the pool's slots. */
static void test_near(void)
{
    Depth3 d;
    REQUIRE(make_flat(&d, 160));
    const DVec3 eye = dvec3(0.0, RADIUS + 5.0, 0.0);
    settle(&g_planet, &d, eye);
    const Planet3Stats st = g_planet.stats;
    CHECK(st.deepest >= 6 && st.drawn > 6 && st.used <= 160 && no_overlap());
    /* The drawn patch nearest the eye is the deepest drawn. */
    int nearest = -1;
    double best = 1e30;
    for (int i = 0; i < g_planet.draw_count; i++) {
        const double dist = dvec3_distance(g_planet.patch[g_planet.draw[i]].centre, eye);
        if (dist < best) { best = dist; nearest = i; }
    }
    REQUIRE(nearest >= 0);
    CHECK((int)((g_planet.patch[g_planet.draw[nearest]].key >> 48) & 31u) == st.deepest);
    /* The far side is beyond the horizon: nothing of face -y (3) is drawn. */
    bool far_side = false;
    for (int i = 0; i < g_planet.draw_count; i++) far_side = far_side || ((g_planet.patch[g_planet.draw[i]].key >> 56) & 7u) == 3u;
    CHECK(!far_side);
    /* Round to the other side: refined there in the same pool. */
    settle(&g_planet, &d, dvec3(0.0, -(RADIUS + 5.0), 0.0));
    CHECK(g_planet.stats.deepest >= 6 && g_planet.stats.used <= 160 && no_overlap());
    planet3_release(&g_planet);
}

/* A pool too small to refine: still the whole visible planet, coarser. */
static void test_small_pool(void)
{
    Depth3 d;
    REQUIRE(make_flat(&d, 8));
    settle(&g_planet, &d, dvec3(0.0, RADIUS + 5.0, 0.0));
    CHECK(g_planet.stats.used <= 8 && g_planet.stats.drawn >= 1 && no_overlap() && g_planet.stats.deepest <= 1);
    planet3_release(&g_planet);
    Planet3Desc bad = { .radius = RADIUS, .surface = flat_surface, .slots = 5 };
    CHECK(!planet3_init(&g_planet, &d, &bad));
    bad.slots = 32;
    bad.surface = NULL;
    CHECK(!planet3_init(&g_planet, &d, &bad) && !g_planet.made);
}

/* One frame's record: the stats and the drawn slots' keys, in draw order. */
typedef struct Frame {
    Planet3Stats stats;
    int          count;
    Uint64       keys[256];
} Frame;

/* Flies the eye down and along over 40 updates of at most 4 builds each,
 * recording every frame into 'out'. */
static void fly(Depth3 *d, Frame *out)
{
    for (int f = 0; f < 40; f++) {
        const double t = (double)f / 39.0;
        const DVec3 eye = dvec3(400.0 * t, RADIUS + 300.0 - 280.0 * t, -200.0 * t);
        planet3_update(&g_planet, d, &(Planet3View){ .eye = eye, .forward = dvec3(0.0, -1.0, 0.0), .cone = 0.9f,
                                                      .pixels = 1000.0f, .target = 10.0f, .builds = 4 });
        Frame *fr = &out[f];
        SDL_memset(fr, 0, sizeof *fr);
        fr->stats = g_planet.stats;
        fr->count = SDL_min(g_planet.draw_count, 256);
        for (int i = 0; i < fr->count; i++) fr->keys[i] = g_planet.patch[g_planet.draw[i]].key;
    }
}

/* With no queue, and with a queue of 0 workers, the same views give the
 * same frames: every update's stats and drawn patches, in order. */
static void test_deterministic(void)
{
    static Frame none[40], inline_jobs[40];
    Depth3 d;
    REQUIRE(make_flat(&d, 400));
    fly(&d, none);
    planet3_release(&g_planet);
    REQUIRE(jobs_init(&g_jobs, 0, "test_planet3d"));
    depth3_begin_collect(&d, g_buf, COLLECT);
    REQUIRE(make_on(&g_planet, &d, flat_surface, 400, &g_jobs));
    fly(&d, inline_jobs);
    planet3_release(&g_planet);
    CHECK(jobs_busy(&g_jobs) == 0);
    jobs_shutdown(&g_jobs);
    CHECK(SDL_memcmp(none, inline_jobs, sizeof none) == 0);
    CHECK(none[39].stats.deepest >= 4 && none[39].stats.built > 0 && none[10].stats.built <= 4);
}

/* Settled from one eye: no queue, a queue of 0 workers and one of 4 give
 * the same patches drawn, each with the same vertices, bit for bit. */
static void test_same_patches(void)
{
    static Uint64 keys[3][PLANET3_SLOTS_MAX];
    static Depth3Vertex verts[64][PLANET3_PATCH_VERTICES];   /* the first drawn patches' vertices, from no queue */
    const DVec3 eye = dvec3(300.0, RADIUS + 60.0, -100.0);
    int count[3] = { 0 };
    bool same_vertices = true;
    for (int run = 0; run < 3; run++) {
        Depth3 d;
        depth3_begin_collect(&d, g_buf, COLLECT);
        if (run > 0) REQUIRE(jobs_init(&g_jobs, run == 1 ? 0 : 4, "test_planet3d"));
        REQUIRE(make_on(&g_planet, &d, flat_surface, 1500, run > 0 ? &g_jobs : NULL));
        settle(&g_planet, &d, eye);
        planet3_update(&g_planet, &d, &(Planet3View){ .eye = eye, .pixels = 1000.0f, .target = 10.0f, .builds = 8,
                                                       .forward = dvec3(0.0, -1.0, 0.0) });
        CHECK(g_planet.stats.building == 0 && g_planet.stats.asked == 0 && g_planet.stats.deepest >= 4);
        count[run] = drawn_keys(&g_planet, keys[run]);
        for (int i = 0; i < SDL_min(count[run], 64); i++) {
            const Depth3Mesh *m = &g_planet.patch[slot_of(&g_planet, keys[run][i])].mesh;
            if (run == 0) SDL_memcpy(verts[i], m->vertices, sizeof verts[i]);
            else same_vertices = same_vertices && SDL_memcmp(verts[i], m->vertices, sizeof verts[i]) == 0;
        }
        planet3_release(&g_planet);
        if (run > 0) {
            CHECK(jobs_busy(&g_jobs) == 0);
            jobs_shutdown(&g_jobs);
        }
    }
    CHECK(count[0] > 6 && count[0] == count[1] && count[0] == count[2]);
    CHECK(SDL_memcmp(keys[0], keys[1], (size_t)count[0] * sizeof keys[0][0]) == 0);
    CHECK(SDL_memcmp(keys[0], keys[2], (size_t)count[0] * sizeof keys[0][0]) == 0);
    CHECK(same_vertices);
}

/* A planet released with its jobs waiting and running in its queue (4
 * workers, used by the planet alone) takes them all out: the queue is empty. */
static void test_release_busy(void)
{
    Depth3 d;
    depth3_begin_collect(&d, g_buf, COLLECT);
    REQUIRE(jobs_init(&g_jobs, 4, "test_planet3d"));
    REQUIRE(make_on(&g_planet, &d, slow_surface, 400, &g_jobs));
    /* Near the ground with no cone: the roots' children are asked for, and
     * all handed to the queue by this one update (a few ms each, 4 at a time). */
    planet3_update(&g_planet, &d, &(Planet3View){ .eye = dvec3(0.0, RADIUS + 2.0, 0.0), .pixels = 1000.0f,
                                                   .target = 10.0f, .builds = 8, .forward = dvec3(0.0, -1.0, 0.0) });
    CHECK(g_planet.stats.building > 4 && jobs_busy(&g_jobs) > 0);
    planet3_release(&g_planet);
    CHECK(jobs_busy(&g_jobs) == 0 && !g_planet.made);
    jobs_shutdown(&g_jobs);
}

/* Two planets on one queue of 4 workers, with a slot of another user's
 * held DONE all along: each settles on the patches it settles on alone
 * with no queue, and neither touches the other user's slot. */
static void test_shared_queue(void)
{
    static Uint64 alone[2][PLANET3_SLOTS_MAX], shared[2][PLANET3_SLOTS_MAX];
    Planet3 *planets[2] = { &g_planet, &g_other };
    const Planet3Surface surfaces[2] = { flat_surface, wavy_surface };
    const DVec3 eyes[2] = { dvec3(300.0, RADIUS + 60.0, -100.0), dvec3(-RADIUS - 40.0, 100.0, 50.0) };
    int n_alone[2], n_shared[2];
    Depth3 d;
    depth3_begin_collect(&d, g_buf, COLLECT);
    for (int i = 0; i < 2; i++) {
        REQUIRE(make_on(planets[i], &d, surfaces[i], 1500, NULL));
        settle(planets[i], &d, eyes[i]);
        n_alone[i] = drawn_keys(planets[i], alone[i]);
        planet3_release(planets[i]);
    }
    REQUIRE(jobs_init(&g_jobs, 4, "test_planet3d"));
    static int other_data;
    const int other = jobs_add(&g_jobs, row_of_other_user, &other_data);
    REQUIRE(other >= 0);
    for (int i = 0; i < 2; i++) REQUIRE(make_on(planets[i], &d, surfaces[i], 1500, &g_jobs));
    /* Both updated every frame, as a host with two planets would. */
    bool settled[2] = { false, false };
    for (int f = 0; f < 4000 && !(settled[0] && settled[1]); f++) {
        for (int i = 0; i < 2; i++) {
            planet3_update(planets[i], &d, &(Planet3View){ .eye = eyes[i], .pixels = 1000.0f, .target = 10.0f,
                                                            .builds = 8, .forward = dvec3(0.0, -1.0, 0.0) });
            const Planet3Stats *st = &planets[i]->stats;
            settled[i] = st->built == 0 && st->asked == 0 && st->building == 0;
        }
        SDL_Delay(1);
    }
    CHECK(settled[0] && settled[1]);
    for (int i = 0; i < 2; i++) n_shared[i] = drawn_keys(planets[i], shared[i]);
    for (int i = 0; i < 2; i++) planet3_release(planets[i]);
    CHECK(jobs_state(&g_jobs, other) == JOB_DONE && jobs_busy(&g_jobs) == 1 && other_data == 42);   /* untouched */
    jobs_release(&g_jobs, other);
    jobs_shutdown(&g_jobs);
    for (int i = 0; i < 2; i++) {
        CHECK(n_alone[i] > 6 && n_alone[i] == n_shared[i]);
        CHECK(SDL_memcmp(alone[i], shared[i], (size_t)n_alone[i] * sizeof alone[i][0]) == 0);
    }
}

static Planet3Scratch g_scratch;   /* about 59 KB: static */

/* Patch (face, level, i, j) of the wavy planet, no skirt, into 'out'; the
 * vertex count (PLANET3_GRID_VERTICES). */
static int wavy_patch(int face, int level, Uint32 i, Uint32 j, Depth3Vertex *out, DVec3 *centre)
{
    const Planet3Desc desc = { .radius = RADIUS, .relief = 20.0f, .surface = wavy_surface };
    return planet3_build_patch(&desc, face, level, i, j, false, &g_scratch, out, centre);
}

/* The largest gap, in metres, between grid point (a0 + k * da, b0 + k * db)
 * of patch A and (a1 + k * da, b1 + k * db) of patch B, along an edge
 * (k = 0..GRID), each placed in the planet's frame in doubles. */
static double edge_gap(const Depth3Vertex *pa, DVec3 ca, int a0, int b0, const Depth3Vertex *pb, DVec3 cb, int a1, int b1,
                       int da, int db)
{
    enum { POINTS = PLANET3_GRID + 1 };
    double most = 0.0;
    for (int k = 0; k <= PLANET3_GRID; k++) {
        const Depth3Vertex *x = &pa[(b0 + k * db) * POINTS + a0 + k * da], *y = &pb[(b1 + k * db) * POINTS + a1 + k * da];
        const DVec3 p = dvec3_add(ca, dvec3(x->x, x->y, x->z)), q = dvec3_add(cb, dvec3(y->x, y->y, y->z));
        most = SDL_max(most, dvec3_distance(p, q));
    }
    return most;
}

static void test_build_patch(void)
{
    static Depth3Vertex a[PLANET3_PATCH_VERTICES], b[PLANET3_PATCH_VERTICES];
    DVec3 ca, cb;
    /* The same patch twice: the same bytes and the same centre. */
    REQUIRE(wavy_patch(2, 3, 5, 1, a, &ca) == PLANET3_GRID_VERTICES);
    REQUIRE(wavy_patch(2, 3, 5, 1, b, &cb) == PLANET3_GRID_VERTICES);
    CHECK(same_bytes(a, b, sizeof a[0] * PLANET3_GRID_VERTICES) && same_bytes(&ca, &cb, sizeof ca));
    /* With the skirt: the same grid first, then the skirt. */
    const Planet3Desc desc = { .radius = RADIUS, .relief = 20.0f, .surface = wavy_surface };
    REQUIRE(planet3_build_patch(&desc, 2, 3, 5, 1, true, &g_scratch, b, &cb) == PLANET3_PATCH_VERTICES);
    CHECK(same_bytes(a, b, sizeof a[0] * PLANET3_GRID_VERTICES));
    /* Neighbours on one face: (i, j)'s right column is (i + 1, j)'s left. */
    REQUIRE(wavy_patch(0, 2, 1, 1, a, &ca) && wavy_patch(0, 2, 2, 1, b, &cb));
    CHECK(edge_gap(a, ca, PLANET3_GRID, 0, b, cb, 0, 0, 0, 1) < 1e-3);
    /* ... and (i, j)'s top row is (i, j + 1)'s bottom. */
    REQUIRE(wavy_patch(0, 2, 1, 2, b, &cb));
    CHECK(edge_gap(a, ca, 0, PLANET3_GRID, b, cb, 0, 0, 1, 0) < 1e-3);
    /* Across two faces: +x's u = -1 edge is +z's u = +1 edge, row for row. */
    REQUIRE(wavy_patch(0, 2, 0, 3, a, &ca) && wavy_patch(4, 2, 3, 3, b, &cb));
    CHECK(edge_gap(a, ca, 0, 0, b, cb, PLANET3_GRID, 0, 0, 1) < 1e-3);
    CHECK(dvec3_distance(ca, cb) > 100.0);   /* two different patches */
    /* Patches that do not exist; the shared numbers stay inside the grid's vertices. */
    CHECK(wavy_patch(6, 0, 0, 0, a, &ca) == 0 && wavy_patch(0, 2, 4, 0, a, &ca) == 0 &&
          wavy_patch(0, PLANET3_LEVELS, 0, 0, a, &ca) == 0);
    static Uint16 numbers[PLANET3_PATCH_INDICES];
    planet3_patch_numbers(numbers);
    bool inside = true;
    for (int n = 0; n < PLANET3_GRID_INDICES; n++) inside = inside && numbers[n] < PLANET3_GRID_VERTICES;
    CHECK(inside);
}

/* THE GLOW (Planet3Sample.glow): each vertex's emissive is its sample's
 * glow (none below 0), the skirt's foot glows as its edge does, and the
 * desc's material code, the night flag in it, reaches every vertex. */
static void test_glow(void)
{
    static Depth3Vertex v[PLANET3_PATCH_VERTICES];
    const float night_code = depth3_material_night(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f));
    const Planet3Desc desc = { .radius = RADIUS, .relief = 0.0f, .surface = glowing_surface, .pattern = night_code };
    DVec3 centre;
    /* Face 4 (+z), level 1, the patch (1, 1): y from about 0 up to 0.7 (its upper half). Face 4's v runs along +y. */
    REQUIRE(planet3_build_patch(&desc, 4, 1, 1, 1, true, &g_scratch, v, &centre) == PLANET3_PATCH_VERTICES);
    bool matches = true, night = true, some = false;
    for (int i = 0; i < PLANET3_GRID_VERTICES; i++) {
        const DVec3 dir = dvec3_normalise(dvec3_add(centre, dvec3(v[i].x, v[i].y, v[i].z)), dvec3(0, 1, 0));
        matches = matches && SDL_fabs((double)v[i].emissive - SDL_max(dir.y, 0.0)) < 1e-4;
        night = night && v[i].pattern == night_code;
        some = some || v[i].emissive > 0.5f;
    }
    CHECK(matches && night && some && depth3_material_is_night(v[0].pattern));
    /* The skirt's foot under the first edge's first point glows as that point. */
    CHECK(v[PLANET3_GRID_VERTICES].emissive == v[0].emissive && v[PLANET3_PATCH_VERTICES - 1].pattern == night_code);
    /* The lower half of the same face: below the equator, no glow at all. */
    REQUIRE(planet3_build_patch(&desc, 4, 1, 1, 0, false, &g_scratch, v, &centre) == PLANET3_GRID_VERTICES);
    float most = 0.0f;
    for (int i = 0; i < PLANET3_GRID_VERTICES; i++) most = SDL_max(most, v[i].emissive);
    CHECK(most < 1e-4f && v[0].emissive >= 0.0f);
}

/* THE WATER'S LEVEL (Planet3Sample.water): each vertex carries its sample's
 * level as given (the skirt's foot its edge's), 0 (the sea's) where the
 * surface gives none, and a NaN is never passed on. */
static void test_water(void)
{
    static Depth3Vertex v[PLANET3_PATCH_VERTICES];
    const Planet3Desc desc = { .radius = RADIUS, .relief = 200.0f, .surface = lake_surface };
    DVec3 centre;
    /* Face 0 (+x), level 1, the patch (0, 0): x from about 0.58 to 1 (all in the lake). */
    int lake = 0, sea = 0;
    bool levels = true;
    for (int face = 0; face < 6; face++) {
        REQUIRE(planet3_build_patch(&desc, face, 1, 0, 0, true, &g_scratch, v, &centre) == PLANET3_PATCH_VERTICES);
        for (int i = 0; i < PLANET3_GRID_VERTICES; i++) {
            const DVec3 dir = dvec3_normalise(dvec3_add(centre, dvec3(v[i].x, v[i].y, v[i].z)), dvec3(0, 1, 0));
            const float want = dir.z > 0.9 + 1e-6 ? 0.0f : (dir.x > 0.5 + 1e-6 ? 30.0f : 0.0f);
            if (SDL_fabs(dir.x - 0.5) < 1e-6 || SDL_fabs(dir.z - 0.9) < 1e-6) continue;   /* on a border: either */
            levels = levels && !SDL_isnanf(v[i].water) && v[i].water == want;
            lake += v[i].water == 30.0f;
            sea += v[i].water == 0.0f;
        }
        for (int i = PLANET3_GRID_VERTICES; i < PLANET3_PATCH_VERTICES; i++) levels = levels && !SDL_isnanf(v[i].water);
    }
    CHECK(levels && lake > 100 && sea > 100);
    /* The skirt's foot under the first edge's first point: that point's level. */
    REQUIRE(planet3_build_patch(&desc, 0, 1, 0, 0, true, &g_scratch, v, &centre) == PLANET3_PATCH_VERTICES);
    CHECK(v[PLANET3_GRID_VERTICES].water == v[0].water && v[0].water == 30.0f);
    /* A surface that says nothing of water: the sea's level everywhere. */
    const Planet3Desc plain = { .radius = RADIUS, .relief = 0.0f, .surface = flat_surface };
    REQUIRE(planet3_build_patch(&plain, 0, 1, 0, 0, true, &g_scratch, v, &centre) == PLANET3_PATCH_VERTICES);
    bool none = true;
    for (int i = 0; i < PLANET3_PATCH_VERTICES; i++) none = none && v[i].water == 0.0f;
    CHECK(none);
}

int main(void)
{
    printf("test_planet3d\n");
    test_cube_sphere();
    test_far();
    test_near();
    test_small_pool();
    test_deterministic();
    test_same_patches();
    test_release_busy();
    test_shared_queue();
    test_build_patch();
    test_glow();
    test_water();
    return test_finish();
}
