/* =============================================================================
 * tests/test_speedfx3d.c: the speed effects (render3d/speedfx3d.h), with no window
 *
 * The field of view by speed is pure arithmetic: its ends, its middle, its
 * bounds and its ease are checked as numbers. The tunnel and the spool are
 * drawn into a renderer that only collects vertices (no window, no GPU), so
 * the test can count what they drew (within a budget worked out from the
 * look's counts), check that nothing is drawn at zero intensity, that the
 * same arguments draw the same picture, and that every vertex lands round
 * the view's middle, where points ahead of the eye go (a point behind the
 * eye would not project at all).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "render3d/orient3d.h"
#include "render3d/speedfx3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };

/* A renderer that only collects vertices (the engine's headless mode). */
static Renderer *collecting_renderer(void)
{
    static Renderer r;
    static Vertex vertices[RENDERER_MAX_VERTICES];
    renderer_begin_collect(&r, vertices, RENDERER_MAX_VERTICES);
    return &r;
}

static bool near_f(float a, float b, float eps)
{
    return SDL_fabsf(a - b) <= eps;
}

static void test_fov_curve(void)
{
    const float base = 1.0f, extra = 0.5f;
    CHECK(speedfx3_fov(base, 0.0f, 100.0f, extra) == base);
    CHECK(near_f(speedfx3_fov(base, 100.0f, 100.0f, extra), base + extra, 1e-6f));
    CHECK(near_f(speedfx3_fov(base, 5000.0f, 100.0f, extra), base + extra, 1e-6f));   /* never wider past ref_speed */
    CHECK(near_f(speedfx3_fov(base, 50.0f, 100.0f, extra), base + 0.5f * extra, 1e-6f));   /* smoothstep(0.5) is 0.5 */
    CHECK(speedfx3_fov(base, -60.0f, 100.0f, extra) == speedfx3_fov(base, 60.0f, 100.0f, extra));
    CHECK(speedfx3_fov(base, 80.0f, 0.0f, extra) == base && speedfx3_fov(base, 80.0f, -5.0f, extra) == base);
    /* Eased: flat at the start (a tenth of the speed gives well under a tenth of the extra). */
    CHECK(speedfx3_fov(base, 10.0f, 100.0f, extra) - base < 0.05f * extra);
    /* Never narrower or wider than its bounds, and never narrower as the speed rises. */
    float last = base;
    bool rises = true, bounded = true;
    for (int i = 0; i <= 300; i++) {
        const float f = speedfx3_fov(base, (float)i, 100.0f, extra);
        rises = rises && f >= last;
        bounded = bounded && f >= base && f <= base + extra;
        last = f;
    }
    CHECK(rises && bounded);

    /* The log scale: base up to 'from', the middle at the geometric middle. */
    CHECK(speedfx3_fov_log(base, 0.2f, 0.3f, 3000.0f, extra) == base);
    CHECK(near_f(speedfx3_fov_log(base, 30.0f, 0.3f, 3000.0f, extra), base + 0.5f * extra, 1e-4f));
    CHECK(near_f(speedfx3_fov_log(base, 3000.0f, 0.3f, 3000.0f, extra), base + extra, 1e-5f));
    CHECK(near_f(speedfx3_fov_log(base, 1.0e6f, 0.3f, 3000.0f, extra), base + extra, 1e-5f));
    CHECK(speedfx3_fov_log(base, 30.0f, 0.0f, 3000.0f, extra) == base);   /* no 'from' */
    CHECK(speedfx3_fov_log(base, 30.0f, 10.0f, 5.0f, extra) == base);     /* 'to' not above 'from' */
}

