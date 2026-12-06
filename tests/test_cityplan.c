/* =============================================================================
 * tests/test_cityplan.c: a town's plan from a seed (systems/cityplan.h)
 *
 *   - a description that cannot be made is refused, the plan left empty;
 *   - the same seed gives the same plan, byte for byte; another seed another;
 *   - the plan's invariants, for towns of every size: the counts within the
 *     pools; roads that meet only at their junctions; every lot convex,
 *     anticlockwise, inside the radius and fronting its road (its front
 *     corners on the pavement's edge, on the side it says); no lot overlaps
 *     a road with its pavements, or another lot; rows of attached lots
 *     share their walls;
 *   - lot sizes in real metres for each use;
 *   - the uses where a town has them: the median distance from the centre
 *     of shops below that of houses, and houses below industry; every use
 *     appears in a few towns;
 *   - water and steep ground kept off, given as callbacks;
 *   - a target of buildings stops the town; a city fills its pools and says so;
 *   - the questions: the road nearest a point, the lot under one.
 *
 * The checks here are written again from the definitions (not with the
 * module's own helpers), so a mistake in those is caught too.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "systems/cityplan.h"

/* Two plans: about 4 MB each, so static, never on the stack. */
static CityPlan g_a, g_b;

static const float GAP = 0.05f;   /* lots stand this far off the pavement (cityplan_lots.c) */

/* ---- Geometry of our own ------------------------------------------------------ */

static float seg_point(Vec2 a, Vec2 b, Vec2 p)
{
    const Vec2 ab = vec2_sub(b, a);
    const float len2 = vec2_dot(ab, ab);
    const float t = len2 > 0.0f ? SDL_clamp(vec2_dot(vec2_sub(p, a), ab) / len2, 0.0f, 1.0f) : 0.0f;
    return vec2_length(vec2_sub(p, vec2_add(a, vec2_scale(ab, t))));
}

static bool segs_cross(Vec2 p, Vec2 q, Vec2 a, Vec2 b)
{
    const float d1 = vec2_cross(vec2_sub(q, p), vec2_sub(a, p)), d2 = vec2_cross(vec2_sub(q, p), vec2_sub(b, p));
    const float d3 = vec2_cross(vec2_sub(b, a), vec2_sub(p, a)), d4 = vec2_cross(vec2_sub(b, a), vec2_sub(q, a));
    return ((d1 > 0.0f) != (d2 > 0.0f)) && ((d3 > 0.0f) != (d4 > 0.0f)) && d1 != 0.0f && d2 != 0.0f && d3 != 0.0f && d4 != 0.0f;
}

static bool inside(const Vec2 *c, int n, Vec2 p)
{
    for (int i = 0; i < n; i++) {
        if (vec2_cross(vec2_sub(c[(i + 1) % n], c[i]), vec2_sub(p, c[i])) < 0.0f) return false;
    }
    return true;
}

/* The distance from segment a-b to polygon c (0 when it reaches inside). */
static float poly_seg(const Vec2 *c, int n, Vec2 a, Vec2 b)
{
    if (inside(c, n, a) || inside(c, n, b)) return 0.0f;
    float best = 1e30f;
    for (int i = 0; i < n; i++) {
        const Vec2 p = c[i], q = c[(i + 1) % n];
        if (segs_cross(p, q, a, b)) return 0.0f;
        best = SDL_min(best, SDL_min(SDL_min(seg_point(a, b, p), seg_point(a, b, q)), SDL_min(seg_point(p, q, a), seg_point(p, q, b))));
    }
    return best;
}

