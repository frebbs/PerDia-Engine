/* =============================================================================
 * tests/test_eyeview.c: the eye-view's projection and its strip, with no window
 *
 * render/eyeview.h turns a plane of polygons into the line of light an eye
 * inside the plane sees. These tests check the shapes of that line: an
 * empty world is dark; a square seen face-on is flat; a triangle seen
 * point-first peaks in the middle; the fog dims with distance and hides
 * what is past its sight; a nearer shape hides a farther one; the profile
 * tells a triangle from a pentagon; the columns run left to right as the
 * eye faces. Then the strip: drawn into a collecting renderer
 * (render/renderer.h), it stays inside its band, draws nothing for an empty
 * view, and takes each shape's colour.
 *
 * Every shape is about 300 units off with a "radius" (centre to corner) of
 * 40, in a view one radian wide: small and far.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/eyeview.h"
#include "render/renderer.h"

#define EV_COLS 200
#define EV_PI 3.14159265f

/* The eye used by most tests: at the origin, looking along +x. */
static EyeViewEye ev_eye(float facing)
{
    return (EyeViewEye){ { 0.0f, 0.0f }, facing, 1.0f, EV_COLS };
}

static const EyeViewFog EV_FOG = { 100.0f, 600.0f };

/* The columns are big enough (200 x 12 bytes) to be worth keeping off the
 * stack, and every test fills them afresh: one static array, shared. */
static EyeColumn ev_cols[EV_COLS];

static void test_empty_world(void)
{
    const EyeViewEye eye = ev_eye(0.0f);
    CHECK(eyeview_cast(&eye, NULL, 0, &EV_FOG, ev_cols, EV_COLS) == EV_COLS);
    bool all_dark = true;
    for (int c = 0; c < EV_COLS; c++) {
        if (ev_cols[c].shape != -1 || ev_cols[c].distance >= 0.0f || ev_cols[c].brightness != 0.0f) all_dark = false;
    }
    CHECK(all_dark);

    /* A pool slot with no points is skipped: still nothing seen. */
    EyeShape empty = { .poly = { .count = 0 }, .brightness = 1.0f };
    eyeview_cast(&eye, &empty, 1, &EV_FOG, ev_cols, EV_COLS);
    CHECK(ev_cols[EV_COLS / 2].shape == -1);

    /* Fewer columns than the eye asks for: only out_max are written. */
    CHECK(eyeview_cast(&eye, NULL, 0, NULL, ev_cols, 10) == 10);
}

static void test_square_face_on(void)
{
    /* Corners at 45, 135, 225, 315 degrees: its sides square to the axes,
     * so one face looks straight back at the eye. */
    EyeShape sq;
    poly2_regular(&sq.poly, vec2(300.0f, 0.0f), 40.0f, 4, EV_PI / 4.0f);
    sq.brightness = 1.0f;
    const EyeViewEye eye = ev_eye(0.0f);
    eyeview_cast(&eye, &sq, 1, &EV_FOG, ev_cols, EV_COLS);

    float lo = 1e9f;
    float hi = -1.0f;
    int run = 0;
    for (int c = 0; c < EV_COLS; c++) {
        if (ev_cols[c].shape != 0) continue;
        run++;
        lo = SDL_min(lo, ev_cols[c].distance);
        hi = SDL_max(hi, ev_cols[c].distance);
    }
    CHECK(run > 10);
    CHECK(SDL_fabsf(lo - (300.0f - 40.0f * 0.70710678f)) < 0.5f);   /* the near face */
    CHECK(hi / lo < 1.01f);                                       /* flat: near-equal across the run */

    EyeProfile p;
    REQUIRE(eyeview_profile(&eye, ev_cols, EV_COLS, 0, &p));
    CHECK(SDL_fabsf(p.sharpness) < 0.05f);
    CHECK(p.brightness_drop < 0.01f);
}

static void test_triangle_apex_first(void)
{
    /* Its first corner at angle pi: the apex points back at the eye. */
    EyeShape tri;
    poly2_regular(&tri.poly, vec2(300.0f, 0.0f), 40.0f, 3, EV_PI);
    tri.brightness = 1.0f;
    const EyeViewEye eye = ev_eye(0.0f);
    eyeview_cast(&eye, &tri, 1, &EV_FOG, ev_cols, EV_COLS);

    EyeProfile p;
    REQUIRE(eyeview_profile(&eye, ev_cols, EV_COLS, 0, &p));
    CHECK(SDL_abs(p.nearest - EV_COLS / 2) <= 1);                     /* the apex in the middle */
    /* The apex is 260 off, but no column looks exactly at it (200 columns:
     * the middle two are half a column either side), so the nearest hit is
     * a little way down a side: about 1 unit farther. */
    CHECK(p.nearest_distance >= 260.0f && p.nearest_distance < 262.0f);
    CHECK(p.first < p.nearest && p.nearest < p.last);
    /* Distance rises from the apex to both edges, column by column. */
    bool rises = true;
    for (int c = p.nearest; c > p.first; c--) {
        if (ev_cols[c - 1].distance < ev_cols[c].distance) rises = false;
    }
    for (int c = p.nearest; c < p.last; c++) {
        if (ev_cols[c + 1].distance < ev_cols[c].distance) rises = false;
    }
    CHECK(rises);
    CHECK(ev_cols[p.first].distance > p.nearest_distance + 40.0f);
    CHECK(ev_cols[p.last].distance > p.nearest_distance + 40.0f);
}

