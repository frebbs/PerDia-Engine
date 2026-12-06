/* =============================================================================
 * tests/test_flora3d.c: nature across a planet (render3d/flora3d.h), with no
 * window and no GPU
 *
 * The checks:
 *   - THE CELLS: a direction's cell holds its own middle; a neighbour's
 *     neighbour back is the cell itself; the layers' grids nest;
 *   - PLACEMENT IS PURE: a cell placed twice, and on two worker threads at
 *     once, gives the same bytes; a THIN cell keeps a subset of its wood
 *     cells' trees, at the same places;
 *   - THE KEEP-OUT callback is respected: nothing grows inside a circle it
 *     keeps clear, and things grow round it;
 *   - THE LEVELS: flora3_item_looks and flora3_fade at their boundaries;
 *   - THE POOLS: an eye flown from 3 km down to the ground over the flora
 *     on a collecting pass never makes a slot or room serve two cells, a
 *     record and its slot always agree, and a draw never adds more copies
 *     than max_copies;
 *   - THE FIELDS: plots, crops and hedges round a centre, none outside the
 *     ring; hedges are planted along the boundaries;
 *   - THE SURFACE RULE: nothing grows in the sea, woods grow on land;
 *   - RELEASE with jobs still in a queue of two worker threads: none left.
 * The Flora3 and the item buffers are 'static': far too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "render3d/flora3d.h"
#include "render3d/flora3d_internal.h"   /* the keys' parts and the cells' states */

static const double RADIUS = 20000.0;   /* a small planet: quick to walk round */
static const double GROUND = 12.0;      /* the test ground: a sphere this far above the radius */

static Flora3 g_flora;
static Depth3 g_collect;
static Depth3Vertex g_verts[4096];
static Flora3Item g_a[FLORA3_SCRATCH_ITEMS], g_b[FLORA3_SCRATCH_ITEMS], g_c[FLORA3_SCRATCH_ITEMS];

/* The test's rule: the same everywhere (woods of broadleaves and conifers). */
static void even_rule(const void *ctx, DVec3 dir, Flora3Here *out)
{
    (void)ctx;
    (void)dir;
    out->trees = 0.5f;
    out->bushes = 0.1f;
    out->rocks = 0.05f;
    out->grass = 0.6f;
    out->species[FLORA3_BROADLEAF] = 1.0f;
    out->species[FLORA3_CONIFER] = 1.0f;
}

static double sphere_ground(const void *ctx, DVec3 dir)
{
    (void)ctx;
    (void)dir;
    return RADIUS + GROUND;
}

/* The keep-out circle: 'ctx' a const KeepOut. */
typedef struct KeepOut {
    DVec3  centre;
    double metres;
} KeepOut;

static bool keep_circle(const void *ctx, DVec3 dir, Flora3Kind kind)
{
    (void)kind;   /* everything is kept out */
    const KeepOut *k = ctx;
    return dvec3_distance(dir, k->centre) * RADIUS < k->metres;
}

static Flora3Desc test_desc(void)
{
    Flora3Desc d = flora3_desc_default();
    d.radius = RADIUS;
    d.seed = 77u;
    d.rule = even_rule;
    d.ground = sphere_ground;
    return d;
}

/* A direction from two numbers (no randomness: a fixed walk over the sphere). */
static DVec3 dir_of(int i)
{
    const double a = (double)i * 0.6180339887, b = (double)i * 0.3819660113;
    return dvec3_normalise(dvec3(SDL_sin(a * 6.283) + 0.1, SDL_cos(b * 6.283) - 0.2, SDL_sin(b * 3.1) * 1.3), dvec3(0.0, 1.0, 0.0));
}

