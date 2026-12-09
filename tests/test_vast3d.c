/* =============================================================================
 * tests/test_vast3d.c: the camera and places across vast ranges of scale
 * (render3d/vast3d.h, render3d/depth3d_vast.h), with no window
 *
 * Places in two levels keep a point 1 m from the eye at 1e20 m from the
 * origin to a millionth of a metre (one double would be kilometres out); the
 * zoom is linear in the logarithm of the distance and the same at every
 * scale; a zoom at a point keeps it still on the screen; the flight leaves
 * and arrives exactly, zooms out on the way and has no jump; the layers'
 * weights sum to one and fade smoothly; the scale bar says round lengths in
 * the right units; and the lit pass draws a point where the camera says.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_points_internal.h"   /* depth3_points_chunk_row: the shader's sum */
#include "render3d/depth3d_vast.h"
#include "render3d/vast3d.h"

static const float TICK = 1.0f / 60.0f;

static bool near_d(double a, double b, double tolerance)
{
    return SDL_fabs(a - b) <= tolerance;
}

static void test_places(void)
{
    const DVec3 anchor = dvec3(3.0e22, -1.0e21, 1048576.0);
    const Vast3Pos a = vast3_pos(anchor, dvec3(1.5e11, 2.0, -3.0)), b = vast3_pos(anchor, dvec3(1.5e11, 1.0, -3.0));
    const DVec3 d = vast3_pos_sub(a, b);
    CHECK(d.x == 0.0 && d.y == 1.0 && d.z == 0.0);   /* one anchor: exact */
    const Vast3Pos r = vast3_pos_rebase(a, dvec3(3.0e22, -1.0e21, 0.0));
    CHECK(r.local.z == 1048576.0 - 3.0 && r.local.x == 1.5e11);   /* numbers a double holds exactly */
    const Vast3Pos far = vast3_pos(dvec3(-5e23, 0.0, 0.0), dvec3(1.0, 2.0, 3.0));
    const Vast3Pos l0 = vast3_pos_lerp(a, far, 0.0), l1 = vast3_pos_lerp(a, far, 1.0);
    CHECK(SDL_memcmp(&l0, &a, sizeof a) == 0 && SDL_memcmp(&l1, &far, sizeof far) == 0);   /* both ends exactly */
}

/* A point 1 m from the eye at 1e20 m from the origin: drawn within 1e-6 m of
 * where it is, where one double would put it kilometres out; and steady: as
 * the eye moves a millimetre at a time, the point moves back a millimetre. */
static void test_precision(void)
{
    const DVec3 anchor = dvec3(1.0e20, -3.0e19, 7.0e19);
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(anchor, dvec3(0.0, 0.0, 0.0)), 2.0, 0.3f, 0.2f);
    Vast3View v = vast3_camera_view(&cam, 1.0f);
    const DVec3 off = dvec3(0.6, -0.48, 0.64);   /* 1 m long */
    const Vast3Pos p = vast3_pos_move(v.eye, off);
    const Vec3 drawn = vast3_view_place(&v, p);
    const double err = dvec3_length(dvec3_sub(dvec3_scale(dvec3_from_vec3(drawn), v.unit), off));
    CHECK(err < 1e-6);
    /* One double for the eye and one for the point: at 1e20 they are 16 km
     * apart at the least, so the metre between them is lost (it rounds to 0,
     * or to a step of 16 km). */
    const DVec3 eye_one = vast3_pos_world(v.eye), p_one = dvec3_add(eye_one, off);
    const double one_err = dvec3_length(dvec3_sub(dvec3_sub(p_one, eye_one), off));
    CHECK(one_err > 0.5);
    double worst = 0.0;
    for (int i = 1; i <= 200; i++) {
        vast3_camera_follow(&cam, vast3_pos_move(cam.target, dvec3(0.001, 0.0, 0.0)));
        v = vast3_camera_view(&cam, 1.0f);
        const Vec3 now = vast3_view_place(&v, p);
        const double want = off.x - 0.001 * i;
        worst = SDL_max(worst, SDL_fabs((double)now.x * v.unit - want));
    }
    CHECK(worst < 1e-6);
}

/* Holding the zoom: the logarithm of the distance moves by the same amount
 * each tick at 1 km as at 1e20 m, and settles exactly where the goal went. */
