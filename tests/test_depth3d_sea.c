/* =============================================================================
 * tests/test_depth3d_sea.c: a planet's sea (render3d/depth3d_sea.h) and the
 * seabed under it (render3d/planet_surface3d.h), with no window and no GPU
 *
 * What the sea's look rests on, checked on the CPU copies of the shader's
 * arithmetic:
 *   - the SEABED: with one, every sea point lies below the sea level (and no
 *     deeper than asked), every land point keeps its height and colour bit
 *     for bit; with none, the sea is flat at 0 as before; the depth's
 *     setter keeps within the relief;
 *   - the WAVES' normal per pixel is a pure function (the same numbers, the
 *     same normal), the water's own normal when every wave is drawn, the
 *     planet's up with the slope they had handed to the glint when none is;
 *   - the ALTITUDE above the sea level keeps centimetres on a large planet;
 *   - the NEAR MESH is chosen within its pool's bounds for every height
 *     (rings, cells, fade), and none is drawn high up; a frame's sea draws
 *     never overrun the water's queue;
 *   - the SHORELINE blend is pure and continuous (no seam where land meets
 *     sea), and the hand-over from the mesh to the shading is a smooth step;
 *   - RAISED WATER (a lake, Depth3Vertex.water): its surface is always the
 *     shading's, coming in smoothly above the sea's level, and its waves sit
 *     where the line of sight meets the flat water (dry ground, an eye under
 *     the water and no sea leave the point as it is);
 *   - BOUNDS AND CAPS: the altitude and the near mesh finite and bounded on
 *     planets of 1500 km and 6400 km for eyes 0.5 m .. 50 km up; a mesh
 *     from bad numbers refused, never drawn; the lit pass's pixel shader
 *     (compiled) declaring exactly the blocks every pipeline gives it (a
 *     pipeline with fewer made the GPU read an unwritten descriptor: a lost
 *     device); the shaders' caps on the lights' lists in place.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_sea.h"
#include "render3d/depth3d_internal.h"   /* the lit fragment shader's counts (DEPTH3_LIT_FRAGMENT_*) */
#include "render3d/depth3d_lights.h"     /* DEPTH3_MAX_SHADED_LIGHTS: the shaders' cap on a list */
#include "render3d/planet_surface3d.h"

static const double RADIUS    = 1500000.0;   /* metres: the PLANET SEA lab's planet */
static const double RELIEF    = 3000.0;
static const double SEA_DEPTH = 2500.0;
static const Uint64 SEED      = 4242u;
enum { POINTS = 800 };

/* Directions spread over the sphere (a fixed spiral, no randomness). */
static DVec3 spread_dir(int i, int n)
{
    const double y = 1.0 - 2.0 * ((double)i + 0.5) / (double)n;
    const double ring = SDL_sqrt(SDL_max(1.0 - y * y, 0.0));
    const double a = (double)i * 2.399963229728653;   /* the golden angle */
    return dvec3(ring * SDL_cos(a), y, ring * SDL_sin(a));
}