/* How deep convex polygons a and b overlap (<= 0: apart or touching). */
static float overlap_depth(const Vec2 *a, int na, const Vec2 *b, int nb)
{
    float least = 1e30f;
    for (int pass = 0; pass < 2; pass++) {
        const Vec2 *p = pass ? b : a;
        const int np = pass ? nb : na;
        for (int i = 0; i < np; i++) {
            const Vec2 e = vec2_sub(p[(i + 1) % np], p[i]);
            const Vec2 axis = vec2_normalise(vec2(e.y, -e.x), vec2(1.0f, 0.0f));
            float alo = 1e30f, ahi = -1e30f, blo = 1e30f, bhi = -1e30f;
            for (int k = 0; k < na; k++) { const float d = vec2_dot(a[k], axis); alo = SDL_min(alo, d); ahi = SDL_max(ahi, d); }
            for (int k = 0; k < nb; k++) { const float d = vec2_dot(b[k], axis); blo = SDL_min(blo, d); bhi = SDL_max(bhi, d); }
            least = SDL_min(least, SDL_min(ahi, bhi) - SDL_max(alo, blo));
        }
    }
    return least;
}

static void lot_box(const CityLot *l, Vec2 *lo, Vec2 *hi)
{
    *lo = *hi = l->corners[0];
    for (int i = 1; i < l->corner_count; i++) {
        *lo = vec2(SDL_min(lo->x, l->corners[i].x), SDL_min(lo->y, l->corners[i].y));
        *hi = vec2(SDL_max(hi->x, l->corners[i].x), SDL_max(hi->y, l->corners[i].y));
    }
}

static Vec2 jp(const CityPlan *p, int j)
{
    return p->junctions[j].pos;
}

/* ---- The invariants ------------------------------------------------------------- */

static void check_counts_and_roads(const CityPlan *p)
{
    CHECK(p->junction_count <= CITYPLAN_MAX_JUNCTIONS && p->road_count <= CITYPLAN_MAX_ROADS);
    CHECK(p->block_count <= CITYPLAN_MAX_BLOCKS && p->lot_count <= CITYPLAN_MAX_LOTS);
    CHECK(p->road_count > 0 && p->lot_count > 0 && p->block_count > 0);
    for (int r = 0; r < p->road_count; r++) {
        const CityRoad *a = &p->roads[r];
        REQUIRE(a->a >= 0 && a->a < p->junction_count && a->b >= 0 && a->b < p->junction_count && a->a != a->b);
        CHECK(a->width > 0.0f && a->pavement >= 0.0f && a->block_left >= -1 && a->block_left < p->block_count);
        for (int s = r + 1; s < p->road_count; s++) {   /* roads meet only at their junctions */
            const CityRoad *b = &p->roads[s];
            if (a->a == b->a || a->a == b->b || a->b == b->a || a->b == b->b) continue;
            CHECK(!segs_cross(jp(p, a->a), jp(p, a->b), jp(p, b->a), jp(p, b->b)));
        }
    }
    for (int b = 0; b < p->block_count; b++) CHECK(p->blocks[b].area > 0.0f && p->blocks[b].count >= 3);
    for (int j = 0; j < p->junction_count; j++) CHECK(p->junctions[j].degree >= 1);
}

/* Each lot: convex and anticlockwise, inside the radius, its front corners
 * on the pavement's edge of its road on its side. */
static void check_lot_shapes(const CityPlan *p)
{
    for (int i = 0; i < p->lot_count; i++) {
        const CityLot *l = &p->lots[i];
        REQUIRE(l->corner_count >= 3 && l->corner_count <= CITYPLAN_LOT_CORNERS);
        REQUIRE(l->road >= 0 && l->road < p->road_count && (l->side == 0 || l->side == 1));
        CHECK(l->block >= -1 && l->block < p->block_count);
        for (int k = 0; k < l->corner_count; k++) {
            const Vec2 e0 = vec2_sub(l->corners[(k + 1) % l->corner_count], l->corners[k]);
            const Vec2 e1 = vec2_sub(l->corners[(k + 2) % l->corner_count], l->corners[(k + 1) % l->corner_count]);
            CHECK(vec2_cross(e0, e1) > 0.0f);   /* convex, anticlockwise */
            CHECK(vec2_length(l->corners[k]) <= p->radius + 0.01f);
        }
        const CityRoad *r = &p->roads[l->road];
        const float off = r->width * 0.5f + r->pavement + GAP;
        CHECK(SDL_fabsf(seg_point(jp(p, r->a), jp(p, r->b), l->corners[0]) - off) < 0.05f);
        CHECK(SDL_fabsf(seg_point(jp(p, r->a), jp(p, r->b), l->corners[1]) - off) < 0.05f);
        const float s = vec2_cross(vec2_sub(jp(p, r->b), jp(p, r->a)), vec2_sub(cityplan_lot_centre(l), jp(p, r->a)));
        CHECK(l->side == 0 ? s > 0.0f : s < 0.0f);
        CHECK(cityplan_lot_area(l) > 0.0f && (cityplan_use_has_building(l->use) ? l->storeys > 0 : l->storeys == 0));
        if (l->attached & CITYPLAN_ATTACHED_END) {   /* the next lot shares the wall */
            REQUIRE(i + 1 < p->lot_count);
            CHECK((p->lots[i + 1].attached & CITYPLAN_ATTACHED_START) && vec2_length(vec2_sub(p->lots[i + 1].corners[0], l->corners[1])) < 0.01f);
        }
    }
}