static void test_zoom_log_linear(void)
{
    const double starts[2] = { 1.0e3, 1.0e20 };
    double steps[2][200];
    for (int k = 0; k < 2; k++) {
        Vast3Camera cam;
        vast3_camera_init(&cam, vast3_pos(dvec3(4e21, 0, 0), dvec3(0, 0, 0)), starts[k], 0.0f, 0.3f);
        for (int i = 0; i < 200; i++) {
            const double before = cam.log_dist;
            if (i < 90) vast3_camera_zoom(&cam, 0.05);   /* a held key: 0.05 a tick in, for 1.5 s */
            vast3_camera_tick(&cam, TICK);
            steps[k][i] = cam.log_dist - before;
        }
        CHECK(near_d(cam.log_dist - SDL_log(starts[k]), -0.05 * 90, 1e-9));   /* settled on the goal */
        CHECK(!cam.zooming_at && cam.log_dist == cam.log_goal);
    }
    double worst = 0.0;
    for (int i = 0; i < 200; i++) worst = SDL_max(worst, SDL_fabs(steps[0][i] - steps[1][i]));
    CHECK(worst < 1e-12);   /* the same zoom at every scale */
    /* Once the eased lag is reached, each tick moves the same in the log. */
    CHECK(near_d(steps[0][70], steps[0][85], 1e-4) && near_d(steps[0][85], -0.05, 1e-4));
}

/* A zoom at a point under the pointer keeps it on the same pixel. */
static void test_zoom_at_point(void)
{
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(dvec3(-2e19, 5e18, 1e19), dvec3(3e16, 0, 0)), 4e17, 0.8f, 0.5f);
    const Vec2 pointer = vec2(1500.0f, 260.0f);
    Vast3View v = vast3_camera_view(&cam, 1.0f);
    const Vast3Pos point = vast3_view_pointer_point(&v, pointer);
    Vec2 at;
    CHECK(vast3_view_project(&v, point, &at) && SDL_fabsf(at.x - pointer.x) < 0.01f && SDL_fabsf(at.y - pointer.y) < 0.01f);
    vast3_camera_zoom_at(&cam, 3.0, point);   /* twenty times nearer */
    float worst = 0.0f;
    for (int i = 0; i < 200; i++) {
        vast3_camera_tick(&cam, TICK);
        v = vast3_camera_view(&cam, 1.0f);
        CHECK(vast3_view_project(&v, point, &at));
        worst = SDL_max(worst, SDL_max(SDL_fabsf(at.x - pointer.x), SDL_fabsf(at.y - pointer.y)));
    }
    CHECK(worst < 0.01f);
    CHECK(near_d(cam.log_dist, SDL_log(4e17) - 3.0, 1e-9));
}

/* The path: exact at both ends, wider in the middle, no jump where its two
 * halves meet, and no step of it a big jump on the screen. */
static void test_flight_path(void)
{
    const Vast3Pos a = vast3_pos(dvec3(1e22, 0, 1e22), dvec3(2e16, 3e15, -1e16));
    const Vast3Pos b = vast3_pos(dvec3(-1e22, 1e22, -1e22), dvec3(0, 0, 0));
    const double w0 = 1e7, w1 = 3e22;
    const Vast3Flight f = vast3_flight_plan(a, w0, b, w1);
    Vast3Pos t;
    CHECK(vast3_flight_at(&f, 0.0, &t) == w0 && vast3_pos_sub(t, a).x == 0.0);
    const double w_end = vast3_flight_at(&f, f.length, &t);
    CHECK(near_d(w_end, w1, w1 * 1e-12));
    const DVec3 miss = vast3_pos_sub(t, b);
    CHECK(miss.x == 0.0 && miss.y == 0.0 && miss.z == 0.0);
    /* Continuity where the halves meet. */
    Vast3Pos ta, tb;
    const double half = 0.5 * f.length;
    const double wa = vast3_flight_at(&f, half, &ta), wb = vast3_flight_at(&f, half + 1e-9, &tb);
    CHECK(near_d(wa, wb, wa * 1e-6) && dvec3_length(vast3_pos_sub(ta, tb)) < wa * 1e-6);
    /* It zooms out on the way, beyond both ends, and no step is a leap. */
    double widest = 0.0, worst_pan = 0.0, worst_zoom = 0.0, prev_w = w0;
    Vast3Pos prev_t = a;
    const int n = 4000;
    for (int i = 1; i <= n; i++) {
        const double s = f.length * i / n;
        const double w = vast3_flight_at(&f, s, &t);
        widest = SDL_max(widest, w);
        worst_pan = SDL_max(worst_pan, dvec3_length(vast3_pos_sub(t, prev_t)) / SDL_min(w, prev_w));
        worst_zoom = SDL_max(worst_zoom, SDL_fabs(SDL_log(w / prev_w)));
        prev_w = w;
        prev_t = t;
    }
    const double ds = f.length / n;
    CHECK(widest > SDL_max(w0, w1));
    CHECK(worst_pan < 3.0 * ds && worst_zoom < 3.0 * ds);
    /* A pure zoom: S = |ln(w1 / w0)| / rho. */
    const Vast3Flight z = vast3_flight_plan(a, 1e3, a, 1e15);
    CHECK(near_d(z.length, SDL_log(1e12) / VAST3_FLIGHT_RHO, 1e-9));
}

