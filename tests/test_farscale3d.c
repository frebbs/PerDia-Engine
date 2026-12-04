/* =============================================================================
 * tests/test_farscale3d.c: far bodies drawn nearer and big spheres sorted by
 * their outline (render3d/farscale3d.h), with no window
 *
 * Compression: unchanged up to the knee, smooth there, never decreasing,
 * never past the cap; a compressed body lands on the same screen place with
 * the same size. Sorting: the keys agree with the exact "does the sphere
 * hide this point" test, including the two cases the usual depth of the
 * centre gets wrong (flying low over a planet; a moon behind its outer edge),
 * and a Painter3 fed the keys draws in the right order.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/farscale3d.h"
#include "render3d/orient3d.h"
#include "render3d/painter3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };
static const FarScale3 FAR = { 1000.0f, 20000.0f };

static bool near_rel(float a, float b, float share)
{
    return SDL_fabsf(a - b) <= share * SDL_max(SDL_fabsf(a), SDL_fabsf(b)) + 1e-4f;
}

static void test_distance(void)
{
    /* Up to the knee: unchanged. */
    CHECK(farscale3_distance(&FAR, 0.0f) == 0.0f);
    CHECK(farscale3_distance(&FAR, 500.0f) == 500.0f);
    CHECK(farscale3_distance(&FAR, 1000.0f) == 1000.0f);
    /* Just past it: slope 1, so no kink where compression starts. */
    const float past = farscale3_distance(&FAR, 1001.0f);
    CHECK(past > 1000.9f && past <= 1001.0f);
    /* Never decreasing, always below the cap, from 1e3 to 1e28; and clearly
     * rising across each factor of ten, up to 1e30. */
    float prev = 0.0f;
    float d = 1000.0f;
    for (int i = 0; i < 680; i++, d *= 1.1f) {   /* 1.1^680 is about 1e28 */
        const float drawn = farscale3_distance(&FAR, d);
        CHECK(drawn >= prev && drawn < FAR.cap);
        prev = drawn;
    }
    d = 1e4f;
    for (int i = 0; i < 26; i++, d *= 10.0f) CHECK(farscale3_distance(&FAR, d * 10.0f) > farscale3_distance(&FAR, d));
    /* A cap at or below the knee only clamps. */
    const FarScale3 flat = { 100.0f, 100.0f };
    CHECK(farscale3_distance(&flat, 50.0f) == 50.0f && farscale3_distance(&flat, 1e9f) == 100.0f);
}

/* Where a sphere lands on the screen: its centre, and how far from the
 * centre its outline is (a point of the sphere at right angles to the line
 * of sight, which scales about the eye with the sphere). */
static void sphere_on_screen(const View3R *v, Vec3 eye, Vec3 centre, float radius, Vec2 *at, float *size)
{
    const Vec3 sight = vec3_normalise(vec3_sub(centre, eye), vec3(0.0f, 0.0f, 1.0f));
    const Vec3 side = vec3_normalise(vec3_cross(sight, vec3(0.0f, 1.0f, 0.0f)), vec3(1.0f, 0.0f, 0.0f));
    Vec2 edge;
    CHECK(view3r_project(v, centre, at, NULL));
    CHECK(view3r_project(v, vec3_add(centre, vec3_scale(side, radius)), &edge, NULL));
    *size = vec2_length(vec2_sub(edge, *at));
}