/* No lot reaches into a road's footprint or into another lot. */
static void check_overlaps(const CityPlan *p)
{
    int bad_roads = 0, bad_lots = 0;
    for (int i = 0; i < p->lot_count; i++) {
        const CityLot *l = &p->lots[i];
        Vec2 lo, hi;
        lot_box(l, &lo, &hi);
        for (int r = 0; r < p->road_count; r++) {
            const CityRoad *road = &p->roads[r];
            const float reach = road->width * 0.5f + road->pavement;
            const Vec2 a = jp(p, road->a), b = jp(p, road->b);
            if (SDL_min(a.x, b.x) - reach > hi.x || SDL_max(a.x, b.x) + reach < lo.x || SDL_min(a.y, b.y) - reach > hi.y || SDL_max(a.y, b.y) + reach < lo.y) continue;
            if (poly_seg(l->corners, l->corner_count, a, b) < reach - 0.02f) bad_roads++;
        }
        for (int k = i + 1; k < p->lot_count; k++) {
            Vec2 lo2, hi2;
            lot_box(&p->lots[k], &lo2, &hi2);
            if (lo2.x > hi.x || hi2.x < lo.x || lo2.y > hi.y || hi2.y < lo.y) continue;
            if (overlap_depth(l->corners, l->corner_count, p->lots[k].corners, p->lots[k].corner_count) > 0.06f) bad_lots++;
        }
    }
    CHECK(bad_roads == 0);
    CHECK(bad_lots == 0);
}

static void check_plan(const CityPlan *p)
{
    check_counts_and_roads(p);
    check_lot_shapes(p);
    check_overlaps(p);
}

/* ---- The tests ---------------------------------------------------------------------- */

static CityPlanDesc town(Uint64 seed, CitySize size)
{
    CityPlanDesc d = cityplan_desc_default(seed);
    d.size = size;
    return d;
}

static void test_refused(void)
{
    CityPlanDesc d = town(1, CITYPLAN_SIZE_TOWN);
    CHECK(!cityplan_generate(NULL, &g_a) && g_a.lot_count == 0 && g_a.road_count == 0);
    CHECK(!cityplan_generate(&d, NULL));
    d.radius = 50.0f;
    CHECK(!cityplan_generate(&d, &g_a));
    d.radius = 9000.0f;
    CHECK(!cityplan_generate(&d, &g_a));
    d = town(1, (CitySize)99);
    CHECK(!cityplan_generate(&d, &g_a));
    d = town(1, CITYPLAN_SIZE_TOWN);
    d.target_buildings = -1;
    CHECK(!cityplan_generate(&d, &g_a));
    d = town(1, CITYPLAN_SIZE_TOWN);
    d.arrival_count = CITYPLAN_MAX_ARRIVALS + 1;
    CHECK(!cityplan_generate(&d, &g_a) && g_a.lot_count == 0);
}

static void test_determinism(void)
{
    const CityPlanDesc d = town(42, CITYPLAN_SIZE_TOWN);
    REQUIRE(cityplan_generate(&d, &g_a) && cityplan_generate(&d, &g_b));
    CHECK(same_bytes(&g_a, &g_b, sizeof g_a));   /* the whole plan, scratch and grid too */
    const CityPlanDesc e = town(43, CITYPLAN_SIZE_TOWN);
    REQUIRE(cityplan_generate(&e, &g_b));
    CHECK(!same_bytes(g_a.lots, g_b.lots, sizeof g_a.lots));
}

