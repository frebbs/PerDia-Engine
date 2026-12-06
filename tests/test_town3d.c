/* =============================================================================
 * tests/test_town3d.c: a town drawn with levels of detail
 * (render3d/town3d.h), with no window and no GPU
 *
 * The checks:
 *   - THE JOIN: every building's lot lies inside its plan lots; each plan lot
 *     with a building is in exactly one building, the others (parks, the
 *     square, car parks, allotments) in none; semi-detached halves are
 *     paired, terraced runs joined into rows of at most TOWN3_ROW_LOTS,
 *     parades of at most TOWN3_PARADE_LOTS; a church, a hall and a school
 *     keep their kind through building3_plan; the join is the same, byte for
 *     byte, twice;
 *   - THE GROUND and the FAR meshes are the same twice (two towns made from
 *     one plan on collecting passes);
 *   - THE LEVELS: town3_level_choose's boundaries and its hysteresis;
 *   - THE POOLS: an eye flown over the town, low and high, never makes a
 *     pool hold more than its slots, a slot and its building always agree,
 *     a building is drawn at one level only, and buildings do reach NEAR;
 *   - THE SOLIDS: made from the join alone they are the town's own, byte
 *     for byte; over a building's highest mass its height is its ridge, and
 *     a ray straight down meets that building there; a level ray meets a
 *     wall, one above every roof meets nothing;
 *   - A CAMERA over the town (render3d/planet_cam3d.h with the solids as
 *     its obstacles): settled at hundreds of low places, never inside a
 *     building's box and always its clearance above the roofs;
 *   - THE DROP: the town's points go down by (x^2 + z^2) / (2 r);
 *   - RELEASE with jobs still in a queue of two worker threads: none left.
 * Plans and towns are 'static': megabytes each, far too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "render3d/planet_cam3d.h"
#include "render3d/town3d.h"
#include "render3d/town3d_internal.h"   /* the chunks' states, to check one level a building */

static CityPlan g_plan;
static Town3Join g_join, g_join2;
static Town3 g_town, g_town2;
static Depth3 g_collect, g_collect2;
static Depth3Vertex g_verts[1024];

/* A plan of 'size' from 'seed' into g_plan. */
static void make_plan(Uint64 seed, CitySize size)
{
    CityPlanDesc d = cityplan_desc_default(seed);
    d.size = size;
    REQUIRE(cityplan_generate(&d, &g_plan));
}

/* True when p is inside the convex plan lot l, give or take 'tol' metres. */
static bool in_lot(const CityLot *l, Vec2 p, float tol)
{
    float area2 = 0.0f;
    for (int i = 0; i < l->corner_count; i++) area2 += vec2_cross(l->corners[i], l->corners[(i + 1) % l->corner_count]);
    const float sign = area2 >= 0.0f ? 1.0f : -1.0f;
    for (int i = 0; i < l->corner_count; i++) {
        const Vec2 a = l->corners[i], b = l->corners[(i + 1) % l->corner_count];
        const float len = vec2_length(vec2_sub(b, a));
        if (len > 0.0f && sign * vec2_cross(vec2_sub(b, a), vec2_sub(p, a)) / len < -tol) return false;
    }
    return true;
}

/* True when p is inside one of building b's plan lots. */
static bool in_its_lots(const Town3Join *j, const Town3Building *b, Vec2 p)
{
    for (int k = 0; k < b->lot_count; k++) {
        if (in_lot(&g_plan.lots[j->lots[b->first_lot + k]], p, 0.05f)) return true;
    }
    return false;
}