/* The camera flies it: arrives exactly, at rest; and bends to a goal that moves. */
static void test_camera_flight(void)
{
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(dvec3(0, 0, 0), dvec3(0, 0, 0)), 5e22, 0.2f, 0.4f);
    const Vast3Pos goal = vast3_pos(dvec3(1.2e22, 0.0, 1.1e22), dvec3(2e16, 1e15, -3e16));
    const double secs = vast3_camera_fly_to(&cam, goal, 4e11, 1.0f, 0.3f, 0.0);
    CHECK(secs >= VAST3_FLIGHT_MIN_TIME && secs <= VAST3_FLIGHT_MAX_TIME && vast3_camera_flying(&cam));
    int ticks = 0;
    double first_step = 0.0;
    while (vast3_camera_flying(&cam) && ticks < 2000) {
        const double before = cam.log_dist;
        vast3_camera_tick(&cam, TICK);
        if (ticks == 0) first_step = SDL_fabs(cam.log_dist - before);
        ticks++;
    }
    CHECK(!vast3_camera_flying(&cam) && ticks <= (int)(secs * 60.0) + 2);
    const DVec3 miss = vast3_pos_sub(cam.target, goal);
    CHECK(miss.x == 0.0 && miss.y == 0.0 && miss.z == 0.0);
    CHECK(near_d(vast3_camera_dist(&cam), 4e11, 4e11 * 1e-12) && SDL_fabsf(cam.yaw - 1.0f) < 1e-5f);
    CHECK(first_step < 0.01);   /* it leaves at rest */
    /* A goal that moves on: the flight ends on where it is at the end. */
    (void)vast3_camera_fly_to(&cam, vast3_pos(goal.anchor, dvec3(0, 0, 0)), 3e7, 1.0f, 0.3f, 0.0);
    Vast3Pos moving = vast3_pos(goal.anchor, dvec3(0, 0, 0));
    while (vast3_camera_flying(&cam)) {
        moving = vast3_pos_move(moving, dvec3(2e6, 0.0, 0.0));   /* 120,000 km/s of lab time */
        vast3_camera_fly_follow(&cam, moving);
        vast3_camera_tick(&cam, TICK);
    }
    CHECK(dvec3_length(vast3_pos_sub(cam.target, moving)) < 1e-3);
    CHECK(vast3_camera_arrived(&cam));
    /* No zoom and no turn leave a flight alone; a turn stops it where it is. */
    (void)vast3_camera_fly_to(&cam, vast3_pos(dvec3(0, 0, 0), dvec3(0, 0, 0)), 5e22, 0.0f, 0.4f, 0.0);
    for (int i = 0; i < 30; i++) vast3_camera_tick(&cam, TICK);
    vast3_camera_zoom(&cam, 0.0);
    vast3_camera_turn(&cam, 0.0f, 0.0f);
    CHECK(vast3_camera_flying(&cam));
    const double mid = cam.log_dist;
    vast3_camera_turn(&cam, 0.01f, 0.0f);
    vast3_camera_tick(&cam, TICK);
    CHECK(!vast3_camera_flying(&cam) && !vast3_camera_arrived(&cam) && cam.log_dist == mid);
}