static bool close_to(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* The seabed: below the sea everywhere the sea is, land unchanged. */
static void test_seabed(void)
{
    PlanetSurface3 flat, wet;
    planet_surface3_init(&flat, SEED, RADIUS, RELIEF);
    planet_surface3_init(&wet, SEED, RADIUS, RELIEF);
    planet_surface3_set_seabed(&wet, SEA_DEPTH);
    CHECK(flat.sea_depth == 0.0 && wet.sea_depth == SEA_DEPTH);
    int sea = 0, land = 0;
    bool below = true, within = true, land_same = true, flat_sea = true, depth_ok = true;
    for (int i = 0; i < POINTS; i++) {
        const DVec3 dir = spread_dir(i, POINTS);
        const double detail = i % 2 == 0 ? 0.0 : 800.0;
        Planet3Sample a = { 0 }, b = { 0 };
        planet_surface3_sample(&flat, dir, detail, &a);
        planet_surface3_sample(&wet, dir, detail, &b);
        if (planet_surface3_is_sea(&wet, dir)) {
            sea++;
            below = below && b.height < 0.0f && planet_surface3_height(&wet, dir, detail) < 0.0;
            within = within && b.height >= -(float)SEA_DEPTH;
            flat_sea = flat_sea && a.height == 0.0f && planet_surface3_is_sea(&flat, dir);
            depth_ok = depth_ok && planet_surface3_water_depth(&wet, dir, detail) > 0.0 &&
                       planet_surface3_water_depth(&flat, dir, detail) == 0.0;
        } else {
            land++;
            land_same = land_same && a.height == b.height && a.albedo.r == b.albedo.r && a.albedo.g == b.albedo.g &&
                        a.albedo.b == b.albedo.b && planet_surface3_water_depth(&wet, dir, detail) == 0.0;
        }
    }
    CHECK(sea > 100 && land > 50);
    CHECK(below && within && land_same && flat_sea && depth_ok);
    /* The setter: within the relief; nothing or a NaN is no seabed. */
    planet_surface3_set_seabed(&wet, RELIEF * 10.0);
    CHECK(wet.sea_depth == RELIEF);
    planet_surface3_set_seabed(&wet, -5.0);
    CHECK(wet.sea_depth == 0.0);
    planet_surface3_set_seabed(&wet, (double)SDL_sqrtf(-1.0f));
    CHECK(wet.sea_depth == 0.0);
}

/* The waves' normal: pure, the water's own when every wave shows, the
 * planet's up with the lost slope handed on when none does. */
static void test_waves(void)
{
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    depth3_water_sea(&sea.water, 0.4f, 0.7f);
    const Vec3 eye = vec3(3.0f, 2.0f, -5.0f);
    float lost_a = -1.0f, lost_b = -1.0f, slopes = 0.0f;
    for (int i = 0; i < sea.water.wave_count; i++) {
        const float k = 2.0f * SDL_PI_F / sea.water.waves[i].length;
        slopes += (k * sea.water.waves[i].amplitude) * (k * sea.water.waves[i].amplitude);
    }
    /* With no sideways move (steepness 0) a wave's rest point is where it is
     * drawn, so the water's own normal (depth3_water_normal_at) is the same. */
    Depth3Sea round = sea;
    for (int i = 0; i < round.water.wave_count; i++) round.water.waves[i].steepness = 0.0f;
    bool same = true, unit = true, like_water = true;
    for (int i = 0; i < 64; i++) {
        const float x = -40.0f + 1.37f * (float)i, z = 12.0f - 0.91f * (float)i;
        const double t = 3.5 + 0.25 * (double)i;
        const Vec3 a = depth3_sea_normal(&sea, eye, x, z, t, 0.01f, &lost_a);
        const Vec3 b = depth3_sea_normal(&sea, eye, x, z, t, 0.01f, &lost_b);
        same = same && a.x == b.x && a.y == b.y && a.z == b.z && lost_a == lost_b && lost_a == 0.0f;
        unit = unit && close_to(vec3_length(a), 1.0f, 1e-5f) && a.y > 0.0f;
        const Vec3 r = depth3_sea_normal(&round, eye, x, z, t, 0.01f, NULL);
        const Vec3 w = depth3_water_normal_at(&round.water, x, z, t);
        like_water = like_water && close_to(r.x, w.x, 1e-4f) && close_to(r.y, w.y, 1e-4f) && close_to(r.z, w.z, 1e-4f);
    }
    CHECK(same && unit && like_water);
    float lost = 0.0f;
    const Vec3 far = depth3_sea_normal(&sea, eye, 1234.5f, -987.0f, 10.0, 1e5f, &lost);
    CHECK(far.x == 0.0f && far.y == 1.0f && far.z == 0.0f && close_to(lost, slopes, slopes * 1e-4f));
    CHECK(depth3_sea_normal(&sea, eye, 0.0f, 0.0f, 1.0, 1.0f, NULL).y > 0.0f);   /* 'lost' may be NULL */
}

/* The height above the sea level: centimetres on a planet of 1500 km. */
static void test_altitude(void)
{
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const Vec3 eye = vec3(0.0f, 2.0f, 0.0f);
    CHECK(depth3_sea_altitude(&sea, eye, vec3(0.0f, 0.0f, 0.0f)) == 0.0f);
    CHECK(close_to(depth3_sea_altitude(&sea, eye, vec3(0.0f, 5.0f, 0.0f)), 5.0f, 1e-4f));
    CHECK(close_to(depth3_sea_altitude(&sea, eye, vec3(0.0f, -3.5f, 0.0f)), -3.5f, 1e-4f));
    for (int i = 1; i <= 8; i++) {   /* points on the sea level kilometres away: 0 to a centimetre */
        const double d = 1250.0 * (double)i;
        const double drop = d * d / (RADIUS + SDL_sqrt(RADIUS * RADIUS - d * d));   /* exact, without cancelling */
        CHECK(close_to(depth3_sea_altitude(&sea, eye, vec3((float)d, (float)-drop, 0.0f)), 0.0f, 0.01f));
    }
    Depth3Sea none;
    depth3_sea_default(&none, vec3(0.0f, 0.0f, 0.0f), 0.0f);
    CHECK(none.radius == 0.0f && depth3_sea_altitude(&none, eye, vec3(1.0f, 2.0f, 3.0f)) == 0.0f);
}

/* The near mesh within its bounds for every height; the frame's draws never overrun. */
static void test_near_mesh(void)
{
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    bool bounded = true;
    int drawn = 0;
    for (int i = 0; i < 200; i++) {
        const float height = 0.5f * SDL_powf(1.08f, (float)i);   /* 0.5 m .. far above near_top */
        Depth3Water w;
        if (!depth3_sea_near(&sea, vec3(0.0f, height, 0.0f), &w)) {
            bounded = bounded && height > sea.near_top;
            continue;
        }
        drawn++;
        const float steps = SDL_logf(w.cell / sea.water.cell) / SDL_logf(2.0f);
        bounded = bounded && height <= sea.near_top && w.rings >= 1 && w.rings <= DEPTH3_TERRAIN_MAX_RINGS &&
                  w.surface_only && w.shore == NULL && w.curve_radius == sea.radius && w.level == 0.0f &&
                  close_to(steps, SDL_roundf(steps), 1e-4f) && w.cell <= 256.0f && w.fade_from > 0.0f &&
                  w.fade_from < w.fade_to && w.fade_to <= sea.near_reach;
    }
    CHECK(bounded && drawn > 50 && drawn < 200);
    /* A collecting pass: one sea a frame, its mesh one of the waters, the rest refused. */
    static Depth3Vertex unused[3];
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    CHECK(depth3_sea_init(&d) && d.sea == NULL);   /* nothing to make headless */
    REQUIRE(depth3_begin(&d, NULL));
    for (int i = 0; i < 10; i++) depth3_sea_draw(&d, &sea, vec3(0.0f, 2.0f, 0.0f), 1.0);
    CHECK(d.sea_count == 1 && d.water_count == 1 && d.water_count <= DEPTH3_MAX_WATERS && d.instances_dropped == 9);
    depth3_end(&d, NULL, NULL);
    depth3_sea_draw(&d, &sea, vec3(0.0f, 2.0f, 0.0f), 1.0);   /* outside a frame: refused */
    CHECK(d.sea_count == 1 && d.instances_dropped == 10);
}

/* The shoreline and the hand-over: pure, continuous, the right ends. */
/* The near mesh lies on the sea's sphere wherever the eye is: kilometres
 * off the world's top its calm surface is still at the sea's level, to
 * centimetres (it curves about the top, not about the eye). */
static void test_near_off_top(void)
{
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -1500000.0f, 0.0f), 1500000.0f);
    sea.water.wave_count = 0;   /* calm: the surface alone */
    bool on_sphere = true;
    int checked = 0;
    for (int k = 0; k < 4; k++) {
        const float off = 2000.0f * (float)k;   /* 0, 2, 4, 6 km from the top */
        const Vec3 eye = vec3(off, -off * off / (2.0f * sea.radius) + 6.0f, off * 0.5f);
        Depth3Water w;
        REQUIRE(depth3_sea_near(&sea, eye, &w));
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        const int n = depth3_water_rings(&w, eye, rings);
        for (int r = 0; r < n; r++) {
            for (int c = 0; c < 4; c++) {   /* each ring's corners */
                const Vec3 v = depth3_water_vertex(&w, eye, &rings[r], (c & 1) * DEPTH3_TERRAIN_GRID, (c >> 1) * DEPTH3_TERRAIN_GRID, 0.0);
                on_sphere = on_sphere && SDL_fabsf(depth3_sea_altitude(&sea, eye, v)) < 0.05f;
                checked++;
            }
        }
    }
    CHECK(on_sphere && checked >= 16);
}