static void test_same_picture(void)
{
    const Vec3 eye = vec3(100.0f, 50.0f, -200.0f);
    View3R v;
    view3r_init_angles(&v, eye, 0.2f, 0.1f, 0.3f, 1.2f, SCREEN, MIDDLE, 0.5f);
    /* A planet very far ahead, a moon off to one side, a rock beyond the knee. */
    const Vec3 centres[3] = { { 2e7f, -1e7f, 9e8f }, { -4e6f, 3e6f, 4e7f }, { 120.0f, 20.0f, 2500.0f } };
    const float radii[3] = { 2e8f, 1e6f, 40.0f };
    for (int i = 0; i < 3; i++) {
        const FarScale3Body b = farscale3_body(&FAR, eye, centres[i], radii[i]);
        CHECK(b.scale < 1.0f && b.scale > 0.0f);
        CHECK(vec3_length(vec3_sub(b.centre, eye)) < FAR.cap);
        CHECK(near_rel(b.radius, radii[i] * b.scale, 1e-5f));
        Vec2 at_true, at_drawn;
        float size_true = 0.0f, size_drawn = 0.0f;
        sphere_on_screen(&v, eye, centres[i], radii[i], &at_true, &size_true);
        sphere_on_screen(&v, eye, b.centre, b.radius, &at_drawn, &size_drawn);
        CHECK(SDL_fabsf(at_true.x - at_drawn.x) < 0.05f && SDL_fabsf(at_true.y - at_drawn.y) < 0.05f);
        CHECK(near_rel(size_true, size_drawn, 1e-3f));
        /* The key is the TRUE one, not the compressed one's. */
        CHECK(b.key == farscale3_sphere_key(eye, centres[i], radii[i]));
    }
    /* Nearer than the knee: left alone. */
    const FarScale3Body near = farscale3_body(&FAR, eye, vec3(100.0f, 50.0f, 300.0f), 10.0f);
    CHECK(near.scale == 1.0f && near.radius == 10.0f && near.centre.z == 300.0f);
    /* A centre at the eye: left alone, no division by zero. */
    const FarScale3Body at_eye = farscale3_body(&FAR, eye, eye, 5.0f);
    CHECK(at_eye.scale == 1.0f && at_eye.key == 0.0f);
}

static void test_order_kept(void)
{
    /* Points at rising distances in different directions keep their order of
     * distance from the eye when compressed. */
    const Vec3 eye = vec3(0.0f, 0.0f, 0.0f);
    float prev = 0.0f;
    float d = 10.0f;
    for (int i = 0; i < 60; i++, d *= 1.7f) {
        const float a = (float)i * 0.7f;
        const Vec3 p = vec3_scale(vec3(SDL_cosf(a), SDL_sinf(a * 0.3f), SDL_sinf(a)), d / vec3_length(vec3(SDL_cosf(a), SDL_sinf(a * 0.3f), SDL_sinf(a))));
        const FarScale3Body b = farscale3_body(&FAR, eye, p, 0.0f);
        const float key = farscale3_point_key(eye, b.centre);
        CHECK(key > prev);
        prev = key;
    }
}

/* Low over a huge planet: its centre is below the camera, so its depth along
 * the view is about 0 and the usual key draws it after (over) a ship ahead.
 * The outline key draws it first; a ship beyond the horizon still goes behind. */
static void test_low_over_planet(void)
{
    const float radius = 6e5f;
    const Vec3 centre = vec3(0.0f, 0.0f, 0.0f);
    const Vec3 eye = vec3(0.0f, radius + 2000.0f, 0.0f);
    View3R v;
    view3r_init_angles(&v, eye, 0.0f, 0.0f, 0.0f, 1.2f, SCREEN, MIDDLE, 0.5f);   /* level: the horizon a little below the middle */
    const Vec3 ship = vec3(0.0f, radius + 1980.0f, 60.0f);              /* ahead, a little below the eye */
    const Vec3 hidden = vec3(0.0f, radius * 0.6f, radius * 0.9f);       /* far beyond the horizon, below it */
    CHECK(!farscale3_sphere_hides(eye, centre, radius, ship));
    CHECK(farscale3_sphere_hides(eye, centre, radius, hidden));
    /* The old key fails: the planet's centre is nearer along the view than the ship. */
    CHECK(view3r_depth(&v, centre) < view3r_depth(&v, ship));
    static Painter3 p;   /* 'static': too big for the stack */
    painter3_clear(&p);
    painter3_add(&p, farscale3_point_key(eye, ship), 1, 0);
    painter3_add(&p, farscale3_sphere_key(eye, centre, radius), 2, 0);
    painter3_add(&p, farscale3_point_key(eye, hidden), 3, 0);
    painter3_sort(&p);
    REQUIRE(p.count == 3);
    CHECK(p.items[0].kind == 3 && p.items[1].kind == 2 && p.items[2].kind == 1);   /* hidden, planet, ship */
}

