/* =============================================================================
 * tests/test_helpers.c: the small shared helpers, with no window
 *
 * core/hash.h, core/noise.h, the easing helpers in core/math.h,
 * physics/wrap.h, the circles in render/neon.h, render/color.h, the large
 * HUD and share bars in ui/hud.h, the special-slot calls in ui/inventory.h
 * and render/backdrop_lights.h; a body (not a point) finding its way
 * through a maze (physics/flow.h, physics/tilemap.h: test_physics.c has
 * the rest of them, and is at its size limit); and the parts of
 * core/snap.h that need no GPU (the recorder's frame rate, waiting for a
 * game's moment); the benchmark's GPU numbers and the line it prints of
 * them (core/bench.h: test_systems.c has its histogram, and is at its size
 * limit); who gets "back" in play (states/play_back.h: play_takes_back,
 * and app_wants_back's default). The performance tools (pacing, the overlay's summary, the GPU
 * ledger, the heap count) are in test_perf.c.
 *
 * These helpers were MOVED into the engine from the games, which must get
 * exactly the numbers they had (their replays and pictures depend on it).
 * So most tests here keep a copy of a game's original code, word for word,
 * and check that the engine's version gives the same bits: the same floats
 * (==, not "close"), the same vertices (memcmp of what a collecting
 * renderer gathered, render/renderer.h).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/bench.h"
#include "core/heapcount.h"
#include "core/hash.h"
#include "core/math.h"
#include "core/noise.h"
#include "core/snap.h"
#include "physics/flow.h"
#include "physics/tilemap.h"
#include "physics/wrap.h"
#include "render/backdrop_lights.h"
#include "render/color.h"
#include "render/gpu_ledger.h"
#include "render/neon.h"
#include "render/parallax.h"
#include "core/app.h"          /* app_wants_back */
#include "game/game_info.h"   /* GAME_WANTS_BACK, if the game names it */
#include "states/play_back.h"
#include "render/renderer.h"
#include "ui/hud.h"
#include "ui/inventory.h"

/* ---- copies of the games' originals -------------------------------------- */