static void test_cells(void)
{
    const Flora3Desc d = test_desc();
    int side[FLORA3_LAYERS];
    for (int l = 0; l < FLORA3_LAYERS; l++) side[l] = flora3_cells_per_side(RADIUS, d.cell, (Flora3Layer)l);
    CHECK(side[FLORA3_LAYER_ITEMS] % FLORA3_THIN_SPAN == 0 && side[FLORA3_LAYER_THIN] * FLORA3_THIN_SPAN == side[FLORA3_LAYER_ITEMS]);
    CHECK(side[FLORA3_LAYER_COVER] == side[FLORA3_LAYER_ITEMS] * 4);
    int bad_middle = 0, bad_back = 0, bad_nest = 0;
    for (int i = 0; i < 400; i++) {
        const DVec3 dir = dir_of(i);
        for (int l = 0; l < FLORA3_LAYERS; l++) {
            const Uint64 key = flora3_cell_at(RADIUS, d.cell, (Flora3Layer)l, dir);
            if (key == 0 || flora3_cell_at(RADIUS, d.cell, (Flora3Layer)l, flora3_cell_middle(RADIUS, d.cell, key, NULL)) != key) bad_middle++;
            const Flora3Key k = flora3i_key_split(key);
            if (k.i > 0 && k.i < side[l] - 1) {
                const Flora3Key n = flora3i_key_split(flora3i_neighbour(&d, side, k, 1, 0));
                if (flora3i_neighbour(&d, side, n, -1, 0) != key) bad_back++;
            }
        }
        const Flora3Key wood = flora3i_key_split(flora3_cell_at(RADIUS, d.cell, FLORA3_LAYER_FULL, dir));
        const Flora3Key thin = flora3i_key_split(flora3_cell_at(RADIUS, d.cell, FLORA3_LAYER_THIN, dir));
        if (wood.face != thin.face || wood.i / FLORA3_THIN_SPAN != thin.i || wood.j / FLORA3_THIN_SPAN != thin.j) bad_nest++;
    }
    printf("  cells: %d sides %d/%d/%d/%d; bad middles %d, neighbours %d, nesting %d\n", 400, side[0], side[1], side[2], side[3], bad_middle,
           bad_back, bad_nest);
    CHECK(bad_middle == 0 && bad_back == 0 && bad_nest == 0);
}

/* Two worker threads placing one cell each into their own buffer. */
typedef struct PlaceJob {
    const Flora3Desc *desc;
    Uint64 key;
    Flora3Item *out;
    int count;
} PlaceJob;

static void place_job(void *data, int worker)
{
    (void)worker;
    PlaceJob *j = data;
    j->count = flora3_place(j->desc, j->key, 1.0f, j->out, FLORA3_SCRATCH_ITEMS, NULL, NULL);
}

static void test_place_pure(void)
{
    const Flora3Desc d = test_desc();
    const Uint64 key = flora3_cell_at(RADIUS, d.cell, FLORA3_LAYER_ITEMS, dir_of(5));
    DVec3 o1, o2;
    const int n1 = flora3_place(&d, key, 1.0f, g_a, FLORA3_SCRATCH_ITEMS, &o1, NULL);
    const int n2 = flora3_place(&d, key, 1.0f, g_b, FLORA3_SCRATCH_ITEMS, &o2, NULL);
    CHECK(n1 > 50 && n1 == n2 && same_bytes(g_a, g_b, sizeof(Flora3Item) * (size_t)n1) && o1.x == o2.x && o1.y == o2.y && o1.z == o2.z);
    static Jobs q;
    REQUIRE(jobs_init(&q, 2, "test_flora3d"));
    PlaceJob ja = { &d, key, g_b, 0 }, jb = { &d, key, g_c, 0 };
    REQUIRE(jobs_add(&q, place_job, &ja) >= 0 && jobs_add(&q, place_job, &jb) >= 0);
    jobs_wait(&q);
    jobs_shutdown(&q);
    CHECK(ja.count == n1 && jb.count == n1 && same_bytes(g_a, g_b, sizeof(Flora3Item) * (size_t)n1) &&
          same_bytes(g_a, g_c, sizeof(Flora3Item) * (size_t)n1));
    /* Every item stands on the ground (less the sink), upright, turned across it. */
    int bad = 0;
    for (int i = 0; i < n1; i++) {
        const DVec3 foot = dvec3_add(o1, dvec3_from_vec3(g_a[i].pos));
        const double r = dvec3_length(foot);
        if (SDL_fabs(r - (RADIUS + GROUND - d.sink)) > 0.01 || SDL_fabs(vec3_dot(g_a[i].up, g_a[i].side)) > 1e-4f || g_a[i].kind >= FLORA3_KINDS) bad++;
    }
    /* A THIN cell keeps a subset of its wood cells' trees, at the same places. */
    const Uint64 thin = flora3_cell_at(RADIUS, d.cell, FLORA3_LAYER_THIN, dir_of(5));
    DVec3 ot;
    const int nt = flora3_place(&d, thin, 0.3f, g_b, FLORA3_SCRATCH_ITEMS, &ot, NULL);
    int found = 0, trees_in_cell = 0;
    for (int i = 0; i < n1; i++) trees_in_cell += g_a[i].kind < FLORA3_TREE_KINDS ? 1 : 0;
    for (int t = 0; t < nt; t++) {
        const DVec3 p = dvec3_add(ot, dvec3_from_vec3(g_b[t].pos));
        for (int i = 0; i < n1; i++) {
            if (dvec3_distance(p, dvec3_add(o1, dvec3_from_vec3(g_a[i].pos))) < 0.01) { found++; break; }
        }
        if (g_b[t].kind >= FLORA3_TREE_KINDS) bad++;
    }
    printf("  place: %d items in a wood cell (%d trees), %d in its THIN cell kept at 0.3, %d of them in this wood cell\n", n1, trees_in_cell, nt,
           found);
    CHECK(bad == 0 && nt > 0 && found > 0 && found <= trees_in_cell);
}

