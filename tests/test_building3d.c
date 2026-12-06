/* =============================================================================
 * tests/test_building3d.c: buildings from a lot and a use
 * (render3d/building3d.h), with no window and no GPU
 *
 * Every use is planned on a lot of a size it is meant for, and meshed at
 * every level into a static array; then the checks:
 *   - the same lot gives the same spec and the same vertices, byte for byte;
 *   - every vertex is inside the lot (but for a roof's or a sill's few
 *     centimetres past a frontage built to the pavement) and not under the
 *     ground, and inside building3_bounds; the eaves are under the ridge;
 *   - each level keeps to its budget, NEAR > MID > FAR, and every normal
 *     has length 1;
 *   - each use has what makes it that use: a house a pitched roof and a
 *     door, a terrace several houses, a shop a shopfront, an office roof
 *     plant and glazing, a warehouse roller doors, heavy industry a stack...;
 *   - panes glow only by night (their material carries the night flag);
 *   - a mesh never writes past the capacity it is given (a canary after it);
 *   - a turned, five-cornered lot is planned inside itself too; a lot of two
 *     corners gives nothing;
 *   - a terrace's front paths each lead to a door, also on lots too narrow
 *     for any door (which then have no paths).
 * The arrays are 'static': far too big for the stack.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/building3d.h"
#include "render3d/depth3d_air.h"

static Depth3Vertex g_buf[BUILDING3_NEAR_BUDGET + 64];
static Depth3Vertex g_again[BUILDING3_NEAR_BUDGET + 64];

/* A lot of a size meant for 'use', at x0 along a street on z = 0. */
static Building3Lot lot_for(Building3Use use, Uint64 seed)
{
    static const float SIZE[BUILDING3_USE_COUNT][2] = {
        { 16, 32 }, { 20, 30 }, { 34, 24 }, { 44, 40 }, { 24, 26 }, { 40, 40 }, { 36, 46 }, { 30, 40 }, { 90, 80 }, { 90, 90 },
    };
    return building3_lot_rect(10.0f, 5.0f, SIZE[use][0], SIZE[use][1], 2.0f, use, seed);
}

/* The distance from (x, z) to the lot's outline when outside it, 0 inside. */
static float outside_by(const Building3Lot *lot, float x, float z)
{
    bool inside = false;
    float best = 1.0e9f;
    for (int i = 0, j = lot->corner_count - 1; i < lot->corner_count; j = i++) {
        const Building3Corner a = lot->corners[i], b = lot->corners[j];
        if ((a.z > z) != (b.z > z) && x < (b.x - a.x) * (z - a.z) / (b.z - a.z) + a.x) inside = !inside;
        const float ex = b.x - a.x, ez = b.z - a.z, len2 = ex * ex + ez * ez;
        const float t = SDL_clamp(((x - a.x) * ex + (z - a.z) * ez) / len2, 0.0f, 1.0f);
        const float dx = a.x + ex * t - x, dz = a.z + ez * t - z;
        best = SDL_min(best, SDL_sqrtf(dx * dx + dz * dz));
    }
    return inside ? 0.0f : best;
}

/* Whole triangles, unit normals, inside the lot (tolerance 'tol'), above
 * its ground, inside the bounds. Returns how many vertices failed. */
static int bad_vertices(const Building3Lot *lot, const Building3Spec *s, const Depth3Vertex *v, int n, float tol)
{
    Vec3 lo, hi;
    building3_bounds(s, &lo, &hi);
    int bad = n % 3 != 0;
    for (int i = 0; i < n; i++) {
        const float len = SDL_sqrtf(v[i].nx * v[i].nx + v[i].ny * v[i].ny + v[i].nz * v[i].nz);
        const bool ok = SDL_fabsf(len - 1.0f) < 1e-3f && outside_by(lot, v[i].x, v[i].z) <= tol && v[i].y >= lot->ground - 0.01f &&
                        v[i].x >= lo.x - 0.01f && v[i].x <= hi.x + 0.01f && v[i].y >= lo.y - 0.01f && v[i].y <= hi.y + 0.01f &&
                        v[i].z >= lo.z - 0.01f && v[i].z <= hi.z + 0.01f;
        if (!ok && bad < 3) {
            fprintf(stderr, "  vertex %d of %d at (%.2f %.2f %.2f) n %.3f outside by %.2f (use %d)\n", i, n, (double)v[i].x, (double)v[i].y,
                    (double)v[i].z, (double)len, (double)outside_by(lot, v[i].x, v[i].z), (int)s->use);
        }
        bad += !ok;
    }
    return bad;
}