static void test_fog(void)
{
    CHECK(eyeview_fog(&EV_FOG, 50.0f) == 1.0f);
    CHECK(eyeview_fog(&EV_FOG, 100.0f) == 1.0f);
    CHECK(SDL_fabsf(eyeview_fog(&EV_FOG, 350.0f) - 0.5f) < 1e-5f);
    CHECK(eyeview_fog(&EV_FOG, 600.0f) == 0.0f);
    CHECK(eyeview_fog(&EV_FOG, 900.0f) == 0.0f);
    CHECK(eyeview_fog(NULL, 5000.0f) == 1.0f);

    /* The same Square nearer and farther: the farther one is dimmer, and
     * past the sight distance it is hit but gives no light. */
    const EyeViewEye eye = ev_eye(0.0f);
    const float at[3] = { 200.0f, 400.0f, 700.0f };
    float light[3];
    for (int i = 0; i < 3; i++) {
        EyeShape sq;
        poly2_regular(&sq.poly, vec2(at[i], 0.0f), 40.0f, 4, EV_PI / 4.0f);
        sq.brightness = 0.8f;
        eyeview_cast(&eye, &sq, 1, &EV_FOG, ev_cols, EV_COLS);
        CHECK(ev_cols[EV_COLS / 2].shape == 0);
        light[i] = ev_cols[EV_COLS / 2].brightness;
    }
    CHECK(light[0] > light[1]);
    CHECK(light[1] > 0.0f);
    CHECK(light[2] == 0.0f);
    /* The shape's own brightness is scaled, not replaced: 0.8 x the fog. */
    CHECK(SDL_fabsf(light[0] - 0.8f * eyeview_fog(&EV_FOG, 200.0f - 40.0f * 0.70710678f)) < 1e-3f);

    /* No fog: full brightness however far. */
    EyeShape far_sq;
    poly2_regular(&far_sq.poly, vec2(2000.0f, 0.0f), 200.0f, 4, EV_PI / 4.0f);
    far_sq.brightness = 1.0f;
    eyeview_cast(&eye, &far_sq, 1, NULL, ev_cols, EV_COLS);
    CHECK(ev_cols[EV_COLS / 2].brightness == 1.0f);
}

static void test_nearer_hides_farther(void)
{
    /* A big Square behind, a small one in front; the near one listed second
     * so the order in the array cannot be what decides. */
    EyeShape shapes[2];
    poly2_regular(&shapes[0].poly, vec2(450.0f, 0.0f), 120.0f, 4, EV_PI / 4.0f);
    shapes[0].brightness = 1.0f;
    poly2_regular(&shapes[1].poly, vec2(250.0f, 0.0f), 30.0f, 4, EV_PI / 4.0f);
    shapes[1].brightness = 1.0f;
    const EyeViewEye eye = ev_eye(0.0f);
    eyeview_cast(&eye, shapes, 2, &EV_FOG, ev_cols, EV_COLS);

    CHECK(ev_cols[EV_COLS / 2].shape == 1);                       /* the near one, in the middle */
    CHECK(SDL_fabsf(ev_cols[EV_COLS / 2].distance - (250.0f - 30.0f * 0.70710678f)) < 0.5f);
    EyeProfile near_p;
    EyeProfile far_p;
    REQUIRE(eyeview_profile(&eye, ev_cols, EV_COLS, 1, &near_p));
    REQUIRE(eyeview_profile(&eye, ev_cols, EV_COLS, 0, &far_p));
    CHECK(far_p.first < near_p.first && near_p.last < far_p.last); /* the far one shows round it */
    for (int c = near_p.first; c <= near_p.last; c++) CHECK(ev_cols[c].shape == 1);
}

/* The profile of a regular 'sides'-gon pointing a corner at the eye. */
static bool ev_corner_first(int sides, EyeProfile *p)
{
    EyeShape s;
    poly2_regular(&s.poly, vec2(300.0f, 0.0f), 40.0f, sides, EV_PI);
    s.brightness = 1.0f;
    const EyeViewEye eye = ev_eye(0.0f);
    eyeview_cast(&eye, &s, 1, &EV_FOG, ev_cols, EV_COLS);
    return eyeview_profile(&eye, ev_cols, EV_COLS, 0, p);
}