/* Every corner and edge middle of every building's lot (moved 5 cm in) lies in its plan lots. */
static void check_inside(const Town3Join *j)
{
    int bad = 0;
    for (int b = 0; b < j->building_count; b++) {
        const Building3Lot *lot = &j->buildings[b].lot;
        Vec2 mid = vec2(0.0f, 0.0f);
        for (int c = 0; c < lot->corner_count; c++) mid = vec2_add(mid, vec2(lot->corners[c].x, lot->corners[c].z));
        mid = vec2_scale(mid, 1.0f / (float)lot->corner_count);
        for (int c = 0; c < lot->corner_count; c++) {
            const Vec2 p = vec2(lot->corners[c].x, lot->corners[c].z);
            const Vec2 q = vec2(lot->corners[(c + 1) % lot->corner_count].x, lot->corners[(c + 1) % lot->corner_count].z);
            const Vec2 e = vec2_scale(vec2_add(p, q), 0.5f);
            const Vec2 pin = vec2_add(p, vec2_scale(vec2_normalise(vec2_sub(mid, p), vec2(0, 0)), 0.05f));
            const Vec2 ein = vec2_add(e, vec2_scale(vec2_normalise(vec2_sub(mid, e), vec2(0, 0)), 0.05f));
            if (!in_its_lots(j, &j->buildings[b], pin) || !in_its_lots(j, &j->buildings[b], ein)) {
                if (bad++ < 3) fprintf(stderr, "  building %d (%d lots, use %d): corner %d outside its lots\n", b, j->buildings[b].lot_count, j->buildings[b].use, c);
            }
        }
    }
    CHECK(bad == 0);
}

/* Each plan lot with a building is in exactly one building; the rest in none. */
static void check_lots_used(const Town3Join *j)
{
    static int uses[CITYPLAN_MAX_LOTS];
    SDL_memset(uses, 0, sizeof uses);
    for (int k = 0; k < j->lot_count; k++) uses[j->lots[k]]++;
    int bad = 0;
    for (int i = 0; i < g_plan.lot_count; i++) {
        const CityLot *l = &g_plan.lots[i];
        const bool builds = l->storeys > 0 && cityplan_use_has_building(l->use);
        bad += uses[i] != (builds ? 1 : 0);
        bad += builds != (j->lot_building[i] >= 0);
    }
    CHECK(bad == 0);
}

/* Semis in pairs, terraces in rows, parades, civic kinds; and buildings fewer than lots. */
static void check_groups(const Town3Join *j)
{
    int pairs = 0, rows = 0, row_lots = 0, terrace_lots = 0, civic = 0, bad = 0;
    static Building3Spec spec;
    for (int b = 0; b < j->building_count; b++) {
        const Town3Building *tb = &j->buildings[b];
        for (int k = 0; k < tb->lot_count; k++) bad += g_plan.lots[j->lots[tb->first_lot + k]].use != tb->use;
        if (tb->use == CITYPLAN_USE_SEMI) {
            bad += tb->lot_count > 2 || (tb->lot_count == 2) != (tb->lot.use == BUILDING3_SEMI);
            pairs += tb->lot_count == 2;
        }
        if (tb->use == CITYPLAN_USE_TERRACE) {
            bad += tb->lot_count > TOWN3_ROW_LOTS || tb->lot.use != BUILDING3_TERRACE;
            rows += tb->lot_count > 1;
            row_lots += tb->lot_count > 1 ? tb->lot_count : 0;
            terrace_lots += tb->lot_count;
        }
        if (tb->use == CITYPLAN_USE_SHOP) bad += tb->lot_count > TOWN3_PARADE_LOTS;
        if (cityplan_use_is_civic(tb->use)) {
            building3_plan(&tb->lot, &spec);
            const int want = tb->use == CITYPLAN_USE_HALL ? 0 : (tb->use == CITYPLAN_USE_SCHOOL ? 1 : 2);
            bad += tb->lot.use != BUILDING3_CIVIC || spec.variant != want || spec.mass_count == 0;
            civic++;
        }
    }
    CHECK(bad == 0);
    CHECK(pairs > 0 && rows > 0 && civic >= 3);
    CHECK(row_lots * 2 > terrace_lots);           /* most terraced houses stand in rows */
    CHECK(j->building_count < g_plan.building_count);
}

static void test_join(void)
{
    make_plan(7, CITYPLAN_SIZE_TOWN);
    const int n = town3_join(&g_plan, &g_join);
    printf("  join: %d lots with a building -> %d buildings\n", g_plan.building_count, n);
    CHECK(n > 0 && n == g_join.building_count);
    check_inside(&g_join);
    check_lots_used(&g_join);
    check_groups(&g_join);
    (void)town3_join(&g_plan, &g_join2);
    CHECK(SDL_memcmp(&g_join, &g_join2, sizeof g_join) == 0);
    Building3Use u;
    Building3Civic k;
    CHECK(!town3_building_use(CITYPLAN_USE_PARK, &u, &k) && !town3_building_use(CITYPLAN_USE_SQUARE, &u, &k));
    CHECK(town3_building_use(CITYPLAN_USE_CHURCH, &u, &k) && u == BUILDING3_CIVIC && k == BUILDING3_CIVIC_CHURCH);
}