static void test_fov_ease(void)
{
    SpeedFx3Fov f;
    speedfx3_fov_place(&f, 1.0f);
    CHECK(f.fov == 1.0f && f.prev_fov == 1.0f && speedfx3_fov_at(&f, 0.5f) == 1.0f);
    /* Towards a wider view: a share each tick, never past it, closing in. */
    bool towards = true;
    for (int i = 0; i < 600; i++) {
        const float before = f.fov;
        speedfx3_fov_follow(&f, 1.6f, 3.0f, 1.0f / 60.0f);
        towards = towards && f.prev_fov == before && f.fov >= before && f.fov <= 1.6f;
    }
    CHECK(towards && near_f(f.fov, 1.6f, 1e-4f));
    speedfx3_fov_place(&f, 1.0f);
    speedfx3_fov_follow(&f, 1.6f, 3.0f, 1.0f / 60.0f);
    CHECK(f.fov > 1.0f && f.fov < 1.1f);   /* the first tick moves a share, not the whole way */
    /* Between two ticks, the frame blends the two (alpha clamped to 0..1). */
    speedfx3_fov_place(&f, 1.0f);
    speedfx3_fov_follow(&f, 2.0f, 5.0f, 0.1f);
    CHECK(f.prev_fov == 1.0f && f.fov > 1.0f && f.fov < 2.0f);
    CHECK(speedfx3_fov_at(&f, 0.0f) == 1.0f && speedfx3_fov_at(&f, 1.0f) == f.fov && speedfx3_fov_at(&f, 7.0f) == f.fov);
    CHECK(near_f(speedfx3_fov_at(&f, 0.5f), 0.5f * (1.0f + f.fov), 1e-6f));
    /* The same feel at any tick rate: two half steps land where one whole step does. */
    SpeedFx3Fov a, b;
    speedfx3_fov_place(&a, 1.0f);
    speedfx3_fov_place(&b, 1.0f);
    speedfx3_fov_follow(&a, 2.0f, 4.0f, 0.1f);
    speedfx3_fov_follow(&b, 2.0f, 4.0f, 0.05f);
    speedfx3_fov_follow(&b, 2.0f, 4.0f, 0.05f);
    CHECK(near_f(a.fov, b.fov, 1e-5f));
    /* A rate of 0: it holds (and still remembers last tick's view). */
    speedfx3_fov_follow(&a, 9.0f, 0.0f, 0.1f);
    CHECK(a.fov == a.prev_fov);
}

static void test_jump_curves(void)
{
    CHECK(speedfx3_jump_fade(0.0f) == 0.0f && speedfx3_jump_fade(1.0f) == 0.0f);
    CHECK(speedfx3_jump_fade(-0.5f) == 0.0f && speedfx3_jump_fade(1.5f) == 0.0f);
    CHECK(speedfx3_jump_fade(0.5f) == 1.0f);
    CHECK(speedfx3_jump_fade(0.05f) > 0.0f && speedfx3_jump_fade(0.05f) < 1.0f);
    CHECK(speedfx3_jump_travel(0.0f) == 0.0f && near_f(speedfx3_jump_travel(1.0f), 1.0f, 1e-6f));
    CHECK(near_f(speedfx3_jump_travel(0.5f), 0.5f, 1e-6f));
    float last = 0.0f;
    bool rises = true;
    for (int i = 1; i <= 100; i++) {
        const float t = speedfx3_jump_travel((float)i / 100.0f);
        rises = rises && t >= last;
        last = t;
    }
    CHECK(rises);
    CHECK(speedfx3_jump_travel(0.05f) < 0.01f);   /* a gentle start */
}

/* Vertices one line and one glow make, measured (so the budget follows the renderer). */
static void per_shape(Uint32 *line, Uint32 *glow)
{
    Renderer *r = collecting_renderer();
    renderer_line(r, vec2(100.0f, 100.0f), vec2(300.0f, 200.0f), 2.0f, (Color){ 1, 1, 1, 1 });
    *line = r->vertex_count;
    r = collecting_renderer();
    renderer_glow(r, MIDDLE, 50.0f, (Color){ 1, 1, 1, 1 });
    *glow = r->vertex_count;
}

/* Every vertex within 'reach' of the screen's middle. */
static bool round_middle(const Renderer *r, float reach)
{
    Vec2 lo, hi;
    if (!renderer_vertex_bounds(r, 0, r->vertex_count, &lo, &hi)) return false;
    return lo.x >= MIDDLE.x - reach && hi.x <= MIDDLE.x + reach && lo.y >= MIDDLE.y - reach && hi.y <= MIDDLE.y + reach;
}

