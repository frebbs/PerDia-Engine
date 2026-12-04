/* =============================================================================
 * tests/test_uiview.c: the interface's seam to the world's renderers
 * (render/uiview.h and its fillers), with no window
 *
 * For every kind of view (a View3 in perspective and orthographic, a
 * rolling View3R, the lit pass's scene, a 2D Camera, the eye-view's line):
 * a UiView filled from it projects where the renderer's own projection
 * does, and the ray under that screen place passes through the point again
 * (the round trip). A point behind the camera is refused. Picking through a
 * UiView chooses what render3d/pick3d.h chooses. A billion metres from the
 * origin, with the eye in doubles, a label still lands where it does near
 * the origin.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/camera.h"
#include "render/eyeview.h"
#include "render/uiview.h"
#include "render/uiview2d.h"
#include "render3d/depth3d.h"
#include "render3d/dvec3.h"
#include "render3d/orient3d.h"
#include "render3d/pick3d.h"
#include "render3d/uiview3d.h"
#include "render3d/uiview_lit.h"
#include "render3d/view3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };

static bool near2(Vec2 a, Vec2 b, float within)
{
    return SDL_fabsf(a.x - b.x) <= within && SDL_fabsf(a.y - b.y) <= within;
}

/* How far 'p' is from the line of 'ray' (0: on it). */
static double off_ray(UiRay ray, DVec3 p)
{
    const DVec3 d = dvec3_sub(p, ray.origin), dir = dvec3_from_vec3(ray.dir);
    const double t = dvec3_dot(d, dir);
    return dvec3_length(dvec3_sub(d, dvec3_scale(dir, t)));
}

/* The round trip through 'ui' for 'p': it is projected, the ray under its
 * screen place passes through it, and a point farther along that ray lands
 * on the same place. 'want' (may be NULL) is where the renderer's own
 * projection put it. */
static void check_round_trip(const UiView *ui, DVec3 p, const Vec2 *want, double within)
{
    Vec2 s = { 0.0f, 0.0f };
    double ahead = 0.0;
    REQUIRE(ui_view_project(ui, p, &s, &ahead));
    if (want != NULL) CHECK(near2(s, *want, 0.02f));
    const UiRay ray = ui_view_ray(ui, s);
    CHECK(SDL_fabsf(vec3_length(ray.dir) - 1.0f) < 1e-5f);
    CHECK(off_ray(ray, p) <= within);
    if (ui->kind == UI_VIEW_FLAT) return;   /* a flat world has one point under the pointer, not a line of them */
    Vec2 again = { 0.0f, 0.0f };
    const DVec3 farther = dvec3_add(ray.origin, dvec3_scale(dvec3_from_vec3(ray.dir), ahead * 2.0 + 3.0));
    CHECK(ui_view_project(ui, farther, &again, NULL) && near2(again, s, 0.05f));
}

static const Vec3 POINTS[] = {
    { 0.0f, 0.0f, 0.0f }, { 3.0f, 1.0f, 4.0f }, { -5.0f, 2.5f, 7.0f }, { 6.0f, 0.0f, -3.0f }, { -2.0f, 6.0f, 1.0f },
};
enum { POINT_COUNT = sizeof POINTS / sizeof POINTS[0] };

/* A View3, tilted as a map is seen, in perspective and orthographic: the
 * UiView projects where view3_project does. */
static void test_view3(void)
{
    for (int ortho = 0; ortho < 2; ortho++) {
        View3 v;
        view3_init(&v, vec3(-6.0f, 14.0f, -16.0f), 0.35f, 0.65f, 1.0f, SCREEN, vec2(960.0f, 500.0f), 0.5f);
        if (ortho) view3_set_ortho(&v, 12.0f);
        const UiView ui = ui_view_from_view3(&v);
        CHECK(ui.kind == (ortho ? UI_VIEW_ORTHO : UI_VIEW_PERSPECTIVE));
        for (int i = 0; i < POINT_COUNT; i++) {
            Vec2 want;
            float depth = 0.0f;
            double ahead = 0.0;
            REQUIRE(view3_project(&v, POINTS[i], &want, &depth));
            check_round_trip(&ui, dvec3_from_vec3(POINTS[i]), &want, 1e-3);
            CHECK(ui_view_project(&ui, dvec3_from_vec3(POINTS[i]), NULL, &ahead) && SDL_fabs(ahead - (double)depth) < 1e-3);
        }
        /* The seam's ray is pick3d's ray. */
        const Vec2 at = vec2(400.0f, 700.0f);
        const Ray3 a = view3_screen_ray(&v, at), b = ui_ray_local(ui_view_ray(&ui, at), dvec3(0.0, 0.0, 0.0));
        CHECK(vec3_length(vec3_sub(a.origin, b.origin)) < 1e-4f && vec3_length(vec3_sub(a.dir, b.dir)) < 1e-6f);
    }
}