static void test_layers(void)
{
    const Vast3Layer plain[4] = { { 1e24, false }, { 1e20, false }, { 1e17, false }, { 1e11, false } };
    float w[4], prev[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    double worst_sum = 0.0, worst_jump = 0.0;
    int most_on = 0;
    for (double x = 27.0; x >= 8.0; x -= 0.005) {
        CHECK(vast3_layer_weights(plain, 4, SDL_pow(10.0, x), 1.5, w));
        double sum = 0.0;
        int on = 0;
        for (int i = 0; i < 4; i++) {
            sum += w[i];
            on += w[i] > 0.0f ? 1 : 0;
            worst_jump = SDL_max(worst_jump, SDL_fabs((double)(w[i] - prev[i])));
            prev[i] = w[i];
        }
        worst_sum = SDL_max(worst_sum, SDL_fabs(sum - 1.0));
        most_on = SDL_max(most_on, on);
    }
    CHECK(worst_sum < 1e-6 && most_on == 2 && worst_jump < 0.01);
    for (int i = 0; i < 4; i++) {
        CHECK(vast3_layer_weights(plain, 4, plain[i].scale, 1.5, w));
        CHECK(w[i] == 1.0f);   /* each in full at its own scale */
    }
    /* Order: zooming in, the cluster comes in after the galaxy and before the system. */
    CHECK(vast3_layer_weights(plain, 4, 3e18, 1.5, w) && w[1] > 0.0f && w[2] > 0.0f && w[3] == 0.0f);
    /* A layer that stays: in full at every smaller scale. */
    const Vast3Layer staying[3] = { { 1e22, false }, { 1e17, true }, { 1e11, false } };
    CHECK(vast3_layer_weights(staying, 3, 1e9, 1.0, w) && w[1] == 1.0f && w[2] == 1.0f && w[0] == 0.0f);
    /* Refused: scales that do not fall, too many, a view of 0. */
    const Vast3Layer wrong[2] = { { 1e11, false }, { 1e17, false } };
    CHECK(!vast3_layer_weights(wrong, 2, 1e12, 1.0, w) && w[0] == 0.0f && w[1] == 0.0f);
    CHECK(!vast3_layer_weights(plain, 4, 0.0, 1.0, w));
    CHECK(!vast3_layer_weights(plain, VAST3_MAX_LAYERS + 1, 1e12, 1.0, w));
}

static void test_scale_bar(void)
{
    const double pc = 648000.0 / SDL_PI_D * 149597870700.0, au = 149597870700.0;
    Vast3ScaleBar b = vast3_scale_bar(1.3e3 * pc / 200.0, 200.0f, VAST3_UNITS_PARSECS);
    CHECK(SDL_strcmp(b.text, "1 kpc") == 0 && SDL_fabsf(b.pixels - 200.0f / 1.3f) < 0.01f);
    b = vast3_scale_bar(2.5 * au / 300.0, 300.0f, VAST3_UNITS_PARSECS);
    CHECK(SDL_strcmp(b.text, "2 AU") == 0 && SDL_fabs(b.metres - 2.0 * au) < 1.0);
    b = vast3_scale_bar(2.5e7 / 100.0, 100.0f, VAST3_UNITS_PARSECS);
    CHECK(SDL_strcmp(b.text, "20,000 km") == 0);
    b = vast3_scale_bar(0.15 * pc / 100.0, 100.0f, VAST3_UNITS_PARSECS);
    CHECK(SDL_strcmp(b.text, "0.1 pc") == 0);
    b = vast3_scale_bar(7.0 * 9.4607304725808e15 / 100.0, 100.0f, VAST3_UNITS_LIGHT_YEARS);
    CHECK(SDL_strcmp(b.text, "5 ly") == 0);
    b = vast3_scale_bar(0.003 / 100.0 * 1e3, 100.0f, VAST3_UNITS_PARSECS);   /* 3 m */
    CHECK(SDL_strcmp(b.text, "2 m") == 0);
    b = vast3_scale_bar(0.0, 100.0f, VAST3_UNITS_PARSECS);
    CHECK(b.text[0] == '\0' && b.pixels == 0.0f);
    char s[32];
    vast3_format_length(384400e3, VAST3_UNITS_PARSECS, s, (int)sizeof s);
    CHECK(SDL_strcmp(s, "384,000 km") == 0);
    vast3_format_length(1.4196e3 * pc, VAST3_UNITS_PARSECS, s, (int)sizeof s);
    CHECK(SDL_strcmp(s, "1.42 kpc") == 0);
    vast3_format_length(0.5 * 9.4607304725808e15, VAST3_UNITS_LIGHT_YEARS, s, (int)sizeof s);
    CHECK(SDL_strcmp(s, "0.5 ly") == 0);
}

/* The lit pass draws a point set and a place where the camera says: through
 * the scene vast3_scene fills (depth3_project, the pass's own matrix) and
 * the frame vast3_points_frame gives, the same pixel as vast3_view_project. */
static void test_lit_pass(void)
{
    Vast3Camera cam;
    const Vast3Pos star = vast3_pos(dvec3(1.0e22, 0.0, 1.0e22), dvec3(2.0e16, 3.0e15, -1.0e16));
    vast3_camera_init(&cam, star, 4e11, 0.7f, 0.35f);
    const Vast3View v = vast3_camera_view(&cam, 1.0f);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    vast3_scene(&v, &scene);
    CHECK(scene.near == (float)VAST3_NEAR_SHARE);   /* a share of the target's distance, in units */
    const double au = 149597870700.0;
    const Vast3Pos planet = vast3_pos_move(star, dvec3(0.3 * au, 0.0, -0.9 * au));
    Vec2 want, got;
    CHECK(vast3_view_project(&v, planet, &want));
    Depth3Points set;
    SDL_memset(&set, 0, sizeof set);
    vast3_points_frame(&v, star, au, &set);
    const Vec3 drawn = vec3_add(set.offset, vec3_scale(vec3(0.3f, 0.0f, -0.9f), set.scale));   /* the vertex shader's sum */
    float depth = 0.0f;
    CHECK(depth3_project(&scene, drawn, &got, &depth));
    CHECK(SDL_fabsf(got.x - want.x) < 0.05f && SDL_fabsf(got.y - want.y) < 0.05f && depth > 0.0f && depth < 1.0f);
    /* The target: in the middle of the picture, one unit ahead. */
    CHECK(depth3_project(&scene, vast3_view_place(&v, v.target), &got, &depth));
    CHECK(SDL_fabsf(got.x - 960.0f) < 0.01f && SDL_fabsf(got.y - 540.0f) < 0.01f);
    CHECK(SDL_fabsf(depth - (float)VAST3_NEAR_SHARE) < 1e-7f);
}

/* THE REBASE: zoomed at a planet from the whole box (target on the origin's
 * anchor, 3e22 m out) down to 1e7 m from it, the planet stays on its pixel
 * at every tick and between ticks, and moves steadily, and the point under
 * that pixel is the planet; without rebasing, the target keeps an offset of
 * 1.4e22 m (good to 2e6 m) and the planet wanders off. Returns the worst
 * distance from its first pixel, pixels. */
static float wheel_to_planet(bool rebase, float *worst_step)
{
    const DVec3 anchors[2] = { dvec3(0.0, 0.0, 0.0), dvec3(1.2e22, 3.0e21, -7.0e21) };
    const Vast3Pos planet = vast3_pos(anchors[1], dvec3(1.5e11, 2.0e9, 4.0e10));
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(anchors[0], dvec3(0, 0, 0)), 3e22, 0.7f, 0.3f);
    /* The target: on the planet's plane square to the view, the planet off the middle. */
    const Basis3 b = basis3_from_yaw_pitch_roll(0.7f, 0.3f, 0.0f);
    const DVec3 side = dvec3_add(dvec3_scale(dvec3_from_vec3(b.right), 0.6e22), dvec3_scale(dvec3_from_vec3(b.up), 0.3e22));
    vast3_camera_init(&cam, vast3_pos(anchors[0], dvec3_add(vast3_pos_world(planet), side)), 3e22, 0.7f, 0.3f);
    Vast3View v = vast3_camera_view(&cam, 1.0f);
    Vec2 pointer, at;
    CHECK(vast3_view_project(&v, planet, &pointer) && pointer.x > 0.0f && pointer.x < 1920.0f && pointer.y > 0.0f && pointer.y < 1080.0f);
    float worst = 0.0f, last = 0.0f;
    *worst_step = 0.0f;
    for (int i = 0; i < 600; i++) {
        v = vast3_camera_view(&cam, 1.0f);
        /* At the planet itself (a pixel's ray, 1e-4 pixel wide, misses a thing
         * 1e22 m off by 1e15 m: a zoom at the pixel would go there, not to it). */
        if (cam.log_goal > SDL_log(1e7)) vast3_camera_zoom_at(&cam, 0.1, planet);
        vast3_camera_tick(&cam, TICK);
        if (rebase) (void)vast3_camera_rebase_nearest(&cam, anchors, 2);
        for (int k = 1; k <= 2; k++) {   /* half way between ticks, and the tick itself */
            v = vast3_camera_view(&cam, 0.5f * (float)k);
            if (!vast3_view_project(&v, planet, &at)) return 1e9f;
            const float off = SDL_max(SDL_fabsf(at.x - pointer.x), SDL_fabsf(at.y - pointer.y));
            *worst_step = SDL_max(*worst_step, SDL_fabsf(off - last));
            last = off;
            worst = SDL_max(worst, off);
        }
    }
    CHECK(SDL_fabs(vast3_camera_dist(&cam) / 1e7 - 1.0) < 0.1);
    /* The point under the planet's pixel, from the view (the eye on the target's anchor). */
    v = vast3_camera_view(&cam, 1.0f);
    if (rebase) CHECK(dvec3_length(vast3_pos_sub(vast3_view_pointer_point(&v, pointer), planet)) < 1e-4 * v.dist);
    return worst;
}