static void test_levels(void)
{
    const Town3Levels lv = { .near = 100.0f, .mid = 400.0f, .hysteresis = 0.15f };
    CHECK(town3_level_choose(BUILDING3_FAR, 0.0f, &lv) == BUILDING3_NEAR);
    CHECK(town3_level_choose(BUILDING3_FAR, 399.0f, &lv) == BUILDING3_MID);
    CHECK(town3_level_choose(BUILDING3_FAR, 420.0f, &lv) == BUILDING3_FAR);     /* not finer until under 400 */
    CHECK(town3_level_choose(BUILDING3_MID, 420.0f, &lv) == BUILDING3_MID);     /* not coarser until past 460 */
    CHECK(town3_level_choose(BUILDING3_MID, 461.0f, &lv) == BUILDING3_FAR);
    CHECK(town3_level_choose(BUILDING3_MID, 105.0f, &lv) == BUILDING3_MID);
    CHECK(town3_level_choose(BUILDING3_NEAR, 105.0f, &lv) == BUILDING3_NEAR);
    CHECK(town3_level_choose(BUILDING3_NEAR, 116.0f, &lv) == BUILDING3_MID);
    CHECK(town3_level_choose(BUILDING3_NEAR, 470.0f, &lv) == BUILDING3_FAR);
}

/* A small desc for the tests: small pools (a collecting pass keeps a CPU copy of every room). */
static Town3Desc small_desc(void)
{
    Town3Desc d = town3_desc_default();
    d.near_slots = 6;
    d.mid_slots = 48;
    d.upload_vertices = 200000;
    return d;
}

/* Makes a town of g_plan on a collecting pass into 't' (no queue: everything inline). */
static void make_town(Town3 *t, Depth3 *collect, const Town3Desc *desc)
{
    depth3_begin_collect(collect, g_verts, 1024);
    REQUIRE(town3_init(t, collect, &g_plan, desc));
}

static void test_ground_same_twice(void)
{
    make_plan(3, CITYPLAN_SIZE_VILLAGE);
    const Town3Desc desc = small_desc();
    make_town(&g_town, &g_collect, &desc);
    make_town(&g_town2, &g_collect2, &desc);
    int same = 1, meshes = 0;
    for (int c = 0; c < g_town.chunk_count; c++) {
        const Depth3Mesh *a[2] = { &g_town.chunks[c].ground, &g_town.chunks[c].far };
        const Depth3Mesh *b[2] = { &g_town2.chunks[c].ground, &g_town2.chunks[c].far };
        for (int k = 0; k < 2; k++) {
            same &= a[k]->count == b[k]->count;
            if (a[k]->count > 0 && a[k]->count == b[k]->count) {
                same &= SDL_memcmp(a[k]->vertices, b[k]->vertices, a[k]->count * sizeof a[k]->vertices[0]) == 0;
                meshes++;
            }
        }
    }
    printf("  ground: %d chunks, %d buildings, %d lamps, %d trees, %d meshes compared\n", g_town.chunk_count, g_town.join.building_count,
           g_town.lamp_count, g_town.tree_count, meshes);
    CHECK(same && meshes > 2 && g_town.lamp_count > 0 && g_town.tree_count > 0);
    CHECK(SDL_memcmp(g_town.lamps, g_town2.lamps, sizeof g_town.lamps) == 0 && SDL_memcmp(g_town.trees, g_town2.trees, sizeof g_town.trees) == 0);
    town3_release(&g_town2);
}

