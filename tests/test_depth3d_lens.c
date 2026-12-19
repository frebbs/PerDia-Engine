/* =============================================================================
 * tests/test_depth3d_lens.c: a lit scene's lens (render3d/depth3d_lens.h), headless
 *
 * The shader's own sums (assets/shaders/engine_lens3d.glsl, compiled as C
 * here) held to known answers:
 *   - the BINS: black, nothing and not-a-number in bin 0, a stop five bins,
 *     the brightest in the last, each bin's middle back in its own bin;
 *   - the MEAN: one bin's pixels give that bin; nothing counted gives the
 *     key; a few per cent of very bright pixels (sparks, a bulb) and a deep
 *     shadow leave it where it was; a bin the window cuts counts for its part;
 *   - the TARGET: the mean brought to middle grey, held by the limits, the
 *     compensation added after;
 *   - ADAPTING: k steps of one tick land where one of k ticks does (the
 *     frame rate does not move it), each way with its own time.
 * The CPU side:
 *   - the CLOCK: the first frame and a clock gone back start at the target,
 *     a frame drawn twice in one tick adapts over none, a long gap is capped;
 *   - a zeroed lens is MANUAL at 0 EV; a 2D mark drawn in the scene layer
 *     after a lit pass with a strong lens (set or AUTO) keeps its colour.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_TICK_DT */
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lens.h"

/* GLSL's types and built-ins as C, then the shader's sums themselves. */
typedef unsigned int L3Uint;
#define L3_UINT L3Uint
#define L3_FLOAT(u) ((float)(u))
#define L3_INT(f) ((int)(f))
#define log2(v) log2f(v)
#define clamp(v, lo, hi) SDL_clamp(v, lo, hi)
/* The shader's functions' prototypes, as C asks for before a definition with external linkage. */
int lens3_bin(float lum);
float lens3_bin_log(int bin);
float lens3_mean_log(const L3Uint h[128]);
float lens3_target_ev(float mean_log, float ev, float ev_min, float ev_max);
float lens3_adapt(float now, float target, float keep_up, float keep_down);
#include "../assets/shaders/engine_lens3d.glsl"
#undef log2
#undef clamp

static bool near(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance;
}

static void test_bins(void)
{
    CHECK(LENS3_BINS == DEPTH3_LENS_BINS);
    CHECK(lens3_bin(0.0f) == 0 && lens3_bin(-1.0f) == 0 && lens3_bin(NAN) == 0);
    CHECK(lens3_bin(0.0002f) == 0);                    /* below 2^-12: too dark to count */
    CHECK(lens3_bin(0.000244140625f) == 1);            /* 2^-12: the first bin */
    CHECK(lens3_bin(1.0f) == 1 + 12 * 5);              /* twelve stops up, five bins a stop */
    CHECK(lens3_bin(2.0f) - lens3_bin(1.0f) == 5);
    CHECK(lens3_bin(1.0e30f) == LENS3_BINS - 1 && lens3_bin(INFINITY) == LENS3_BINS - 1);
    for (int b = 1; b < LENS3_BINS - 1; b++) CHECK(lens3_bin(exp2f(lens3_bin_log(b))) == b);
}

static void test_mean(void)
{
    static L3Uint h[LENS3_BINS];
    SDL_memset(h, 0, sizeof h);
    CHECK(lens3_mean_log(h) == LENS3_LOG_KEY);   /* nothing counted: as if at the key */
    h[0] = 1000;                                 /* black only (space): still nothing counted */
    CHECK(lens3_mean_log(h) == LENS3_LOG_KEY);
    const int grey = lens3_bin(0.25f);
    h[grey] = 10000;
    CHECK(near(lens3_mean_log(h), lens3_bin_log(grey), 1e-5f));
    /* A few per cent of sparks a thousand times as bright: under the top 5 %, not counted. */
    h[lens3_bin(250.0f)] = 400;
    CHECK(near(lens3_mean_log(h), lens3_bin_log(grey), 1e-5f));
    /* A deep shadow over a third of the picture: under the darkest 40 %, not counted. */
    h[lens3_bin(0.001f)] = 3000;
    CHECK(near(lens3_mean_log(h), lens3_bin_log(grey), 1e-5f));
    /* Half dark, half bright: the window [0.4, 0.95] takes a tenth of the dark and 0.45 of the bright. */
    SDL_memset(h, 0, sizeof h);
    const int dark = lens3_bin(0.01f), bright = lens3_bin(2.0f);
    h[dark] = 5000;
    h[bright] = 5000;
    const float want = (0.10f * lens3_bin_log(dark) + 0.45f * lens3_bin_log(bright)) / 0.55f;
    CHECK(near(lens3_mean_log(h), want, 1e-4f));
}