static void test_triangle_and_pentagon_differ(void)
{
    EyeProfile tri;
    EyeProfile sq;
    EyeProfile pent;
    REQUIRE(ev_corner_first(3, &tri));
    REQUIRE(ev_corner_first(4, &sq));
    REQUIRE(ev_corner_first(5, &pent));

    /* Abbott's lesson: the Triangle's sides fall away at 30 degrees off the
     * line of sight (1 / tan 30 = 1.73 depth per unit of width), the
     * Square's at 45 (1), the Pentagon's at 54 (0.73). */
    CHECK(SDL_fabsf(tri.sharpness - 1.732f) < 0.15f);
    CHECK(SDL_fabsf(sq.sharpness - 1.0f) < 0.1f);
    CHECK(SDL_fabsf(pent.sharpness - 0.727f) < 0.1f);
    CHECK(tri.sharpness > sq.sharpness && sq.sharpness > pent.sharpness);

    /* What a player sees: the Triangle darkens more towards its edges. */
    CHECK(tri.brightness_drop > pent.brightness_drop * 1.5f);
    CHECK(pent.brightness_drop > 0.0f);

    /* The measure does not depend on distance: the same Triangle twice as
     * far reads (nearly) the same. */
    EyeShape far_tri;
    poly2_regular(&far_tri.poly, vec2(500.0f, 0.0f), 40.0f, 3, EV_PI);
    far_tri.brightness = 1.0f;
    const EyeViewEye eye = ev_eye(0.0f);
    eyeview_cast(&eye, &far_tri, 1, &EV_FOG, ev_cols, EV_COLS);
    EyeProfile far_p;
    REQUIRE(eyeview_profile(&eye, ev_cols, EV_COLS, 0, &far_p));
    CHECK(SDL_fabsf(far_p.sharpness - tri.sharpness) < 0.25f);

    /* A shape nobody sees has no profile. */
    CHECK(!eyeview_profile(&eye, ev_cols, EV_COLS, 7, &far_p));
}

static void test_left_to_right(void)
{
    /* Facing +x with y down the screen: -y is on the eye's left. */
    EyeShape s;
    const EyeViewEye east = ev_eye(0.0f);
    CHECK(eyeview_column_angle(&east, 0) < eyeview_column_angle(&east, EV_COLS - 1));
    CHECK(SDL_fabsf(eyeview_column_angle(&east, 0) + 0.5f) < 0.01f);  /* facing - fov/2 */

    poly2_regular(&s.poly, vec2(300.0f, -80.0f), 20.0f, 4, 0.0f);
    s.brightness = 1.0f;
    eyeview_cast(&east, &s, 1, NULL, ev_cols, EV_COLS);
    EyeProfile p;
    REQUIRE(eyeview_profile(&east, ev_cols, EV_COLS, 0, &p));
    CHECK(p.last < EV_COLS / 2);                                  /* left half */

    poly2_regular(&s.poly, vec2(300.0f, 80.0f), 20.0f, 4, 0.0f);
    s.brightness = 1.0f;
    eyeview_cast(&east, &s, 1, NULL, ev_cols, EV_COLS);
    REQUIRE(eyeview_profile(&east, ev_cols, EV_COLS, 0, &p));
    CHECK(p.first > EV_COLS / 2);                                 /* right half */

    /* Facing +y (down the screen): the eye's left is +x. */
    const EyeViewEye south = ev_eye(EV_PI / 2.0f);
    poly2_regular(&s.poly, vec2(80.0f, 300.0f), 20.0f, 4, 0.0f);
    s.brightness = 1.0f;
    eyeview_cast(&south, &s, 1, NULL, ev_cols, EV_COLS);
    REQUIRE(eyeview_profile(&south, ev_cols, EV_COLS, 0, &p));
    CHECK(p.last < EV_COLS / 2);

    /* Behind the eye: never seen. */
    poly2_regular(&s.poly, vec2(-300.0f, 0.0f), 40.0f, 4, 0.0f);
    s.brightness = 1.0f;
    eyeview_cast(&east, &s, 1, NULL, ev_cols, EV_COLS);
    CHECK(!eyeview_profile(&east, ev_cols, EV_COLS, 0, &p));
}

