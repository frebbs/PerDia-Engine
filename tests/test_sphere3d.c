/* =============================================================================
 * tests/test_sphere3d.c: lit spheres and their rings (render3d/sphere3d.h),
 * with no window
 *
 * The projection's maths (where the centre lands, the outline's radius),
 * the cases behind the camera, on the near plane, inside and off the
 * screen; where the lit part of a disc falls for a light from the side and
 * from the eye; the rings split into the half behind the centre and the
 * half in front; and a scene of several spheres drawn into a collecting
 * renderer within a budget of vertices.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "render3d/orient3d.h"
#include "render3d/sphere3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };

/* A collecting renderer and its buffer: static, a Renderer is big. */
static Renderer g_r;
static Vertex g_buf[RENDERER_MAX_VERTICES];

static void collect(void)
{
    renderer_begin_collect(&g_r, g_buf, SDL_arraysize(g_buf));
}

static Uint32 collected(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

static bool near_f(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

/* A camera at the origin looking north, level, 1.2 radians across. */
static View3R level_view(void)
{
    View3R v;
    view3r_init_angles(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 0.0f, 1.2f, SCREEN, MIDDLE, 0.1f);
    return v;
}

/* A plain style: one sharp step of light, nothing else drawn over it. */
static Sphere3Style plain_style(void)
{
    Sphere3Style s = sphere3_style_default();
    s.steps = 1;
    s.softness = 0.0f;
    s.atmosphere = 0.0f;
    s.line.a = 0.0f;
    s.bands = 0;
    return s;
}

static void test_projection(void)
{
    const View3R v = level_view();
    Sphere3Proj p;
    /* Straight ahead: the middle of the screen; the outline where the lines
     * from the eye touch the sphere, a little more than focal * R / d. */
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 10.0f), 1.0f, &p) == SPHERE3_DISC && p.seen == SPHERE3_DISC);
    CHECK(near_f(p.screen.x, MIDDLE.x, 0.01f) && near_f(p.screen.y, MIDDLE.y, 0.01f));
    CHECK(near_f(p.screen_r, v.base.focal / SDL_sqrtf(99.0f), 0.01f) && p.screen_r > v.base.focal / 10.0f);
    CHECK(near_f(p.horizon, 0.1f, 1e-6f) && near_f(p.to_eye.z, -1.0f, 1e-6f));
    /* Off to one side: the centre lands where the camera puts it. */
    Vec2 s;
    CHECK(sphere3_project(&v, vec3(3.0f, -1.0f, 10.0f), 0.5f, &p) == SPHERE3_DISC);
    CHECK(view3r_project(&v, vec3(3.0f, -1.0f, 10.0f), &s, NULL) && near_f(s.x, p.screen.x, 0.01f) && near_f(s.y, p.screen.y, 0.01f));
    CHECK(p.screen.x > MIDDLE.x && p.screen.y > MIDDLE.y);   /* right, and below (screen y grows down) */
    /* The surface: the point facing the eye lands on the centre, one facing away nowhere. */
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 10.0f), 1.0f, &p) == SPHERE3_DISC);
    CHECK(sphere3_surface_point(&p, vec3(0.0f, 0.0f, -1.0f), &s) && near_f(s.x, MIDDLE.x, 0.01f) && near_f(s.y, MIDDLE.y, 0.01f));
    CHECK(!sphere3_surface_point(&p, vec3(0.0f, 0.0f, 1.0f), &s));
    /* Upwards on the sphere is up on the screen (smaller y). */
    CHECK(sphere3_surface_point(&p, vec3_normalise(vec3(0.0f, 1.0f, -1.0f), vec3(0, 1, 0)), &s) && s.y < MIDDLE.y);
    /* Through an orthographic camera the outline is R at its fixed scale,
     * however far the sphere is. */
    View3R o = level_view();
    view3_set_ortho(&o.base, 20.0f);
    CHECK(sphere3_project(&o, vec3(0.0f, 0.0f, 10.0f), 1.0f, &p) == SPHERE3_DISC && near_f(p.screen_r, o.base.ortho, 1e-3f));
    CHECK(sphere3_project(&o, vec3(0.0f, 0.0f, 40.0f), 2.0f, &p) == SPHERE3_DISC && near_f(p.screen_r, o.base.ortho * 2.0f, 1e-3f));
}

