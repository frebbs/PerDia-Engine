/* =============================================================================
 * tests/test_water3d.c: water in the lit pass (render3d/depth3d_water.h),
 * with no window and no GPU
 *
 * The water is drawn by a vertex shader from a few numbers; the rules (a
 * ship bobbing, a splash) read the same waves on the CPU. These check that
 * the two agree and that the drawing holds together:
 *   - a single wave is the textbook one (a sine of k z - k c t), its speed
 *     deep water's own when none is given;
 *   - the vertex shader's arithmetic (depth3_water_vertex) near the eye is
 *     the rules' surface: the height over where a vertex is drawn is its
 *     height (the Gerstner inverse), in a storm too;
 *   - the normal agrees with the slope of the heights;
 *   - the rings meet with no cracks (every vertex on a ring's outer edge
 *     lies on the coarse ring's surface), with a curve too;
 *   - the culling's box round a block of a ring holds all its vertices;
 *   - the phases stay exact after a long time (a wave a period later is
 *     the same wave, after eleven days of play);
 *   - far from the eye the short waves are not drawn, the long ones are;
 *   - the sea for a storm amount, the ripples' ring, and the pass:
 *     a collecting pass counts a water draw, outside a frame it is refused.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_water.h"

static bool water_near(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* One wave travelling north (+z), 10 m long, 0.4 m up, round (no steepness). */
static void one_wave(Depth3Water *w, float steepness)
{
    depth3_water_default(w);
    w->level = 2.0f;
    w->wave_count = 1;
    w->waves[0] = (Depth3Wave){ .angle = 0.0f, .length = 10.0f, .amplitude = 0.4f, .speed = 0.0f, .steepness = steepness };
}

static void test_one_wave(void)
{
    Depth3Water w;
    one_wave(&w, 0.0f);
    const double k = 2.0 * SDL_PI_D / 10.0, c = SDL_sqrt(9.81 / k);   /* deep water: about 3.95 m/s */
    for (int i = 0; i < 20; i++) {
        const float x = (float)i * 3.7f - 30.0f, z = (float)i * 1.3f + 4.0f;
        const double t = (double)i * 0.77;
        const float expect = 2.0f + 0.4f * (float)SDL_sin(k * (double)z - k * c * t);
        CHECK(water_near(depth3_water_height_at(&w, x, z, t), expect, 1e-4f));
    }
    /* No steepness: a sine wave's slope; level ground at its crest. */
    const float crest_z = 2.5f;   /* k z = pi / 2 at t = 0 */
    const Vec3 n = depth3_water_normal_at(&w, 0.0f, crest_z, 0.0);
    CHECK(water_near(n.y, 1.0f, 1e-4f));
    const Vec3 slope = depth3_water_normal_at(&w, 0.0f, 0.0f, 0.0);   /* steepest: k A = 0.25 */
    CHECK(water_near(slope.z / slope.y, -(float)(k * 0.4), 1e-3f) && water_near(slope.x, 0.0f, 1e-6f));
    /* A flat mirror with no waves. */
    w.wave_count = 0;
    CHECK(depth3_water_height_at(&w, 3.0f, 4.0f, 9.0) == 2.0f);
}

/* Near the eye every wave is drawn whole, so where the vertex shader puts
 * a vertex, the rules' height over that place is its height. */
static void test_drawn_is_the_rules(void)
{
    for (int pass = 0; pass < 2; pass++) {
        Depth3Water w;
        depth3_water_default(&w);
        w.cell = 0.25f;
        depth3_water_sea(&w, pass == 0 ? 0.3f : 1.0f, 0.7f);
        for (int i = 0; i < w.wave_count; i++) w.waves[i].length = SDL_max(w.waves[i].length, 1.6f);   /* whole near the eye */
        w.level = -1.5f;
        const Vec3 eye = vec3(1203.3f, 6.0f, -387.1f);
        const double t = 4321.25;
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        REQUIRE(depth3_water_rings(&w, eye, rings) == 10);
        const int ci = (int)SDL_floorf(eye.x / 0.25f + 0.5f) - rings[0].corner_x, cj = (int)SDL_floorf(eye.z / 0.25f + 0.5f) - rings[0].corner_z;
        bool agree = true, moved = false;
        for (int dj = -6; dj <= 6; dj += 3) {
            for (int di = -6; di <= 6; di += 3) {
                const Vec3 v = depth3_water_vertex(&w, eye, &rings[0], ci + di, cj + dj, t);
                agree = agree && water_near(depth3_water_height_at(&w, v.x, v.z, t), v.y, 5e-4f);
                agree = agree && water_near(depth3_water_height_seen(&w, eye, v.x, v.z, t), v.y, 5e-4f);
                const float rest_x = (float)(rings[0].corner_x + ci + di) * 0.25f;
                moved = moved || SDL_fabsf(v.x - rest_x) > 0.01f;   /* Gerstner: carried sideways too */
            }
        }
        CHECK(agree);
        CHECK(moved);
        /* The normal: the slope of the heights a centimetre either side. */
        const float x = eye.x + 1.1f, z = eye.z - 0.6f, e = 0.01f;
        const float sx = (depth3_water_height_at(&w, x + e, z, t) - depth3_water_height_at(&w, x - e, z, t)) / (2.0f * e);
        const float sz = (depth3_water_height_at(&w, x, z + e, t) - depth3_water_height_at(&w, x, z - e, t)) / (2.0f * e);
        const Vec3 n = depth3_water_normal_at(&w, x, z, t);
        CHECK(water_near(n.x / n.y, -sx, 0.02f) && water_near(n.z / n.y, -sz, 0.02f));
        CHECK(water_near(vec3_length(n), 1.0f, 1e-5f));
    }
}