/* The pools and slots agree, and every building is at one level. Returns the problems. */
static int pool_problems(const Town3 *t)
{
    int bad = t->stats.near_used > t->desc.near_slots || t->stats.mid_used > t->desc.mid_slots;
    for (int s = 0; s < t->desc.near_slots; s++) bad += t->near[s].building >= 0 && t->place[t->near[s].building].slot[TOWN3_POOL_NEAR] != s;
    for (int s = 0; s < t->desc.mid_slots; s++) bad += t->mid[s].building >= 0 && t->place[t->mid[s].building].slot[TOWN3_POOL_MID] != s;
    for (int s = 0; s < t->desc.mid_slots; s++) bad += t->mid[s].mesh.count > (Uint32)t->mid[s].room;
    for (int c = 0; c < t->chunk_count; c++) {
        const Town3Chunk *ch = &t->chunks[c];
        for (int k = ch->first; k < ch->first + ch->count; k++) {
            const Town3Place *p = &t->place[t->order[k]];
            if (ch->state == TOWN3_CLOSED) bad += p->slot[0] >= 0 || p->slot[1] >= 0;       /* closed: FAR only */
            if (ch->state == TOWN3_OPEN) bad += p->slot[1] < 0 || !p->ready[1];             /* open: MID at least */
            bad += p->ready[0] && p->slot[0] < 0;
        }
    }
    const Town3Stats *st = &t->stats;
    bad += st->at_level[0] + st->at_level[1] + st->at_level[2] != t->join.building_count;
    return bad;
}

static void test_pools(void)
{
    /* g_town (the village of test_ground_same_twice): flown over from 3 km
     * up, down to the street and along it, and up again. */
    static const float PATH[][3] = {
        { 0, 3000, 0 }, { 0, 600, 0 }, { 0, 120, 0 }, { 0, 2, 0 }, { 60, 2, 10 }, { 160, 2, -40 }, { 260, 30, 0 },
        { -200, 2, 150 }, { -200, 2, 150 }, { 0, 2, 0 }, { 0, 800, 0 }, { 0, 5000, 0 },
    };
    int bad = 0, most_near = 0, most_open = 0;
    for (size_t i = 0; i < sizeof PATH / sizeof PATH[0]; i++) {
        for (int k = 0; k < 6; k++) {
            town3_update(&g_town, &g_collect, vec3(PATH[i][0], PATH[i][1], PATH[i][2]), vec3(1.0f, 0.0f, 0.0f), 0.0f);
            bad += pool_problems(&g_town);
            most_near = SDL_max(most_near, g_town.stats.at_level[BUILDING3_NEAR]);
            most_open = SDL_max(most_open, g_town.stats.chunks_open);
        }
    }
    printf("  pools: at most %d NEAR, %d chunks open; at the end %d FAR\n", most_near, most_open, g_town.stats.at_level[BUILDING3_FAR]);
    CHECK(bad == 0);
    CHECK(most_near > 0 && most_near <= g_town.desc.near_slots && most_open > 0);
    CHECK(g_town.stats.at_level[BUILDING3_FAR] == g_town.join.building_count && g_town.stats.chunks_open == 0);   /* 5 km up */
    /* Drawn on a collecting pass: the town's meshes are copied out (the buffer is small: some are refused, counted). */
    (void)depth3_begin(&g_collect, NULL);
    town3_draw(&g_town, &g_collect, 1.0f);
    CHECK(g_collect.count > 0 || g_collect.dropped > 0);
    depth3_end(&g_collect, NULL, NULL);
}

/* ---- The solids ------------------------------------------------------------------ */

/* The middle of building b's highest mass, in the town's frame (out: x, z),
 * and the building's ridge height (building3_ridge_height); false when the
 * building has no masses or a tall feature (whose top may stand higher). */
static bool ridge_point(const Town3 *t, int b, float *x, float *z, float *ridge)
{
    static Building3Spec spec;   /* about 7 KB: static */
    building3_plan(&t->join.buildings[b].lot, &spec);
    if (spec.mass_count == 0 || building3_has_feature(&spec, BUILDING3_CHIMNEY) || building3_has_feature(&spec, BUILDING3_PLANT) ||
        building3_has_feature(&spec, BUILDING3_STACK) || building3_has_feature(&spec, BUILDING3_TANK) ||
        building3_has_feature(&spec, BUILDING3_SILO) || building3_has_feature(&spec, BUILDING3_WATER_TANK)) {
        return false;
    }
    *ridge = building3_ridge_height(&spec);
    int best = 0;
    for (int i = 1; i < spec.mass_count; i++) {
        const Building3Mass *m = &spec.masses[i], *k = &spec.masses[best];
        if (SDL_max(m->ridge, m->eaves + m->parapet) > SDL_max(k->ridge, k->eaves + k->parapet)) best = i;
    }
    const Building3Mass *m = &spec.masses[best];
    const float u = (m->u0 + m->u1) * 0.5f, w = (m->w0 + m->w1) * 0.5f;
    *x = spec.origin_x + spec.ux * u + spec.wx * w;
    *z = spec.origin_z + spec.uz * u + spec.wz * w;
    return true;
}