static void test_unseen_and_near(void)
{
    const View3R v = level_view();
    Sphere3Proj p;
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, -10.0f), 1.0f, &p) == SPHERE3_UNSEEN);    /* behind */
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, -1.5f), 1.0f, &p) == SPHERE3_UNSEEN);     /* behind, just */
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, -0.9f), 1.0f, &p) == SPHERE3_INSIDE);     /* the eye in it */
    CHECK(sphere3_project(&v, vec3(0.0f, -1.5f, 0.5f), 1.0f, &p) == SPHERE3_NEAR);      /* reaches past the near plane */
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 101.0f), 100.0f, &p) == SPHERE3_NEAR);   /* too big for a disc */
    CHECK(sphere3_project(&v, vec3(500.0f, 0.0f, 10.0f), 1.0f, &p) == SPHERE3_UNSEEN);  /* off the screen */
    CHECK(sphere3_project(&v, vec3(SDL_sqrtf(-1.0f), 0.0f, 10.0f), 1.0f, &p) == SPHERE3_UNSEEN);
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 10.0f), 0.0f, &p) == SPHERE3_UNSEEN);
    CHECK(sphere3_project(NULL, vec3(0.0f, 0.0f, 10.0f), 1.0f, &p) == SPHERE3_UNSEEN);

    /* Nothing is drawn for unseen or inside; something, all of it finite, close by. */
    const Sphere3Style style = sphere3_style_default();
    const Sphere3Rings rings = sphere3_rings_default();
    collect();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, -10.0f), 1.0f, vec3(1, 0, 0), &style, &p);
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, -0.9f), 1.0f, vec3(1, 0, 0), &style, NULL);
    sphere3_draw_rings_back(&g_r, &v, vec3(0.0f, 0.0f, -10.0f), 1.0f, vec3(1, 0, 0), &rings);
    sphere3_draw_rings_front(&g_r, &v, vec3(0.0f, 0.0f, -10.0f), 1.0f, vec3(1, 0, 0), &rings);
    CHECK(collected() == 0 && p.seen == SPHERE3_UNSEEN);
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, -1.02f, 0.5f), 1.0f, vec3(0, 1, 0), &style, &p);
    const Uint32 n = collected();
    CHECK(p.seen == SPHERE3_NEAR && n > 0);
    bool finite = true;
    for (Uint32 i = 0; i < n; i++) finite = finite && !SDL_isnanf(g_buf[i].x) && !SDL_isnanf(g_buf[i].y) && !SDL_isinff(g_buf[i].x);
    CHECK(finite);
    /* A far small one is a dot: a few vertices only. */
    collect();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, 5000.0f), 1.0f, vec3(1, 0, 0), &style, &p);
    CHECK(p.seen == SPHERE3_DISC && p.screen_r < style.dot_below && collected() > 0 && collected() < 128);
}

/* The mean screen x of vertices first .. first + count - 1. */
static float mean_x(Uint32 first, Uint32 count)
{
    double sum = 0.0;
    for (Uint32 i = first; i < first + count; i++) sum += g_buf[i].x;
    return count > 0 ? (float)(sum / count) : 0.0f;
}

/* The lit step's vertices, after the night fill's fan of 'segs' triangles. */
static void lit_bounds(Uint32 skip, Vec2 *lo, Vec2 *hi)
{
    const Uint32 n = collected();
    CHECK(renderer_vertex_bounds(&g_r, skip, n - skip, lo, hi));
}

static void test_terminator(void)
{
    const View3R v = level_view();
    const Sphere3Style style = plain_style();
    Sphere3Proj p;
    /* Lit from the right, square to the view: the right half of the disc. */
    collect();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, 10.0f), 1.0f, vec3(1.0f, 0.0f, 0.0f), &style, &p);
    REQUIRE(p.seen == SPHERE3_DISC);
    const Uint32 fan = 3u * (Uint32)SDL_clamp(p.screen_r * 0.6f, 12.0f, 96.0f);
    Vec2 lo, hi;
    lit_bounds(fan, &lo, &hi);
    CHECK(lo.x > p.screen.x - 1.0f && near_f(hi.x, p.screen.x + p.screen_r, 1.0f));
    CHECK(near_f(lo.y, p.screen.y - p.screen_r, 1.0f) && near_f(hi.y, p.screen.y + p.screen_r, 1.0f));
    /* Lit from the eye: the whole disc. */
    collect();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, 10.0f), 1.0f, vec3(0.0f, 0.0f, -1.0f), &style, &p);
    lit_bounds(fan, &lo, &hi);
    CHECK(near_f(lo.x, p.screen.x - p.screen_r, 1.0f) && near_f(hi.x, p.screen.x + p.screen_r, 1.0f));
    /* Lit from behind, a little to the left: a thin crescent on the left edge. */
    collect();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, 0.0f, 10.0f), 1.0f, vec3(-0.3f, 0.0f, 1.0f), &style, &p);
    lit_bounds(fan, &lo, &hi);
    CHECK(near_f(lo.x, p.screen.x - p.screen_r, 1.0f) && hi.x < p.screen.x + 1.0f);   /* the horns meet at the poles */
    CHECK(mean_x(fan, collected() - fan) < p.screen.x - p.screen_r * 0.5f);
}

/* The mean screen y of vertices first .. first + count - 1. */
static float mean_y(Uint32 first, Uint32 count)
{
    double sum = 0.0;
    for (Uint32 i = first; i < first + count; i++) sum += g_buf[i].y;
    return count > 0 ? (float)(sum / count) : 0.0f;
}

