/* =============================================================================
 * tests/test_wormhole3d.c: the wormhole's optics (render3d/wormhole3d.h),
 * headless
 *
 * The sky's shader (engine_wormhole3d.glsl) reads the table that
 * wormhole3_table makes, the way wormhole3_table_bend reads it, so what is
 * checked here is what the GPU draws: r(l) is 1 at the throat and its
 * slope runs from -1 to 1; the eye's distance gives the sphere the size
 * asked for; rays inside the sphere go through and those outside do not; a
 * ray straight at it goes on unbent; one far out bends by 2M / b; the bending
 * grows without end towards the edge from both sides; the table read
 * between its entries is within a fraction of a degree of a traced ray, and
 * so is one blended from the rows made for other sizes; and
 * the scene's wormhole is off unless a game turns it on.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/wormhole3d.h"
#include "render3d/depth3d.h"

static bool near(double a, double b, double tolerance)
{
    return SDL_fabs(a - b) <= tolerance;
}

static const float LENSES[] = { 0.05f, 0.3f, 1.0f };

/* The shape: 1 at the throat, the same on both sides, growing as |l| far
 * out; its slope 0 at the throat, towards +-1 far out. */
static void test_shape(void)
{
    for (size_t i = 0; i < SDL_arraysize(LENSES); i++) {
        const float m = LENSES[i];
        CHECK(near(wormhole3_radius(0.0f, m), 1.0, 1e-6));
        CHECK(near(wormhole3_radius(3.0f, m), wormhole3_radius(-3.0f, m), 1e-6));
        CHECK(wormhole3_radius(2.0f, m) > wormhole3_radius(1.0f, m));
        CHECK(near(wormhole3_slope(0.0f, m), 0.0, 1e-6));
        CHECK(wormhole3_slope(500.0f, m) > 0.99f && wormhole3_slope(-500.0f, m) < -0.99f);
        /* r(l) <= 1 + |l|: the flare is gentler than a cone's. */
        CHECK(wormhole3_radius(10.0f, m) <= 11.0f);
    }
}

/* The distance for a sphere of a given size gives that size back. */
static void test_distance(void)
{
    static const float ANGLES[] = { 0.01f, 0.05f, 0.12f, 0.3f, 0.6f };
    for (size_t i = 0; i < SDL_arraysize(LENSES); i++) {
        for (size_t j = 0; j < SDL_arraysize(ANGLES); j++) {
            const float l0 = wormhole3_distance(ANGLES[j], LENSES[i]);
            CHECK(l0 > 0.0f);
            CHECK(near(1.0 / wormhole3_radius(l0, LENSES[i]), SDL_sin(ANGLES[j]), 1e-5));
        }
    }
}

/* Inside the sphere a ray goes through; outside it comes back; straight at
 * the middle it goes on unbent. */
static void test_through(void)
{
    for (size_t i = 0; i < SDL_arraysize(LENSES); i++) {
        const float m = LENSES[i], edge = 0.2f, l0 = wormhole3_distance(edge, m);
        const Wormhole3Ray middle = wormhole3_trace(l0, 0.0f, m);
        CHECK(middle.through && !middle.trapped);
        CHECK(near(middle.bend, 0.0, 1e-4) && near(middle.heading, SDL_PI_D, 1e-4));
        CHECK(wormhole3_trace(l0, edge * 0.9f, m).through);
        CHECK(wormhole3_trace(l0, edge * 0.999f, m).through);
        CHECK(!wormhole3_trace(l0, edge * 1.001f, m).through);
        CHECK(!wormhole3_trace(l0, edge * 1.5f, m).through);
        CHECK(!wormhole3_trace(l0, 2.0f, m).through);   /* looking away from it */
        CHECK(!wormhole3_trace(l0, edge * 0.999f, m).trapped);
    }
}

/* Far out a ray bends towards the throat by 2M / b (half a star's 4M / b:
 * no time is bent here), within a few percent (the next terms, and the
 * ray given up WORMHOLE3_FAR out). */
static void test_weak_field(void)
{
    CHECK(near(wormhole3_deflection(10.0f, 0.05f), 2.0 * 0.05 / 10.0, 0.08 * 2.0 * 0.05 / 10.0));
    CHECK(near(wormhole3_deflection(10.0f, 0.3f), 2.0 * 0.3 / 10.0, 0.08 * 2.0 * 0.3 / 10.0));
    CHECK(wormhole3_deflection(5.0f, 0.3f) > wormhole3_deflection(10.0f, 0.3f));
    CHECK(wormhole3_deflection(10.0f, 1.0f) > wormhole3_deflection(10.0f, 0.3f));
    CHECK(wormhole3_deflection(0.5f, 0.3f) == -1.0f);   /* through the throat */
}

/* Towards the edge the bending grows from both sides, and a ray just inside
 * has wound round the throat at least once more than one near the middle. */
static void test_edge(void)
{
    for (size_t i = 0; i < SDL_arraysize(LENSES); i++) {
        const float m = LENSES[i], edge = 0.12f, l0 = wormhole3_distance(edge, m);
        float last = -1.0f;
        for (int k = 1; k <= 5; k++) {   /* inside: 1 - 10^-k of the edge */
            const float bend = wormhole3_trace(l0, edge * (1.0f - SDL_powf(10.0f, (float)-k)), m).bend;
            CHECK(bend > last);
            last = bend;
        }
        CHECK(last > 2.0f * SDL_PI_F);
        last = 1e9f;
        for (int k = 5; k >= 1; k--) {   /* outside: 1 + 10^-k of the edge, falling away */
            const float bend = wormhole3_trace(l0, edge * (1.0f + SDL_powf(10.0f, (float)-k)), m).bend;
            CHECK(bend < last);
            last = bend;
        }
    }
}