static void test_rebase(void)
{
    float step = 0.0f, step_off = 0.0f;
    const float worst = wheel_to_planet(true, &step);
    const float worst_off = wheel_to_planet(false, &step_off);
    printf("rebase: worst %.4f px, step %.4f px; without: worst %.1f px, step %.1f px\n", (double)worst, (double)step, (double)worst_off, (double)step_off);
    CHECK(worst < 0.05f && step < 0.05f);
    CHECK(worst_off > 5.0f);   /* what the rebase is for */
    /* A rebase moves the target onto the anchor and keeps the place. */
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos(dvec3(0, 0, 0), dvec3(4096.0, 0.0, 0.0)), 10.0, 0.0f, 0.0f);
    const DVec3 near_one[1] = { dvec3(4000.0, 0.0, 0.0) };
    CHECK(vast3_camera_rebase_nearest(&cam, near_one, 1) && cam.target.local.x == 96.0 && cam.target.anchor.x == 4000.0);
    const DVec3 not_nearer[1] = { dvec3(0.0, 0.0, 0.0) };
    CHECK(!vast3_camera_rebase_nearest(&cam, not_nearer, 1));   /* 4096 is not under half of 96 */
}

/* The path against the paper's own form, where that form keeps its digits
 * (w and u of one size): the same widths and the same way along. */
