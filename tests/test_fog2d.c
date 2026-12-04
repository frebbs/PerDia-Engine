/* =============================================================================
 * tests/test_fog2d.c: darkness and lights over a flat world (render/fog2d.h), no window
 *
 * The light: 1 inside a light's clear radius, the fog's floor beyond its
 * sight, falling in between without a step; overlapping lights take the
 * brightest, not the sum. The overlay, drawn into a collecting renderer:
 * every vertex as dark as 1 - the light there (so overlapping lights are
 * drawn right), nothing drawn where all is lit, the whole screen covered
 * through a zoomed camera, and never more vertices than the budget, even
 * for a view far zoomed out; a budget too small for any grid, and a view
 * no grid can cover, draw nothing and return. Names carry a f2_ prefix (this test is built
 * with every game).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/camera.h"
#include "render/fog2d.h"

/* Static: a Renderer and its vertex array are too big for the stack. */
static Renderer f2_r;
static Vertex   f2_buffer[RENDERER_MAX_VERTICES];

static Fog2dLight f2_lamp(float x, float y, float clear, float sight)
{
    Fog2dLight l;
    SDL_zero(l);
    l.pos = vec2(x, y);
    l.clear = clear;
    l.sight = sight;
    l.strength = 1.0f;
    return l;
}

static void test_light_one(void)
{
    Fog2d fog = fog2d_default();
    fog.floor = 0.1f;
    const Fog2dLight l = f2_lamp(100.0f, 100.0f, 50.0f, 150.0f);
    CHECK(fog2d_light(&fog, &l, 1, vec2(100.0f, 100.0f)) == 1.0f);   /* at the middle */
    CHECK(fog2d_light(&fog, &l, 1, vec2(149.0f, 100.0f)) == 1.0f);   /* inside the clear radius */
    CHECK(fog2d_light(&fog, &l, 1, vec2(251.0f, 100.0f)) == 0.1f);   /* beyond sight: the floor */
    CHECK(fog2d_light(&fog, &l, 1, vec2(900.0f, 900.0f)) == 0.1f);
    CHECK(fog2d_light(&fog, NULL, 0, vec2(100.0f, 100.0f)) == 0.1f); /* no lights: the floor */
    /* In between it only falls, and never jumps (smooth: steps of 1 unit change it a little). */
    float last = 1.0f;
    for (int x = 150; x <= 250; x++) {
        const float k = fog2d_light(&fog, &l, 1, vec2((float)x, 100.0f));
        CHECK(k <= last + 1e-6f && last - k < 0.03f);
        last = k;
    }
    /* Half-way through the fall, smoothstep gives a half. */
    CHECK(SDL_fabsf(fog2d_light_one(&l, vec2(200.0f, 100.0f)) - 0.5f) < 1e-4f);
    /* A weaker light (a flicker) is weaker everywhere it reaches. */
    Fog2dLight dim = l;
    dim.strength = 0.5f;
    CHECK(fog2d_light_one(&dim, vec2(100.0f, 100.0f)) == 0.5f);
    /* Sight no farther than clear: no division by zero, still a light. */
    const Fog2dLight flat = f2_lamp(0.0f, 0.0f, 80.0f, 80.0f);
    CHECK(fog2d_light_one(&flat, vec2(10.0f, 0.0f)) == 1.0f && fog2d_light_one(&flat, vec2(200.0f, 0.0f)) == 0.0f);
}

static void test_light_overlap(void)
{
    const Fog2d fog = fog2d_default();
    const Fog2dLight two[2] = { f2_lamp(0.0f, 0.0f, 40.0f, 200.0f), f2_lamp(150.0f, 0.0f, 40.0f, 200.0f) };
    for (int x = -250; x <= 400; x += 10) {
        const Vec2 p = vec2((float)x, 30.0f);
        const float a = fog2d_light_one(&two[0], p), b = fog2d_light_one(&two[1], p);
        CHECK(fog2d_light(&fog, two, 2, p) == SDL_max(a, b));   /* the brightest, never the sum */
        CHECK(fog2d_light(&fog, two, 2, p) <= 1.0f);
    }
}

/* The darkness each collected vertex should have, from the light at its place. */
static void f2_check_vertices(const Fog2d *fog, const Fog2dLight *lights, int count, int *bad)
{
    Uint32 n = 0;
    const Vertex *v = renderer_collected(&f2_r, &n);
    for (Uint32 i = 0; i < n; i++) {
        const float want = 1.0f - fog2d_light(fog, lights, count, vec2(v[i].x, v[i].y));
        if (SDL_fabsf(v[i].a - want) > 1e-4f) (*bad)++;
    }
}