static void test_invariants(void)
{
    static const struct { Uint64 seed; CitySize size; } CASES[] = {
        { 1, CITYPLAN_SIZE_VILLAGE }, { 2, CITYPLAN_SIZE_TOWN }, { 3, CITYPLAN_SIZE_TOWN }, { 4, CITYPLAN_SIZE_LARGE_TOWN },
    };
    for (int i = 0; i < (int)SDL_arraysize(CASES); i++) {
        CityPlanDesc d = town(CASES[i].seed, CASES[i].size);
        if (CASES[i].size == CITYPLAN_SIZE_LARGE_TOWN) d.target_buildings = 2500;   /* its radius, but fewer lots: the checks are n squared */
        REQUIRE(cityplan_generate(&d, &g_a));
        check_plan(&g_a);
        CHECK(g_a.full == 0);
        CHECK(g_a.building_count >= (d.target_buildings > 0 ? d.target_buildings : 250));
    }
    /* Arrivals given: the main roads leave that way (a junction of an arterial far out along each). */
    CityPlanDesc d = town(9, CITYPLAN_SIZE_TOWN);
    d.arrival_count = 2;
    d.arrivals[0] = vec2(1.0f, 0.0f);
    d.arrivals[1] = vec2(0.0f, -3.0f);   /* any length */
    REQUIRE(cityplan_generate(&d, &g_a));
    check_plan(&g_a);
    for (int a = 0; a < 2; a++) {
        const Vec2 dir = vec2_normalise(d.arrivals[a], vec2(1.0f, 0.0f));
        bool reached = false;
        for (int r = 0; r < g_a.road_count; r++) {
            if (g_a.roads[r].kind != CITYPLAN_ROAD_ARTERIAL) continue;
            const Vec2 p = jp(&g_a, g_a.roads[r].b);
            reached = reached || (vec2_length(p) > g_a.radius * 0.8f && vec2_dot(p, dir) > vec2_length(p) * 0.85f);
        }
        CHECK(reached);
    }
}

/* Lots in real metres: frontage and depth by use (as the module's table says). */
static void test_sizes(void)
{
    const CityPlanDesc d = town(5, CITYPLAN_SIZE_TOWN);
    REQUIRE(cityplan_generate(&d, &g_a));
    for (int i = 0; i < g_a.lot_count; i++) {
        const CityLot *l = &g_a.lots[i];
        const float f = cityplan_lot_frontage(l), deep = cityplan_lot_depth(l);
        switch (l->use) {
        case CITYPLAN_USE_TERRACE:   CHECK(f >= 4.49f && f <= 6.01f && deep >= 14.99f && deep <= 30.01f); break;
        case CITYPLAN_USE_SEMI:      CHECK(f >= 6.99f && f <= 9.51f); break;
        case CITYPLAN_USE_DETACHED:  CHECK(f >= 11.99f && f <= 20.01f && l->setback >= 6.0f); break;
        case CITYPLAN_USE_SHOP:      CHECK(f >= 4.99f && f <= 8.01f && deep >= 14.99f && deep <= 30.01f && l->setback == 0.0f); break;
        case CITYPLAN_USE_WAREHOUSE: CHECK(f >= 29.99f && f <= 80.01f); break;
        default: break;
        }
    }
}

static float median(float *v, int n)
{
    for (int i = 1; i < n; i++) {   /* insertion sort: small arrays */
        const float x = v[i];
        int k = i;
        for (; k > 0 && v[k - 1] > x; k--) v[k] = v[k - 1];
        v[k] = x;
    }
    return n > 0 ? v[n / 2] : 0.0f;
}

