/* =============================================================================
 * tests/test_dvec3.c: places in doubles and the floating origin
 * (render3d/dvec3.h), with no window
 *
 * The point of the header, checked: a billion metres from the world's
 * origin, floats alone cannot tell two places 0.023 m apart (they are 64 m
 * from one float to the next there), while the camera-relative path keeps
 * millimetres; a view fed camera-relative floats puts a far point on the
 * screen exactly where the same scene near zero lands; and the floating
 * origin rebases only past its reach, by the shift it reports.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/dvec3.h"
#include "render3d/view3d.h"

static const double FAR_AWAY = 1.0e9;   /* metres from the world's origin */
static const double MM = 1.0e-3;

static void test_basics(void)
{
    const DVec3 a = dvec3(1.0, 2.0, 3.0), b = dvec3(4.0, -6.0, 8.0);
    const DVec3 s = dvec3_add(a, b), d = dvec3_sub(b, a);
    CHECK(s.x == 5.0 && s.y == -4.0 && s.z == 11.0);
    CHECK(d.x == 3.0 && d.y == -8.0 && d.z == 5.0);
    CHECK(dvec3_dot(a, b) == 4.0 - 12.0 + 24.0);
    const DVec3 x = dvec3_cross(dvec3(1, 0, 0), dvec3(0, 1, 0));
    CHECK(x.x == 0.0 && x.y == 0.0 && x.z == 1.0);   /* the same hand as vec3_cross */
    CHECK(dvec3_length(dvec3(3.0, 4.0, 12.0)) == 13.0);
    CHECK(dvec3_distance(dvec3(1, 1, 1), dvec3(1, 1, 4)) == 3.0);
    const DVec3 m = dvec3_lerp(a, b, 0.5);
    CHECK(m.x == 2.5 && m.y == -2.0 && m.z == 5.5);
    const DVec3 n = dvec3_normalise(dvec3(0.0, 0.0, -5.0), dvec3(1, 0, 0));
    CHECK(n.z == -1.0 && n.x == 0.0);
    const DVec3 fb = dvec3_normalise(dvec3(0, 0, 0), dvec3(0, 1, 0));
    CHECK(fb.y == 1.0);
    const Vec3 f = dvec3_to_vec3(dvec3_from_vec3(vec3(0.1f, -2.5f, 7.0f)));   /* widening and back: exact */
    CHECK(f.x == 0.1f && f.y == -2.5f && f.z == 7.0f);
    CHECK(sizeof(DVec3) == 3 * sizeof(double) && sizeof(DVec3Origin) == 5 * sizeof(double));
}

/* The reason for it all: 1e9 m out, floats lose the place, the relative path keeps it. */
static void test_precision_far_away(void)
{
    const DVec3 cam = dvec3(FAR_AWAY + 0.100, FAR_AWAY * 0.6, -FAR_AWAY * 0.8);
    const DVec3 p = dvec3_add(cam, dvec3(0.023, -1.5, 2.25));   /* a point 2.7 m from the camera */
    /* Floats alone: both places round to the same 64 m grid, so their difference is way off. */
    const Vec3 fd = vec3_sub(dvec3_to_vec3(p), dvec3_to_vec3(cam));
    const float float_error = SDL_fabsf(fd.x - 0.023f) + SDL_fabsf(fd.y + 1.5f) + SDL_fabsf(fd.z - 2.25f);
    CHECK(float_error > 1.0f);
    /* Relative in doubles first: millimetres (in fact far better). */
    const Vec3 rd = dvec3_relative(p, cam);
    CHECK(SDL_fabs((double)rd.x - 0.023) < MM && SDL_fabs((double)rd.y + 1.5) < MM && SDL_fabs((double)rd.z - 2.25) < MM);
    /* A step of a millimetre is still seen, a billion metres out. */
    const Vec3 step = dvec3_relative(dvec3_add(p, dvec3(MM, 0, 0)), cam);
    CHECK(SDL_fabs((double)(step.x - rd.x) - MM) < 1e-5);
}