static void test_overlay(void)
{
    const Fog2d fog = fog2d_default();
    const Vec2 lo = vec2(0.0f, 0.0f), hi = vec2(1920.0f, 1080.0f);

    /* No light: all dark, every vertex fully opaque. */
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    CHECK(fog2d_draw_darkness(&f2_r, &fog, NULL, 0, lo, hi) > 0);
    Uint32 n = 0;
    const Vertex *v = renderer_collected(&f2_r, &n);
    REQUIRE(v != NULL && n > 0);
    for (Uint32 i = 0; i < n; i++) CHECK(v[i].a == 1.0f);
    Vec2 bmin, bmax;
    CHECK(renderer_vertex_bounds(&f2_r, 0, n, &bmin, &bmax) && bmin.x <= 0.0f && bmin.y <= 0.0f && bmax.x >= 1920.0f && bmax.y >= 1080.0f);

    /* A light that fills the view: nothing to draw. */
    const Fog2dLight sun = f2_lamp(960.0f, 540.0f, 5000.0f, 6000.0f);
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    CHECK(fog2d_draw_darkness(&f2_r, &fog, &sun, 1, lo, hi) == 0);
    renderer_collected(&f2_r, &n);
    CHECK(n == 0);

    /* Three lights, two overlapping: each vertex exactly as dark as the light
     * there says, the overlap no darker than either light alone, and cells
     * split at the holes' edges (more quads than the plain grid's). */
    const Fog2dLight three[3] = {
        f2_lamp(700.0f, 500.0f, 80.0f, 300.0f), f2_lamp(900.0f, 520.0f, 60.0f, 260.0f), f2_lamp(1500.0f, 300.0f, 30.0f, 200.0f),
    };
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    const int quads = fog2d_draw_darkness(&f2_r, &fog, three, 3, lo, hi);
    int bad = 0;
    f2_check_vertices(&fog, three, 3, &bad);
    CHECK(bad == 0);
    renderer_collected(&f2_r, &n);
    CHECK(quads > 0 && n == (Uint32)quads * 6u && n <= fog.max_vertices);
    CHECK(renderer_stats(&f2_r).dropped == 0);
    /* Fewer quads than a full plain grid (the lit middles are skipped) but some split. */
    Fog2d plain = fog;
    plain.split = 2.0f;   /* never split */
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    const int plain_quads = fog2d_draw_darkness(&f2_r, &plain, three, 3, lo, hi);
    CHECK(quads > plain_quads);
}

static void test_overlay_budget(void)
{
    Fog2d fog = fog2d_default();
    const Fog2dLight l = f2_lamp(0.0f, 0.0f, 100.0f, 400.0f);
    /* A view far zoomed out (40 000 x 22 500 units): bigger cells, within budget. */
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    CHECK(fog2d_draw_darkness(&f2_r, &fog, &l, 1, vec2(-20000.0f, -11250.0f), vec2(20000.0f, 11250.0f)) > 0);
    Uint32 n = 0;
    renderer_collected(&f2_r, &n);
    CHECK(n > 0 && n <= fog.max_vertices && renderer_stats(&f2_r).dropped == 0);
    /* A tight budget: splits stop before it is passed. */
    fog.max_vertices = 3000;
    for (int i = 0; i < 20; i++) {
        const Fog2dLight moving = f2_lamp(37.0f * (float)i, 23.0f * (float)i, 40.0f, 240.0f);
        renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
        (void)fog2d_draw_darkness(&f2_r, &fog, &moving, 1, vec2(0.0f, 0.0f), vec2(1920.0f, 1080.0f));
        renderer_collected(&f2_r, &n);
        CHECK(n <= fog.max_vertices);
    }
    /* A budget under the coarsest grid's (4 x 4 cells) draws nothing, and
     * returns: the cells cannot double their way under it. NULLs are refused. */
    const Uint32 small[] = { 0, 5, 6, 23, 24, 60, FOG2D_MIN_VERTICES - 1 };
    for (int i = 0; i < (int)SDL_arraysize(small); i++) {
        fog.max_vertices = small[i];
        renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
        CHECK(fog2d_draw_darkness(&f2_r, &fog, &l, 1, vec2(0.0f, 0.0f), vec2(100.0f, 100.0f)) == 0);
        CHECK(fog2d_draw_darkness(&f2_r, &fog, &l, 1, vec2(-960.0f, -540.0f), vec2(960.0f, 540.0f)) == 0);
        renderer_collected(&f2_r, &n);
        CHECK(n == 0);
    }
    CHECK(fog2d_draw_darkness(NULL, &fog, &l, 1, vec2(0.0f, 0.0f), vec2(100.0f, 100.0f)) == 0);
}

/* The smallest budget that draws, over views near, far and huge: always
 * some darkness, inside the budget, every vertex a real number. Then the
 * views that get none: inside out, not a number, out of a float's reach. */
