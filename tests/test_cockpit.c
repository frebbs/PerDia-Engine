/* =============================================================================
 * tests/test_cockpit.c: the cockpit frame and gauges (ui/cockpit.h), no window
 *
 * Drawing is checked through a collecting renderer (render/renderer.h): the
 * vertices a call appends are read back and measured. What is checked:
 *   - the default cockpit fits the batch with room to spare, and draws
 *     inside the screen (the frame within its overscan, the gauges inside);
 *   - the pose turns the frame: every vertex drawn at a roll is the vertex
 *     drawn level turned about the pivot, and an offset moves them all;
 *   - an all-zero style draws nothing, and so does a piece of size 0;
 *   - the gauges follow their readings: the throttle's fill grows, the
 *     horizon moves with the pitch and tilts with the roll.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/neon.h"
#include "render/renderer.h"
#include "ui/cockpit.h"

enum { CK_BATCH = 20000 };   /* vertices a test frame may collect */

/* static: a Renderer and these arrays are too big for the stack. */
static Renderer ck_r;
static Vertex   ck_a[CK_BATCH], ck_b[CK_BATCH];

static Uint32 ck_count(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&ck_r, &n);
    return n;
}

/* Draws the frame and the gauges into 'buffer'; returns the vertex count. */
static Uint32 ck_draw_all(Vertex *buffer, const CockpitStyle *s, const CockpitPose *pose, const CockpitReadings *read)
{
    renderer_begin_collect(&ck_r, buffer, CK_BATCH);
    cockpit_draw_frame(&ck_r, s, pose);
    if (read != NULL) cockpit_draw_gauges(&ck_r, s, pose, read);
    CHECK(renderer_stats(&ck_r).dropped == 0);
    return ck_count();
}

/* Are all 'n' vertices within the screen grown by 'margin' on every side? */
static bool ck_inside(const Vertex *v, Uint32 n, float margin)
{
    for (Uint32 i = 0; i < n; i++) {
        if (v[i].x < -margin || v[i].x > (float)GAME_WIDTH + margin || v[i].y < -margin || v[i].y > (float)GAME_HEIGHT + margin) return false;
    }
    return true;
}

static void test_budget_and_bounds(void)
{
    const CockpitStyle s = cockpit_style_default();
    const CockpitPose level = { 0 };
    const CockpitReadings read = { .speed = 237.0f, .throttle = 0.6f, .pitch = 0.1f, .roll = -0.3f };
    const Uint32 n = ck_draw_all(ck_a, &s, &level, &read);
    CHECK(n > 0 && n < 12000);   /* a cockpit is a few thousand vertices: far below RENDERER_MAX_VERTICES */
    /* The frame reaches its overscan past the edges, plus half a band and a line's thickness. */
    CHECK(ck_inside(ck_a, n, s.overscan + s.strut_width + 4.0f));
    /* The gauges alone stay on the screen, and under the dash line's top. */
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_draw_gauges(&ck_r, &s, &level, &read);
    const Uint32 g = ck_count();
    CHECK(g > 0 && ck_inside(ck_a, g, 0.0f));
    for (Uint32 i = 0; i < g; i++) CHECK(ck_a[i].y > s.dash_y - s.dash_rise);
    /* Even a big lean stays in the batch and near the screen. */
    const CockpitPose lean = { .roll = 0.3f, .offset = { 25.0f, -18.0f } };
    const Uint32 m = ck_draw_all(ck_a, &s, &lean, &read);
    CHECK(m > 0 && m < 12000);
}

/* Turns 'p' by 'roll' about 'pivot' the way the pose does (clockwise on the screen). */
static Vec2 ck_turned(Vec2 p, Vec2 pivot, float roll, Vec2 offset)
{
    const float c = SDL_cosf(roll), s = SDL_sinf(roll), x = p.x - pivot.x, y = p.y - pivot.y;
    return vec2(pivot.x + x * c - y * s + offset.x, pivot.y + x * s + y * c + offset.y);
}

static void test_roll_turns_the_frame(void)
{
    const CockpitStyle s = cockpit_style_default();
    const CockpitPose level = { 0 };
    const Uint32 n = ck_draw_all(ck_a, &s, &level, NULL);
    const float rolls[3] = { 0.12f, -0.2f, 0.05f };
    const Vec2 offsets[3] = { { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 12.0f, -7.0f } };
    for (int k = 0; k < 3; k++) {
        const CockpitPose pose = { .roll = rolls[k], .offset = offsets[k] };
        CHECK(ck_draw_all(ck_b, &s, &pose, NULL) == n);
        float worst = 0.0f, moved = 0.0f;
        for (Uint32 i = 0; i < n; i++) {
            const Vec2 want = ck_turned(vec2(ck_a[i].x, ck_a[i].y), s.pivot, rolls[k], offsets[k]);
            worst = SDL_max(worst, SDL_max(SDL_fabsf(want.x - ck_b[i].x), SDL_fabsf(want.y - ck_b[i].y)));
            moved = SDL_max(moved, SDL_fabsf(ck_a[i].x - ck_b[i].x) + SDL_fabsf(ck_a[i].y - ck_b[i].y));
        }
        CHECK(worst < 0.05f);   /* the same frame, turned: float rounding only */
        CHECK(moved > 10.0f);   /* and it did move */
    }
    /* A positive roll puts the right side down: the right strut's vertices move down, the left's up. */
    const CockpitPose right = { .roll = 0.1f };
    (void)ck_draw_all(ck_b, &s, &right, NULL);
    float left_dy = 0.0f, right_dy = 0.0f;
    for (Uint32 i = 0; i < n; i++) {
        if (ck_a[i].x < 200.0f) left_dy += ck_b[i].y - ck_a[i].y;
        if (ck_a[i].x > (float)GAME_WIDTH - 200.0f) right_dy += ck_b[i].y - ck_a[i].y;
    }
    CHECK(right_dy > 0.0f && left_dy < 0.0f);
    /* cockpit_point agrees with the turn. */
    const CockpitPose pose = { .roll = 0.3f, .offset = { 5.0f, 6.0f } };
    const Vec2 p = cockpit_point(&s, &pose, vec2(100.0f, 200.0f)), q = ck_turned(vec2(100.0f, 200.0f), s.pivot, 0.3f, vec2(5.0f, 6.0f));
    CHECK(SDL_fabsf(p.x - q.x) < 1e-3f && SDL_fabsf(p.y - q.y) < 1e-3f);
}

