/* =============================================================================
 * tests/test_pick3d.c: the orthographic camera (view3d.h, view3_set_ortho)
 * and picking (pick3d.h), with no window
 *
 * The orthographic projection keeps sizes at every depth and keeps depths
 * (the painter's order, the fog) as perspective has them; a screen ray
 * goes back through the same place a point was projected to, in both
 * projections and through a rolling camera; the nearest projected point
 * is picked. Drawing goes into a renderer that only collects vertices.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"
#include "render/renderer.h"
#include "render3d/clip3d.h"
#include "render3d/orient3d.h"
#include "render3d/pick3d.h"
#include "render3d/view3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };

static bool near2(Vec2 a, Vec2 b, float within)
{
    return SDL_fabsf(a.x - b.x) <= within && SDL_fabsf(a.y - b.y) <= within;
}

static bool near3(Vec3 a, Vec3 b, float within)
{
    return vec3_length(vec3_sub(a, b)) <= within;
}

/* A camera above and south of the origin, turned a little east and looking
 * down at it, as a tilted map is seen. */
static void tilted_view(View3 *v, bool ortho)
{
    view3_init(v, vec3(-6.0f, 14.0f, -16.0f), 0.35f, 0.65f, 1.0f, SCREEN, MIDDLE, 0.5f);
    if (ortho) view3_set_ortho(v, 12.0f);
}

static void test_ortho_projection(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    const float focal = v.focal;
    CHECK(v.ortho == 0.0f);                              /* view3_init: perspective */
    view3_set_ortho(&v, 10.0f);                          /* 10 world units from the middle to the top */
    CHECK(SDL_fabsf(v.ortho - 54.0f) < 0.001f && v.focal == focal);
    Vec2 a = { 0.0f, 0.0f }, b = { 0.0f, 0.0f };
    float da = 0.0f, db = 0.0f;
    /* The same offset at two depths lands on the same place: no perspective. */
    CHECK(view3_project(&v, vec3(2.0f, 10.0f, 5.0f), &a, &da) && view3_project(&v, vec3(2.0f, 10.0f, 500.0f), &b, &db));
    CHECK(near2(a, b, 0.001f) && SDL_fabsf(a.y) < 0.01f && SDL_fabsf(a.x - (960.0f + 108.0f)) < 0.01f);
    /* Depths stay distances along the view (painter3d.h sorts by them, fog3d.h fades by them). */
    CHECK(da == 5.0f && db == 500.0f && view3_depth(&v, vec3(0.0f, 0.0f, 42.0f)) == 42.0f);
    CHECK(!view3_project(&v, vec3(0.0f, 0.0f, -3.0f), &a, NULL));   /* behind the eye: still not drawn */
    CHECK(view3_scale(&v, 3.0f) == view3_scale(&v, 300.0f));
    /* The visibility test: the same reach on the screen at every depth. */
    CHECK(view3_sphere_visible(&v, vec3(17.0f, 0.0f, 900.0f), 1.0f, 1000.0f));
    CHECK(!view3_sphere_visible(&v, vec3(19.0f, 0.0f, 900.0f), 1.0f, 1000.0f));    /* 960 / 54 = 17.8 to the side */
    CHECK(!view3_sphere_visible(&v, vec3(0.0f, 0.0f, 1200.0f), 1.0f, 1000.0f));    /* beyond 'far' */
    /* And back: 0 makes it a perspective camera again, the field of view kept. */
    view3_set_ortho(&v, 0.0f);
    CHECK(v.ortho == 0.0f && SDL_fabsf(view3_scale(&v, 100.0f) - focal / 100.0f) < 0.0001f);
    /* A rolling camera made orthographic through its base. */
    View3R vr;
    view3r_init_angles(&vr, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 0.0f, 1.0f, SCREEN, MIDDLE, 1.0f);
    view3_set_ortho(&vr.base, 10.0f);
    CHECK(view3r_project(&vr, vec3(1.0f, 0.0f, 7.0f), &a, NULL) && view3r_project(&vr, vec3(1.0f, 0.0f, 70.0f), &b, NULL) && near2(a, b, 0.001f));
    /* The camera's three directions are at right angles, forward where it looks. */
    tilted_view(&v, false);
    const Vec3 f = view3_forward(&v), u = view3_up(&v), r = view3_right(&v);
    CHECK(SDL_fabsf(vec3_dot(f, u)) < 0.0001f && SDL_fabsf(vec3_dot(f, r)) < 0.0001f && SDL_fabsf(vec3_dot(u, r)) < 0.0001f);
    CHECK(SDL_fabsf(view3_depth(&v, vec3_add(v.eye, vec3_scale(f, 9.0f))) - 9.0f) < 0.001f);
}

/* Screen -> ray -> a point on it -> screen, and world -> screen -> ray
 * passing through the world point, for one camera. */
