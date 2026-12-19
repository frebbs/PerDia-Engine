/* =============================================================================
 * tests/test_depth3d_glow.c: the lens's own glow (render3d/depth3d_lens.h,
 * render3d/depth3d_glow.c), headless
 *
 * The shader's own weights (assets/shaders/engine_lens3d_glow.glsl, compiled
 * as C here) held to known answers:
 *   - the DOWN filter's 13 taps and its five groups each add up to 1, and
 *     the taps are the groups' quarters; the UP tent adds up to 1; the
 *     levels' shares add up to 1 for any spread and number of levels; the
 *     firefly weight is 1 for black and a half at 1.
 * Then the whole chain run on the CPU with those weights (a bilinear
 * sampler clamped at the edges, as the GPU's), on one channel:
 *   - ENERGY: a smooth picture's total light is the same after the glow is
 *     mixed in, to a thousandth (the mix moves light, never makes it);
 *   - a SPIKE (a bright 2 x 2 centred on a corner every level shares)
 *     spreads symmetrically, left as right and up as down, never brighter
 *     than it was, never below 0, and nothing beyond the chain's reach;
 *   - FIREFLIES: the weighting leaves an even picture exactly as the plain
 *     filter does, and gives a lone spike less to the glow;
 * and the engine's side:
 *   - the chain's SIZES and BYTES for a 1920 x 1080 picture and small ones;
 *   - the HAND-OVER: the lit picture goes into the 2D batch as a run of
 *     RENDER_KIND_OWN_GLOW for NONE and LENS, of the kind in force for the
 *     renderer's glow, and 2D drawn after it is of the kind it was and keeps
 *     its colours exactly.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>
#include <stdlib.h>   /* abs */
#include <SDL3/SDL.h>
#include "render/layer.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_glow_internal.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_lens.h"

/* GLSL's built-ins as C, then the shader's sums themselves. */
#define G3_FLOAT(i) ((float)(i))
#define pow(a, b) powf(a, b)
/* The shader's functions' prototypes, as C asks for before a definition with external linkage. */
float glow3_group_weight(int group);
float glow3_tap_weight(int x, int y);
float glow3_karis(float luma);
float glow3_tent_weight(int x, int y);
float glow3_level_weight(int level, int levels, float spread);
float glow3_mix(float picture, float glow, float share);
#include "../assets/shaders/engine_lens3d_glow.glsl"
#undef pow

static bool near(float a, float b, float tolerance)
{
    return SDL_fabsf(a - b) <= tolerance;
}

static void test_weights(void)
{
    CHECK(GLOW3_LEVELS == DEPTH3_GLOW_LEVELS);
    float taps = 0.0f;
    int count = 0;
    for (int y = -3; y <= 3; y++) {
        for (int x = -3; x <= 3; x++) {
            taps += glow3_tap_weight(x, y);
            count += glow3_tap_weight(x, y) > 0.0f;
        }
    }
    CHECK(count == 13 && near(taps, 1.0f, 1e-6f));
    float groups = 0.0f;
    for (int g = 0; g < 5; g++) groups += glow3_group_weight(g);
    CHECK(near(groups, 1.0f, 1e-6f));
    /* The taps are the groups' quarters: the middle tap is in all four corner groups, an edge one in two. */
    CHECK(glow3_tap_weight(1, 1) == glow3_group_weight(0) * 0.25f);
    CHECK(glow3_tap_weight(0, 0) == 4.0f * glow3_group_weight(1) * 0.25f);
    CHECK(glow3_tap_weight(2, 0) == 2.0f * glow3_group_weight(1) * 0.25f);
    CHECK(glow3_tap_weight(-2, 2) == glow3_group_weight(4) * 0.25f);
    float tent = 0.0f;
    for (int y = -2; y <= 2; y++) {
        for (int x = -2; x <= 2; x++) tent += glow3_tent_weight(x, y);
    }
    CHECK(near(tent, 1.0f, 1e-6f) && glow3_tent_weight(0, 0) == 0.25f && glow3_tent_weight(2, 0) == 0.0f);
    static const float SPREADS[4] = { 0.0f, 0.5f, 0.7f, 0.95f };
    for (int levels = 1; levels <= GLOW3_LEVELS; levels++) {
        for (int k = 0; k < 4; k++) {
            float sum = 0.0f;
            for (int i = 0; i < levels; i++) sum += glow3_level_weight(i, levels, SPREADS[k]);
            CHECK(near(sum, 1.0f, 1e-5f));
        }
    }
    CHECK(glow3_level_weight(0, 6, 0.0f) == 1.0f && glow3_level_weight(1, 6, 0.0f) == 0.0f);   /* no spread: a rim only */
    CHECK(glow3_karis(0.0f) == 1.0f && glow3_karis(1.0f) == 0.5f && glow3_karis(-3.0f) == 1.0f);
    CHECK(glow3_mix(2.0f, 2.0f, 0.3f) == 2.0f && glow3_mix(1.0f, 0.0f, 0.25f) == 0.75f);
}