static void test_ring_split(void)
{
    /* Above the rings, looking down at them: the far half is higher on the
     * screen than the centre, the near half lower. */
    View3R v;
    view3r_init_angles(&v, vec3(0.0f, 4.0f, -10.0f), 0.0f, SDL_atan2f(4.0f, 10.0f), 0.0f, 1.2f, SCREEN, MIDDLE, 0.1f);
    const Sphere3Rings rings = sphere3_rings_default();
    Sphere3Proj p;
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 0.0f), 1.0f, &p) == SPHERE3_DISC);
    collect();
    sphere3_draw_rings_back(&g_r, &v, vec3(0.0f, 0.0f, 0.0f), 1.0f, vec3(0.0f, 1.0f, 0.0f), &rings);
    const Uint32 back = collected();
    sphere3_draw_rings_front(&g_r, &v, vec3(0.0f, 0.0f, 0.0f), 1.0f, vec3(0.0f, 1.0f, 0.0f), &rings);
    const Uint32 front = collected() - back;
    CHECK(back > 0 && front > 0 && back > front / 2 && front > back / 2);
    /* The split is at the horizon's plane, a little towards the eye: the back half has the more. */
    CHECK(back >= front);
    CHECK(mean_y(0, back) < p.screen.y - 10.0f && mean_y(back, front) > p.screen.y + 10.0f);
    /* Turned to face the other way round the planet, the halves swap. */
    view3r_init_angles(&v, vec3(0.0f, 4.0f, 10.0f), SDL_PI_F, SDL_atan2f(4.0f, 10.0f), 0.0f, 1.2f, SCREEN, MIDDLE, 0.1f);
    CHECK(sphere3_project(&v, vec3(0.0f, 0.0f, 0.0f), 1.0f, &p) == SPHERE3_DISC);
    collect();
    sphere3_draw_rings_back(&g_r, &v, vec3(0.0f, 0.0f, 0.0f), 1.0f, vec3(0.0f, 1.0f, 0.0f), &rings);
    CHECK(collected() == back && mean_y(0, back) < p.screen.y - 10.0f);
    /* The eye inside the rings' plane, near the planet: rings still drawn, cut at the near plane. */
    view3r_init_angles(&v, vec3(0.0f, 0.0f, -1.8f), 0.0f, 0.0f, 0.0f, 1.2f, SCREEN, MIDDLE, 0.1f);
    collect();
    sphere3_draw_rings_front(&g_r, &v, vec3(0.0f, 0.0f, 0.0f), 1.0f, vec3(0.0f, 1.0f, 0.0f), &rings);
    CHECK(renderer_stats(&g_r).dropped == 0);
}

/* Several spheres, one ringed, one close by, a busy look (12 bands,
 * all the steps, a thick atmosphere): one sphere stays under a third
 * of the batch, the whole frame under half. */
static void test_budget(void)
{
    View3R v;
    view3r_init_angles(&v, vec3(0.0f, 2.0f, -14.0f), 0.0f, 0.12f, 0.0f, 1.2f, SCREEN, MIDDLE, 0.1f);
    Sphere3Style style = sphere3_style_default();
    style.bands = 12;
    style.band_wave = 0.05f;
    style.steps = SPHERE3_STEPS_MAX;
    style.atmosphere = 1.0f;
    const Sphere3Rings rings = sphere3_rings_default();
    const Vec3 centres[4] = { { 0, 0, 0 }, { -6, 1, 4 }, { 5, -1, 3 }, { 2, 0, 30 } };
    const float radii[4] = { 3.0f, 1.2f, 1.0f, 0.4f };
    collect();
    Uint32 most = 0;
    for (int i = 0; i < 4; i++) {
        const Uint32 before = collected();
        const Vec3 light = vec3_sub(vec3(20.0f, 5.0f, -5.0f), centres[i]);
        if (i == 0) sphere3_draw_rings_back(&g_r, &v, centres[i], radii[i], light, &rings);
        sphere3_draw_lit(&g_r, &v, centres[i], radii[i], light, &style, NULL);
        if (i == 0) sphere3_draw_rings_front(&g_r, &v, centres[i], radii[i], light, &rings);
            most = SDL_max(most, collected() - before);
    }
    /* And a close-up: the eye just above a big one's surface. */
    const Uint32 before = collected();
    sphere3_draw_lit(&g_r, &v, vec3(0.0f, -1002.0f, -14.0f), 1000.0f, vec3(0, 1, 0), &style, NULL);
    const Uint32 close = collected() - before;
    CHECK(close > 0 && close < 20000);
    CHECK(most < RENDERER_MAX_VERTICES / 3);
    CHECK(collected() < RENDERER_MAX_VERTICES / 2 && renderer_stats(&g_r).dropped == 0);
}

int main(void)
{
    printf("test_sphere3d\n");
    test_projection();
    test_unseen_and_near();
    test_terminator();
    test_ring_split();
    test_budget();
    return test_finish();
}