static void test_flight_shape(void)
{
    const Vast3Pos a = vast3_pos(dvec3(0, 0, 0), dvec3(0, 0, 0)), b = vast3_pos(dvec3(0, 0, 0), dvec3(5.0, 0, 0));
    const double w0 = 1.0, w1 = 2.0, rho = VAST3_FLIGHT_RHO, rho2 = rho * rho;
    const Vast3Flight f = vast3_flight_plan(a, w0, b, w1);
    double worst_u = 0.0, worst_w = 0.0;
    for (int i = 0; i <= 100; i++) {
        const double s = f.length * i / 100.0;
        Vast3Pos t;
        const double w = vast3_flight_at(&f, s, &t);
        const double x = rho * s + f.r0;
        const double ch0 = 0.5 * (SDL_exp(f.r0) + SDL_exp(-f.r0)), sh0 = 0.5 * (SDL_exp(f.r0) - SDL_exp(-f.r0));
        const double chx = 0.5 * (SDL_exp(x) + SDL_exp(-x)), thx = (SDL_exp(2.0 * x) - 1.0) / (SDL_exp(2.0 * x) + 1.0);
        const double u_paper = w0 / rho2 * ch0 * thx - w0 / rho2 * sh0;
        const double w_paper = w0 * ch0 / chx;
        worst_u = SDL_max(worst_u, SDL_fabs(vast3_pos_sub(t, a).x - u_paper));
        worst_w = SDL_max(worst_w, SDL_fabs(w - w_paper));
    }
    CHECK(worst_u < 1e-9 && worst_w < 1e-9);
}