static const int BUDGETS[BUILDING3_LEVEL_COUNT] = { BUILDING3_NEAR_BUDGET, BUILDING3_MID_BUDGET, BUILDING3_FAR_BUDGET };

/* Every use, several seeds, every level: inside, sound, within budget. */
static void test_inside_and_budgets(void)
{
    static Building3Spec spec;
    for (int use = 0; use < BUILDING3_USE_COUNT; use++) {
        for (Uint64 seed = 1; seed <= 12; seed++) {
            const Building3Lot lot = lot_for((Building3Use)use, seed * 7919u);
            building3_plan(&lot, &spec);
            CHECK(spec.mass_count > 0);
            CHECK(building3_eaves_height(&spec) > lot.ground + 2.0f);
            CHECK(building3_ridge_height(&spec) >= building3_eaves_height(&spec));
            int sizes[BUILDING3_LEVEL_COUNT];
            for (int level = 0; level < BUILDING3_LEVEL_COUNT; level++) {
                sizes[level] = building3_mesh_size(&spec, (Building3Level)level);
                const int n = building3_mesh(&spec, (Building3Level)level, g_buf, BUILDING3_NEAR_BUDGET);
                CHECK(n == sizes[level] && n <= BUDGETS[level]);
                CHECK(bad_vertices(&lot, &spec, g_buf, n, 0.45f) == 0);
            }
            CHECK(sizes[BUILDING3_NEAR] > sizes[BUILDING3_MID] && sizes[BUILDING3_MID] > sizes[BUILDING3_FAR] && sizes[BUILDING3_FAR] > 0);
        }
    }
}

/* The biggest lots the budgets promise: 120 x 120 m of warehouse and works. */
static void test_big_lots(void)
{
    static Building3Spec spec;
    for (int use = 0; use < BUILDING3_USE_COUNT; use++) {
        for (Uint64 seed = 1; seed <= 6; seed++) {
            const Building3Lot lot = building3_lot_rect(0.0f, 0.0f, 120.0f, 120.0f, 0.0f, (Building3Use)use, seed);
            building3_plan(&lot, &spec);
            for (int level = 0; level < BUILDING3_LEVEL_COUNT; level++) {
                CHECK(building3_mesh_size(&spec, (Building3Level)level) <= BUDGETS[level]);
            }
        }
    }
}

/* One lot, one building: the spec and the vertices compare byte for byte. */
static void test_deterministic(void)
{
    static Building3Spec a, b;
    for (int use = 0; use < BUILDING3_USE_COUNT; use++) {
        const Building3Lot lot = lot_for((Building3Use)use, 42);
        building3_plan(&lot, &a);
        building3_plan(&lot, &b);
        CHECK(same_bytes(&a, &b, sizeof a));
        const int n = building3_mesh(&a, BUILDING3_NEAR, g_buf, BUILDING3_NEAR_BUDGET);
        const int m = building3_mesh(&b, BUILDING3_NEAR, g_again, BUILDING3_NEAR_BUDGET);
        CHECK(n == m && n > 0 && same_bytes(g_buf, g_again, (size_t)n * sizeof(Depth3Vertex)));
    }
    /* Two seeds side by side: two different houses. */
    const Building3Lot l1 = lot_for(BUILDING3_DETACHED, 1), l2 = lot_for(BUILDING3_DETACHED, 2);
    building3_plan(&l1, &a);
    building3_plan(&l2, &b);
    CHECK(!same_bytes(&a.masses[0], &b.masses[0], sizeof a.masses[0]));
}

/* The count of features of 'kind'. */
static int count_of(const Building3Spec *s, Building3FeatureKind kind)
{
    int n = 0;
    for (int i = 0; i < s->feature_count; i++) n += s->features[i].kind == (Uint8)kind;
    return n;
}