/* Shops nearest the centre, then houses, then industry; and every use in a few towns. */
static void test_zones(void)
{
    static float shops[CITYPLAN_MAX_LOTS], houses[CITYPLAN_MAX_LOTS], works[CITYPLAN_MAX_LOTS];
    int seen[CITYPLAN_USE_COUNT] = { 0 };
    for (Uint64 seed = 11; seed < 15; seed++) {
        CityPlanDesc d = town(seed, CITYPLAN_SIZE_TOWN);
        d.has_coast = seed == 14;   /* one town by the sea: industry by the docks */
        d.coast = vec2(0.0f, 1.0f);
        REQUIRE(cityplan_generate(&d, &g_a));
        int ns = 0, nh = 0, nw = 0;
        for (int i = 0; i < g_a.lot_count; i++) {
            const CityLot *l = &g_a.lots[i];
            const float r = vec2_length(cityplan_lot_centre(l));
            seen[l->use]++;
            if (l->use == CITYPLAN_USE_SHOP) shops[ns++] = r;
            if (l->use == CITYPLAN_USE_DETACHED || l->use == CITYPLAN_USE_SEMI || l->use == CITYPLAN_USE_TERRACE) houses[nh++] = r;
            if (cityplan_use_is_industry(l->use)) works[nw++] = r;
        }
        REQUIRE(ns > 0 && nh > 0 && nw > 0);
        const float ms = median(shops, ns), mh = median(houses, nh), mw = median(works, nw);
        CHECK(ms < mh && mh < mw);
        /* Terraces nearer than semis, semis nearer than detached houses. */
        int nt = 0, n2 = 0, nd = 0;
        for (int i = 0; i < g_a.lot_count; i++) {
            const CityLot *l = &g_a.lots[i];
            const float r = vec2_length(cityplan_lot_centre(l));
            if (l->use == CITYPLAN_USE_TERRACE) shops[nt++] = r;
            if (l->use == CITYPLAN_USE_SEMI) houses[n2++] = r;
            if (l->use == CITYPLAN_USE_DETACHED) works[nd++] = r;
        }
        CHECK(median(shops, nt) < median(houses, n2) && median(houses, n2) < median(works, nd));
    }
    for (int u = 0; u < CITYPLAN_USE_COUNT; u++) {
        if (seen[u] == 0) fprintf(stderr, "no %s in four towns\n", cityplan_use_name((CityLotUse)u));
        CHECK(seen[u] > 0);
    }
    CHECK(seen[CITYPLAN_USE_SQUARE] == 4);   /* one market place a town */
}

/* A lake and a river, and a steep hill: the town keeps off them. */
static bool wet(const void *ctx, float x, float z)
{
    (void)ctx;
    const float lake = (x - 220.0f) * (x - 220.0f) + (z + 180.0f) * (z + 180.0f);
    return lake < 100.0f * 100.0f || SDL_fabsf(z - 0.35f * x - 420.0f) < 25.0f;
}

static float hill(const void *ctx, float x, float z)
{
    (void)ctx;
    const float d = SDL_sqrtf((x + 300.0f) * (x + 300.0f) + (z - 250.0f) * (z - 250.0f));
    return 80.0f * SDL_max(0.0f, 1.0f - d / 160.0f);   /* a cone: a grade of 0.5 on its sides */
}

static void test_water_and_slopes(void)
{
    CityPlanDesc d = town(21, CITYPLAN_SIZE_TOWN);
    d.water = wet;
    d.height = hill;
    REQUIRE(cityplan_generate(&d, &g_a));
    check_plan(&g_a);
    for (int r = 0; r < g_a.road_count; r++) {
        const Vec2 a = jp(&g_a, g_a.roads[r].a), b = jp(&g_a, g_a.roads[r].b);
        const float len = vec2_length(vec2_sub(b, a));
        const float grade = d.max_grade * (g_a.roads[r].kind == CITYPLAN_ROAD_PATH ? 1.6f : 1.0f);
        for (int k = 0; k <= 8; k++) CHECK(!wet(NULL, a.x + (b.x - a.x) * (float)k / 8.0f, a.y + (b.y - a.y) * (float)k / 8.0f));
        CHECK(SDL_fabsf(hill(NULL, b.x, b.y) - hill(NULL, a.x, a.y)) <= grade * len + 0.01f);
    }
    for (int i = 0; i < g_a.lot_count; i++) {
        const CityLot *l = &g_a.lots[i];
        const Vec2 c = cityplan_lot_centre(l);
        CHECK(!wet(NULL, c.x, c.y));
        for (int k = 0; k < l->corner_count; k++) CHECK(!wet(NULL, l->corners[k].x, l->corners[k].y));
    }
}