/* CHUNKS: a star 1e16 m from the eye, in a galaxy whose middle is 2.5e20 m
 * off, through the shader's own float sums: one frame for the galaxy puts it
 * pixels out at 4K; its chunk's frame (middle 5e18 m off) a small share of one. */
static void test_chunks(void)
{
    const double unit = 1e17;
    const Vast3Pos galaxy = vast3_pos(dvec3(-3e22, 1e21, 2e22), dvec3(0, 0, 0));
    const DVec3 sun = dvec3(2.5e20, 1.0e18, -3.0e19);
    const DVec3 chunk = dvec3_add(sun, dvec3(5e18, -2e18, 1e18));
    Vast3Camera cam;
    vast3_camera_init(&cam, vast3_pos_move(galaxy, sun), 1e13, 0.4f, 0.2f);
    const Vast3View v = vast3_camera_view(&cam, 1.0f);
    const double px = 3840.0 * 0.5 / SDL_tan((double)v.fov_x * 0.5);   /* pixels a radian across, at 4K */
    Depth3Points one, chunked;
    SDL_memset(&one, 0, sizeof one);
    SDL_memset(&chunked, 0, sizeof chunked);
    vast3_points_frame(&v, galaxy, unit, &one);
    Vec3 offsets[1];
    vast3_points_chunks(&v, galaxy, &chunk, 1, 1024, unit, offsets, &chunked);
    CHECK(chunked.chunks == offsets && chunked.chunk_count == 1 && chunked.chunk_points == 1024 && chunked.scale == one.scale);
    double worst_one = 0.0, worst_chunked = 0.0;
    for (int i = 0; i < 64; i++) {
        const double a = i * 0.7, z = SDL_sin(i * 1.3);
        const DVec3 star = dvec3_add(sun, dvec3(1e16 * SDL_cos(a) * SDL_sqrt(1.0 - z * z), 1e16 * z, 1e16 * SDL_sin(a) * SDL_sqrt(1.0 - z * z)));
        const DVec3 exact = dvec3_scale(vast3_pos_sub(vast3_pos_move(galaxy, star), v.eye), 1.0 / v.unit);
        const Vec3 p1 = dvec3_to_vec3(dvec3_scale(star, 1.0 / unit)), p2 = dvec3_to_vec3(dvec3_scale(dvec3_sub(star, chunk), 1.0 / unit));
        const Vec3 d1 = vec3_add(one.offset, vec3_scale(p1, one.scale)), d2 = vec3_add(offsets[0], vec3_scale(p2, chunked.scale));
        const double len = dvec3_length(exact);
        worst_one = SDL_max(worst_one, dvec3_length(dvec3_sub(dvec3_from_vec3(d1), exact)) / len * px);
        worst_chunked = SDL_max(worst_chunked, dvec3_length(dvec3_sub(dvec3_from_vec3(d2), exact)) / len * px);
    }
    printf("chunks: one frame %.3f px, its chunk's %.4f px\n", worst_one, worst_chunked);
    CHECK(worst_one > 1.0 && worst_chunked < 0.2 && worst_chunked * 20.0 < worst_one);
    /* The row a point reads: runs of chunk_points from 'first', kept to the set's rows. */
    const Depth3Points s = { .first = 100, .count = 2500, .chunks = offsets, .chunk_count = 3, .chunk_points = 1000 };
    CHECK(depth3_points_chunk_row(&s, 40, 0) == 40 && depth3_points_chunk_row(&s, 40, 999) == 40 && depth3_points_chunk_row(&s, 40, 1000) == 41);
    CHECK(depth3_points_chunk_row(&s, 40, 2499) == 42 && depth3_points_chunk_row(&s, 40, 9999) == 42);
}

int main(void)
{
    printf("test_vast3d\n");
    test_places();
    test_precision();
    test_zoom_log_linear();
    test_zoom_at_point();
    test_flight_path();
    test_camera_flight();
    test_layers();
    test_scale_bar();
    test_lit_pass();
    test_rebase();
    test_flight_shape();
    test_chunks();
    return test_finish();
}