static void test_shore(void)
{
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    bool pure = true, smooth = true;
    Depth3SeaShore prev = depth3_sea_shore(&sea, -2.0f);
    for (int i = 1; i <= 4000; i++) {
        const float alt = -2.0f + 0.001f * (float)i;
        const Depth3SeaShore a = depth3_sea_shore(&sea, alt), b = depth3_sea_shore(&sea, alt);
        pure = pure && SDL_memcmp(&a, &b, sizeof a) == 0;
        smooth = smooth && SDL_fabsf(a.water - prev.water) < 0.05f && SDL_fabsf(a.foam - prev.foam) < 0.05f &&
                 SDL_fabsf(a.wet - prev.wet) < 0.05f;
        prev = a;
    }
    CHECK(pure && smooth);
    const Depth3SeaShore deep = depth3_sea_shore(&sea, -5.0f), dry = depth3_sea_shore(&sea, 3.0f);
    const Depth3SeaShore edge = depth3_sea_shore(&sea, -0.1f), line = depth3_sea_shore(&sea, 0.0f);
    CHECK(deep.water == 1.0f && deep.foam == 0.0f && deep.wet == 1.0f);
    CHECK(dry.water == 0.0f && dry.foam == 0.0f && dry.wet == 0.0f);
    CHECK(edge.water == 1.0f && edge.foam > 0.3f && line.water == 0.0f && line.wet == 1.0f);
    CHECK(depth3_sea_handover(100.0f, 200.0f, 50.0f, 0.0f) == 0.0f && depth3_sea_handover(100.0f, 200.0f, 250.0f, 0.0f) == 1.0f);
    CHECK(close_to(depth3_sea_handover(100.0f, 200.0f, 150.0f, 0.0f), 0.5f, 1e-6f) &&
          depth3_sea_handover(0.0f, 0.0f, 1.0f, 0.0f) == 1.0f);
    float last = 0.0f;
    bool rising = true;
    for (int i = 0; i <= 300; i++) {
        const float h = depth3_sea_handover(100.0f, 200.0f, (float)i, 0.0f);
        rising = rising && h >= last;
        last = h;
    }
    CHECK(rising);
}