static void test_turned_shape(void)
{
    /* The caller's own points, turned a quarter and moved: (10, 0) lands at
     * centre + (0, 10). */
    const Vec2 local[3] = { { 10.0f, 0.0f }, { -5.0f, -4.0f }, { -5.0f, 4.0f } };
    EyeShape s;
    poly2_turned(&s.poly, vec2(100.0f, 50.0f), EV_PI / 2.0f, local, 3);
    s.brightness = 0.5f;
    CHECK(s.poly.count == 3);
    CHECK(SDL_fabsf(s.poly.points[0].x - 100.0f) < 1e-4f && SDL_fabsf(s.poly.points[0].y - 60.0f) < 1e-4f);
    CHECK(s.brightness == 0.5f);

    EyeShape big;
    poly2_regular(&big.poly, vec2(0.0f, 0.0f), 1.0f, 99, 0.0f);
    big.brightness = 1.0f;
    CHECK(big.poly.count == POLY2_POINTS_MAX);                 /* clamped to the fixed size */
}

/* ---- The strip ----------------------------------------------------------- */

static Renderer g_r;                 /* static: a Renderer is big (its run list) */
static Vertex g_batch[16384];        /* the test owns it; the renderer borrows it */

static Uint32 collected(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

static void test_strip(void)
{
    const EyeViewEye eye = ev_eye(0.0f);
    EyeViewStrip strip = eyeview_strip_default(100.0f, 900.0f, 500.0f, 40.0f);

    /* Nothing seen: only the horizon and the straight-ahead marks. */
    eyeview_cast(&eye, NULL, 0, &EV_FOG, ev_cols, EV_COLS);
    renderer_begin_collect(&g_r, g_batch, SDL_arraysize(g_batch));
    eyeview_draw_strip(&g_r, &strip, &eye, ev_cols, EV_COLS, NULL, 0);
    const Uint32 empty = collected();
    CHECK(empty > 0 && empty < 200);

    /* A red triangle in front: much more is drawn, all inside the band (the
     * glow's half height, the marks a little past it, the halo's 1.4). */
    EyeShape tri;
    poly2_regular(&tri.poly, vec2(300.0f, 0.0f), 40.0f, 3, EV_PI);
    tri.brightness = 1.0f;
    eyeview_cast(&eye, &tri, 1, &EV_FOG, ev_cols, EV_COLS);
    const Color red = { 1.0f, 0.0f, 0.0f, 1.0f };
    renderer_begin_collect(&g_r, g_batch, SDL_arraysize(g_batch));
    eyeview_draw_strip(&g_r, &strip, &eye, ev_cols, EV_COLS, &red, 1);
    const Uint32 seen = collected();
    CHECK(seen > empty + 100);
    CHECK(renderer_stats(&g_r).dropped == 0);
    Vec2 lo;
    Vec2 hi;
    REQUIRE(renderer_vertex_bounds(&g_r, 0, seen, &lo, &hi));
    CHECK(lo.x >= 100.0f - 60.0f && hi.x <= 900.0f + 60.0f);
    CHECK(lo.y >= 500.0f - 40.0f * 1.5f && hi.y <= 500.0f + 40.0f * 1.5f);
    /* The shape's own colour: some vertex is red with no green or blue. */
    const Vertex *v = renderer_collected(&g_r, NULL);
    bool red_seen = false;
    for (Uint32 i = 0; i < seen; i++) {
        if (v[i].r > 0.5f && v[i].g == 0.0f && v[i].b == 0.0f) red_seen = true;
    }
    CHECK(red_seen);

    /* No colour of its own: the strip's colour (blue the strongest). */
    renderer_begin_collect(&g_r, g_batch, SDL_arraysize(g_batch));
    strip.horizon.a = 0.0f;
    strip.ahead.a = 0.0f;
    strip.halo = 0.0f;
    eyeview_draw_strip(&g_r, &strip, &eye, ev_cols, EV_COLS, NULL, 0);
    v = renderer_collected(&g_r, NULL);
    bool blue_seen = false;
    red_seen = false;
    for (Uint32 i = 0; i < collected(); i++) {
        if (v[i].b > 0.5f && v[i].b > v[i].r) blue_seen = true;
        if (v[i].r > 0.5f && v[i].g == 0.0f && v[i].b == 0.0f) red_seen = true;
    }
    CHECK(blue_seen && !red_seen);

    /* A band with no width draws nothing. */
    strip.x1 = strip.x0;
    renderer_begin_collect(&g_r, g_batch, SDL_arraysize(g_batch));
    eyeview_draw_strip(&g_r, &strip, &eye, ev_cols, EV_COLS, NULL, 0);
    CHECK(collected() == 0);
}

int main(void)
{
    printf("test_eyeview\n");
    test_empty_world();
    test_square_face_on();
    test_triangle_apex_first();
    test_fog();
    test_nearer_hides_farther();
    test_triangle_and_pentagon_differ();
    test_left_to_right();
    test_turned_shape();
    test_strip();
    return test_finish();
}