static void test_zero_draws_nothing(void)
{
    const CockpitStyle zero = { 0 };
    const CockpitPose pose = { .roll = 0.2f, .offset = { 3.0f, 4.0f } };
    const CockpitReadings read = { .speed = 100.0f, .throttle = 1.0f, .pitch = 0.2f, .roll = 0.4f };
    CHECK(ck_draw_all(ck_a, &zero, &pose, &read) == 0);
    /* Pieces left out one by one: no struts, no bow, no glass, no edges, no panel: nothing of the frame. */
    CockpitStyle s = cockpit_style_default();
    const Uint32 all = ck_draw_all(ck_a, &s, &pose, NULL);
    s.strut_width = 0.0f;
    const Uint32 no_struts = ck_draw_all(ck_a, &s, &pose, NULL);
    CHECK(no_struts < all);
    s.bow_width = 0.0f;
    s.glass.a = 0.0f;
    s.dash_fill.a = 0.0f;
    s.line_width = 0.0f;
    CHECK(ck_draw_all(ck_a, &s, &pose, NULL) == 0);
    /* A gauge of size 0 is left out. */
    s = cockpit_style_default();
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_draw_gauges(&ck_r, &s, &pose, &read);
    const Uint32 gauges = ck_count();
    s.tape_width = 0.0f;
    s.throttle_height = 0.0f;
    s.attitude_radius = 0.0f;
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_draw_gauges(&ck_r, &s, &pose, &read);
    CHECK(gauges > 0 && ck_count() == 0);
}

/* The lowest y of the vertices in the colour 'c' (the hot colour: the fill, the horizon). */
static float ck_top_of(const Vertex *v, Uint32 n, Color c, float *x_at)
{
    float top = 1e9f;
    for (Uint32 i = 0; i < n; i++) {
        if (v[i].r == c.r && v[i].g == c.g && v[i].b == c.b && v[i].y < top) {
            top = v[i].y;
            if (x_at != NULL) *x_at = v[i].x;
        }
    }
    return top;
}

static void test_gauges_follow(void)
{
    CockpitStyle s = cockpit_style_default();
    s.text_size = 0.0f;   /* lines only, so the colours below are the lines' */
    const CockpitPose level = { 0 };
    /* The throttle: more of it, a taller fill (its top higher up). Its fill is gauge_hot with less alpha. */
    float tops[3];
    for (int k = 0; k < 3; k++) {
        renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
        cockpit_throttle(&ck_r, &s, &level, s.throttle_at, 0.2f + 0.35f * (float)k);
        tops[k] = ck_top_of(ck_a, ck_count(), color_scale(s.gauge_hot, NEON_INTENSITY), NULL);
    }
    CHECK(tops[0] > tops[1] && tops[1] > tops[2]);
    /* The horizon: the nose down puts it higher on the ball. */
    s.gauge_dim.a = 0.0f;   /* hide the ladder (its rungs are dim) */
    s.attitude_step = 0.0f;
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_attitude(&ck_r, &s, &level, s.attitude_at, 0.0f, 0.0f);
    const Uint32 n_level = ck_count();
    const Color hot = color_scale(s.gauge_hot, NEON_INTENSITY);   /* neon lines are drawn brightened */
    const float y_level = ck_top_of(ck_a, n_level, hot, NULL);
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_attitude(&ck_r, &s, &level, s.attitude_at, 0.15f, 0.0f);
    const float y_down = ck_top_of(ck_a, ck_count(), hot, NULL);
    CHECK(y_level > s.attitude_at.y - 4.0f && y_level < s.attitude_at.y + 4.0f);
    CHECK(y_down < y_level - 0.15f * s.attitude_scale + 6.0f && y_down < y_level - 20.0f);
    /* Banked right, the horizon's highest point is on its right. */
    float x_top = 0.0f;
    renderer_begin_collect(&ck_r, ck_a, CK_BATCH);
    cockpit_attitude(&ck_r, &s, &level, s.attitude_at, 0.0f, 0.4f);
    (void)ck_top_of(ck_a, ck_count(), hot, &x_top);
    CHECK(x_top > s.attitude_at.x + s.attitude_radius * 0.5f);
}

int main(void)
{
    printf("test_cockpit\n");
    test_budget_and_bounds();
    test_roll_turns_the_frame();
    test_zero_draws_nothing();
    test_gauges_follow();
    return test_finish();
}