static void test_solids(void)
{
    /* g_town (the village): the same solids from its join alone. */
    static Town3Solids alone;
    REQUIRE(town3_solids_make(&alone, &g_town.join));
    CHECK(alone.count == g_town.solids.count && alone.count > g_town.join.building_count);
    CHECK(SDL_memcmp(alone.solids, g_town.solids.solids, sizeof alone.solids[0] * (size_t)alone.count) == 0);
    town3_solids_release(&alone);
    town3_solids_release(&alone);   /* twice: safe */
    /* Over a ridge, the ridge; straight down onto it, a hit on that building. */
    int tried = 0, same = 0, rays = 0, under = 0;
    for (int b = 0; b < g_town.join.building_count; b++) {
        float x, z, ridge;
        if (!ridge_point(&g_town, b, &x, &z, &ridge)) continue;
        tried++;
        const float h = town3_height_at(&g_town, x, z);
        under += h < ridge - 1e-3f;
        same += SDL_fabsf(h - ridge) < 1e-3f;
        Town3Hit hit;
        if (town3_ray(&g_town, vec3(x, ridge + 50.0f, z), vec3(0.0f, -1.0f, 0.0f), 500.0f, &hit)) {
            rays += hit.building == b && SDL_fabsf(hit.t - 50.0f) < 1e-3f && hit.normal.y > 0.0f;
        }
    }
    printf("  solids: %d in %d buildings; %d ridges tried: %d at the ridge, %d rays hit it\n", g_town.solids.count,
           g_town.join.building_count, tried, same, rays);
    CHECK(tried > 20 && under == 0 && same * 10 >= tried * 9 && rays * 10 >= tried * 9);
    /* Level rays: one at a wall from outside, one over every roof. */
    float x, z, ridge;
    int b = 0;
    while (b < g_town.join.building_count && !ridge_point(&g_town, b, &x, &z, &ridge)) b++;
    REQUIRE(b < g_town.join.building_count);
    Town3Hit hit;
    const Vec3 from = vec3(x + 300.0f, 1.0f, z);
    REQUIRE(town3_ray(&g_town, from, vec3(-1.0f, 0.0f, 0.0f), 1000.0f, &hit));
    CHECK(hit.t < 300.0f && SDL_fabsf(hit.normal.y) < 1e-3f);   /* a wall: a level normal */
    CHECK(!town3_ray(&g_town, vec3(x + 300.0f, g_town.solids.top + 1.0f, z), vec3(-1.0f, 0.0f, 0.0f), 1000.0f, &hit));
    CHECK(town3_height_at(&g_town, 1.0e6f, 0.0f) == 0.0f);   /* off the grid: nothing */
}

/* ---- A camera over the town (render3d/planet_cam3d.h's obstacles) ------------------ */

static const double WORLD_R = 1.0e9;   /* a world so big its ground is flat across the town */

/* The town lies at direction (0, 0, 1): its x along +x, its z along +y. */
static double flat_ground(const void *ctx, DVec3 u)
{
    (void)ctx;
    (void)u;
    return WORLD_R;
}

static double town_obstacles(const void *ctx, DVec3 u, double spread)
{
    const Town3 *t = ctx;
    return u.z > 0.0 ? (double)town3_solids_height(&t->solids, (float)(u.x * WORLD_R), (float)(u.y * WORLD_R), (float)spread) : 0.0;
}

/* True when the town point (x, y, z) is inside one of the town's solids' boxes. */
static bool in_a_box(const Town3 *t, float x, float y, float z)
{
    for (int i = 0; i < t->solids.count; i++) {
        const Town3Solid *s = &t->solids.solids[i];
        const float dx = x - s->ox, dz = z - s->oz;
        const float u = dx * s->ux + dz * s->uz, w = dx * s->wx + dz * s->wz;
        if (u > s->u0 && u < s->u1 && w > s->w0 && w < s->w1 && y > s->base && y < s->top) return true;
    }
    return false;
}