/* Every vertex on a ring's outer edge lies on the coarse ring's surface. */
static void test_rings_meet(void)
{
    Depth3Water w;
    depth3_water_default(&w);
    w.rings = 5;
    depth3_water_sea(&w, 0.8f, -1.2f);
    for (int pass = 0; pass < 2; pass++) {
        w.curve_radius = pass == 0 ? 0.0f : 900.0f;
        const Vec3 eye = vec3(-55.3f, 3.0f, 812.6f);
        const double t = 77.5;
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        REQUIRE(depth3_water_rings(&w, eye, rings) == 5);
        CHECK(rings[0].spacing == 0.5f && rings[4].spacing == 8.0f && rings[3].morphs && !rings[4].morphs);
        bool edges = true;
        for (int k = 1; k < 5; k++) {
            const Depth3TerrainRing *in = &rings[k - 1], *out = &rings[k];
            for (int e = 0; e <= DEPTH3_TERRAIN_GRID; e++) {
                const int edge[4][2] = { { e, 0 }, { e, DEPTH3_TERRAIN_GRID }, { 0, e }, { DEPTH3_TERRAIN_GRID, e } };
                for (int s = 0; s < 4; s++) {
                    const int i = edge[s][0], j = edge[s][1];
                    const Vec3 v = depth3_water_vertex(&w, eye, in, i, j, t);
                    const int gx = in->corner_x + i, gz = in->corner_z + j;
                    const int ox = (gx - (gx & 1)) / 2 - out->corner_x, oz = (gz - (gz & 1)) / 2 - out->corner_z;
                    const Vec3 a = depth3_water_vertex(&w, eye, out, ox, oz, t);
                    const Vec3 b = depth3_water_vertex(&w, eye, out, ox + (gx & 1), oz + (gz & 1), t);
                    const Vec3 mid = vec3_scale(vec3_add(a, b), 0.5f);
                    edges = edges && water_near(v.x, mid.x, 2e-3f) && water_near(v.y, mid.y, 2e-3f) && water_near(v.z, mid.z, 2e-3f);
                }
            }
        }
        CHECK(edges);
    }
    /* The curve: a vertex drops by distance^2 / 2R from the eye. */
    Depth3Water flat = w;
    flat.wave_count = 0;
    flat.curve_radius = 1000.0f;
    const Vec3 eye = vec3(0.0f, 2.0f, 0.0f);
    Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
    (void)depth3_water_rings(&flat, eye, rings);
    const Vec3 v = depth3_water_vertex(&flat, eye, &rings[4], 0, 0, 0.0);
    CHECK(water_near(v.y, flat.level - (v.x * v.x + v.z * v.z) / 2000.0f, 1e-3f));
}

/* The culling's box round each block holds every vertex of that block as
 * the vertex shader places it: the waves, the morph and the curve. */
static void test_block_boxes(void)
{
    Depth3Water w;
    depth3_water_default(&w);
    w.rings = 4;
    w.curve_radius = 600.0f;
    depth3_water_sea(&w, 1.0f, 0.4f);
    const Vec3 eye = vec3(311.7f, 4.0f, -92.2f);
    const double t = 12.75;
    Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
    REQUIRE(depth3_water_rings(&w, eye, rings) == 4);
    bool inside = true;
    for (int k = 0; k < 4; k++) {
        for (int b = 0; b < DEPTH3_TERRAIN_BLOCKS * DEPTH3_TERRAIN_BLOCKS; b += 5) {   /* every fifth block: enough */
            const int bx = b % DEPTH3_TERRAIN_BLOCKS, bz = b / DEPTH3_TERRAIN_BLOCKS;
            Vec3 lo, hi;
            depth3_water_block_box(&w, eye, &rings[k], bx, bz, &lo, &hi);
            for (int j = 0; j <= DEPTH3_TERRAIN_BLOCK_CELLS; j += 4) {
                for (int i = 0; i <= DEPTH3_TERRAIN_BLOCK_CELLS; i += 4) {
                    const Vec3 v = depth3_water_vertex(&w, eye, &rings[k], bx * DEPTH3_TERRAIN_BLOCK_CELLS + i,
                                                       bz * DEPTH3_TERRAIN_BLOCK_CELLS + j, t);
                    inside = inside && v.x >= lo.x && v.x <= hi.x && v.y >= lo.y - 1e-3f && v.y <= hi.y + 1e-3f
                          && v.z >= lo.z && v.z <= hi.z;
                }
            }
        }
    }
    CHECK(inside);
}