static void test_keep_out(void)
{
    Flora3Desc d = test_desc();
    const KeepOut k = { dir_of(11), 150.0 };
    d.keep_out = keep_circle;
    d.keep_ctx = &k;
    int inside = 0, near = 0;
    for (int l = 0; l < FLORA3_LAYERS; l++) {
        const Uint64 key = flora3_cell_at(RADIUS, d.cell, (Flora3Layer)l, k.centre);
        DVec3 o;
        const int n = flora3_place(&d, key, 1.0f, g_a, FLORA3_SCRATCH_ITEMS, &o, NULL);
        for (int i = 0; i < n; i++) {
            const DVec3 dir = dvec3_normalise(dvec3_add(o, dvec3_from_vec3(g_a[i].pos)), dvec3(0.0, 1.0, 0.0));
            const double m = dvec3_distance(dir, k.centre) * RADIUS;
            inside += m < k.metres - 0.01 ? 1 : 0;
            near += m < k.metres + 60.0 ? 1 : 0;
        }
    }
    printf("  keep-out: %d inside the circle, %d just outside it\n", inside, near);
    CHECK(inside == 0 && near > 0);
}

static void test_levels(void)
{
    const Flora3Levels lv = { .near = 50.0f, .items = 400.0f, .full = 1500.0f, .far = 5000.0f, .cover = 40.0f, .band = 0.2f, .hysteresis = 0.1f };
    Flora3Look l[2];
    CHECK(flora3_item_looks(10.0f, &lv, l) == 1 && l[0].level == FLORA3_NEAR && l[0].see_through == 0.0f);
    CHECK(flora3_item_looks(55.0f, &lv, l) == 2 && l[0].level == FLORA3_MID && l[0].see_through == 0.0f && l[1].level == FLORA3_NEAR &&
          SDL_fabsf(l[1].see_through - 0.5f) < 1e-5f);
    CHECK(flora3_item_looks(61.0f, &lv, l) == 1 && l[0].level == FLORA3_MID && l[0].see_through == 0.0f);
    CHECK(flora3_item_looks(440.0f, &lv, l) == 1 && SDL_fabsf(l[0].see_through - 0.5f) < 1e-5f);
    CHECK(flora3_item_looks(480.0f, &lv, l) == 0);
    CHECK(flora3_fade(10.0f, 20.0f, 5.0f) == 0.0f && flora3_fade(22.5f, 20.0f, 5.0f) == 0.5f && flora3_fade(30.0f, 20.0f, 5.0f) == 1.0f);
    CHECK(flora3_fade(19.0f, 20.0f, 0.0f) == 0.0f && flora3_fade(20.0f, 20.0f, 0.0f) == 1.0f);
}

/* The pools' invariants after an update: each slot and room serves one
 * record, which points back at it; the counts stay within the desc's. */
static int check_pools(const Flora3 *f)
{
    int bad = 0, items = 0, cover = 0, rooms = 0;
    for (int r = 0; r < FLORA3_MAX_CELLS; r++) {
        const Flora3Cell *c = &f->cells[r];
        if (c->key == 0) continue;
        if (c->layer == FLORA3_LAYER_ITEMS) {
            items++;
            if (c->slot < 0 || c->slot >= f->desc.item_slots || !f->work->item_used[c->slot] || c->count > FLORA3_CELL_ITEMS) bad++;
        } else if (c->layer == FLORA3_LAYER_COVER) {
            cover++;
            if (c->slot < 0 || c->slot >= f->desc.cover_slots || !f->work->cover_used[c->slot] || c->count > FLORA3_COVER_ITEMS) bad++;
        } else if (c->slot >= 0) {
            rooms++;
            const Flora3Room *room = &f->rooms[c->slot];
            if (room->cell != r || c->count > (room->big ? FLORA3_ROOM_BIG : FLORA3_ROOM_SMALL)) bad++;
        }
        if (flora3i_key_split(c->key).layer != c->layer) bad++;
    }
    int used = 0;
    for (int s = 0; s < f->desc.item_slots; s++) used += f->work->item_used[s];
    for (int s = 0; s < f->desc.cover_slots; s++) used += f->work->cover_used[s];
    int held = 0;
    for (int k = 0; k < f->desc.far_big + f->desc.far_small; k++) held += f->rooms[k].cell >= 0 ? 1 : 0;
    if (used != items + cover || held != rooms || items > f->desc.item_slots || cover > f->desc.cover_slots) bad++;
    return bad;
}