static void test_tunnel_draw(void)
{
    Uint32 line, glow;
    per_shape(&line, &glow);
    REQUIRE(line > 0 && glow > 0);
    const SpeedFx3Tunnel look = speedfx3_tunnel_default(7u);
    const Uint32 budget = (Uint32)(look.rings * look.sides + look.streaks) * line + glow;
    /* A camera far from the origin, turned every way: the tunnel goes with it. */
    View3R v;
    view3r_init_angles(&v, vec3(1200.0f, -300.0f, 5000.0f), 2.1f, -0.4f, 0.7f, 1.2f, SCREEN, MIDDLE, 0.5f);
    /* The nearest point is 0.4 units ahead and 1.1 out: 2.75 focal lengths from the middle, plus a line's width. */
    const float reach = v.base.focal * 2.8f + 8.0f;

    Renderer *r = collecting_renderer();
    speedfx3_draw_tunnel(r, &v, &look, 0.0f, 3.0f, 1.0f);
    speedfx3_draw_tunnel(r, &v, &look, -1.0f, 3.0f, 1.0f);
    speedfx3_draw_jump(r, &v, &look, 0.0f, 1.0f);
    speedfx3_draw_jump(r, &v, &look, 1.0f, 1.0f);
    speedfx3_draw_jump(r, &v, &look, 1.4f, 1.0f);
    speedfx3_draw_spool(r, &v, &look, 0.0f, 1.0f);
    CHECK(r->vertex_count == 0);   /* zero intensity, a jump not under way, no spool: nothing */

    r = collecting_renderer();
    speedfx3_draw_tunnel(r, &v, &look, 1.0f, 3.3f, 2.0f);
    const Uint32 full = r->vertex_count;
    CHECK(full > budget / 2 && full <= budget && renderer_stats(r).dropped == 0);
    CHECK(round_middle(r, reach));
    /* The same arguments: the same picture, byte for byte. */
    static Vertex first[RENDERER_MAX_VERTICES];
    SDL_memcpy(first, r->vertices, full * sizeof first[0]);
    r = collecting_renderer();
    speedfx3_draw_tunnel(r, &v, &look, 1.0f, 3.3f, 2.0f);
    CHECK(r->vertex_count == full && same_bytes(first, r->vertices, full * sizeof first[0]));
    /* Another seed: the streaks go elsewhere. */
    const SpeedFx3Tunnel other = speedfx3_tunnel_default(8u);
    r = collecting_renderer();
    speedfx3_draw_tunnel(r, &v, &other, 1.0f, 3.3f, 2.0f);
    CHECK(r->vertex_count != full || !same_bytes(first, r->vertices, full * sizeof first[0]));

    /* Through a whole jump, frame by frame: within the budget and round the middle. */
    bool ok = true;
    for (int i = 1; i < 60; i++) {
        r = collecting_renderer();
        speedfx3_draw_jump(r, &v, &look, (float)i / 60.0f, (float)i * 0.05f);
        ok = ok && r->vertex_count > 0 && r->vertex_count <= budget && round_middle(r, reach);
    }
    CHECK(ok);

    /* The spool: its dashes and ring, round the middle. */
    r = collecting_renderer();
    speedfx3_draw_spool(r, &v, &look, 0.7f, 1.3f);
    CHECK(r->vertex_count > 0 && r->vertex_count <= (Uint32)(look.dashes + look.sides) * line + glow);
    CHECK(round_middle(r, reach));

    /* Asking for too much is clamped: the frame's cost stays bounded. */
    SpeedFx3Tunnel huge = look;
    huge.rings = 100000;
    huge.sides = 100000;
    huge.streaks = 100000;
    huge.dashes = 100000;
    r = collecting_renderer();
    speedfx3_draw_tunnel(r, &v, &huge, 1.0f, 0.5f, 0.0f);
    speedfx3_draw_spool(r, &v, &huge, 1.0f, 0.0f);
    CHECK(r->vertex_count <= (Uint32)(64 * 64 + 256 + 64 + 64) * line + 2 * glow && renderer_stats(r).dropped == 0);
    /* A camera with no near plane still draws (and nothing breaks). */
    View3R flat;
    view3r_init_angles(&flat, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 0.0f, 1.2f, SCREEN, MIDDLE, 0.0f);
    r = collecting_renderer();
    speedfx3_draw_tunnel(r, &flat, &look, 0.5f, 1.0f, 0.0f);
    CHECK(r->vertex_count <= budget);
}

int main(void)
{
    printf("test_speedfx3d\n");
    test_fov_curve();
    test_fov_ease();
    test_jump_curves();
    test_tunnel_draw();
    return test_finish();
}