/* A camera that rolls, and the lit pass's scene with the same eye and
 * basis: both project where their renderers do. */
static void test_roll_and_lit(void)
{
    const Basis3 basis = basis3_from_yaw_pitch_roll(0.4f, 0.3f, 0.7f);
    const Vec3 eye = vec3(-4.0f, 9.0f, -20.0f);
    View3R v;
    view3r_init(&v, eye, &basis, 1.1f, SCREEN, MIDDLE, 0.25f);
    const UiView roll = ui_view_from_view3r(&v);
    Depth3Scene scene;
    SDL_zero(scene);   /* only the camera's fields are read by the filler and by depth3_project */
    scene.eye = eye;
    scene.view = basis;
    scene.fov_x = 1.1f;
    scene.near = 0.25f;
    const UiView lit = ui_view_from_depth3(&scene);
    for (int i = 0; i < POINT_COUNT; i++) {
        Vec2 want_roll, want_lit;
        REQUIRE(view3r_project(&v, POINTS[i], &want_roll, NULL) && depth3_project(&scene, POINTS[i], &want_lit, NULL));
        check_round_trip(&roll, dvec3_from_vec3(POINTS[i]), &want_roll, 1e-3);
        check_round_trip(&lit, dvec3_from_vec3(POINTS[i]), &want_lit, 1e-3);
    }
}

/* A point behind the camera, or nearer than its near plane, is refused and
 * the caller's variables are left alone. */
static void test_behind(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 1.0f, SCREEN, MIDDLE, 1.0f);
    for (int ortho = 0; ortho < 2; ortho++) {
        if (ortho) view3_set_ortho(&v, 10.0f);
        const UiView ui = ui_view_from_view3(&v);
        Vec2 s = { -7.0f, -7.0f };
        double ahead = -7.0;
        CHECK(!ui_view_project(&ui, dvec3(0.0, 0.0, -5.0), &s, &ahead));   /* behind */
        CHECK(!ui_view_project(&ui, dvec3(0.0, 0.0, 0.5), &s, &ahead));    /* nearer than the near plane */
        CHECK(s.x == -7.0f && s.y == -7.0f && ahead == -7.0);
        CHECK(ui_view_project(&ui, dvec3(0.0, 0.0, 5.0), &s, &ahead) && near2(s, MIDDLE, 1e-3f) && ahead == 5.0);
        const DVec3 behind[2] = { { 0.0, 0.0, -5.0 }, { 0.1, 0.0, -9.0 } };
        CHECK(ui_view_pick_nearest(&ui, behind, 2, MIDDLE, 500.0f) == -1);   /* nothing in front: nothing picked */
    }
}

/* A 2D camera: the UiView agrees with camera_to_screen and camera_to_world,
 * and the ray's origin is the world point under the pointer. */
static void test_flat(void)
{
    Camera c;
    camera_init(&c, vec2(3000.0f, -400.0f));
    c.zoom = 0.5f;
    const UiView ui = ui_view_from_camera(&c, 1.0f);
    CHECK(ui.kind == UI_VIEW_FLAT);
    const Vec2 world[3] = { { 3000.0f, -400.0f }, { 2500.0f, 100.0f }, { 4200.0f, -900.0f } };
    for (int i = 0; i < 3; i++) {
        const Vec2 want = camera_to_screen(&c, world[i]);
        const DVec3 p = dvec3((double)world[i].x, (double)world[i].y, 0.0);
        check_round_trip(&ui, p, &want, 1e-2);
        const UiRay ray = ui_view_ray(&ui, want);
        const Vec2 back = camera_to_world(&c, want);
        CHECK(SDL_fabs(ray.origin.x - (double)back.x) < 1e-2 && SDL_fabs(ray.origin.y - (double)back.y) < 1e-2);
        CHECK(ray.origin.z == 0.0 && ray.dir.z == 1.0f);
    }
    /* A flat view refuses nothing, and 'alpha' draws from between two ticks as camera_begin does. */
    CHECK(ui_view_project(&ui, dvec3(-1e6, 1e6, -50.0), NULL, NULL));
    c.prev_pos = vec2(2000.0f, -400.0f);
    Vec2 s;
    const UiView half = ui_view_from_camera(&c, 0.5f);
    CHECK(ui_view_project(&half, dvec3(2500.0, -400.0, 0.0), &s, NULL) && near2(s, MIDDLE, 1e-3f));
}