/* The table: its angles run from the middle to the edge and on to straight
 * away; read between its entries it is within 0.3 degrees of the traced ray
 * everywhere but the last hair at the edge (where the glow covers it). */
static void test_table(void)
{
    static const float EDGES[] = { 0.02f, 0.12f, 0.5f };
    static float table[WORMHOLE3_TABLE];   /* static: kept off the stack */
    for (size_t i = 0; i < SDL_arraysize(LENSES); i++) {
        for (size_t j = 0; j < SDL_arraysize(EDGES); j++) {
            const float m = LENSES[i], e = EDGES[j], l0 = wormhole3_distance(e, m);
            CHECK(near(wormhole3_table_angle(0, e), 0.0, 1e-7));
            CHECK(wormhole3_table_angle(WORMHOLE3_TABLE_HALF - 1, e) < e);
            CHECK(near(wormhole3_table_angle(WORMHOLE3_TABLE_HALF, e), e, 1e-7));
            CHECK(near(wormhole3_table_angle(WORMHOLE3_TABLE - 1, e), SDL_PI_D, 1e-4));
            wormhole3_table(e, m, table);
            CHECK(near(table[0], 0.0, 1e-4));
            float worst = 0.0f;
            for (int k = 1; k < 200; k++) {
                const float t = SDL_PI_F * (float)k / 200.0f * (k < 20 ? e * 5.0f / SDL_PI_F : 1.0f);
                if (SDL_fabsf(t - e) < 0.01f * e) continue;
                const float err = SDL_fabsf(wormhole3_trace(l0, t, m).bend - wormhole3_table_bend(table, e, t));
                worst = SDL_max(worst, err);
            }
            CHECK(worst < 0.3f * SDL_PI_F / 180.0f);
            /* Exactly at an entry, the lookup gives the entry. */
            const float at = wormhole3_table_angle(WORMHOLE3_TABLE_HALF + 40, e);
            CHECK(near(wormhole3_table_bend(table, e, at), table[WORMHOLE3_TABLE_HALF + 40], 1e-3));
        }
    }
}

/* The rows: their sizes run from WORMHOLE3_ROW_MIN to WORMHOLE3_MAX_ANGLE;
 * a row's own size gives the row back; and a size between two rows,
 * blended, is within 0.4 degrees of the traced ray. */
static void test_rows(void)
{
    static float rows[WORMHOLE3_ROWS * WORMHOLE3_TABLE], table[WORMHOLE3_TABLE];   /* static: 24 KB off the stack */
    CHECK(near(wormhole3_row_edge(0), WORMHOLE3_ROW_MIN, 1e-7));
    CHECK(near(wormhole3_row_edge(WORMHOLE3_ROWS - 1), WORMHOLE3_MAX_ANGLE, 1e-5));
    const float m = 0.3f;
    wormhole3_rows(m, rows);
    wormhole3_table_at(rows, wormhole3_row_edge(10), table);
    CHECK(near(table[WORMHOLE3_TABLE_HALF + 20], rows[10 * WORMHOLE3_TABLE + WORMHOLE3_TABLE_HALF + 20], 1e-4));
    static const float EDGES[] = { 0.0025f, 0.07f, 0.45f };   /* between rows */
    for (size_t j = 0; j < SDL_arraysize(EDGES); j++) {
        const float e = EDGES[j], l0 = wormhole3_distance(e, m);
        wormhole3_table_at(rows, e, table);
        float worst = 0.0f;
        for (int k = 1; k < 120; k++) {
            const float t = SDL_PI_F * (float)k / 120.0f * (k < 30 ? e * 4.0f / SDL_PI_F : 1.0f);
            if (SDL_fabsf(t - e) < 0.01f * e) continue;
            worst = SDL_max(worst, SDL_fabsf(wormhole3_trace(l0, t, m).bend - wormhole3_table_bend(table, e, t)));
        }
        CHECK(worst < 0.4f * SDL_PI_F / 180.0f);
    }
}

/* The scene's wormhole is off unless a game turns it on; the default is a
 * 0.12 rad sphere with a crisp ring and a far sky of its own. */
static void test_defaults(void)
{
    Depth3Scene scene;
    depth3_scene_default(&scene);
    CHECK(scene.wormhole.radius == 0.0f);
    Depth3Wormhole w;
    depth3_wormhole_default(&w);
    CHECK(near(w.radius, 0.12, 1e-6) && w.lens >= WORMHOLE3_MIN_LENS && w.lens <= WORMHOLE3_MAX_LENS);
    CHECK(near(vec3_length(w.dir), 1.0, 1e-5));
    CHECK(w.far_galaxy.r > 0.0f && w.far_width > 0.0f && w.far_stars > 0.0f);
}

int main(void)
{
    printf("test_wormhole3d\n");
    test_shape();
    test_distance();
    test_through();
    test_weak_field();
    test_edge();
    test_table();
    test_rows();
    test_defaults();
    return test_finish();
}