static void test_target(void)
{
    /* A mean at the key needs no change; one a stop brighter, a stop down. */
    CHECK(near(lens3_target_ev(LENS3_LOG_KEY, 0.0f, -4.0f, 6.0f), 0.0f, 1e-6f));
    CHECK(near(lens3_target_ev(LENS3_LOG_KEY + 1.0f, 0.0f, -4.0f, 6.0f), -1.0f, 1e-6f));
    /* A dark room ten stops under: held at the limit, the compensation added after it. */
    CHECK(near(lens3_target_ev(LENS3_LOG_KEY - 10.0f, 0.0f, -4.0f, 6.0f), 6.0f, 1e-6f));
    CHECK(near(lens3_target_ev(LENS3_LOG_KEY - 10.0f, 0.5f, -4.0f, 6.0f), 6.5f, 1e-6f));
    CHECK(near(lens3_target_ev(LENS3_LOG_KEY + 10.0f, -1.0f, -4.0f, 6.0f), -5.0f, 1e-6f));
    /* Never past +-15 stops, whatever the limits and the compensation: 2^15 fits a half float. */
    CHECK(lens3_target_ev(LENS3_LOG_KEY - 40.0f, 16.0f, -16.0f, 16.0f) == LENS3_EV_LIMIT);
    CHECK(lens3_target_ev(LENS3_LOG_KEY + 40.0f, -16.0f, -16.0f, 16.0f) == -LENS3_EV_LIMIT);
    CHECK(exp2f(LENS3_EV_LIMIT) < 65504.0f);
}

static void test_adapt(void)
{
    CHECK(depth3_lens_keep(0, 1.0f) == 1.0f);
    CHECK(depth3_lens_keep(5, 0.0f) == 0.0f && depth3_lens_keep(5, -1.0f) == 0.0f && depth3_lens_keep(5, NAN) == 0.0f);
    CHECK(near(depth3_lens_keep((Uint64)(1.0f / GAME_TICK_DT + 0.5f), 1.0f), expf(-1.0f), 1e-4f));
    /* k steps of one tick against one step of k ticks, rising (to_dark) and falling (to_light). */
    const float to_dark = DEPTH3_LENS_TO_DARK, to_light = DEPTH3_LENS_TO_LIGHT;
    for (int way = 0; way < 2; way++) {
        const float target = way == 0 ? 5.0f : -3.0f;
        float stepped = 0.0f;
        for (int k = 0; k < 37; k++) {
            stepped = lens3_adapt(stepped, target, depth3_lens_keep(1, to_dark), depth3_lens_keep(1, to_light));
        }
        const float once = lens3_adapt(0.0f, target, depth3_lens_keep(37, to_dark), depth3_lens_keep(37, to_light));
        CHECK(near(stepped, once, 1e-4f));
        const float tau = way == 0 ? to_dark : to_light;   /* the way decides which time */
        CHECK(near(once, target * (1.0f - expf(-37.0f * GAME_TICK_DT / tau)), 1e-4f));
    }
    CHECK(lens3_adapt(2.0f, 2.0f, 0.5f, 0.5f) == 2.0f);   /* at the target: stays */
}

static void test_clock(void)
{
    Depth3LensClock c = { 0 };
    Uint64 ticks = 99;
    CHECK(!depth3_lens_clock_step(&c, 100, &ticks) && ticks == 0 && c.primed);   /* the first frame: at the target */
    CHECK(depth3_lens_clock_step(&c, 103, &ticks) && ticks == 3);
    CHECK(depth3_lens_clock_step(&c, 103, &ticks) && ticks == 0);                 /* drawn twice in one tick */
    CHECK(!depth3_lens_clock_step(&c, 50, &ticks) && ticks == 0);                 /* gone back: a new run */
    CHECK(depth3_lens_clock_step(&c, 50 + 100000, &ticks) && ticks == DEPTH3_LENS_MAX_TICKS);
}

/* A 2D mark drawn in the scene layer after a lit pass with a strong lens
 * keeps its colour: the lens is the 3D picture's alone and leaves no state in
 * the renderer (headless, so what this shows is that no renderer-wide
 * exposure exists; the picture on the GPU is the exposure lab's). */
static void test_2d_untouched(void)
{
    static Vertex buffer[256];
    static Renderer r;
    static Depth3Vertex verts[64];
    static Depth3 d;
    const Color mark = { 0.3f, 0.6f, 0.9f, 1.0f };
    for (int auto_mode = 0; auto_mode < 2; auto_mode++) {
        renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
        (void)renderer_begin_frame(&r);
        depth3_begin_collect(&d, verts, SDL_arraysize(verts));
        Depth3Scene scene;
        depth3_scene_default(&scene);
        CHECK(scene.lens.exposure == DEPTH3_EXPOSURE_MANUAL && scene.lens.ev == 0.0f);   /* zeroed: as drawn */
        scene.lens = auto_mode ? depth3_lens_auto(60) : (Depth3Lens){ .ev = 8.0f };
        scene.lens.ev = 8.0f;
        REQUIRE(depth3_begin(&d, &r));
        depth3_end(&d, &r, &scene);
        renderer_rect(&r, vec2(100.0f, 100.0f), 20.0f, 20.0f, mark);
        const RendererStats st = renderer_stats(&r);
        REQUIRE(st.vertices >= 6);
        for (Uint32 i = st.vertices - 6; i < st.vertices; i++) {
            CHECK(buffer[i].r == mark.r && buffer[i].g == mark.g && buffer[i].b == mark.b && buffer[i].a == mark.a);
        }
        depth3_shutdown(&d);
        renderer_end_frame(&r);
    }
    const Depth3Lens metering = depth3_lens_auto(120);
    CHECK(metering.exposure == DEPTH3_EXPOSURE_AUTO && metering.ev == 0.0f && metering.ev_min == DEPTH3_LENS_EV_MIN &&
          metering.ev_max == DEPTH3_LENS_EV_MAX && metering.tick == 120);
}

int main(void)
{
    printf("test_depth3d_lens\n");
    test_bins();
    test_mean();
    test_target();
    test_adapt();
    test_clock();
    test_2d_untouched();
    return test_finish();
}