/* The eye-view's line: a point along a column's own ray lands on that
 * column's middle, and the ray under it is the column's. */
static void test_strip(void)
{
    enum { COLUMNS = 64 };
    const EyeViewEye eye = { .pos = { 40.0f, -25.0f }, .facing = 0.8f, .fov = 1.2f, .columns = COLUMNS };
    const EyeViewStrip strip = eyeview_strip_default(200.0f, 1720.0f, 540.0f, 90.0f);
    const UiView ui = ui_view_from_eyeview(&eye, &strip);
    CHECK(ui.kind == UI_VIEW_STRIP);
    const float column_width = (strip.x1 - strip.x0) / (float)COLUMNS;
    for (int c = 0; c < COLUMNS; c += 9) {
        const float a = eyeview_column_angle(&eye, c);
        const DVec3 p = dvec3((double)(eye.pos.x + 30.0f * SDL_cosf(a)), (double)(eye.pos.y + 30.0f * SDL_sinf(a)), 0.0);
        const Vec2 want = vec2(strip.x0 + ((float)c + 0.5f) * column_width, strip.cy);
        check_round_trip(&ui, p, &want, 1e-3);
        double far = 0.0;
        CHECK(ui_view_project(&ui, p, NULL, &far) && SDL_fabs(far - 30.0) < 1e-3);   /* the distance the fog uses */
        const UiRay ray = ui_view_ray(&ui, want);
        CHECK(SDL_fabsf(ray.dir.x - SDL_cosf(a)) < 1e-5f && SDL_fabsf(ray.dir.y - SDL_sinf(a)) < 1e-5f);
    }
    /* Behind the eye, and outside its field: not on the line. */
    const float back = eye.facing + SDL_PI_F, side = eye.facing + eye.fov * 0.5f + 0.1f;
    CHECK(!ui_view_project(&ui, dvec3((double)(eye.pos.x + 5.0f * SDL_cosf(back)), (double)(eye.pos.y + 5.0f * SDL_sinf(back)), 0.0), NULL, NULL));
    CHECK(!ui_view_project(&ui, dvec3((double)(eye.pos.x + 5.0f * SDL_cosf(side)), (double)(eye.pos.y + 5.0f * SDL_sinf(side)), 0.0), NULL, NULL));
}

/* Picking through the seam chooses what pick3d chooses, for a sweep of
 * pointers over a board of points, in both projections and with a roll. */
static void test_pick_agrees(void)
{
    enum { COUNT = 40 };
    Vec3 points[COUNT];
    DVec3 wide[COUNT];
    for (int i = 0; i < COUNT; i++) {
        const int row = i / 8;   /* eight points a row */
        points[i] = vec3((float)(i % 8) * 3.0f - 10.0f, (float)(i % 5), (float)row * 4.0f - 8.0f + (float)(i % 3));
        wide[i] = dvec3_from_vec3(points[i]);
    }
    int picked = 0;
    for (int ortho = 0; ortho < 2; ortho++) {
        View3R v;
        const Basis3 basis = basis3_from_yaw_pitch_roll(0.3f, 0.6f, 0.2f);
        view3r_init(&v, vec3(-8.0f, 16.0f, -18.0f), &basis, 1.0f, SCREEN, MIDDLE, 0.5f);
        if (ortho) view3_set_ortho(&v.base, 14.0f);
        const UiView flat = ui_view_from_view3(&v.base), roll = ui_view_from_view3r(&v);
        for (int k = 0; k < 400; k++) {
            const Vec2 pointer = vec2(100.0f + (float)((k * 37) % 1720), 80.0f + (float)((k * 53) % 920));
            const int want_flat = view3_pick_nearest(&v.base, points, COUNT, pointer, 70.0f);
            const int want_roll = view3r_pick_nearest(&v, points, COUNT, pointer, 70.0f);
            CHECK(ui_view_pick_nearest3(&flat, points, COUNT, pointer, 70.0f) == want_flat);
            CHECK(ui_view_pick_nearest(&roll, wide, COUNT, pointer, 70.0f) == want_roll);
            if (want_roll >= 0) picked++;
        }
    }
    CHECK(picked > 100);   /* the sweep did pick: the agreement is not "both said none" */
    /* One exactly behind another on the screen: the one in front, as pick3d. */
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 1.0f, SCREEN, MIDDLE, 0.5f);
    view3_set_ortho(&v, 10.0f);
    const UiView ui = ui_view_from_view3(&v);
    const DVec3 stacked[3] = { { 1.0, 1.0, 30.0 }, { 1.0, 1.0, 10.0 }, { 1.0, 1.0, 20.0 } };
    CHECK(ui_view_pick_nearest(&ui, stacked, 3, vec2(960.0f + 54.0f, 540.0f - 54.0f), 5.0f) == 1);
    CHECK(ui_view_pick_nearest(&ui, stacked, 0, MIDDLE, 5.0f) == -1);
}