static void check_round_trips(const View3 *v)
{
    const Vec2 places[] = { { 960.0f, 540.0f }, { 100.0f, 80.0f }, { 1800.0f, 1000.0f }, { 400.0f, 900.0f } };
    for (int i = 0; i < (int)SDL_arraysize(places); i++) {
        const Ray3 ray = view3_screen_ray(v, places[i]);
        CHECK(SDL_fabsf(vec3_length(ray.dir) - 1.0f) < 0.0001f);
        for (int step = 0; step < 5; step++) {
            const float t = 2.0f + 13.0f * (float)step;   /* along the ray, near to far */
            Vec2 s;
            CHECK(view3_project(v, vec3_add(ray.origin, vec3_scale(ray.dir, t)), &s, NULL) && near2(s, places[i], 0.02f));
        }
    }
    const Vec3 points[] = { { 0.0f, 0.0f, 0.0f }, { 3.0f, 2.0f, -1.0f }, { -4.0f, 0.5f, 6.0f } };
    for (int i = 0; i < (int)SDL_arraysize(points); i++) {
        Vec2 s;
        REQUIRE(view3_project(v, points[i], &s, NULL));
        const Ray3 ray = view3_screen_ray(v, s);
        const float t = vec3_dot(vec3_sub(points[i], ray.origin), ray.dir);   /* the ray's nearest approach */
        CHECK(t > 0.0f && near3(vec3_add(ray.origin, vec3_scale(ray.dir, t)), points[i], 0.001f));
    }
}

static void test_round_trips(void)
{
    View3 v;
    tilted_view(&v, false);
    check_round_trips(&v);
    tilted_view(&v, true);
    check_round_trips(&v);
    /* Off-middle: the view's middle away from the screen's. */
    view3_init(&v, vec3(1.0f, 3.0f, -9.0f), -0.4f, 0.2f, 1.3f, SCREEN, vec2(1300.0f, 600.0f), 0.5f);
    check_round_trips(&v);
    view3_set_ortho(&v, 7.0f);
    check_round_trips(&v);
    /* Perspective rays start at the eye; orthographic ones all point along the view. */
    tilted_view(&v, false);
    CHECK(near3(view3_screen_ray(&v, vec2(10.0f, 10.0f)).origin, v.eye, 0.0001f));
    tilted_view(&v, true);
    CHECK(near3(view3_screen_ray(&v, vec2(10.0f, 10.0f)).dir, view3_forward(&v), 0.0001f));
    CHECK(near3(view3_screen_ray(&v, MIDDLE).origin, v.eye, 0.0001f));
}

/* Through a rolled camera, in both projections. */
static void test_round_trips_roll(void)
{
    for (int ortho = 0; ortho < 2; ortho++) {
        View3R v;
        view3r_init_angles(&v, vec3(-5.0f, 12.0f, -14.0f), 0.3f, 0.6f, 0.4f, 1.1f, SCREEN, MIDDLE, 0.5f);
        if (ortho) view3_set_ortho(&v.base, 9.0f);
        const Vec2 places[] = { { 960.0f, 540.0f }, { 200.0f, 150.0f }, { 1700.0f, 950.0f } };
        for (int i = 0; i < (int)SDL_arraysize(places); i++) {
            const Ray3 ray = view3r_screen_ray(&v, places[i]);
            Vec2 s;
            CHECK(view3r_project(&v, vec3_add(ray.origin, vec3_scale(ray.dir, 20.0f)), &s, NULL) && near2(s, places[i], 0.02f));
        }
        Vec3 pts[3] = { { 0.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 2.0f }, { -3.0f, 0.0f, 1.0f } };
        Vec2 s;
        REQUIRE(view3r_project(&v, pts[1], &s, NULL));
        CHECK(view3r_pick_nearest(&v, pts, 3, s, 5.0f) == 1);
    }
}