/* A target stops the town; a city fills its pools and says which. */
static void test_targets(void)
{
    CityPlanDesc d = town(31, CITYPLAN_SIZE_TOWN);
    d.target_buildings = 300;
    REQUIRE(cityplan_generate(&d, &g_a));
    CHECK(g_a.building_count >= 300 && g_a.building_count <= 301);   /* a semi-detached pair may pass it by one */
    CHECK(g_a.town_radius < g_a.radius * 0.7f);
    check_counts_and_roads(&g_a);
    d = town(32, CITYPLAN_SIZE_CITY);
    REQUIRE(cityplan_generate(&d, &g_a));
    CHECK(g_a.lot_count <= CITYPLAN_MAX_LOTS && g_a.road_count <= CITYPLAN_MAX_ROADS && g_a.junction_count <= CITYPLAN_MAX_JUNCTIONS);
    CHECK(g_a.lot_count > 8000);
    CHECK(g_a.lot_count < CITYPLAN_MAX_LOTS || (g_a.full & CITYPLAN_FULL_LOTS));
    check_lot_shapes(&g_a);
}

/* The questions about places. */
static void test_queries(void)
{
    const CityPlanDesc d = town(51, CITYPLAN_SIZE_TOWN);
    REQUIRE(cityplan_generate(&d, &g_a));
    for (int i = 0; i < g_a.lot_count; i += 7) {
        const CityLot *l = &g_a.lots[i];
        const Vec2 front = vec2_scale(vec2_add(l->corners[0], l->corners[1]), 0.5f);
        float dist = -1.0f;
        const int r = cityplan_road_at(&g_a, front, &dist);
        REQUIRE(r >= 0);
        const CityRoad *own = &g_a.roads[l->road];
        CHECK(dist <= seg_point(jp(&g_a, own->a), jp(&g_a, own->b), front) + 1e-3f);
        CHECK(cityplan_lot_at(&g_a, cityplan_lot_centre(l)) == i);
    }
    CHECK(cityplan_lot_at(&g_a, vec2(g_a.radius * 3.0f, 0.0f)) == -1);
    CHECK(cityplan_road_at(&g_a, vec2(5000.0f, 0.0f), NULL) >= 0);   /* far away: still the nearest */
    CHECK(cityplan_lot(&g_a, -1) == NULL && cityplan_lot(&g_a, g_a.lot_count) == NULL && cityplan_road(&g_a, 0) != NULL);
    Vec2 poly[CITYPLAN_LOT_CORNERS];
    CHECK(cityplan_lot_polygon(&g_a, 0, poly) == g_a.lots[0].corner_count && cityplan_lot_polygon(&g_a, -5, poly) == 0);
    Vec2 ring[64];
    const int n = cityplan_block_polygon(&g_a, 0, ring, 64);
    CHECK(n >= 3 && n <= 64);
    CHECK(SDL_strcmp(cityplan_use_name(CITYPLAN_USE_TERRACE), "TERRACE") == 0 && SDL_strcmp(cityplan_use_name((CityLotUse)-1), "?") == 0);
    CHECK(SDL_strcmp(cityplan_road_kind_name(CITYPLAN_ROAD_HIGH_STREET), "HIGH STREET") == 0);
    CHECK(cityplan_use_is_civic(CITYPLAN_USE_SCHOOL) && !cityplan_use_has_building(CITYPLAN_USE_PARK) && cityplan_use_is_industry(CITYPLAN_USE_WAREHOUSE));
}

int main(void)
{
    test_refused();
    test_determinism();
    test_invariants();
    test_sizes();
    test_zones();
    test_water_and_slopes();
    test_targets();
    test_queries();
    return test_finish();
}