static void test_pools(void)
{
    Flora3Desc d = test_desc();
    d.item_slots = 6;
    d.cover_slots = 8;
    d.far_big = 10;
    d.far_small = 20;
    d.max_copies = 900;
    d.inline_builds = 40;
    d.levels.far = 3000.0f;
    depth3_begin_collect(&g_collect, g_verts, 4096);
    REQUIRE(flora3_init(&g_flora, &g_collect, &d));
    const DVec3 at = dir_of(3), east = dvec3_normalise(dvec3_cross(dvec3(0.0, 1.0, 0.0), at), dvec3(1.0, 0.0, 0.0));
    int bad = 0, most_copies = 0, near_seen = 0, far_seen = 0, worst = 0;
    for (int step = 0; step < 60; step++) {
        const double height = 3000.0 * SDL_pow(0.001, step / 59.0) + 1.5;   /* 3 km down to the ground */
        const DVec3 dir = dvec3_normalise(dvec3_add(at, dvec3_scale(east, step * 40.0 / RADIUS)), at);
        const Flora3View v = { .eye = dvec3_scale(dir, RADIUS + GROUND + height), .forward = east, .cone = 0.9f, .pixels = 1000.0f };
        flora3_update(&g_flora, &g_collect, &v);
        bad += check_pools(&g_flora);
        REQUIRE(depth3_begin(&g_collect, NULL));
        Flora3Drawn drawn;
        const Planet3Turn none = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        flora3_draw(&g_flora, &g_collect, dvec3(0.0, 0.0, 0.0), &none, &drawn);
        depth3_end(&g_collect, NULL, NULL);
        const int copies = drawn.copies[0] + drawn.copies[1] + drawn.copies[2] + drawn.copies[3] + drawn.cover;
        most_copies = SDL_max(most_copies, copies);
        near_seen += drawn.copies[FLORA3_NEAR];
        far_seen += drawn.copies[FLORA3_FULL] + drawn.copies[FLORA3_THIN];
        worst = SDL_max(worst, g_flora.stats.cells[0] + g_flora.stats.cells[1] + g_flora.stats.cells[2] + g_flora.stats.cells[3]);
    }
    printf("  pools: %d bad, most copies a draw %d (of %d), cells known at most %d, NEAR copies %d, far %d, starved %d\n", bad, most_copies,
           d.max_copies, worst, near_seen, far_seen, g_flora.stats.starved);
    CHECK(bad == 0 && most_copies <= d.max_copies && near_seen > 0 && far_seen > 0 && worst <= FLORA3_MAX_CELLS);
    flora3_release(&g_flora);
    CHECK(!g_flora.made);
}

static void test_fields(void)
{
    Flora3Desc d = test_desc();
    d.fields = flora3_fields(dir_of(21), 300.0, 1500.0, 120.0f, 9u);
    Flora3Field a, b;
    const DVec3 c = d.fields.centre, east = dvec3_normalise(dvec3_cross(dvec3(0.0, 1.0, 0.0), c), dvec3(1.0, 0.0, 0.0));
    const DVec3 in_ring = dvec3_normalise(dvec3_add(c, dvec3_scale(east, 800.0 / RADIUS)), c);
    CHECK(flora3_field_at(&d.fields, RADIUS, in_ring, &a) && flora3_field_at(&d.fields, RADIUS, in_ring, &b));
    CHECK(a.crop == b.crop && a.hedge == b.hedge && a.crop >= 0 && a.crop < FLORA3_FIELD_CROPS && a.hedge >= 0.0f && a.ring > 0.0f);
    CHECK(!flora3_field_at(&d.fields, RADIUS, c, &a));   /* the town: no fields */
    CHECK(!flora3_field_at(&d.fields, RADIUS, dvec3_normalise(dvec3_add(c, dvec3_scale(east, 2000.0 / RADIUS)), c), &a));
    int hedges = 0, trees_in_fields = 0, crops = 0;
    for (int s = -6; s <= 6; s++) {
        const DVec3 dir = dvec3_normalise(dvec3_add(c, dvec3_scale(east, (double)s * 128.0 / RADIUS)), c);
        for (int l = 0; l < FLORA3_LAYERS; l += 3) {   /* ITEMS and COVER */
            DVec3 o;
            const int n = flora3_place(&d, flora3_cell_at(RADIUS, d.cell, (Flora3Layer)l, dir), 1.0f, g_a, FLORA3_SCRATCH_ITEMS, &o, NULL);
            for (int i = 0; i < n; i++) {
                hedges += (g_a[i].flags & FLORA3_ITEM_HEDGE) ? 1 : 0;
                crops += (g_a[i].flags & FLORA3_ITEM_CROP) ? 1 : 0;
                Flora3Field fd;
                const DVec3 p = dvec3_normalise(dvec3_add(o, dvec3_from_vec3(g_a[i].pos)), c);
                if (g_a[i].kind < FLORA3_TREE_KINDS && flora3_field_at(&d.fields, RADIUS, p, &fd) && fd.ring >= 1.0f && fd.hedge > 3.0f) trees_in_fields++;
            }
        }
    }
    printf("  fields: %d hedge bushes, %d crop tufts, %d trees inside a field\n", hedges, crops, trees_in_fields);
    CHECK(hedges > 20 && crops > 20 && trees_in_fields == 0);
}