/* A planet big on the screen and off to the right; a moon hidden behind its
 * outer (right) edge is nearer ALONG THE VIEW than the planet's centre, so
 * the usual key draws it over the planet. The outline key draws it first. A
 * ship between the eye and the planet's near side is drawn after it. */
static void test_moon_behind_edge(void)
{
    const Vec3 eye = vec3(0.0f, 0.0f, 0.0f);
    View3R v;
    view3r_init_angles(&v, eye, 0.0f, 0.0f, 0.0f, 1.6f, SCREEN, MIDDLE, 0.5f);
    const float a = 40.0f * SDL_PI_F / 180.0f, m = 65.0f * SDL_PI_F / 180.0f;
    const Vec3 planet = vec3(1000.0f * SDL_sinf(a), 0.0f, 1000.0f * SDL_cosf(a));
    const float radius = 500.0f;
    const Vec3 moon = vec3(1200.0f * SDL_sinf(m), 0.0f, 1200.0f * SDL_cosf(m));
    const float moon_radius = 10.0f;
    const Vec3 ship = vec3_scale(planet, 0.3f);   /* on the line to the planet's centre, well in front of its surface */
    CHECK(farscale3_sphere_hides(eye, planet, radius, moon));
    CHECK(!farscale3_sphere_hides(eye, planet, radius, ship));
    CHECK(view3r_depth(&v, moon) < view3r_depth(&v, planet));   /* the old key fails */
    static Painter3 p;
    painter3_clear(&p);
    painter3_add(&p, farscale3_point_key(eye, ship), 1, 0);
    painter3_add(&p, farscale3_sphere_key(eye, planet, radius), 2, 0);
    painter3_add(&p, farscale3_sphere_key(eye, moon, moon_radius), 3, 0);
    painter3_sort(&p);
    REQUIRE(p.count == 3);
    CHECK(p.items[0].kind == 3 && p.items[1].kind == 2 && p.items[2].kind == 1);   /* moon, planet, ship */
}

/* Many points round a big sphere, from many eyes: whenever the sphere and
 * the point overlap on the screen (the line from the eye to the point meets
 * the sphere), the key says the same as the exact test. */
static void test_keys_match_exact(void)
{
    Uint32 seed = 12345u;
    int compared = 0, hidden = 0;
    for (int i = 0; i < 4000; i++) {
        float n[9];
        for (int k = 0; k < 9; k++) {
            seed = seed * 1664525u + 1013904223u;   /* a small fixed generator: the same numbers every run */
            n[k] = (float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f;
        }
        const Vec3 centre = vec3(n[0] * 50.0f, n[1] * 50.0f, 400.0f + n[2] * 50.0f);
        const float radius = 150.0f + 100.0f * n[3];
        const Vec3 eye = vec3(n[4] * 30.0f, n[5] * 30.0f, n[6] * 30.0f);
        /* A place near the sphere, then anywhere from a fifth of the way there to beyond it. */
        const Vec3 aim = vec3_add(centre, vec3(n[7] * 300.0f, n[8] * 300.0f, n[1] * 300.0f));
        const Vec3 p = vec3_lerp(eye, aim, 1.0f + 0.8f * n[0]);
        const Vec3 to_p = vec3_sub(p, eye), to_c = vec3_sub(centre, eye);
        const float len = vec3_length(to_p);
        const float along = vec3_dot(to_c, to_p) / len;
        const float miss2 = vec3_dot(to_c, to_c) - along * along;   /* squared distance of the line from the centre */
        if (len < 1.0f || along <= 0.0f || miss2 >= radius * radius) continue;   /* they do not overlap on the screen */
        if (vec3_length(vec3_sub(p, centre)) <= radius) continue;              /* inside: no order means anything */
        const bool hides = farscale3_sphere_hides(eye, centre, radius, p);
        CHECK(hides == (farscale3_point_key(eye, p) > farscale3_sphere_key(eye, centre, radius)));
        compared++;
        hidden += hides ? 1 : 0;
    }
    CHECK(compared > 300 && hidden > 50 && hidden < compared - 50);   /* both cases were met many times */
}

int main(void)
{
    printf("test_farscale3d\n");
    test_distance();
    test_same_picture();
    test_order_kept();
    test_low_over_planet();
    test_moon_behind_edge();
    test_keys_match_exact();
    return test_finish();
}