/* After eleven days a wave is still exactly itself a period later. */
static void test_long_time(void)
{
    Depth3Water w;
    one_wave(&w, 0.6f);
    w.waves[0].speed = 5.0f;   /* a period of 2 s */
    const double late = 1.0e6;
    bool same = true;
    for (int i = 0; i < 10; i++) {
        const float x = 3000.0f + (float)i * 17.1f, z = -2500.0f + (float)i * 9.3f;
        same = same && water_near(depth3_water_height_at(&w, x, z, late), depth3_water_height_at(&w, x, z, late + 2.0), 1e-4f);
        same = same && water_near(depth3_water_height_at(&w, x, z, late + 0.3), depth3_water_height_at(&w, x, z, 0.3), 1e-4f);
    }
    CHECK(same);
}

/* Far from the eye short waves fade from the drawing; long ones stay. */
static void test_fade(void)
{
    Depth3Water w;
    one_wave(&w, 0.0f);
    w.waves[0].length = 1.5f;   /* three 0.5 m cells: never displaced */
    const Vec3 eye = vec3(0.0f, 3.0f, 0.0f);
    CHECK(depth3_water_height_seen(&w, eye, 1.0f, 0.3f, 0.0) == w.level);
    w.waves[0].length = 40.0f;   /* whole within about 210 m, gone past 420 m */
    const float h = depth3_water_height_at(&w, 30.0f, 107.0f, 1.0);
    CHECK(water_near(depth3_water_height_seen(&w, eye, 30.0f, 107.0f, 1.0), h, 1e-4f));
    CHECK(depth3_water_height_seen(&w, eye, 30.0f, 600.0f, 1.0) == w.level);
}

static void test_sea_and_ripples(void)
{
    Depth3Water calm, storm;
    depth3_water_default(&calm);
    depth3_water_default(&storm);
    depth3_water_sea(&calm, 0.0f, 0.0f);
    depth3_water_sea(&storm, 1.0f, 0.0f);
    CHECK(calm.wave_count == DEPTH3_WATER_MAX_WAVES && storm.storm == 1.0f && calm.storm == 0.0f);
    CHECK(storm.waves[0].length > 5.0f * calm.waves[0].length && storm.waves[0].amplitude > 1.0f && calm.waves[0].amplitude < 0.1f);
    float steep = 0.0f;
    for (int i = 0; i < storm.wave_count; i++) steep += storm.waves[i].steepness / (float)storm.wave_count;
    CHECK(steep <= 1.0f);   /* the surface never folds */

    for (int i = 0; i < DEPTH3_WATER_MAX_RIPPLES + 3; i++) depth3_water_ripple(&calm, (float)i, 0.0f, (double)i, 2.0f);
    CHECK(calm.ripple_next == 3 && calm.ripples[2].x == (float)(DEPTH3_WATER_MAX_RIPPLES + 2) && calm.ripples[3].x == 3.0f);
    CHECK(calm.ripples[0].strength == 1.0f);   /* clamped */
}

static void test_pass(void)
{
    static Depth3Vertex unused[3];
    Depth3 d;
    depth3_begin_collect(&d, unused, 3);
    Depth3Water w;
    depth3_water_default(&w);
    CHECK(depth3_water_init(&d) && d.water == NULL);   /* nothing to make headless */
    CHECK(depth3_begin(&d, NULL));
    for (int i = 0; i < DEPTH3_MAX_WATERS + 1; i++) depth3_water_draw(&d, &w, 1.0);
    CHECK(d.water_count == DEPTH3_MAX_WATERS && d.instances_dropped == 1 && d.count == 0);
    depth3_end(&d, NULL, NULL);
    depth3_water_draw(&d, &w, 1.0);   /* outside a frame */
    CHECK(d.instances_dropped == 2);
    CHECK(depth3_begin(&d, NULL) && d.water_count == 0);
    depth3_end(&d, NULL, NULL);
    /* No GPU and not collecting: refused, nothing made. */
    Depth3 none;
    SDL_memset(&none, 0, sizeof none);
    CHECK(!depth3_water_init(&none) && none.water == NULL);
    depth3_shutdown(&none);
}

int main(void)
{
    printf("test_water3d\n");
    test_one_wave();
    test_drawn_is_the_rules();
    test_rings_meet();
    test_block_boxes();
    test_long_time();
    test_fade();
    test_sea_and_ripples();
    test_pass();
    return test_finish();
}