/* ---- The chain on the CPU ------------------------------------------------------ */

enum { SIDE = 128, CPU_LEVELS = 3 };

/* One channel of a picture, 'w' x 'h' pixels, row by row. */
typedef struct Img {
    int   w, h;
    float px[SIDE * SIDE];
} Img;

/* The pixel (x, y), clamped into the picture (CLAMP_TO_EDGE). */
static float at(const Img *m, int x, int y)
{
    return m->px[SDL_clamp(y, 0, m->h - 1) * m->w + SDL_clamp(x, 0, m->w - 1)];
}

/* A bilinear sample at (u, v) in pixels (pixel i's centre at i + 0.5), as the GPU's linear sampler. */
static float sample(const Img *m, float u, float v)
{
    const float x = u - 0.5f, y = v - 0.5f;
    const int x0 = (int)floorf(x), y0 = (int)floorf(y);
    const float fx = x - (float)x0, fy = y - (float)y0;
    const float top = at(m, x0, y0) * (1.0f - fx) + at(m, x0 + 1, y0) * fx;
    const float bottom = at(m, x0, y0 + 1) * (1.0f - fx) + at(m, x0 + 1, y0 + 1) * fx;
    return top * (1.0f - fy) + bottom * fy;
}

/* engine_lens3d_glow_down.frag on one channel: 'dst' (half of 'src') from 'src', fireflies weighted if 'karis'. */
static void down(const Img *src, Img *dst, bool karis)
{
    static const int GX[5][4][2] = {
        { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } },   /* the middle group */
        { { -2, -2 }, { 0, -2 }, { -2, 0 }, { 0, 0 } },   /* the corners */
        { { 0, -2 }, { 2, -2 }, { 0, 0 }, { 2, 0 } },
        { { -2, 0 }, { 0, 0 }, { -2, 2 }, { 0, 2 } },
        { { 0, 0 }, { 2, 0 }, { 0, 2 }, { 2, 2 } },
    };
    dst->w = src->w / 2;
    dst->h = src->h / 2;
    for (int y = 0; y < dst->h; y++) {
        for (int x = 0; x < dst->w; x++) {
            const float cu = 2.0f * ((float)x + 0.5f), cv = 2.0f * ((float)y + 0.5f);   /* its centre in src's pixels */
            float sum = 0.0f, weight = 0.0f;
            for (int g = 0; g < 5; g++) {
                float group = 0.0f;
                for (int t = 0; t < 4; t++) group += sample(src, cu + (float)GX[g][t][0], cv + (float)GX[g][t][1]) * 0.25f;
                float w = glow3_group_weight(g);
                if (karis) w *= glow3_karis(group);
                sum += group * w;
                weight += w;
            }
            dst->px[y * dst->w + x] = sum / weight;
        }
    }
}

/* engine_lens3d_glow_up.frag with its blend: 'big' = big x (1 - z) + tent(small) x z. */
static void up(const Img *small, Img *big, float z)
{
    for (int y = 0; y < big->h; y++) {
        for (int x = 0; x < big->w; x++) {
            const float u = ((float)x + 0.5f) * (float)small->w / (float)big->w;
            const float v = ((float)y + 0.5f) * (float)small->h / (float)big->h;
            float tent = 0.0f;
            for (int ty = -1; ty <= 1; ty++) {
                for (int tx = -1; tx <= 1; tx++) tent += sample(small, u + (float)tx, v + (float)ty) * glow3_tent_weight(tx, ty);
            }
            float *p = &big->px[y * big->w + x];
            *p = glow3_mix(*p, tent, z);
        }
    }
}