/* Raised water (a lake): the surface is the shading's wherever the near mesh
 * is, rising smoothly from the sea's level; the waves sit where the line of
 * sight meets the lake's flat surface, not on its bed. */
static void test_raised(void)
{
    CHECK(depth3_sea_handover(100.0f, 200.0f, 50.0f, 368.0f) == 1.0f);    /* a lake in the mesh's reach */
    CHECK(depth3_sea_handover(100.0f, 200.0f, 50.0f, -12.0f) == 1.0f);    /* a level below the sea's: no mesh there either */
    CHECK(close_to(depth3_sea_handover(100.0f, 200.0f, 50.0f, 0.25f), 0.5f, 1e-6f));
    float last = 0.0f;
    bool rising = true;
    for (int i = 0; i <= 100; i++) {
        const float h = depth3_sea_handover(100.0f, 200.0f, 50.0f, 0.01f * (float)i);
        rising = rising && h >= last;
        last = h;
    }
    CHECK(rising && last == 1.0f);

    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    const float level = 368.0f;
    const Vec3 eye = vec3(0.0f, level + 10.0f, 0.0f);   /* 10 m above the lake, 368 m above the sea */
    /* A bed point 5 m under the lake, 30 m ahead: the sight line crosses the
     * surface 10 / 15 of the way there (the sphere's curve is millimetres). */
    const Vec3 bed = vec3(30.0f, level - 5.0f, 0.0f);
    const Vec3 top = depth3_sea_surface_point(&sea, eye, bed, level);
    CHECK(close_to(top.x, 20.0f, 0.01f) && close_to(top.z, 0.0f, 1e-4f));
    CHECK(close_to(depth3_sea_altitude(&sea, eye, top) - level, 0.0f, 0.01f));   /* on the surface */
    /* Dry ground, an eye under the water, no sea: the point itself. */
    const Vec3 shore = vec3(30.0f, level + 2.0f, 0.0f);
    CHECK(vec3_length(vec3_sub(depth3_sea_surface_point(&sea, eye, shore, level), shore)) == 0.0f);
    const Vec3 under = vec3(0.0f, level - 1.0f, 0.0f);
    CHECK(vec3_length(vec3_sub(depth3_sea_surface_point(&sea, under, bed, level), bed)) == 0.0f);
    Depth3Sea none;
    SDL_memset(&none, 0, sizeof none);
    CHECK(vec3_length(vec3_sub(depth3_sea_surface_point(&none, eye, bed, level), bed)) == 0.0f);
    /* The sea's own level (water 0) behaves as before: a seabed point 4 m deep seen from 4 m up, half-way. */
    const Vec3 sea_top = depth3_sea_surface_point(&sea, vec3(0.0f, 4.0f, 0.0f), vec3(10.0f, -4.0f, 0.0f), 0.0f);
    CHECK(close_to(sea_top.x, 5.0f, 0.01f));
    /* Calm raised water: the sea keeps its waves and foam, a lake its ripples and none. */
    const Depth3SeaRaised at_sea = depth3_sea_raised(&sea, 0.0f), lake = depth3_sea_raised(&sea, level);
    CHECK(at_sea.waves == 1.0f && at_sea.foam == 1.0f);
    CHECK(close_to(lake.waves, sea.raised_waves, 1e-6f) && lake.foam == 0.0f && sea.raised_waves > 0.0f && sea.raised_waves < 0.5f);
    const Depth3SeaRaised half = depth3_sea_raised(&sea, -0.25f);
    CHECK(close_to(half.foam, 0.5f, 1e-6f) && half.waves < 1.0f && half.waves > sea.raised_waves);
    /* The colours: the sea's at its level, the lake's own over raised water (greener, murkier), half-way between. */
    CHECK(at_sea.shallow.g == sea.shallow.g && at_sea.deep.b == sea.deep.b && at_sea.clarity == sea.clarity
          && at_sea.colour_depth == sea.colour_depth);
    CHECK(close_to(lake.shallow.r, sea.lake_shallow.r, 1e-6f) && close_to(lake.deep.g, sea.lake_deep.g, 1e-6f)
          && close_to(lake.clarity, sea.lake_clarity, 1e-5f) && close_to(lake.colour_depth, sea.lake_colour_depth, 1e-5f));
    CHECK(sea.lake_clarity < sea.clarity && sea.lake_shallow.b < sea.shallow.b);
    CHECK(close_to(half.shallow.g, 0.5f * (sea.shallow.g + sea.lake_shallow.g), 1e-6f)
          && close_to(half.clarity, 0.5f * (sea.clarity + sea.lake_clarity), 1e-5f));
}