static void test_overlay_smallest(void)
{
    Fog2d fog = fog2d_default();
    fog.max_vertices = FOG2D_MIN_VERTICES;
    const Fog2dLight l = f2_lamp(0.0f, 0.0f, 100.0f, 400.0f);
    const Vec2 views[][2] = {
        { { -960.0f, -540.0f }, { 960.0f, 540.0f } },        /* across the origin: the widest grid, 4 x 4 */
        { { 0.0f, 0.0f }, { 1920.0f, 1080.0f } },
        { { 5000.0f, 3000.0f }, { 6920.0f, 4080.0f } },
        { { 1.0e12f, -1.0e12f }, { 1.0e12f + 131072.0f, -1.0e12f + 131072.0f } },   /* too far for an int of 64-unit cells */
        { { -1.0e29f, -1.0e29f }, { 1.0e29f, 1.0e29f } },    /* about a hundred doublings */
    };
    for (int i = 0; i < (int)SDL_arraysize(views); i++) {
        renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
        const int quads = fog2d_draw_darkness(&f2_r, &fog, &l, 1, views[i][0], views[i][1]);
        Uint32 n = 0;
        const Vertex *v = renderer_collected(&f2_r, &n);
        CHECK(quads > 0 && n == (Uint32)quads * 6u && n <= fog.max_vertices);
        int bad = 0;
        for (Uint32 k = 0; k < n; k++) bad += !(SDL_fabsf(v[k].x) < 1.0e31f && SDL_fabsf(v[k].y) < 1.0e31f);   /* false for inf and NaN */
        CHECK(bad == 0);
    }
    const float no_number = SDL_sqrtf(-1.0f), big = 3.0e38f, endless = big * 10.0f;   /* NaN; near the largest float; infinity */
    const Vec2 none[][2] = {
        { { 100.0f, 100.0f }, { 0.0f, 0.0f } },     /* inside out */
        { { no_number, 0.0f }, { 100.0f, 100.0f } },
        { { 0.0f, 0.0f }, { 100.0f, no_number } },
        { { -endless, -endless }, { endless, endless } },
        { { -big, -big }, { big, big } },
        { { 0.0f, 0.0f }, { 1.0e30f, 100.0f } },
    };
    fog.max_vertices = 12000;
    for (int i = 0; i < (int)SDL_arraysize(none); i++) {
        renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
        CHECK(fog2d_draw_darkness(&f2_r, &fog, &l, 1, none[i][0], none[i][1]) == 0);
        Uint32 n = 0;
        renderer_collected(&f2_r, &n);
        CHECK(n == 0);
    }
}

static void test_overlay_camera(void)
{
    /* Through a camera zoomed out to a half: the darkness, drawn in world
     * units, lands over the whole screen, and the light's hole is where the
     * camera puts the lamp. */
    const Fog2d fog = fog2d_default();
    Camera cam;
    camera_init(&cam, vec2(5000.0f, 3000.0f));
    cam.zoom = 0.5f;
    const Fog2dLight l = f2_lamp(5200.0f, 3100.0f, 120.0f, 500.0f);
    renderer_begin_collect(&f2_r, f2_buffer, SDL_arraysize(f2_buffer));
    camera_begin(&cam, &f2_r, 1.0f, vec2(0.0f, 0.0f));
    Vec2 lo, hi;
    camera_view(&cam, &lo, &hi);
    CHECK(fog2d_draw_darkness(&f2_r, &fog, &l, 1, lo, hi) > 0);
    camera_end(&f2_r);
    Uint32 n = 0;
    const Vertex *v = renderer_collected(&f2_r, &n);
    REQUIRE(v != NULL && n > 0);
    Vec2 bmin, bmax;
    CHECK(renderer_vertex_bounds(&f2_r, 0, n, &bmin, &bmax));
    CHECK(bmin.x <= 0.0f && bmin.y <= 0.0f && bmax.x >= 1920.0f && bmax.y >= 1080.0f);
    /* The clearest vertex is near the lamp's place on the screen. */
    const Vec2 lamp = camera_to_screen(&cam, l.pos);
    Uint32 best = 0;
    for (Uint32 i = 1; i < n; i++) if (v[i].a < v[best].a) best = i;
    CHECK(v[best].a < 0.05f);
    CHECK(vec2_length(vec2_sub(vec2(v[best].x, v[best].y), lamp)) < 120.0f * cam.zoom + fog.cell * cam.zoom);
}

int main(void)
{
    printf("test_fog2d\n");
    test_light_one();
    test_light_overlap();
    test_overlay();
    test_overlay_budget();
    test_overlay_smallest();
    test_overlay_camera();
    return test_finish();
}