/* The whole glow over 'm' (in place), CPU_LEVELS levels, as depth3_glow_run records it. */
static void glow(Img *m, float share, float spread, bool karis)
{
    static Img level[CPU_LEVELS];
    const Img *src = m;
    for (int i = 0; i < CPU_LEVELS; i++) {
        down(src, &level[i], karis && i == 0);
        src = &level[i];
    }
    for (int i = CPU_LEVELS - 1; i > 0; i--) up(&level[i], &level[i - 1], spread);
    up(&level[0], m, share);
}

static double total(const Img *m)
{
    double sum = 0.0;
    for (int i = 0; i < m->w * m->h; i++) sum += m->px[i];
    return sum;
}

static void test_energy(void)
{
    static Img m;
    m.w = m.h = SIDE;
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {   /* two soft lamps and a dim wash, black near the edges */
            const float a = expf(-((float)((x - 50) * (x - 50) + (y - 60) * (y - 60))) / 60.0f) * 20.0f;
            const float b = expf(-((float)((x - 80) * (x - 80) + (y - 70) * (y - 70))) / 200.0f) * 3.0f;
            const float wash = (x > 24 && x < 104 && y > 24 && y < 104) ? 0.2f : 0.0f;
            m.px[y * SIDE + x] = a + b + wash;
        }
    }
    const double before = total(&m);
    glow(&m, 0.3f, 0.7f, false);
    CHECK(SDL_fabs(total(&m) - before) <= before * 1e-3);
    glow(&m, 1.0f, 0.95f, false);   /* all of it the glow: still the same light */
    CHECK(SDL_fabs(total(&m) - before) <= before * 1e-3);
}

static void test_spike(void)
{
    static Img m, plain;
    m.w = m.h = SIDE;
    SDL_memset(m.px, 0, sizeof m.px);
    for (int y = 63; y <= 64; y++) {
        for (int x = 63; x <= 64; x++) m.px[y * SIDE + x] = 100.0f;   /* centred on the corner at (64, 64) */
    }
    const double before = total(&m);
    glow(&m, 0.5f, 0.8f, false);
    CHECK(SDL_fabs(total(&m) - before) <= before * 1e-4);
    float most = 0.0f, least = 0.0f;
    /* How far the chain reaches, in the picture's pixels: each step down reaches 3 of its source pixels from
     * a pixel's middle, each step up 1.5 of its smaller level's, plus a pixel for the bilinear taps. */
    float reach = 0.0f;
    for (int i = 0; i < CPU_LEVELS; i++) reach += 3.0f * (float)(1 << i) + 1.5f * (float)(1 << (i + 1)) + 1.0f;
    bool symmetric = true, outside = true;
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            const float v = m.px[y * SIDE + x];
            most = SDL_max(most, v);
            least = SDL_min(least, v);
            symmetric = symmetric && near(v, m.px[y * SIDE + (SIDE - 1 - x)], 1e-4f) && near(v, m.px[(SIDE - 1 - y) * SIDE + x], 1e-4f);
            const float dx = (float)x + 0.5f - 64.0f, dy = (float)y + 0.5f - 64.0f;
            if (SDL_fabsf(dx) > reach || SDL_fabsf(dy) > reach) outside = outside && v == 0.0f;
        }
    }
    CHECK(symmetric && outside && least >= 0.0f && most <= 100.0f && most >= 50.0f);   /* the spike keeps half itself */
    CHECK(reach < 60.0f);   /* the test's picture holds the whole reach */

    /* Fireflies: an even picture, weighted or not, is the same; a lone spike gives the glow less. */
    static Img even, even_k, lone, lone_k;
    even.w = even.h = SIDE;
    for (int i = 0; i < SIDE * SIDE; i++) even.px[i] = 4.0f;
    down(&even, &even_k, true);
    down(&even, &plain, false);
    bool same = true;
    for (int i = 0; i < plain.w * plain.h; i++) same = same && near(plain.px[i], 4.0f, 1e-5f) && plain.px[i] == even_k.px[i];
    CHECK(same);
    lone.w = lone.h = SIDE;
    SDL_memset(lone.px, 0, sizeof lone.px);
    lone.px[64 * SIDE + 64] = 1000.0f;
    down(&lone, &lone_k, true);
    down(&lone, &plain, false);
    CHECK(total(&lone_k) < total(&plain) * 0.5 && total(&lone_k) > 0.0);
}