/* ---- Bounds and caps (the GPU must never be handed a draw that can hang it) ---------- */

/* Exact metres above a sphere of 'r' round (0, -r, 0) for a point (x, y, z),
 * in double without cancelling: (|p - c|^2 - r^2) / (|p - c| + r). */
static double exact_altitude(double r, double x, double y, double z)
{
    const double from_centre = SDL_sqrt(x * x + (y + r) * (y + r) + z * z);
    return (x * x + z * z + y * y + 2.0 * r * y) / (from_centre + r);
}

/* For a planet of the game's size and of the Earth's, every eye height from
 * 0.5 m to 50 km, over the top and 2 km off it: the altitude finite and
 * right, the near mesh present exactly while the eye is under near_top and
 * always within depth3_sea_near_sane's bounds. */
static void test_near_bounded(void)
{
    static const double RADII[2] = { 1500000.0, 6400000.0 };
    static const float OFFSETS[2] = { 0.0f, 2000.0f };
    for (int p = 0; p < 2; p++) {
        Depth3Sea sea;
        depth3_sea_default(&sea, vec3(0.0f, -(float)RADII[p], 0.0f), (float)RADII[p]);
        bool finite = true, right = true, bounded = true, present = true;
        int drawn = 0;
        for (int o = 0; o < 2; o++) {
            for (int i = 0; i <= 120; i++) {
                const float height = 0.5f * SDL_powf(1.1f, (float)i);   /* 0.5 m .. about 46 km */
                const Vec3 eye = vec3(OFFSETS[o], height, OFFSETS[o] * 0.5f);
                const float alt = depth3_sea_altitude(&sea, eye, eye);
                const double want = exact_altitude(RADII[p], (double)eye.x, (double)eye.y, (double)eye.z);
                finite = finite && !SDL_isnanf(alt) && !SDL_isinff(alt);
                right = right && SDL_fabs((double)alt - want) <= 0.01 + 1e-6 * SDL_fabs(want);
                Depth3Water w;
                const bool near = depth3_sea_near(&sea, eye, &w);
                present = present && near == (SDL_max(alt, 0.0f) <= sea.near_top);
                if (!near) continue;
                drawn++;
                bounded = bounded && depth3_sea_near_sane(&w) && w.rings >= 1 && w.rings <= DEPTH3_TERRAIN_MAX_RINGS &&
                          w.cell >= 0.05f && w.cell <= 256.0f && w.fade_to <= sea.near_reach && w.fade_from < w.fade_to;
            }
        }
        CHECK(finite && right && bounded && present && drawn > 100);
    }
}