/* Each use has what makes it that use, whatever its seed. */
static void test_distinctive(void)
{
    static Building3Spec s;
    for (Uint64 seed = 1; seed <= 20; seed++) {
        Building3Lot lot = lot_for(BUILDING3_DETACHED, seed);
        building3_plan(&lot, &s);
        CHECK((s.masses[0].roof == BUILDING3_ROOF_GABLE || s.masses[0].roof == BUILDING3_ROOF_HIP) && s.masses[0].pitch > 0.5f);
        CHECK(count_of(&s, BUILDING3_DOOR) >= 1 && s.masses[0].windows != BUILDING3_WINDOWS_NONE);
        CHECK(count_of(&s, BUILDING3_PAVING) >= 1);   /* a path to the door */
        lot = lot_for(BUILDING3_SEMI, seed);
        building3_plan(&lot, &s);
        CHECK(s.masses[0].units == 2 && count_of(&s, BUILDING3_DOOR) >= 2 && count_of(&s, BUILDING3_CHIMNEY) >= 1);
        lot = lot_for(BUILDING3_TERRACE, seed);
        building3_plan(&lot, &s);
        CHECK(s.masses[0].units >= 4 && count_of(&s, BUILDING3_DOOR) == s.masses[0].units);
        lot = lot_for(BUILDING3_APARTMENTS, seed);
        building3_plan(&lot, &s);
        CHECK(s.masses[0].storeys >= 4 && s.masses[0].storeys <= 8);
        lot = lot_for(BUILDING3_SHOP, seed);
        building3_plan(&lot, &s);
        CHECK(count_of(&s, BUILDING3_SHOPFRONT) >= 2 && s.masses[0].ground_storey >= 3.5f && s.masses[0].storeys >= 2);
        lot = lot_for(BUILDING3_OFFICE, seed);
        building3_plan(&lot, &s);
        CHECK(count_of(&s, BUILDING3_PLANT) >= 1 && s.masses[0].roof == BUILDING3_ROOF_FLAT);
        CHECK(s.masses[0].windows == BUILDING3_WINDOWS_CURTAIN || s.masses[0].windows == BUILDING3_WINDOWS_RIBBON);
        lot = lot_for(BUILDING3_CIVIC, seed);
        building3_plan(&lot, &s);
        CHECK(s.variant != 0 || count_of(&s, BUILDING3_PORTICO) == 1);
        CHECK(s.variant != 2 || (s.mass_count >= 2 && s.masses[0].pitch >= 1.2f));   /* a church: a steep nave and a tower */
        lot = lot_for(BUILDING3_WORKSHOP, seed);
        building3_plan(&lot, &s);
        CHECK(count_of(&s, BUILDING3_ROLLER) >= 1 && s.masses[0].roof == BUILDING3_ROOF_PORTAL);
        lot = lot_for(BUILDING3_WAREHOUSE, seed);
        building3_plan(&lot, &s);
        CHECK(count_of(&s, BUILDING3_ROLLER) >= 3 && s.masses[0].eaves >= 8.0f && count_of(&s, BUILDING3_FENCE) >= 3);
        lot = lot_for(BUILDING3_HEAVY, seed);
        building3_plan(&lot, &s);
        CHECK(count_of(&s, BUILDING3_STACK) >= 1 && count_of(&s, BUILDING3_TANK) >= 1);
    }
}

/* Panes glow, and only by night: some NEAR vertices glow and every glowing one has the night flag. */
static void test_night_glow(void)
{
    static Building3Spec s;
    const Building3Lot lot = lot_for(BUILDING3_APARTMENTS, 5);
    building3_plan(&lot, &s);
    const int n = building3_mesh(&s, BUILDING3_NEAR, g_buf, BUILDING3_NEAR_BUDGET);
    int glowing = 0, flagged = 0;
    for (int i = 0; i < n; i++) {
        if (g_buf[i].emissive <= 0.0f) continue;
        glowing++;
        flagged += depth3_material_is_night(g_buf[i].pattern);
    }
    CHECK(glowing > 0 && flagged == glowing);
}

/* A mesh never writes past its capacity: whole triangles, a canary after them. */
static void test_capacity(void)
{
    static Building3Spec s;
    const Building3Lot lot = lot_for(BUILDING3_SHOP, 3);
    building3_plan(&lot, &s);
    const int full = building3_mesh_size(&s, BUILDING3_NEAR);
    static const int CAPS[] = { 0, 1, 2, 3, 4, 100, 1001, 4000 };
    for (int k = 0; k < (int)(sizeof CAPS / sizeof CAPS[0]); k++) {
        const int cap = CAPS[k];
        SDL_memset(g_buf, 0x5A, sizeof g_buf);   /* a pattern no vertex writes */
        const int n = building3_mesh(&s, BUILDING3_NEAR, g_buf, cap);
        CHECK(n <= cap && n % 3 == 0 && n >= cap - 2 && n < full);
        const unsigned char *canary = (const unsigned char *)&g_buf[cap];
        bool untouched = true;
        for (size_t i = 0; i < sizeof(Depth3Vertex) * 8; i++) untouched = untouched && canary[i] == 0x5A;
        CHECK(untouched);
    }
    CHECK(building3_mesh(&s, BUILDING3_NEAR, NULL, 0) == 0);
}