static void test_surface_rule(void)
{
    static PlanetSurface3 s;
    planet_surface3_init(&s, 1977u, 200000.0, 3000.0);
    const Flora3SurfaceRule rule = flora3_surface_rule_default(&s, 5u);
    int sea = 0, sea_bad = 0, wooded = 0, palms = 0, sand_bad = 0, low_green = 0;
    for (int i = 0; i < 3000; i++) {
        const DVec3 dir = dir_of(i);
        Flora3Here h = { 0 };
        flora3_surface_rule(&rule, dir, &h);
        if (planet_surface3_is_sea(&s, dir)) {
            sea++;
            sea_bad += (h.trees > 0.0f || h.bushes > 0.0f || h.grass > 0.0f) ? 1 : 0;
        }
        const double sand = planet_surface3_sand(&s, dir, rule.detail), height = planet_surface3_height(&s, dir, rule.detail);
        sand_bad += sand >= 1.0 && (h.trees > 0.0f || h.bushes > 0.0f || h.grass > 0.0f) ? 1 : 0;   /* a bare beach */
        low_green += sand == 0.0 && height > 0.0 && height < 0.02 * s.relief && h.grass > 0.0f ? 1 : 0;   /* a low plain is meadow */
        wooded += h.trees > 0.3f ? 1 : 0;
        palms += h.species[FLORA3_PALM] > 0.0f ? 1 : 0;
    }
    printf("  surface rule: %d of 3000 at sea (%d with plants), %d wooded, %d with palms\n", sea, sea_bad, wooded, palms);
    printf("  surface rule: %d plants on sand, %d low plains with grass\n", sand_bad, low_green);
    CHECK(sea > 0 && sea_bad == 0 && wooded > 0 && sand_bad == 0 && low_green > 0);
    CHECK(SDL_fabs(flora3_surface_ground(&rule, dir_of(4)) - planet_surface3_ground_radius(&s, dir_of(4), rule.detail)) < 1e-9);
}

static void test_release_with_jobs(void)
{
    static Jobs q;
    REQUIRE(jobs_init(&q, 2, "test_flora3d"));
    Flora3Desc d = test_desc();
    d.item_slots = 4;
    d.cover_slots = 4;
    d.far_big = 8;
    d.far_small = 8;
    d.jobs = &q;
    depth3_begin_collect(&g_collect, g_verts, 4096);
    REQUIRE(flora3_init(&g_flora, &g_collect, &d));
    const Flora3View v = { .eye = dvec3_scale(dir_of(8), RADIUS + GROUND + 2.0), .forward = dvec3(1.0, 0.0, 0.0), .pixels = 1000.0f };
    flora3_update(&g_flora, &g_collect, &v);
    const int pending = g_flora.stats.jobs_pending;
    flora3_release(&g_flora);
    printf("  release: %d jobs pending, %d slots busy after\n", pending, jobs_busy(&q));
    CHECK(pending > 0 && jobs_busy(&q) == 0 && !g_flora.made);
    flora3_release(&g_flora);   /* twice: safe */
    jobs_shutdown(&q);
}

int main(void)
{
    printf("test_flora3d\n");
    test_cells();
    test_place_pure();
    test_keep_out();
    test_levels();
    test_pools();
    test_fields();
    test_surface_rule();
    test_release_with_jobs();
    return test_finish();
}