/* A near mesh is REFUSED, never made, from numbers that could size a draw
 * wrongly: not finite, an eye far off the world's top, a reach below 0; and
 * the last gate refuses each number out of bounds. A refusal on a pass is
 * counted, the sea still shaded, no water queued. */
static void test_near_refused(void)
{
    static volatile float zero = 0.0f;   /* volatile: the compiler cannot fold 0 / 0 away */
    const float nan = zero / zero, inf = 1.0f / zero;
    Depth3Sea sea;
    depth3_sea_default(&sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
    Depth3Water w;
    CHECK(!depth3_sea_near(&sea, vec3(0.0f, nan, 0.0f), &w) && !depth3_sea_near(&sea, vec3(inf, 2.0f, 0.0f), &w));
    /* 200 km off the top, 2 m over the sea there (straight up the world's y; the sea level has dropped
     * 13 km, so about 1.98 m along the planet's up): wanted, refused. */
    const double off = 200000.0, drop = off * off / (RADIUS + SDL_sqrt(RADIUS * RADIUS - off * off));
    const Vec3 far_eye = vec3((float)off, (float)(2.0 - drop), 0.0f);
    CHECK(close_to(depth3_sea_altitude(&sea, far_eye, far_eye), 2.0f, 0.05f) && !depth3_sea_near(&sea, far_eye, &w));
    Depth3Sea bad = sea;
    bad.near_reach = -1.0f;
    CHECK(!depth3_sea_near(&bad, vec3(0.0f, 2.0f, 0.0f), &w));
    bad = sea;
    bad.radius = inf;
    CHECK(!depth3_sea_near(&bad, vec3(0.0f, 2.0f, 0.0f), &w));
    bad = sea;
    bad.water.cell = nan;   /* a cell of no size: the finest instead, still sane */
    REQUIRE(depth3_sea_near(&bad, vec3(0.0f, 2.0f, 0.0f), &w));
    CHECK(w.cell == 0.05f && depth3_sea_near_sane(&w));
    REQUIRE(depth3_sea_near(&sea, vec3(0.0f, 150.0f, 0.0f), &w));
    CHECK(depth3_sea_near_sane(&w));
    Depth3Water x = w;
    x.rings = 0;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.rings = DEPTH3_TERRAIN_MAX_RINGS + 1;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.cell = 1000.0f;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.fade_from = x.fade_to + 1.0f;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.fade_to = nan;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.level = inf;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.wave_count = DEPTH3_WATER_MAX_WAVES + 1;
    CHECK(!depth3_sea_near_sane(&x));
    x = w;
    x.waves[0].length = inf;
    CHECK(!depth3_sea_near_sane(&x));
    /* On a collecting pass: refused, counted once, the sea itself still drawn. */
    static Depth3Vertex unused[3];
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    REQUIRE(depth3_begin(&d, NULL));
    depth3_sea_draw(&d, &sea, far_eye, 1.0);
    CHECK(d.sea_count == 1 && d.water_count == 0 && d.sea_refused == 1);
    depth3_end(&d, NULL, NULL);
}

/* A compiled shader's resources: for each descriptor set (0 .. 3), how many
 * variables it holds and the highest binding plus one. */
typedef struct SpvSets {
    int count[4];
    int top[4];
} SpvSets;

/* Reads the SPIR-V file at 'path' into '*out' (every byte written): its
 * OpDecorate words (opcode 71) for DescriptorSet (34) and Binding (33).
 * False when the file is missing or not SPIR-V. */
static bool spv_sets(const char *path, SpvSets *out)
{
    SDL_memset(out, 0, sizeof *out);
    size_t size = 0;
    Uint32 *words = SDL_LoadFile(path, &size);   /* OWNED here: freed below */
    if (words == NULL) return false;
    const size_t n = size / sizeof(Uint32);
    bool ok = n > 5 && words[0] == 0x07230203u;   /* SPIR-V's magic number */
    const Uint32 bound = ok ? words[3] : 0u;      /* every id is below this */
    int *set = ok ? SDL_malloc(bound * sizeof(int) * 2u) : NULL;   /* set[id], then binding[id] */
    if (set != NULL) {
        for (Uint32 i = 0; i < bound * 2u; i++) set[i] = -1;
        for (size_t i = 5; i < n;) {
            const Uint32 len = words[i] >> 16, op = words[i] & 0xffffu;
            if (len == 0u || i + len > n) {
                ok = false;
                break;
            }
            if (op == 71u && len >= 4u && words[i + 1] < bound) {
                if (words[i + 2] == 34u) set[words[i + 1]] = (int)words[i + 3];
                if (words[i + 2] == 33u) set[bound + words[i + 1]] = (int)words[i + 3];
            }
            i += len;
        }
        for (Uint32 id = 0; id < bound; id++) {
            const int s = set[id], b = set[bound + id];
            if (s < 0 || s > 3 || b < 0) continue;
            out->count[s]++;
            out->top[s] = SDL_max(out->top[s], b + 1);
        }
    }
    SDL_free(set);
    SDL_free(words);
    return ok && set != NULL;
}

/* THE HANG'S CAUSE, kept from coming back: engine_depth3d.frag reads every
 * block it declares (the Sea's in every pixel), so each pipeline made with
 * it must declare them all; depth3_load_lit_fragment's counts are checked
 * against the compiled shader itself. */
static void test_lit_fragment_layout(void)
{
    SpvSets s;
    REQUIRE(spv_sets(PERDIA_SHADER_BUILD_DIR "/engine_depth3d.frag.spv", &s));
    /* SDL_GPU's sets for a fragment shader: 2 the samplers and storage buffers, 3 the uniform blocks. */
    CHECK(s.count[3] == DEPTH3_LIT_FRAGMENT_BLOCKS && s.top[3] == DEPTH3_LIT_FRAGMENT_BLOCKS);
    CHECK(s.count[2] == DEPTH3_LIT_FRAGMENT_SAMPLERS + DEPTH3_LIT_FRAGMENT_STORAGE &&
          s.top[2] == DEPTH3_LIT_FRAGMENT_SAMPLERS + DEPTH3_LIT_FRAGMENT_STORAGE);
}

/* The GPU's caps on the lights' lists: each shader that walks them caps the
 * list at LAMP_MAX, the shaded lights' most, and reads no light number
 * uncapped. */
static void test_lamp_caps(void)
{
    static const char *FILES[3] = { "engine_lit3d.glsl", "engine_depth3d_water.frag", "engine_depth3d_blend.frag" };
    char cap[64], path[512];
    SDL_snprintf(cap, sizeof cap, "const uint LAMP_MAX = %uu;", (unsigned)DEPTH3_MAX_SHADED_LIGHTS);
    for (int i = 0; i < 3; i++) {
        SDL_snprintf(path, sizeof path, "%s/%s", PERDIA_SHADER_SOURCE_DIR, FILES[i]);
        char *text = SDL_LoadFile(path, NULL);   /* OWNED here; SDL_LoadFile ends it with a 0 */
        REQUIRE(text != NULL);
        CHECK(SDL_strstr(text, "= cluster[first + k] * 3u") == NULL);   /* an uncapped light number */
        CHECK(SDL_strstr(text, "lamp_list(first)") != NULL);
        if (i < 2) CHECK(SDL_strstr(text, cap) != NULL);   /* the blend shader has lit3d's */
        SDL_free(text);
    }
}

int main(void)
{
    printf("test_depth3d_sea\n");
    test_seabed();
    test_waves();
    test_altitude();
    test_near_mesh();
    test_near_off_top();
    test_shore();
    test_raised();
    test_near_bounded();
    test_near_refused();
    test_lit_fragment_layout();
    test_lamp_caps();
    return test_finish();
}