static void test_camera_over_town(void)
{
    const PlanetCam3Ground g = { .ground = flat_ground, .ctx = &g_town, .top = WORLD_R, .obstacles = town_obstacles,
                                 .obstacle_top = (double)g_town.solids.top, .obstacle_step = 1.0 };
    PlanetCam3Limits l = planet_cam3_limits_default(WORLD_R);
    l.max_distance = 20000.0;
    int inside = 0, over = 0;
    for (int i = 0; i < 600; i++) {
        /* Low over the village: targets on a spiral, distances of 6 to 40 m, every heading and tilt. */
        const double a = 0.37 * i, rad = 2.0 + 0.6 * i;
        const DVec3 target = dvec3(rad * SDL_cos(a) / WORLD_R, rad * SDL_sin(a) / WORLD_R, 1.0);
        PlanetCam3 c;
        planet_cam3_init(&c, target, 6.0 + (double)(i % 9) * 4.0, 0.9 * i, 0.2 + (double)(i % 7) * 0.18);
        planet_cam3_settle(&c, &g, &l);
        const PlanetCam3Pose p = planet_cam3_pose(&c, &g);
        const float x = (float)p.eye.x, z = (float)p.eye.y, y = (float)(dvec3_length(p.eye) - WORLD_R);
        inside += in_a_box(&g_town, x, y, z);
        over += town3_height_at(&g_town, x, z) > 3.0f;
        CHECK(y - town3_height_at(&g_town, x, z) >= (float)l.clearance - 1e-3f);
    }
    printf("  camera: 600 settled eyes low over the village, %d over a roof, %d inside a building\n", over, inside);
    CHECK(inside == 0 && over > 30);
}

static void test_drop(void)
{
    Town3Desc desc = small_desc();
    desc.drop = 10000.0f;   /* a small world: the village's edge 4 to 5 m down */
    desc.origin = vec3(10.0f, 20.0f, 30.0f);
    desc.yaw = 0.7f;
    make_town(&g_town2, &g_collect2, &desc);
    const Vec3 w = town3_to_world(&g_town2, vec3(1000.0f, 0.0f, 0.0f));
    CHECK(SDL_fabsf(w.y - (20.0f - 50.0f)) < 1e-3f);                            /* 1000^2 / (2 x 10 km) = 50 m down */
    const Vec3 back = town3_to_town(&g_town2, w);
    CHECK(SDL_fabsf(back.x - 1000.0f) < 1e-2f && SDL_fabsf(back.z) < 1e-2f);
    /* The chunk farthest from the centre lies lower than the one at it. */
    int far = 0, mid = 0;
    float far_d = -1.0f, mid_d = 1.0e9f;
    for (int c = 0; c < g_town2.chunk_count; c++) {
        const Town3Chunk *ch = &g_town2.chunks[c];
        const float d = ch->cx * ch->cx + ch->cz * ch->cz;
        if (ch->ground.count > 0 && d > far_d) { far_d = d; far = c; }
        if (ch->ground.count > 0 && d < mid_d) { mid_d = d; mid = c; }
    }
    CHECK(g_town2.chunks[far].lo.y < g_town2.chunks[mid].lo.y - 0.5f);
    town3_release(&g_town2);
}

static void test_release_with_jobs(void)
{
    static Jobs q;
    REQUIRE(jobs_init(&q, 2, "test_town3d"));
    Town3Desc desc = small_desc();
    desc.jobs = &q;
    town3_release(&g_town);   /* the one made inline before */
    make_town(&g_town, &g_collect, &desc);
    town3_update(&g_town, &g_collect, vec3(0.0f, 2.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f), 0.0f);   /* at the street: jobs added */
    const int pending = g_town.stats.jobs_pending;
    town3_release(&g_town);
    printf("  release: %d jobs pending, %d slots busy after\n", pending, jobs_busy(&q));
    CHECK(pending > 0 && jobs_busy(&q) == 0 && !g_town.made);
    town3_release(&g_town);   /* twice: safe */
    jobs_shutdown(&q);
}

int main(void)
{
    printf("test_town3d\n");
    test_join();
    test_levels();
    test_ground_same_twice();
    test_pools();
    test_solids();
    test_camera_over_town();
    test_drop();
    test_release_with_jobs();
    return test_finish();
}