static void test_sizes(void)
{
    Uint32 w[DEPTH3_GLOW_LEVELS], h[DEPTH3_GLOW_LEVELS];
    CHECK(depth3_glow_sizes(1920, 1080, w, h) == 6);
    CHECK(w[0] == 960 && h[0] == 540 && w[5] == 30 && h[5] == 16);
    CHECK(depth3_glow_bytes(1920, 1080) == 5527200u);   /* 690 900 pixels of 8 bytes: a third of the picture's 16.6 MB */
    CHECK(depth3_glow_bytes(3840, 2160) == 22112160u);   /* 4K: 2 764 020 pixels (sizes round down: not quite 4 x) */
    CHECK(depth3_glow_sizes(16, 16, w, h) == 1 && w[0] == 8);
    CHECK(depth3_glow_sizes(15, 1000, w, h) == 0 && depth3_glow_bytes(15, 1000) == 0);
}

/* The hand-over on a pass with no GPU: the sprite's run's kind and the 2D after it. */
static void test_hand_over(void)
{
    static Vertex buffer[256];
    static Renderer r;
    static Depth3 d;   /* zeroed: no GPU (neither the metering nor the glow is run) */
    static int stand_in;   /* the picture: a collecting batch only keys its runs by the pointer, never reads it */
    d.color = (SDL_GPUTexture *)(void *)&stand_in;
    d.width = 64;
    d.height = 36;
    const Color mark = { 0.3f, 0.6f, 0.9f, 1.0f };
    static const int GLOWS[3] = { DEPTH3_GLOW_RENDERER, DEPTH3_GLOW_NONE, DEPTH3_GLOW_LENS };
    for (int k = 0; k < 3; k++) {
        renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
        (void)renderer_begin_frame(&r);
        renderer_rect(&r, vec2(10.0f, 10.0f), 4.0f, 4.0f, mark);   /* a run before, so the picture's is a new one */
        Depth3Lens lens = depth3_lens_glow((Depth3Lens){ .ev = 1.0f });
        lens.glow = GLOWS[k];
        depth3_lens_hand_over(&d, &r, NULL, &lens);
        const Uint32 picture_run = r.run_count - 1;
        renderer_rect(&r, vec2(100.0f, 100.0f), 20.0f, 20.0f, mark);
        const RendererStats st = renderer_stats(&r);
        REQUIRE(st.vertices >= 12 && r.run_count >= 2);
        const RenderKind want = GLOWS[k] == DEPTH3_GLOW_RENDERER ? RENDER_KIND_PLAIN : RENDER_KIND_OWN_GLOW;
        CHECK(renderer_run_kind(&r, picture_run) == want);
        CHECK(buffer[st.vertices - 7].r == 2.0f);   /* the sprite's last vertex: tinted by the set exposure, 2^1 */
        CHECK(renderer_run_kind(&r, r.run_count - 1) == RENDER_KIND_PLAIN);
        for (Uint32 i = st.vertices - 6; i < st.vertices; i++) {
            CHECK(buffer[i].r == mark.r && buffer[i].g == mark.g && buffer[i].b == mark.b && buffer[i].a == mark.a);
        }
        renderer_end_frame(&r);
    }
    /* A kind in force before the hand-over is put back after it. */
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    (void)renderer_begin_frame(&r);
    (void)renderer_set_kind(&r, RENDER_KIND_CORNER);
    const Depth3Lens none = { .glow = DEPTH3_GLOW_NONE };
    depth3_lens_hand_over(&d, &r, NULL, &none);
    CHECK(renderer_set_kind(&r, RENDER_KIND_PLAIN) == RENDER_KIND_CORNER);
    renderer_end_frame(&r);
    /* The defaults: a zeroed lens has the renderer's glow; depth3_lens_glow keeps the exposure. */
    const Depth3Lens zero = { 0 }, auto_glow = depth3_lens_glow(depth3_lens_auto(5));
    CHECK(zero.glow == DEPTH3_GLOW_RENDERER && depth3_lens_auto(5).glow == DEPTH3_GLOW_RENDERER);
    CHECK(auto_glow.glow == DEPTH3_GLOW_LENS && auto_glow.exposure == DEPTH3_EXPOSURE_AUTO && auto_glow.tick == 5 &&
          auto_glow.glow_share == DEPTH3_LENS_GLOW_SHARE && auto_glow.glow_spread == DEPTH3_LENS_GLOW_SPREAD);
}

int main(void)
{
    printf("test_depth3d_glow\n");
    test_weights();
    test_energy();
    test_spike();
    test_sizes();
    test_hand_over();
    return test_finish();
}