/* A billion metres out. The scene is drawn relative to the eye (the lit
 * pass's eye at (0, 0, 0)); the UiView is given the eye in doubles and
 * asked about points in doubles. A point 1/4 m to the side at 100 m lands
 * where the same picture near the origin puts it, and the ray under it
 * passes within a millimetre. (As floats, places out there are 64 m apart.) */
static void test_far_from_origin(void)
{
    const Basis3 basis = basis3_from_yaw_pitch_roll(0.9f, 0.2f, 0.3f);
    Depth3Scene scene;
    SDL_zero(scene);
    scene.eye = vec3(0.0f, 0.0f, 0.0f);
    scene.view = basis;
    scene.fov_x = 1.0f;
    scene.near = 0.1f;
    const DVec3 eyes[2] = { { 0.0, 0.0, 0.0 }, { 1.0e9 + 0.37, -2.0e9 + 0.11, 1.5e9 - 0.73 } };
    const Vec3 offsets[3] = { { 0.25f, 0.0f, 100.0f }, { -3.0f, 1.5f, 40.0f }, { 120.0f, -60.0f, 5000.0f } };
    for (int k = 0; k < 3; k++) {
        const DVec3 off = dvec3_from_vec3(basis3_to_world(&basis, offsets[k]));
        Vec2 at[2];
        for (int e = 0; e < 2; e++) {
            const UiView ui = ui_view_from_depth3_at(&scene, eyes[e]);
            const DVec3 p = dvec3_add(eyes[e], off);
            double ahead = 0.0;
            REQUIRE(ui_view_project(&ui, p, &at[e], &ahead));
            CHECK(SDL_fabs(ahead - (double)offsets[k].z) < 1e-3 * (double)offsets[k].z);
            const UiRay ray = ui_view_ray(&ui, at[e]);
            CHECK(ray.origin.x == eyes[e].x && ray.origin.y == eyes[e].y && ray.origin.z == eyes[e].z);
            CHECK(off_ray(ray, p) < 1e-3 * (1.0 + (double)offsets[k].z * 0.01));
            /* The same ray for the float ray tests, measured from the eye. */
            const Ray3 local = ui_ray_local(ray, eyes[e]);
            CHECK(vec3_length(local.origin) == 0.0f);
        }
        CHECK(near2(at[0], at[1], 0.01f));   /* a hundredth of a screen unit, a billion metres out */
        /* What the pass itself projects for the eye-relative point agrees. */
        Vec2 pass;
        CHECK(depth3_project(&scene, basis3_to_world(&basis, offsets[k]), &pass, NULL) && near2(pass, at[1], 0.02f));
    }
    /* Picking out there: two stations 2 m apart, 1 km ahead, told apart. */
    const UiView ui = ui_view_from_depth3_at(&scene, eyes[1]);
    DVec3 stations[2];
    Vec2 on[2];
    for (int i = 0; i < 2; i++) {
        stations[i] = dvec3_add(eyes[1], dvec3_from_vec3(basis3_to_world(&basis, vec3((float)i * 2.0f - 1.0f, 0.0f, 1000.0f))));
        REQUIRE(ui_view_project(&ui, stations[i], &on[i], NULL));
    }
    CHECK(on[1].x - on[0].x > 3.0f);
    CHECK(ui_view_pick_nearest(&ui, stations, 2, on[0], 1.0f) == 0 && ui_view_pick_nearest(&ui, stations, 2, on[1], 1.0f) == 1);
}

int main(void)
{
    printf("test_uiview\n");
    test_view3();
    test_roll_and_lit();
    test_behind();
    test_flat();
    test_strip();
    test_pick_agrees();
    test_far_from_origin();
    return test_finish();
}