static void test_ground(void)
{
    /* Straight down from 10 up, perspective: the middle of the screen is the
     * point under the eye; a place to the right is east of it. */
    View3 v;
    view3_init(&v, vec3(2.0f, 10.0f, 3.0f), 0.0f, SDL_PI_F * 0.5f, 1.0f, SCREEN, MIDDLE, 0.5f);
    Vec3 at;
    CHECK(view3_screen_ground(&v, MIDDLE, 0.0f, &at) && near3(at, vec3(2.0f, 0.0f, 3.0f), 0.001f));
    CHECK(view3_screen_ground(&v, vec2(1500.0f, 540.0f), 0.0f, &at) && at.x > 2.0f && SDL_fabsf(at.y) < 0.0001f);
    CHECK(view3_screen_ground(&v, MIDDLE, 4.0f, &at) && SDL_fabsf(at.y - 4.0f) < 0.0001f);   /* a raised floor */
    /* Level, looking north: above the horizon the pointer meets no ground. */
    view3_init(&v, vec3(0.0f, 5.0f, 0.0f), 0.0f, 0.0f, 1.0f, SCREEN, MIDDLE, 0.5f);
    CHECK(!view3_screen_ground(&v, vec2(960.0f, 200.0f), 0.0f, &at));
    CHECK(view3_screen_ground(&v, vec2(960.0f, 900.0f), 0.0f, &at) && at.z > 0.0f);
    /* Orthographic, tilted: the hit lands where the pointer is. */
    tilted_view(&v, true);
    const Vec2 p = vec2(700.0f, 650.0f);
    Vec2 s;
    CHECK(view3_screen_ground(&v, p, 0.0f, &at) && view3_project(&v, at, &s, NULL) && near2(s, p, 0.02f));
    /* The rays also feed the shape tests of physics/collide3d.h. */
    const Sphere3 ball = { .center = { 1.0f, 1.0f, 2.0f }, .radius = 0.8f };
    REQUIRE(view3_project(&v, ball.center, &s, NULL));
    Hit3 hit;
    CHECK(ray3_sphere(view3_screen_ray(&v, s), ball, &hit) && SDL_fabsf(vec3_length(vec3_sub(hit.point, ball.center)) - 0.8f) < 0.001f);
}

static void test_pick(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    /* Ahead (the middle), up and right, behind the eye. */
    const Vec3 pts[] = { { 0.0f, 0.0f, 100.0f }, { 50.0f, 20.0f, 100.0f }, { 0.0f, 0.0f, -100.0f } };
    CHECK(view3_pick_nearest(&v, pts, 3, vec2(965.0f, 540.0f), 20.0f) == 0);
    CHECK(view3_pick_nearest(&v, pts, 3, vec2(1440.0f, 350.0f), 20.0f) == 1);   /* 960 + 480, 540 - 192 */
    CHECK(view3_pick_nearest(&v, pts, 3, vec2(1200.0f, 540.0f), 20.0f) == -1);  /* too far from both */
    CHECK(view3_pick_nearest(&v, pts, 0, MIDDLE, 1000.0f) == -1);              /* nothing to pick */
    CHECK(view3_pick_nearest(&v, &pts[2], 1, MIDDLE, 100000.0f) == -1);         /* behind: never picked */
    /* Orthographic: points one behind another share a screen place; the one in front wins, in either order. */
    view3_set_ortho(&v, 10.0f);
    const Vec3 stack[] = { { 1.0f, 1.0f, 50.0f }, { 1.0f, 1.0f, 20.0f }, { 1.0f, 1.0f, 80.0f } };
    Vec2 s;
    REQUIRE(view3_project(&v, stack[0], &s, NULL));
    CHECK(view3_pick_nearest(&v, stack, 3, s, 4.0f) == 1);
    const Vec3 flipped[] = { stack[1], stack[0] };
    CHECK(view3_pick_nearest(&v, flipped, 2, s, 4.0f) == 0);
}

/* The drawing paths through an orthographic camera: a line as long on the
 * screen near as far, and one crossing the eye cut at the near plane. */
static void test_ortho_drawing(void)
{
    static Renderer r;
    static Vertex buffer[256];
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 1.0f, SCREEN, MIDDLE, 1.0f);
    view3_set_ortho(&v, 10.0f);
    float width[2] = { 0.0f, 0.0f };
    for (int k = 0; k < 2; k++) {
        renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
        const float z = k == 0 ? 5.0f : 400.0f;
        CHECK(view3_line(&r, &v, vec3(-2.0f, 0.0f, z), vec3(2.0f, 0.0f, z), 2.0f, (Color){ 1, 1, 1, 1 }));
        Uint32 count = 0;
        const Vertex *out = renderer_collected(&r, &count);
        REQUIRE(out != NULL && count > 0);
        float lo = 1e9f, hi = -1e9f;
        for (Uint32 i = 0; i < count; i++) { lo = SDL_min(lo, out[i].x); hi = SDL_max(hi, out[i].x); }
        width[k] = hi - lo;
    }
    CHECK(SDL_fabsf(width[0] - width[1]) < 0.01f && width[0] > 4.0f * 54.0f - 1.0f);
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    CHECK(view3_line(&r, &v, vec3(1.0f, 0.0f, -10.0f), vec3(1.0f, 0.0f, 10.0f), 2.0f, (Color){ 1, 1, 1, 1 }));
    CHECK(!view3_line(&r, &v, vec3(1.0f, 0.0f, -10.0f), vec3(1.0f, 0.0f, -5.0f), 2.0f, (Color){ 1, 1, 1, 1 }));
    renderer_shutdown(&r);
}

int main(void)
{
    printf("test_pick3d\n");
    test_ortho_projection();
    test_round_trips();
    test_round_trips_roll();
    test_ground();
    test_pick();
    test_ortho_drawing();
    return test_finish();
}