/* A five-cornered lot, turned, its frontage edge 2: planned inside itself.
 * A lot of two corners: no masses, nothing meshed. */
static void test_odd_lots(void)
{
    static Building3Spec s;
    for (int use = 0; use < BUILDING3_USE_COUNT; use++) {
        Building3Lot lot;
        SDL_memset(&lot, 0, sizeof lot);
        const float pts[5][2] = { { 0, 0 }, { 30, -6 }, { 44, 20 }, { 28, 46 }, { -4, 34 } };
        for (int i = 0; i < 5; i++) lot.corners[i] = (Building3Corner){ 100.0f + pts[i][0], -40.0f + pts[i][1] };
        lot.corner_count = 5;
        lot.front_edge = 2;
        lot.ground = -3.0f;
        lot.use = (Building3Use)use;
        lot.seed = 99;
        building3_plan(&lot, &s);
        CHECK(s.mass_count > 0);
        const int n = building3_mesh(&s, BUILDING3_NEAR, g_buf, BUILDING3_NEAR_BUDGET);
        CHECK(n > 0 && bad_vertices(&lot, &s, g_buf, n, 0.45f) == 0);
    }
    Building3Lot two = lot_for(BUILDING3_OFFICE, 1);
    two.corner_count = 2;
    building3_plan(&two, &s);
    CHECK(s.mass_count == 0 && building3_mesh(&s, BUILDING3_NEAR, g_buf, BUILDING3_NEAR_BUDGET) == 0);
}

/* A civic lot that names its kind (Building3Lot.civic) gets that kind, whatever its seed. */
static void test_civic_kind(void)
{
    static Building3Spec s;
    for (Uint64 seed = 1; seed <= 6; seed++) {
        for (int kind = BUILDING3_CIVIC_HALL; kind <= BUILDING3_CIVIC_CHURCH; kind++) {
            Building3Lot lot = lot_for(BUILDING3_CIVIC, seed);
            lot.civic = (Uint8)kind;
            building3_plan(&lot, &s);
            CHECK(s.mass_count > 0 && s.variant == kind - BUILDING3_CIVIC_HALL);
        }
    }
}

/* A terrace's front paths each lead to a door: a paving strip's middle is a
 * door's place along the front. On lots too narrow for a door a house gets
 * no path at all (the paths were once read from an array left unwritten
 * when the front had fewer window columns than houses). */
static int stray_paths(const Building3Spec *s)
{
    int stray = 0;
    for (int i = 0; i < s->feature_count; i++) {
        if (s->features[i].kind != BUILDING3_PAVING) continue;
        bool door = false;
        for (int k = 0; k < s->feature_count && !door; k++) {
            door = s->features[k].kind == BUILDING3_DOOR && SDL_fabsf(s->features[k].at - s->features[i].u) < 0.01f;
        }
        stray += !door;
    }
    return stray;
}

static void test_terrace_paths(void)
{
    static Building3Spec s;
    int stray = 0, doorless = 0;
    for (Uint64 seed = 1; seed <= 40; seed++) {
        for (int k = 0; k < 12; k++) {
            const float width = k < 8 ? 1.2f + 0.15f * (float)k : 16.0f + 6.0f * (float)(k - 8);   /* narrow ones, then usual ones */
            const Building3Lot lot = building3_lot_rect(10.0f, 5.0f, width, 30.0f, 2.0f, BUILDING3_TERRACE, seed);
            building3_plan(&lot, &s);
            stray += stray_paths(&s);
            doorless += s.mass_count > 0 && !building3_has_feature(&s, BUILDING3_DOOR);
        }
    }
    printf("  terrace paths: %d stray, %d doorless terraces\n", stray, doorless);
    CHECK(stray == 0 && doorless > 0);
}

int main(void)
{
    printf("test_building3d\n");
    test_civic_kind();
    test_inside_and_budgets();
    test_big_lots();
    test_deterministic();
    test_distinctive();
    test_night_glow();
    test_capacity();
    test_odd_lots();
    test_terrace_paths();
    return test_finish();
}