/* The example games' backdrop hash. */
static float orig_hash01(Uint32 i, Uint32 k)
{
    Uint32 h = i * 0x9E3779B1u ^ (k + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (float)(h & 0xFFFFFFu) / (float)0x1000000u;
}

/* A starfield's hash ("lowbias32"). */
static Uint32 orig_hash_u32(Uint32 x)
{
    x ^= x >> 16;  x *= 0x7feb352dU;
    x ^= x >> 15;  x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

/* A land's noise, with a fixed grid of 256. */
enum { ORIG_CELLS = 256 };

static float orig_lattice(Uint64 seed, int octave, int i, int j)
{
    Uint64 h = seed ^ 0x9E3779B97F4A7C15ull;
    h ^= (Uint64)(Uint32)octave * 0xBF58476D1CE4E5B9ull;
    h ^= (Uint64)(Uint32)i * 0x94D049BB133111EBull;
    h ^= (Uint64)(Uint32)j * 0xD6E8FEB86659FD93ull;
    h ^= h >> 31; h *= 0x7FB5D329728EA185ull;
    h ^= h >> 27; h *= 0x81DADEF4BC2DD44Dull;
    h ^= h >> 33;
    return (float)(h >> 40) / (float)(1ull << 24);
}

static float orig_smooth(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

static float orig_octave_value(Uint64 seed, int octave, int period, int i, int j)
{
    const int cells = ORIG_CELLS / period;
    const int li = i / period, lj = j / period;
    const float fx = orig_smooth((float)(i % period) / (float)period);
    const float fz = orig_smooth((float)(j % period) / (float)period);
    const float a = orig_lattice(seed, octave, li, lj);
    const float b = orig_lattice(seed, octave, (li + 1) % cells, lj);
    const float c = orig_lattice(seed, octave, li, (lj + 1) % cells);
    const float d = orig_lattice(seed, octave, (li + 1) % cells, (lj + 1) % cells);
    const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
    return top + (bottom - top) * fz;
}

static int orig_power_of_two_below(int n)
{
    int p = 1;
    while (p * 2 <= n && p * 2 <= ORIG_CELLS) p *= 2;
    return p;
}

/* The fixed-grid noise() with its tuning numbers as arguments. */
static float orig_noise(Uint64 seed, int octaves, int base_period, float roughness, int i, int j)
{
    int period = orig_power_of_two_below(base_period);
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
    for (int o = 0; o < octaves && period >= 1; o++) {
        sum += orig_octave_value(seed, o, period, i, j) * amplitude;
        total += amplitude;
        amplitude *= roughness;
        period /= 2;
    }
    return total > 0.0f ? sum / total : 0.0f;
}

static int orig_land_wrap(int i) { return i & (ORIG_CELLS - 1); }
static int orig_land_delta(int a, int b) { return orig_land_wrap(b - a + ORIG_CELLS / 2) - ORIG_CELLS / 2; }

static float orig_land_noise(Uint64 seed, int salt, int period, int i, int j)
{
    return orig_octave_value(seed, salt, orig_power_of_two_below(period), orig_land_wrap(i), orig_land_wrap(j));
}

/* ---- hashes and noise ------------------------------------------------------- */

static void test_hashes(void)
{
    for (Uint32 i = 0; i < 3000; i += 7) {
        for (Uint32 k = 0; k < 9; k++) {
            CHECK(hash_01(i, k) == orig_hash01(i, k));
            CHECK(parallax_hash01(i, k) == hash_01(i, k));   /* the old name gives the same number */
        }
        CHECK(hash_mix_u32(i * 2654435761u) == orig_hash_u32(i * 2654435761u));
        CHECK(hash_mix01(i) == (float)(orig_hash_u32(i) & 0xFFFFFFu) / (float)0x1000000);
        CHECK(hash_mix01(i) >= 0.0f && hash_mix01(i) < 1.0f);
    }
    const Uint64 seeds[3] = { 1u, 0xDEADBEEFCAFEull, 987654321ull };
    for (int s = 0; s < 3; s++) {
        for (int i = -40; i < 300; i += 13) {
            for (int j = -40; j < 300; j += 17) {
                CHECK(hash_lattice01(seeds[s], s * 3, i, j) == orig_lattice(seeds[s], s * 3, i, j));
                CHECK(hash_lattice01(seeds[s], 1, i, j) >= 0.0f && hash_lattice01(seeds[s], 1, i, j) < 1.0f);
            }
        }
    }
    /* Neighbours are unrelated: a hash is not a gentle slope. */
    CHECK(hash_01(7u, 3u) != hash_01(8u, 3u) && hash_mix_u32(1u) != hash_mix_u32(2u));
}

static void test_noise(void)
{
    /* A land of 256 corners, several worlds' numbers (octaves, base period, roughness). */
    const struct { Uint64 seed; int octaves, period; float rough; } cases[] = {
        { 1u, 5, 64, 0.5f }, { 42u, 6, 48, 0.55f }, { 0x1234567890ull, 4, 100, 0.45f }, { 7u, 7, 300, 0.6f },
    };
    for (size_t c = 0; c < SDL_arraysize(cases); c++) {
        for (int j = 0; j < ORIG_CELLS; j += 3) {
            for (int i = 0; i < ORIG_CELLS; i += 5) {
                const float want = orig_noise(cases[c].seed, cases[c].octaves, cases[c].period, cases[c].rough, i, j);
                CHECK(noise_wrap_fractal(cases[c].seed, cases[c].octaves, cases[c].period, cases[c].rough, ORIG_CELLS, i, j) == want);
            }
        }
        /* land_noise: any corner, negative and past the edge too. */
        for (int i = -300; i < 600; i += 37) {
            CHECK(noise_wrap(cases[c].seed, 9, cases[c].period, ORIG_CELLS, i, i * 3 - 50) == orig_land_noise(cases[c].seed, 9, cases[c].period, i, i * 3 - 50));
        }
    }
    CHECK(noise_power_of_two_below(48, 256) == 32 && noise_power_of_two_below(0, 256) == 1 && noise_power_of_two_below(5000, 256) == 256);
    /* Another grid size: it wraps seamlessly (corner i and i + size are one corner) and stays in 0..1. */
    for (int i = 0; i < 64; i++) {
        const float v = noise_wrap(99u, 0, 16, 64, i, 5);
        CHECK(v == noise_wrap(99u, 0, 16, 64, i + 64, 5 - 64) && v >= 0.0f && v <= 1.0f);
        const float f = noise_wrap_fractal(99u, 4, 32, 0.5f, 64, i, 63 - i);
        CHECK(f >= 0.0f && f <= 1.0f);
    }
    CHECK(noise_wrap_fractal(3u, 0, 32, 0.5f, 64, 1, 1) == 0.0f);   /* no octaves: nothing */
}

/* ---- easing and wrapping ---------------------------------------------------- */

static void test_easing(void)
{
    CHECK(smoothstepf(0.0f) == 0.0f && smoothstepf(1.0f) == 1.0f && smoothstepf(0.5f) == 0.5f);
    for (int i = 0; i <= 100; i++) {
        const float t = (float)i / 100.0f;
        CHECK(smoothstepf(t) == t * t * (3.0f - 2.0f * t));   /* the form written out by hand before */
    }
    CHECK(approachf(0.0f, 10.0f, 3.0f) == 3.0f && approachf(9.0f, 10.0f, 3.0f) == 10.0f);
    CHECK(approachf(10.0f, 0.0f, 4.0f) == 6.0f && approachf(1.0f, 0.0f, 4.0f) == 0.0f && approachf(5.0f, 5.0f, 1.0f) == 5.0f);
    const float rate = 6.5f, dt = 1.0f / 60.0f;
    CHECK(ease_share(rate, dt) == 1.0f - SDL_expf(-rate * dt));
    CHECK(ease_share(0.0f, dt) == 0.0f && ease_share(rate, dt) > 0.0f && ease_share(rate, dt) < 1.0f);
}

static void test_wrap(void)
{
    const float size = 1000.0f;
    CHECK(wrap_floor(1250.0f, size) == 250.0f && wrap_floor(-250.0f, size) == 750.0f && wrap_floor(-3250.0f, size) == 750.0f);
    float pos = 1010.0f, prev = 995.0f;
    wrap_once(&pos, &prev, size);
    CHECK(pos == 10.0f && prev == -5.0f);   /* last tick's place moves with it: no streak across the world */
    pos = -4.0f; prev = 3.0f;
    wrap_once(&pos, &prev, size);
    CHECK(pos == 996.0f && prev == 1003.0f);
    /* The short way round, across the edge. */
    CHECK(wrap_delta_round(990.0f, 10.0f, size) == 20.0f && wrap_delta_round(10.0f, 990.0f, size) == -20.0f);
    CHECK(wrap_delta_fmod(990.0f, 10.0f, size) == 20.0f && wrap_delta_fmod(10.0f, 990.0f, size) == -20.0f);
    /* Far apart: the round form is right, the fmod form goes wrong beyond -1.5 widths (its known limit). */
    CHECK(wrap_delta_round(2500.0f, 10.0f, size) == 10.0f - 2500.0f + 3.0f * size - size);
    CHECK(wrap_delta_fmod(2500.0f, 10.0f, size) != wrap_delta_round(2500.0f, 10.0f, size));
    /* The nearest copy, both ways (the same copy; equal here, where nothing rounds). */
    CHECK(wrap_near_round(10.0f, 990.0f, size) == 1010.0f && wrap_shift_round(10.0f, 990.0f, size) == 1010.0f);
    CHECK(wrap_near_round(500.0f, 400.0f, size) == 500.0f && wrap_shift_round(-1500.0f, 400.0f, size) == 500.0f);
    const Vec3 p = vec3(5.0f, 77.0f, 995.0f), eye = vec3(990.0f, 10.0f, 3.0f);
    const Vec3 a = wrap_near_round_xz(p, eye, size), b = wrap_shift_round_xz(p, eye, size);
    CHECK(a.x == 1005.0f && a.z == -5.0f && a.y == eye.y + (p.y - eye.y));
    CHECK(b.x == 1005.0f && b.z == -5.0f && b.y == 77.0f);
    CHECK(wrap_share(250.0f, size) == 0.25f);
    /* Whole numbers on a power-of-two grid: the fixed grid's land_wrap and land_delta. */
    for (int i = -600; i < 600; i += 7) {
        CHECK(wrap_int_pow2(i, ORIG_CELLS) == orig_land_wrap(i));
        CHECK(wrap_int_delta_pow2(i, 37, ORIG_CELLS) == orig_land_delta(i, 37));
    }
    CHECK(wrap_int_delta_pow2(250, 3, 256) == 9 && wrap_int_delta_pow2(3, 250, 256) == -9);
}

/* ---- drawing: copies of the games' circles and bars ------------------------- */

static Renderer g_r;                        /* static: a Renderer is big */
static Vertex g_want[8192], g_got[8192];    /* the test owns these; the renderer borrows them */

static void collect(Vertex *buffer)
{
    renderer_begin_collect(&g_r, buffer, 8192u);
}

/* True if the two batches collected so far hold the same vertices, bit for bit. */
static bool same_batch(Uint32 want_count, Uint32 got_count)
{
    return want_count == got_count && want_count > 0 && SDL_memcmp(g_want, g_got, (size_t)want_count * sizeof g_want[0]) == 0;
}

static Uint32 collected(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

/* A pickup ring (24 pieces) and a lock ring (16). */
static void orig_pickup_ring(Renderer *r, Vec2 c, float radius, Color col)
{
    enum { SEGMENTS = 24 };
    for (int i = 0; i < SEGMENTS; i++) {
        float a0 = (float)i / (float)SEGMENTS * 2.0f * SDL_PI_F;
        float a1 = (float)(i + 1) / (float)SEGMENTS * 2.0f * SDL_PI_F;
        neon_line(r, vec2(c.x + SDL_cosf(a0) * radius, c.y + SDL_sinf(a0) * radius),
                     vec2(c.x + SDL_cosf(a1) * radius, c.y + SDL_sinf(a1) * radius), 2.0f, col);
    }
}

static void orig_lock_ring(Renderer *r, Vec2 s, float radius, float width, Color c)
{
    enum { SIDES = 16 };
    for (int k = 0; k < SIDES; k++) {
        const float a0 = (float)k * 2.0f * SDL_PI_F / (float)SIDES, a1 = (float)(k + 1) * 2.0f * SDL_PI_F / (float)SIDES;
        neon_line(r, vec2(s.x + SDL_cosf(a0) * radius, s.y + SDL_sinf(a0) * radius),
                  vec2(s.x + SDL_cosf(a1) * radius, s.y + SDL_sinf(a1) * radius), width, c);
    }
}

/* The orbit example's radar ring (renderer_line, not neon). */
static void orig_orbit_ring(Renderer *r, Vec2 c, float radius, int n, float width, Color color)
{
    for (int k = 0; k < n; k++) {
        const float a0 = (float)k / (float)n * 2.0f * SDL_PI_F, a1 = (float)(k + 1) / (float)n * 2.0f * SDL_PI_F;
        renderer_line(r, vec2(c.x + radius * SDL_cosf(a0), c.y + radius * SDL_sinf(a0)), vec2(c.x + radius * SDL_cosf(a1), c.y + radius * SDL_sinf(a1)), width, color);
    }
}

/* A bead (an n-gon) and a combo timer (a ring of 40 pieces). */
static void orig_bead_ngon(Renderer *r, Vec2 c, float radius, int n, float turn, float width, Color color)
{
    Vec2 pts[12];
    n = SDL_clamp(n, 3, 12);
    for (int i = 0; i < n; i++) {
        float a = turn + (float)i * 2.0f * SDL_PI_F / (float)n;
        pts[i] = vec2(SDL_cosf(a) * radius, SDL_sinf(a) * radius);
    }
    neon_poly(r, pts, n, c, width, color);
}

static void orig_timer_arc(Renderer *r, Vec2 c, float radius, float fraction, Color color)
{
    enum { PIECES = 40 };
    int n = (int)((float)PIECES * SDL_clamp(fraction, 0.0f, 1.0f) + 0.5f);
    Vec2 last = vec2(c.x, c.y - radius);
    for (int i = 1; i <= n; i++) {
        float a = (float)i / (float)PIECES * 2.0f * SDL_PI_F;
        Vec2 next = vec2(c.x + SDL_sinf(a) * radius, c.y - SDL_cosf(a) * radius);
        neon_line(r, last, next, 2.5f, color);
        last = next;
    }
}

/* A blast (a dome or a ring, 20 pieces a half). */
static void orig_blast_dome(Renderer *r, Vec2 c, float radius, float width, Color color, bool full)
{
    enum { SEGMENTS = 20 };
    int steps = full ? 2 * SEGMENTS : SEGMENTS;
    Vec2 prev = vec2(c.x - radius, c.y);
    for (int i = 1; i <= steps; i++) {
        float a = SDL_PI_F * (float)i / (float)SEGMENTS;
        Vec2 p = vec2(c.x - radius * SDL_cosf(a), c.y - radius * SDL_sinf(a));
        neon_line(r, prev, p, width, color);
        prev = p;
    }
}

static void test_circles(void)
{
    const Color col = { 0.3f, 0.9f, 1.0f, 1.0f };
    const Vec2 c = vec2(812.25f, 333.5f);
    Uint32 n_want = 0;
#define SAME_DRAWING(original, engine) do { collect(g_want); original; n_want = collected(); \
                                            collect(g_got); engine; CHECK(same_batch(n_want, collected())); } while (0)
    SAME_DRAWING(orig_pickup_ring(&g_r, c, 37.3f, col), neon_ring(&g_r, c, 37.3f, 24, 2.0f, col));
    SAME_DRAWING(orig_lock_ring(&g_r, c, 14.0f, 1.7f, col), neon_ring(&g_r, c, 14.0f, 16, 1.7f, col));
    SAME_DRAWING(orig_orbit_ring(&g_r, c, 120.0f, 40, 1.5f, col), neon_ring_plain(&g_r, c, 120.0f, 40, 1.5f, col));
    SAME_DRAWING(orig_orbit_ring(&g_r, c, 12.0f, 16, 2.0f, col), neon_ring_plain(&g_r, c, 12.0f, 16, 2.0f, col));
    for (int n = 3; n <= 12; n++) {
        SAME_DRAWING(orig_bead_ngon(&g_r, c, 21.5f, n, 0.37f * (float)n, 2.2f, col), neon_ngon(&g_r, c, 21.5f, n, 0.37f * (float)n, 2.2f, col));
    }
    for (int k = 1; k <= 10; k++) {
        const float f = (float)k * 0.1f - 0.03f;
        SAME_DRAWING(orig_timer_arc(&g_r, c, 44.0f, f, col), neon_arc(&g_r, c, 44.0f, f, 40, 2.5f, col));
    }
    SAME_DRAWING(orig_blast_dome(&g_r, c, 60.0f, 3.0f, col, false), neon_dome(&g_r, c, 60.0f, 20, 3.0f, col, false));
    SAME_DRAWING(orig_blast_dome(&g_r, c, 60.0f, 3.0f, col, true), neon_dome(&g_r, c, 60.0f, 20, 3.0f, col, true));
    /* A ring of n pieces is n lines; an empty arc draws nothing. */
    collect(g_got);
    neon_ring(&g_r, c, 10.0f, 8, 1.0f, col);
    const Uint32 eight = collected();
    collect(g_got);
    neon_ring(&g_r, c, 10.0f, 16, 1.0f, col);
    CHECK(eight > 0 && collected() == 2u * eight);
    collect(g_got);
    neon_arc(&g_r, c, 10.0f, 0.0f, 40, 1.0f, col);
    CHECK(collected() == 0);
    /* Colours: the ends, and halfway on each of the four. */
    const Color a = { 0.0f, 1.0f, 0.2f, 0.0f }, b = { 1.0f, 0.0f, 0.6f, 1.0f };
    const Color m = color_lerp(a, b, 0.5f), e = color_lerp(a, b, 1.0f);
    CHECK(m.r == 0.5f && m.g == 0.5f && SDL_fabsf(m.b - 0.4f) < 1e-6f && m.a == 0.5f);
    CHECK(e.r == b.r && e.g == b.g && e.b == b.b && e.a == b.a && color_lerp(a, b, 0.0f).g == a.g);
}

/* A fuel gauge, as a function of its numbers. */
static void orig_fuel_gauge(Renderer *r, float share, float time, float size, float y)
{
    const Color HUD_COLOR = { 0.3f, 0.9f, 1.0f, 1.0f }, HUD_DIM = { 0.3f, 0.6f, 0.8f, 0.8f }, HUD_WARN = { 1.0f, 0.3f, 0.25f, 1.0f };
    const float gw = 360.0f, gh = size * 0.8f, cx = (float)GAME_WIDTH * 0.5f, gy = y - gh * 0.5f;
    const bool low = share < 0.2f;
    const bool blink = low && !r->style.reduce_flashing && SDL_fmodf(time, 0.5f) < 0.25f;
    const Color bar = low ? (blink ? color_scale(HUD_WARN, 0.4f) : HUD_WARN) : HUD_COLOR;
    renderer_rect(r, vec2(cx - gw * 0.5f + gw * share * 0.5f, gy), gw * share, gh, color_with_alpha(bar, 0.8f));
    const Vec2 frame[4] = { { -gw * 0.5f, -gh * 0.5f }, { gw * 0.5f, -gh * 0.5f }, { gw * 0.5f, gh * 0.5f }, { -gw * 0.5f, gh * 0.5f } };
    neon_poly(r, frame, 4, vec2(cx, gy), 1.5f, HUD_DIM);
}

/* The orbit example's bar (hud_draw.c, before it moved to hud_bar). */
static void orig_orbit_bar(Renderer *r, Vec2 left, float w, float h, float share, Color c)
{
    const Color HUD_DIM = { 0.3f, 0.6f, 0.8f, 0.8f };
    share = clampf(share, 0.0f, 1.0f);
    renderer_rect(r, vec2(left.x + w * share * 0.5f, left.y), w * share, h, color_with_alpha(c, 0.75f));
    const Vec2 frame[4] = { { 0.0f, -h * 0.5f }, { w, -h * 0.5f }, { w, h * 0.5f }, { 0.0f, h * 0.5f } };
    neon_poly(r, frame, 4, left, 1.5f, HUD_DIM);
}

/* A boss bar: the frame first, padded; the fill only above 0. */
static void orig_boss_bar(Renderer *r, float cx, float y, float width, float height, float pad, float frame_w, float health, Color fill)
{
    Color frame = { 0.8f, 0.4f, 1.0f, 0.8f };
    const Vec2 box[4] = {
        { -width * 0.5f - pad, -height * 0.5f - pad }, { width * 0.5f + pad, -height * 0.5f - pad },
        {  width * 0.5f + pad,  height * 0.5f + pad }, { -width * 0.5f - pad, height * 0.5f + pad },
    };
    neon_poly(r, box, 4, vec2(cx, y), frame_w, frame);
    if (health > 0.0f) {
        float fill_w = width * health;
        renderer_rect(r, vec2(cx - width * 0.5f + fill_w * 0.5f, y), fill_w, height, fill);
    }
}

static void test_hud_sizes(void)
{
    collect(g_got);
    CHECK(hud_size(&g_r, 30.0f, 1.25f) == 30.0f && hud_size_scale(&g_r, 1.25f) == 1.0f);
    g_r.style.hud_large = true;
    CHECK(hud_size(&g_r, 30.0f, 1.25f) == 30.0f * 1.25f && hud_size_scale(&g_r, 1.25f) == 1.25f);
    /* Growing away from an edge: from the left and from the right, with the edge 40 in. */
    const float edge = 40.0f, right = (float)GAME_WIDTH - edge, s = 1.25f;
    CHECK(hud_grow(100.0f, edge, s) == edge + (100.0f - edge) * s);
    CHECK(hud_grow(1800.0f, right, s) == right - (right - 1800.0f) * s);
    CHECK(hud_grow(500.0f, 500.0f, 3.0f) == 500.0f);
}

static void test_hud_bars(void)
{
    /* The fuel gauge: full, half, and low (both halves of the blink, and steady with reduce flashing). */
    const HudBarStyle fuel = { .centred = true, .fill = { 0.3f, 0.9f, 1.0f, 1.0f }, .fill_alpha = 0.8f,
                               .frame = { 0.3f, 0.6f, 0.8f, 0.8f }, .frame_width = 1.5f,
                               .low_share = 0.2f, .low = { 1.0f, 0.3f, 0.25f, 1.0f }, .blink_period = 0.5f, .blink_dim = 0.4f };
    const float size = 21.0f, y = 1040.0f, shares[4] = { 1.0f, 0.5f, 0.1f, 0.1f }, times[4] = { 0.0f, 0.3f, 0.1f, 0.4f };
    for (int flashing = 0; flashing < 2; flashing++) {
        for (int k = 0; k < 4; k++) {
            Uint32 n_want = 0;
            collect(g_want);
            g_r.style.reduce_flashing = flashing == 1;
            orig_fuel_gauge(&g_r, shares[k], times[k], size, y);
            n_want = collected();
            collect(g_got);
            g_r.style.reduce_flashing = flashing == 1;
            const float gh = size * 0.8f;
            hud_bar(&g_r, vec2((float)GAME_WIDTH * 0.5f, y - gh * 0.5f), 360.0f, gh, shares[k], times[k], &fuel);
            CHECK(same_batch(n_want, collected()));
        }
    }
    /* The orbit example's bar, from its left end. */
    const Color c = { 1.0f, 0.6f, 0.2f, 1.0f };
    const HudBarStyle orbit = { .fill = c, .fill_alpha = 0.75f, .frame = { 0.3f, 0.6f, 0.8f, 0.8f }, .frame_width = 1.5f };
    for (int k = 1; k <= 4; k++) {
        const float share = (float)k * 0.3f;   /* the last one over 1: clamped */
        collect(g_want);
        orig_orbit_bar(&g_r, vec2(64.5f, 900.25f), 260.0f, 13.0f, share, c);
        const Uint32 n_want = collected();
        collect(g_got);
        hud_bar(&g_r, vec2(64.5f, 900.25f), 260.0f, 13.0f, share, 0.0f, &orbit);
        CHECK(same_batch(n_want, collected()));
    }
    /* The boss bar: the frame under the fill, padded; nothing filled at 0. */
    const Color fill = { 0.2f, 1.0f, 1.0f, 1.0f };
    const HudBarStyle boss = { .centred = true, .fill = fill, .frame = { 0.8f, 0.4f, 1.0f, 0.8f }, .frame_width = 2.0f,
                               .frame_pad = 4.0f, .frame_under = true };
    for (int k = 0; k <= 3; k++) {
        const float health = (float)k / 3.0f;
        collect(g_want);
        orig_boss_bar(&g_r, 960.0f, 120.0f, 700.0f, 14.0f, 4.0f, 2.0f, health, fill);
        const Uint32 n_want = collected();
        collect(g_got);
        hud_bar(&g_r, vec2(960.0f, 120.0f), 700.0f, 14.0f, health, 0.0f, &boss);
        CHECK(same_batch(n_want, collected()));
    }
    /* A box under the bar and nothing else: one rectangle for it, one for the fill. */
    const HudBarStyle plain = { .centred = true, .fill = fill, .back = { 0.0f, 0.0f, 0.0f, 0.5f }, .back_grow = 4.0f };
    collect(g_got);
    hud_bar(&g_r, vec2(100.0f, 100.0f), 50.0f, 6.0f, 0.5f, 0.0f, &plain);
    const Uint32 two = collected();
    collect(g_got);
    renderer_rect(&g_r, vec2(100.0f, 100.0f), 54.0f, 10.0f, plain.back);
    CHECK(two == 2u * collected());
}

/* A game's special slots (a storage), with ints for its pickup types. */
typedef struct OrigStorage { int slots[4]; int count, capacity, selected; } OrigStorage;

static bool orig_storage_add(OrigStorage *s, int type)
{
    if (s->count >= s->capacity) return false;
    s->slots[s->count++] = type;
    return true;
}

static bool orig_storage_cycle(OrigStorage *s, int dir)
{
    if (s->count < 2) return false;
    s->selected = (s->selected + dir + s->count) % s->count;
    return true;
}

static void orig_storage_remove_selected(OrigStorage *s)
{
    if (s->count == 0) return;
    int after = s->count - s->selected - 1;
    SDL_memmove(&s->slots[s->selected], &s->slots[s->selected + 1], (size_t)after * sizeof s->slots[0]);
    s->count--;
    if (s->selected >= s->count) s->selected = s->count > 0 ? s->count - 1 : 0;
}

static void test_inventory_slots(void)
{
    /* The engine's own meaning is unchanged: a zeroed or cleared inventory holds INVENTORY_MAX, nothing in hand. */
    Inventory inv;
    SDL_memset(&inv, 0, sizeof inv);
    inventory_clear(&inv);
    CHECK(inventory_capacity(&inv) == INVENTORY_MAX && inv.selected == -1);
    for (int i = 0; i < INVENTORY_MAX; i++) CHECK(inventory_add(&inv, i));
    CHECK(!inventory_add(&inv, 99) && inv.selected == -1);
    int item = -5;
    CHECK(!inventory_selected_item(&inv, &item) && item == -5 && !inventory_remove_selected(&inv));
    CHECK(inventory_cycle(&inv, -1) && inv.selected == INVENTORY_MAX - 1 && inventory_cycle(&inv, 1) && inv.selected == 0);
    CHECK(inventory_remove_selected(&inv) && inv.selected == -1 && inv.count == INVENTORY_MAX - 1 && inv.items[0] == 1);

    /* The storage's slots: 3, the first caught in hand; a long run of the same moves on both, always equal. */
    OrigStorage st = { .capacity = 3 };
    inventory_setup(&inv, 3, true);
    Uint32 h = 12345u;
    for (int step = 0; step < 4000; step++) {
        h = hash_mix_u32(h + (Uint32)step);
        const int what = (int)(h % 7u);
        if (step == 2000) { st.capacity = 4; inventory_set_capacity(&inv, 4); }   /* the BIGGER STORAGE upgrade */
        if (what <= 2) CHECK(orig_storage_add(&st, (int)(h >> 8) % 6) == inventory_add(&inv, (int)(h >> 8) % 6));
        else if (what == 3) CHECK(orig_storage_cycle(&st, 1) == inventory_cycle(&inv, 1));
        else if (what == 4) CHECK(orig_storage_cycle(&st, -1) == inventory_cycle(&inv, -1));
        else if (what == 5) { orig_storage_remove_selected(&st); (void)inventory_remove_selected(&inv); }
        else if (st.count > 0) { CHECK(inventory_selected_item(&inv, &item) && item == st.slots[st.selected]); }
        CHECK(inv.count == st.count && inventory_capacity(&inv) == st.capacity);
        /* The one difference: empty, the storage says slot 0 and the engine -1 (nothing in hand). */
        CHECK(inv.selected == (st.count > 0 ? st.selected : -1));
        for (int k = 0; k < st.count; k++) CHECK(inv.items[k] == st.slots[k]);
    }
    /* inventory_clear sets every field (an Inventory just declared holds rubbish): the full size, no hand rule;
     * inventory_setup gives them again. A capacity out of range is the full size. */
    SDL_memset(&inv, 0xA5, sizeof inv);
    inventory_clear(&inv);
    CHECK(inventory_capacity(&inv) == INVENTORY_MAX && !inv.keep_in_hand && inv.count == 0 && inv.selected == -1);
    inventory_setup(&inv, 4, true);
    CHECK(inventory_capacity(&inv) == 4 && inv.keep_in_hand && inv.count == 0 && inv.selected == -1);
    inventory_set_capacity(&inv, 0);
    CHECK(inventory_capacity(&inv) == INVENTORY_MAX);
    inventory_set_capacity(&inv, INVENTORY_MAX + 1);
    CHECK(inventory_capacity(&inv) == INVENTORY_MAX);
}

/* ---- the menu backdrop -------------------------------------------------------- */

/* The example games' backdrop (game/backdrop.c before it moved), with the
 * numbers of their tuning files in place of tune.*. */
static const float B_MOTE_SPEED = 22.0f, B_MOTE_SWAY = 26.0f, B_MOTE_SIZE = 12.0f, B_MOTE_ALPHA = 0.55f, B_MARGIN = 40.0f;
static const float B_FF_SIZE = 26.0f, B_FF_ALPHA = 0.9f, B_FF_WANDER = 70.0f, B_FF_SPEED = 0.35f, B_FF_BLINK = 0.3f;
static const float B_SP_FALL = 30.0f, B_SP_WIDTH = 120.0f, B_SP_SIZE = 8.0f, B_SP_ALPHA = 0.5f;
static const Color B_MOTE_COLORS[] = { { 0.25f, 0.9f, 1.0f, 1.0f }, { 1.0f, 0.3f, 0.85f, 1.0f }, { 0.7f, 0.6f, 1.0f, 1.0f } };
static const Color B_FIREFLY_COLORS[] = { { 0.75f, 1.0f, 0.35f, 1.0f }, { 1.0f, 0.8f, 0.3f, 1.0f } };
static const Color B_SPORE_COLOR = { 1.0f, 0.75f, 0.9f, 1.0f };

static void orig_motes(Renderer *r, const Texture *dot, float t, float strength, const Color *colors)
{
    const float h = (float)GAME_HEIGHT + 2.0f * B_MARGIN;
    for (Uint32 i = 0; i < 90; i++) {
        float speed = B_MOTE_SPEED * (0.4f + orig_hash01(i, 1));
        float y0    = orig_hash01(i, 2) * h;
        float y     = (float)GAME_HEIGHT + B_MARGIN - SDL_fmodf(y0 + t * speed, h);
        float sway  = B_MOTE_SWAY * SDL_sinf(t * (0.2f + orig_hash01(i, 3) * 0.3f) + orig_hash01(i, 4) * 6.283f);
        float x     = orig_hash01(i, 0) * (float)GAME_WIDTH + sway;
        float size  = B_MOTE_SIZE * (0.5f + orig_hash01(i, 5));
        float lit   = 0.5f + 0.5f * SDL_sinf(t * (0.5f + orig_hash01(i, 6)) + orig_hash01(i, 7) * 6.283f);
        Color c     = colors[i % 3];
        c.a         = B_MOTE_ALPHA * (0.35f + 0.65f * lit) * strength;
        renderer_sprite(r, dot, vec2(x, y), size, size, 0.0f, c);
    }
}

static float orig_blink(float t, Uint32 i)
{
    float rate = B_FF_BLINK * (0.6f + 0.8f * orig_hash01(i, 6));
    float s = SDL_sinf((t * rate + orig_hash01(i, 7)) * SDL_PI_F);
    float s2 = s * s, s4 = s2 * s2, s8 = s4 * s4;
    return s8 * s8;
}

static void orig_fireflies(Renderer *r, const Texture *dot, float t, float strength)
{
    for (Uint32 n = 0; n < 26; n++) {
        Uint32 i = 1000 + n;
        float sp = B_FF_SPEED * (0.6f + 0.8f * orig_hash01(i, 2));
        float wx = SDL_sinf(t * sp + orig_hash01(i, 3) * 6.283f) * 0.7f + SDL_sinf(t * sp * 2.3f + 1.3f) * 0.3f;
        float wy = SDL_cosf(t * sp * 0.8f + orig_hash01(i, 4) * 6.283f) * 0.7f + SDL_sinf(t * sp * 1.7f + 4.1f) * 0.3f;
        Vec2  p  = vec2(orig_hash01(i, 0) * (float)GAME_WIDTH + wx * B_FF_WANDER,
                        orig_hash01(i, 1) * (float)GAME_HEIGHT + wy * B_FF_WANDER);
        float lit  = 0.08f + 0.92f * orig_blink(t, i);
        Color c    = B_FIREFLY_COLORS[n % 2];
        float size = B_FF_SIZE * (0.7f + 0.6f * orig_hash01(i, 5));
        renderer_glow(r, p, size * (0.6f + 0.6f * lit), color_with_alpha(c, B_FF_ALPHA * lit * 0.5f * strength));
        renderer_sprite(r, dot, p, size * 0.35f, size * 0.35f, 0.0f, color_with_alpha(c, B_FF_ALPHA * lit * strength));
    }
}

static void orig_spores(Renderer *r, const Texture *dot, float t, float strength)
{
    enum { SPORE_STREAMS = 4, SPORES_PER_STREAM = 14 };
    const float h = (float)GAME_HEIGHT + 2.0f * B_MARGIN;
    for (Uint32 s = 0; s < SPORE_STREAMS; s++) {
        Uint32 si = 2000 + s;
        float lane   = ((float)s + 0.5f) / (float)SPORE_STREAMS * (float)GAME_WIDTH;
        float centre = lane + SDL_sinf(t * 0.05f * (0.7f + orig_hash01(si, 0)) + orig_hash01(si, 1) * 6.283f) * (float)GAME_WIDTH * 0.12f;
        for (Uint32 n = 0; n < SPORES_PER_STREAM; n++) {
            Uint32 i = 3000 + s * SPORES_PER_STREAM + n;
            float speed = B_SP_FALL * (0.7f + 0.6f * orig_hash01(i, 0));
            float y = SDL_fmodf(orig_hash01(i, 1) * h + t * speed, h) - B_MARGIN;
            float swirl = SDL_sinf(t * (0.6f + orig_hash01(i, 2)) + orig_hash01(i, 3) * 6.283f);
            float x = centre + (orig_hash01(i, 4) - 0.5f) * B_SP_WIDTH + swirl * B_SP_WIDTH * 0.3f;
            float size = B_SP_SIZE * (0.6f + 0.8f * orig_hash01(i, 5));
            float lit  = 0.6f + 0.4f * swirl;
            renderer_sprite(r, dot, vec2(x, y), size, size, 0.0f, color_with_alpha(B_SPORE_COLOR, B_SP_ALPHA * lit * strength));
        }
    }
}

static void test_backdrop_lights(void)
{
    const Texture dot = renderer_test_texture(0, 32, 32);
    const BackdropLights style = backdrop_lights_default();
    const Color other[3] = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } };
    const Uint64 ticks[4] = { 0u, 1u, 777u, 216000u };   /* 216000: an hour of menus */
    for (int k = 0; k < 4; k++) {
        const float t = ((float)ticks[k] + 0.375f) * GAME_TICK_DT;
        CHECK(backdrop_lights_time(ticks[k], 0.375f) == t);
        for (int pass = 0; pass < 2; pass++) {
            const Color *lights = pass == 0 ? B_MOTE_COLORS : other;
            const float strength = pass == 0 ? 1.0f : 0.35f;
            collect(g_want);
            orig_motes(&g_r, &dot, t, strength, lights);
            orig_spores(&g_r, &dot, t, strength);
            orig_fireflies(&g_r, &dot, t, strength);
            const Uint32 n_want = collected();
            collect(g_got);
            backdrop_lights_motes(&g_r, &dot, t, strength, pass == 0 ? NULL : other, &style);
            backdrop_lights_spores(&g_r, &dot, t, strength, &style);
            backdrop_lights_fireflies(&g_r, &dot, t, strength, &style);
            CHECK(same_batch(n_want, collected()));
        }
    }
    /* No art (so no dot), or no strength: nothing drawn. None of a kind: none of it. */
    collect(g_got);
    backdrop_lights_draw(&g_r, NULL, 10u, 0.0f, 1.0f, NULL, &style);
    CHECK(collected() == 0);
    BackdropLights none = style;
    none.motes = 0;
    none.fireflies = 0;
    none.spore_streams = 0;
    collect(g_got);
    backdrop_lights_motes(&g_r, &dot, 1.0f, 1.0f, NULL, &none);
    backdrop_lights_spores(&g_r, &dot, 1.0f, 1.0f, &none);
    backdrop_lights_fireflies(&g_r, &dot, 1.0f, 1.0f, &none);
    CHECK(collected() == 0);
}

/* The moment a fake game says yes to (snap_wait's 'ctx': a bool here). */
static bool fake_moment(const void *ctx)
{
    return *(const bool *)ctx;
}

/* core/snap.h without a GPU: PERDIA_SNAP_FPS's reading, the fixed step it
 * gives a recording, and a run held until the game's moment. The Snap is
 * set up by hand as snap_start would leave it; no frame here reaches the
 * renderer (the recording starts at 1 s and every frame tested is before
 * it), so a NULL one is never touched. */
static void test_snap(void)
{
    CHECK(snap_parse_fps(NULL) == SNAP_REC_FPS && snap_parse_fps("25") == 25 && snap_parse_fps("120") == 120);
    CHECK(snap_parse_fps("0") == SNAP_REC_FPS && snap_parse_fps("121") == SNAP_REC_FPS);
    CHECK(snap_parse_fps("25fps") == SNAP_REC_FPS && snap_parse_fps("") == SNAP_REC_FPS);
    /* PERDIA_SNAP_SIZE: a width, an x, a height; anything else keeps the size it had. */
    int w = 1920, h = 1080;
    CHECK(snap_parse_size("1280x720", &w, &h) && w == 1280 && h == 720);
    CHECK(snap_parse_size("3840X2160", &w, &h) && w == 3840 && h == 2160);
    CHECK(!snap_parse_size(NULL, &w, &h) && !snap_parse_size("", &w, &h) && !snap_parse_size("1280", &w, &h));
    CHECK(!snap_parse_size("1280x", &w, &h) && !snap_parse_size("x720", &w, &h) && !snap_parse_size("1280x720px", &w, &h));
    CHECK(!snap_parse_size("12x720", &w, &h) && !snap_parse_size("1280x99999", &w, &h) && !snap_parse_size("-1280x720", &w, &h));
    CHECK(w == 3840 && h == 2160);   /* a refused text wrote nothing */
    /* The renderer's capture takes the size before it is switched on, each
     * side held to its limits; 0, 0 puts back the game's own 1920 x 1080. */
    static Renderer cap;   /* zeroed: no GPU, no capture texture yet */
    Uint32 cw = 0, ch = 0;
    renderer_capture_size(&cap, &cw, &ch);
    CHECK(cw == (Uint32)GAME_WIDTH && ch == (Uint32)GAME_HEIGHT);
    CHECK(renderer_capture_set_size(&cap, 1280, 720));
    renderer_capture_size(&cap, &cw, NULL);
    renderer_capture_size(&cap, NULL, &ch);
    CHECK(cw == 1280 && ch == 720);
    CHECK(renderer_capture_set_size(&cap, 1, 100000));
    renderer_capture_size(&cap, &cw, &ch);
    CHECK(cw == (Uint32)RENDERER_CAPTURE_MIN && ch == (Uint32)RENDERER_CAPTURE_MAX);
    CHECK(renderer_capture_set_size(&cap, 0, 0));
    renderer_capture_size(&cap, &cw, &ch);
    CHECK(cw == (Uint32)GAME_WIDTH && ch == (Uint32)GAME_HEIGHT);

    Snap s;
    SDL_zero(s);
    CHECK(snap_fixed_step(&s) == 0.0f && snap_frame(&s, NULL));   /* inactive: nothing to do */
    bool moment = false;
    snap_wait(&s, fake_moment, &moment);
    CHECK(!snap_waiting(&s));                                      /* an inactive run is never held */

    s.active = s.rec = true;                                       /* a recording from 1 s, for 1 s */
    s.rec_start = 1.0f;
    s.rec_seconds = 1.0f;
    CHECK(snap_fixed_step(&s) == 1.0f / (float)SNAP_REC_FPS);     /* no rate given: the default */
    s.rec_fps = 25;
    CHECK(snap_fixed_step(&s) == 1.0f / 25.0f);
    snap_wait(&s, fake_moment, &moment);
    CHECK(snap_waiting(&s));
    for (int i = 0; i < 40; i++) CHECK(snap_frame(&s, NULL));      /* held: no frame counts */
    CHECK(snap_waiting(&s) && s.rec_frame == 0 && s.wait_frames == 40);
    moment = true;
    CHECK(snap_frame(&s, NULL) && !snap_waiting(&s) && s.rec_frame == 1);   /* that frame is the run's first */
    moment = false;                                                 /* once started it stays started */
    for (int i = 0; i < 23; i++) CHECK(snap_frame(&s, NULL));
    CHECK(!snap_waiting(&s) && s.rec_frame == 24);                 /* 24 frames: 0.96 s, still before the start */
}

/* PERDIA_SNAP_FORMAT's reading, and the named views (PERDIA_VIEW) set
 * through SDL's copy of the environment, which SDL_getenv reads. In a build
 * without the scenes there is never a view. */
static void test_snap_view(void)
{
    CHECK(!snap_parse_raw(NULL) && !snap_parse_raw("png") && snap_parse_raw("raw") && !snap_parse_raw("tga"));
    SDL_Environment *env = SDL_GetEnvironment();   /* SDL's, not ours: never freed */
    CHECK(SDL_UnsetEnvironmentVariable(env, "PERDIA_VIEW"));
    CHECK(snap_view_name() == NULL && !snap_view_is("hub") && snap_view_arg("room:") == NULL);
    CHECK(SDL_SetEnvironmentVariable(env, "PERDIA_VIEW", "room:CAFE", true));
#if !defined(NDEBUG) || defined(PERDIA_MEDIA)
    const char *name = snap_view_name(), *arg = snap_view_arg("room:");
    CHECK(name != NULL && SDL_strcmp(name, "room:CAFE") == 0);
    CHECK(arg != NULL && SDL_strcmp(arg, "CAFE") == 0 && snap_view_arg("roomin:") == NULL);
    CHECK(snap_view_is("room:CAFE") && !snap_view_is("room:cafe") && !snap_view_is("room") && !snap_view_is(NULL));
    CHECK(SDL_SetEnvironmentVariable(env, "PERDIA_VIEW", "hub", true));
    CHECK(snap_view_is("hub") && snap_view_arg("room:") == NULL && snap_view_arg(NULL) == NULL);
    CHECK(SDL_SetEnvironmentVariable(env, "PERDIA_VIEW", "room:", true));
    const char *empty = snap_view_arg("room:");   /* the prefix and nothing after it: "" */
    CHECK(empty != NULL && empty[0] == '\0');
    CHECK(SDL_SetEnvironmentVariable(env, "PERDIA_VIEW", "", true) && snap_view_name() == NULL);   /* empty: no view */
#else
    CHECK(snap_view_name() == NULL && !snap_view_is("room:CAFE") && snap_view_arg("room:") == NULL);
#endif
    CHECK(SDL_UnsetEnvironmentVariable(env, "PERDIA_VIEW"));
}

/* tilemap_box_path_blocked and flow_direction_body: a square body, not a
 * point, walks straight where it fits, and through a maze of corridors one
 * cell wide without ever catching a corner. */
static void test_body_in_maze(void)
{
    static const char *const PILLAR[] = {
        "######",
        "#....#",
        "#.#..#",
        "#....#",
        "######",
    };
    static Tilemap m;       /* static: a Tilemap is 9 KB, a FlowField 18 KB */
    static FlowField f;
    CHECK(tilemap_from_text(&m, PILLAR, 5, 100.0f, vec2(0.0f, 0.0f)));
    /* The pillar is cell (2, 2): x and y 200..300. A line that passes 10
     * units above its corner is clear for a point but not for a body 60 wide;
     * along row 1 there is room for both, and a body of size 0 is a point. */
    const Vec2 a = vec2(150.0f, 150.0f), past_corner = vec2(450.0f, 230.0f), along = vec2(450.0f, 150.0f);
    CHECK(!tilemap_path_blocked(&m, a, past_corner) && tilemap_box_path_blocked(&m, a, past_corner, 30.0f));
    CHECK(!tilemap_box_path_blocked(&m, a, along, 30.0f) && !tilemap_box_path_blocked(&m, a, past_corner, 0.0f));
    CHECK(tilemap_box_path_blocked(&m, a, vec2(150.0f, 450.0f), 30.0f));   /* into the wall at the bottom */

    /* A winding maze, every corridor one cell (60) wide; a body 40 wide
     * starts off-centre in the bottom corner and must reach the top one. */
    static const char *const MAZE[] = {
        "###########",
        "#.........#",
        "#########.#",
        "#.........#",
        "#.#########",
        "#.........#",
        "#########.#",
        "#.........#",
        "###########",
    };
    CHECK(tilemap_from_text(&m, MAZE, 9, 60.0f, vec2(0.0f, 0.0f)));
    const float half = 20.0f, step = 3.0f;
    flow_build(&f, &m, tilemap_cell_center(&m, 1, 1));
    Vec2 p = vec2_add(tilemap_cell_center(&m, 1, 7), vec2(-9.0f, 9.0f));
    CHECK(flow_steps(&f, &m, p) == 38);
    int moves = 0;
    bool always_full = true;   /* every move covered its whole step: no wall ever stopped it */
    while (flow_steps(&f, &m, p) > 0 && moves < 5000) {
        const Vec2 way = flow_direction_body(&f, &m, p, half);
        CHECK(way.x == 0.0f || way.y == 0.0f);                               /* along an axis */
        const Vec2 next = tilemap_move(&m, p, half, vec2_scale(way, step));
        always_full = always_full && SDL_fabsf(vec2_length(vec2_sub(next, p)) - step) < 0.01f;
        p = next;
        moves++;
    }
    /* 38 cells of 60 units at 3 a move is 800 moves, and a few to line up. */
    CHECK(always_full && flow_steps(&f, &m, p) == 0 && moves < 840);
    CHECK(flow_direction_body(&f, &m, p, half).x == 0.0f && flow_direction_body(&f, &m, p, half).y == 0.0f);
    /* The point version heads for the next cell's middle on a slant: the
     * same body, off-centre at the first turn, catches the wall's corner. */
    p = vec2_add(tilemap_cell_center(&m, 9, 7), vec2(-15.0f, 15.0f));
    bool stopped = false;
    for (int i = 0; i < 40; i++) {
        const Vec2 next = tilemap_move(&m, p, half, vec2_scale(flow_direction(&f, &m, p), step));
        stopped = stopped || vec2_length(vec2_sub(next, p)) < step - 0.01f;
        p = next;
    }
    CHECK(stopped);
}

/* The benchmark's GPU numbers (core/bench.h, "gpu" and "bound by"): the
 * CPU's own time leaves out the waits; a pipelined run is decided by the
 * swapchain wait, a serialised one by the two times side by side; the report
 * lines say so, and the depth pass's peaks come out as reported. */
static void test_bench_gpu(void)
{
    /* Pipelined, CPU-bound: 8 ms frames of 6 ms update + draw, almost no wait. */
    static BenchStats cpu;
    for (int i = 0; i < 10; i++) {
        const BenchFrame f = { .frame_ms = 8.0, .update_ms = 1.0, .draw_ms = 5.0, .submit_ms = 0.5, .wait_ms = 0.1,
                               .pass_vertices = (Uint32)(1000 * i), .pass_capacity = 262144, .pass_dropped = (i == 3) ? 6u : 0u };
        bench_stats_add(&cpu, &f, 10, 1);
    }
    CHECK(SDL_fabs(bench_cpu_ms(&cpu) - 6.4) < 1e-9);
    CHECK(bench_bound_by(&cpu, true) == BENCH_BOUND_CPU);
    CHECK(cpu.max_pass_vertices == 9000 && cpu.pass_capacity == 262144 && cpu.pass_dropped == 6);
    char line[256];
    bench_format_gpu(&cpu, true, line, sizeof line);
    CHECK(SDL_strstr(line, "cpu 6.40 ms") != NULL && SDL_strstr(line, "bound by: the CPU") != NULL);
    CHECK(SDL_strstr(line, "gpu still busy at 0 % of frames ready") != NULL && SDL_strstr(line, "(1 % of the frame)") != NULL);
    bench_format_pass(&cpu, line, sizeof line);
    CHECK(SDL_strcmp(line, "depth pass: vertices 9000 / 262144, dropped 6") == 0);
    const BenchFrame lit = { .frame_ms = 8.0, .pass_capacity = 262144, .pass_lights = 500, .pass_lights_dropped = 2 };
    bench_stats_add(&cpu, &lit, 10, 1);   /* a frame with lights: the line tells of them too */
    bench_format_pass(&cpu, line, sizeof line);
    CHECK(SDL_strcmp(line, "depth pass: vertices 9000 / 262144, dropped 6 | lights shaded 500 (most in a frame), dropped 2") == 0);

    /* Pipelined, waiting 4 of 10 ms for the swapchain: the GPU, or the
     * display when vsync stayed on. */
    static BenchStats gpu;
    const BenchFrame g = { .frame_ms = 10.0, .update_ms = 1.0, .draw_ms = 1.0, .submit_ms = 5.0, .wait_ms = 4.0, .gpu_behind = true };
    for (int i = 0; i < 10; i++) bench_stats_add(&gpu, &g, 10, 1);
    CHECK(bench_bound_by(&gpu, true) == BENCH_BOUND_GPU && bench_bound_by(&gpu, false) == BENCH_BOUND_DISPLAY);
    CHECK(SDL_fabs(bench_cpu_ms(&gpu) - 3.0) < 1e-9);
    bench_format_pass(&gpu, line, sizeof line);
    CHECK(line[0] == '\0');   /* no depth pass reported: no line */
    /* A middling wait (10 %) is neither. */
    static BenchStats mid;
    const BenchFrame m = { .frame_ms = 10.0, .update_ms = 4.0, .draw_ms = 4.0, .submit_ms = 2.0, .wait_ms = 1.0 };
    bench_stats_add(&mid, &m, 0, 0);
    CHECK(bench_bound_by(&mid, true) == BENCH_BOUND_BOTH);

    /* Serialised: the GPU's 5 ms (inside submit) against the CPU's 3. */
    static BenchStats ser;
    const BenchFrame s = { .frame_ms = 8.0, .update_ms = 1.0, .draw_ms = 1.5, .submit_ms = 5.5, .gpu_ms = 5.0, .gpu_measured = true };
    for (int i = 0; i < 4; i++) bench_stats_add(&ser, &s, 0, 0);
    CHECK(ser.gpu_frames == 4 && SDL_fabs(bench_cpu_ms(&ser) - 3.0) < 1e-9);
    CHECK(bench_bound_by(&ser, true) == BENCH_BOUND_GPU);
    bench_format_gpu(&ser, true, line, sizeof line);
    CHECK(SDL_strstr(line, "gpu ~5.00 ms") != NULL && SDL_strstr(line, "submit to done") != NULL && SDL_strstr(line, "the GPU") != NULL);
    /* Close together (3.0 against 3.2): both. A small buffer is cut, still ended. */
    static BenchStats close;
    const BenchFrame c = { .frame_ms = 6.2, .update_ms = 1.0, .draw_ms = 2.0, .submit_ms = 3.2, .gpu_ms = 3.2, .gpu_measured = true };
    bench_stats_add(&close, &c, 0, 0);
    CHECK(bench_bound_by(&close, true) == BENCH_BOUND_BOTH);
    char tiny[8];
    bench_format_gpu(&close, true, tiny, sizeof tiny);
    CHECK(SDL_strlen(tiny) == sizeof tiny - 1);
    CHECK(SDL_strcmp(bench_bound_name(BENCH_BOUND_UNKNOWN), "unknown") == 0);

    /* The culling's line: averages a frame; none reported, no line. */
    static BenchStats culled;
    BenchFrame cf = { .frame_ms = 5.0, .cull = { 700, 230, 410, 400, 120, 250 } };
    bench_stats_add(&culled, &cf, 0, 0);
    cf.cull[1] = 232;
    bench_stats_add(&culled, &cf, 0, 0);
    bench_format_cull(&culled, line, sizeof line);
    CHECK(SDL_strcmp(line, "culling, a frame: mesh copies 700, drawn 231 main, 410 shadow | ground blocks 400, drawn 120 main, 250 shadow") == 0);
    bench_format_cull(&gpu, line, sizeof line);
    CHECK(line[0] == '\0');
    /* PERDIA_BENCH_SKIP's list. */
    CHECK(bench_parse_skip(NULL) == 0 && bench_parse_skip("") == 0);
    CHECK(bench_parse_skip("shadow,bloom") == (RENDERER_SKIP_SHADOW | RENDERER_SKIP_BLOOM));
    CHECK(bench_parse_skip("meshes,,terrain,nonsense,cull") == (RENDERER_SKIP_MESHES | RENDERER_SKIP_TERRAIN | RENDERER_SKIP_CULL));
    CHECK(bench_parse_skip("stream,depth") == (RENDERER_SKIP_STREAM | RENDERER_SKIP_DEPTH));
    CHECK(bench_parse_skip("shadows") == 0);   /* whole names only */
    /* PERDIA_BENCH_PARTS: the runs, and the line that splits the frame by part. */
    CHECK(bench_part_skip(0) == 0 && bench_part_skip(1) == RENDERER_SKIP_SHADOW && bench_part_skip(BENCH_PARTS) == 0);
    CHECK(SDL_strcmp(bench_part_name(0), "whole") == 0 && SDL_strcmp(bench_part_name(-1), "") == 0);
    Uint32 every = 0;
    for (int p = 1; p < BENCH_PARTS; p++) every |= bench_part_skip(p);
    CHECK(every == (RENDERER_SKIP_SHADOW | RENDERER_SKIP_MESHES | RENDERER_SKIP_TERRAIN | RENDERER_SKIP_STREAM | RENDERER_SKIP_DEPTH |
                    RENDERER_SKIP_BLOOM | RENDERER_SKIP_CULL));
    const double runs[BENCH_PARTS] = { 3.0, 2.2, 2.5, 2.75, 3.0, 0.5, 2.9, 3.5 };
    char parts_line[512];
    bench_format_parts(runs, true, parts_line, sizeof parts_line);
    CHECK(SDL_strcmp(parts_line, "where the time goes (gpu ms a frame): whole 3.00 | shadow maps 0.80 | meshes 0.50 | ground 0.25 | "
                                 "streamed 0.00 | 3D pass 2.50 | bloom 0.10 | culling saves 0.50") == 0);
    bench_format_parts(runs, false, tiny, sizeof tiny);   /* cut short, never past the end */
    CHECK(SDL_strlen(tiny) == sizeof tiny - 1);
}

/* Who gets "back" in play: every answer against every pair of presses. */
static void test_play_back(void)
{
    /* The default: MENU or BACK pause; nothing pressed, nothing taken. */
    CHECK(!play_takes_back(GAME_BACK_PAUSES, false, false));
    CHECK(play_takes_back(GAME_BACK_PAUSES, true, false) && play_takes_back(GAME_BACK_PAUSES, false, true));
    CHECK(play_takes_back(GAME_BACK_PAUSES, true, true));   /* Esc presses both */
    /* BACK to the World: Backspace / pad B go on; Esc and Start still pause. */
    CHECK(!play_takes_back(GAME_BACK_TO_WORLD, false, false) && !play_takes_back(GAME_BACK_TO_WORLD, false, true));
    CHECK(play_takes_back(GAME_BACK_TO_WORLD, true, false) && play_takes_back(GAME_BACK_TO_WORLD, true, true));
    /* Both to the World: the play screen takes nothing. */
    for (int m = 0; m < 2; m++) {
        for (int b = 0; b < 2; b++) CHECK(!play_takes_back(GAME_BACK_AND_MENU_TO_WORLD, m != 0, b != 0));
    }
    /* An answer out of range is the default. */
    CHECK(play_takes_back((GameBack)99, false, true) && play_takes_back((GameBack)-1, true, false));
#ifndef GAME_WANTS_BACK
    /* A game without the hook: the play screen pauses on both, as before. */
    CHECK(app_wants_back(NULL) == GAME_BACK_PAUSES);
#endif
}

int main(void)
{
    heapcount_install();   /* as main.c does: before the tests allocate */
    printf("test_helpers\n");
    test_hashes();
    test_noise();
    test_easing();
    test_wrap();
    test_circles();
    test_hud_sizes();
    test_hud_bars();
    test_inventory_slots();
    test_backdrop_lights();
    test_snap();
    test_snap_view();
    test_body_in_maze();
    test_bench_gpu();
    test_play_back();
    return test_finish();
}