/* A view fed camera-relative floats draws a far scene exactly as the same scene near zero. */
static void test_view_far_away(void)
{
    const Vec2 screen = { 1920.0f, 1080.0f }, middle = { 960.0f, 540.0f };
    const DVec3 base = dvec3(FAR_AWAY, FAR_AWAY * 0.6, -FAR_AWAY * 0.8);
    const DVec3 cam = dvec3_add(base, dvec3(0.37, 1.25, -40.0));
    const DVec3 p = dvec3_add(base, dvec3(3.0, 2.0, 25.0));
    View3 near_zero, far_rel, far_float;
    view3_init(&near_zero, vec3(0.37f, 1.25f, -40.0f), 0.2f, 0.1f, 1.2f, screen, middle, 0.1f);
    view3_init(&far_rel, dvec3_relative(cam, cam), 0.2f, 0.1f, 1.2f, screen, middle, 0.1f);
    view3_init(&far_float, dvec3_to_vec3(cam), 0.2f, 0.1f, 1.2f, screen, middle, 0.1f);
    Vec2 a, b, c;
    REQUIRE(view3_project(&near_zero, vec3(3.0f, 2.0f, 25.0f), &a, NULL));
    REQUIRE(view3_project(&far_rel, dvec3_relative(p, cam), &b, NULL));
    CHECK(SDL_fabsf(a.x - b.x) < 0.01f && SDL_fabsf(a.y - b.y) < 0.01f);
    /* Plain floats: the point is somewhere else (or not in front at all). */
    const bool shown = view3_project(&far_float, dvec3_to_vec3(p), &c, NULL);
    CHECK(!shown || SDL_fabsf(a.x - c.x) + SDL_fabsf(a.y - c.y) > 5.0f);
}

static void test_origin_rebase(void)
{
    DVec3Origin o;
    dvec3_origin_init(&o, dvec3(FAR_AWAY, 0.0, 0.0), 1000.0);
    Vec3 shift = vec3(9.0f, 9.0f, 9.0f);
    /* Within the reach: no rebase, a zero shift, the local place is the offset. */
    CHECK(!dvec3_origin_follow(&o, dvec3(FAR_AWAY + 600.0, 0.0, 700.0), &shift));
    CHECK(shift.x == 0.0f && shift.y == 0.0f && shift.z == 0.0f && o.rebases == 0);
    const Vec3 l = dvec3_origin_local(&o, dvec3(FAR_AWAY + 600.25, 0.0, 700.0));
    CHECK(SDL_fabsf(l.x - 600.25f) < 1e-3f && SDL_fabsf(l.z - 700.0f) < 1e-3f);
    /* Past it: the origin jumps to the camera, by the shift it reports. */
    const DVec3 cam = dvec3(FAR_AWAY + 900.5, 0.0, 700.0);
    CHECK(dvec3_origin_follow(&o, cam, &shift) && o.rebases == 1);
    CHECK(shift.x == 900.5f && shift.y == 0.0f && shift.z == 700.0f);
    CHECK(o.at.x == cam.x && o.at.y == cam.y && o.at.z == cam.z);
    const Vec3 eye = dvec3_origin_local(&o, cam);
    CHECK(eye.x == 0.0f && eye.y == 0.0f && eye.z == 0.0f);
    /* A float kept relative to the old origin, minus the shift, is the same world place. */
    const Vec3 kept_before = vec3(950.0f, 3.0f, 650.0f);   /* relative to the origin before the rebase */
    const Vec3 kept_after = vec3_sub(kept_before, shift);
    const DVec3 w = dvec3_origin_world(&o, kept_after);
    CHECK(SDL_fabs(w.x - (FAR_AWAY + 950.0)) < MM && SDL_fabs(w.y - 3.0) < MM && SDL_fabs(w.z - 650.0) < MM);
    /* NULL shift is allowed; following the same camera again does nothing. */
    CHECK(!dvec3_origin_follow(&o, cam, NULL) && o.rebases == 1);
    /* A long flight: the camera never ends up farther than the reach from the origin. */
    DVec3 c = cam;
    for (int i = 0; i < 1000; i++) {
        c = dvec3_add(c, dvec3(37.5, -3.25, 12.0));
        (void)dvec3_origin_follow(&o, c, NULL);
        CHECK(dvec3_distance(c, o.at) <= o.reach);
    }
    CHECK(o.rebases > 30 && o.rebases < 50);   /* 39.6 m a step: about one rebase every 25 steps */
}

int main(void)
{
    printf("test_dvec3\n");
    test_basics();
    test_precision_far_away();
    test_view_far_away();
    test_origin_rebase();
    return test_finish();
}
