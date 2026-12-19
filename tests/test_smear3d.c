/* =============================================================================
 * tests/test_smear3d.c: fast movers drawn as smears (render3d/smear3d.h)
 *
 * A body that moved no more than SMEAR3_START of its widths is drawn
 * plain (no points); past that its smear's points lie evenly along its path,
 * the newest where it is, the oldest where it was a frame ago, half a radius
 * apart, and shine so that the smear's middle line has the share of the
 * body's light per area the law gives (or the floor): 1 at the start, then
 * straight down to pi r^2 / (2 r L + pi r^2) over as much again, never a
 * jump. The light of the whole smear is KEPT: a long smear and one twice as
 * long give the same total. The frame's interval: the time between the last
 * two frames noted, none while the time stands.
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include "render3d/smear3d.h"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static Depth3Point g_out[SMEAR3_BODY_POINTS];

/* A straight path 'length' long along x, newest first, in 'pieces' pieces. */
static int line(Vec3 *path, float length, int pieces)
{
    for (int i = 0; i <= pieces; i++) path[i] = vec3(-length * (float)i / (float)pieces, 0, 0);
    return pieces + 1;
}

/* The light along a smear's middle line, per area, as a share of the body's: each point gives its light x
 * 32/35 radius per length of the line, the points 'gap' apart. */
static float middle_share(const Depth3Point *p, int n, float radius, float gap)
{
    (void)n;
    return p[0].r * radius * 32.0f / 35.0f / gap;
}

static float total(const Depth3Point *p, int n)
{
    float sum = 0.0f;
    for (int i = 0; i < n; i++) sum += p[i].r;
    return sum;
}

int main(void)
{
    const float r = 0.1f;
    const Color white = { 1, 1, 1, 1 };
    Vec3 path[401];
    /* Plain up to SMEAR3_START widths. */
    CHECK(smear3_plain_arc(r) == SMEAR3_START * 2.0f * r, "plain arc %.3f", smear3_plain_arc(r));
    int c = line(path, 0.99f * smear3_plain_arc(r), 10);
    CHECK(smear3_points(path, c, r, white, 0.0f, g_out, SMEAR3_BODY_POINTS) == 0, "a slow body was smeared");
    /* The law: 1 at the start, continuous, falling, the capsule's share from twice the start on. */
    const float start = smear3_plain_arc(r);
    CHECK(fabsf(smear3_light(start, r) - 1.0f) < 1e-6f, "the share at the start %.4f", smear3_light(start, r));
    const float L = 5.0f * start, kept = SDL_PI_F * r * r / (2.0f * r * L + SDL_PI_F * r * r);
    CHECK(fabsf(smear3_light(L, r) - kept) < 1e-6f, "the share at %.2f: %.5f, want %.5f", L, smear3_light(L, r), kept);
    float before = 1.0f, worst = 0.0f;
    for (int k = 0; k <= 1000; k++) {
        const float now = smear3_light(start * (1.0f + 3.0f * (float)k / 1000.0f), r);
        CHECK(now <= before + 1e-6f, "the share rose with length at step %d", k);
        worst = fmaxf(worst, before - now);
        before = now;
    }
    CHECK(worst < 0.01f, "the share jumped by %.4f", worst);
    /* A smear: evenly along the path, newest first, half a radius apart, its middle line at the share. */
    c = line(path, L, 7);
    int n = smear3_points(path, c, r, white, 0.0f, g_out, SMEAR3_BODY_POINTS);
    const float gap = L / (float)(n - 1);
    CHECK(n >= 2 && gap <= 0.5f * r + 1e-6f, "%d points, %.4f apart (want half a radius or less)", n, gap);
    CHECK(fabsf(g_out[0].x) < 1e-6f && fabsf(g_out[n - 1].x + L) < 1e-5f, "the smear runs from %.4f to %.4f, want 0 to %.4f", g_out[0].x,
          g_out[n - 1].x, -L);
    CHECK(fabsf(g_out[1].x - g_out[0].x + gap) < 1e-5f && g_out[0].radius == r, "points not evenly placed, or not the body's radius");
    CHECK(fabsf(middle_share(g_out, n, r, gap) - kept) < 1e-5f, "middle line %.5f of the body's light, want %.5f",
          middle_share(g_out, n, r, gap), kept);
    /* The floor: a named body's smear keeps at least that much. */
    n = smear3_points(path, c, r, white, SMEAR3_FLOOR, g_out, SMEAR3_BODY_POINTS);
    CHECK(fabsf(middle_share(g_out, n, r, gap) - SMEAR3_FLOOR) < 1e-5f, "with the floor %.4f, want %.2f",
          middle_share(g_out, n, r, gap), SMEAR3_FLOOR);
    /* LIGHT KEPT: a long smear and one twice as long give the same light in all (to the capsule's round ends). */
    c = line(path, 100.0f * r, 50);
    const int n1 = smear3_points(path, c, r, white, 0.0f, g_out, SMEAR3_BODY_POINTS);
    const float t1 = total(g_out, n1);
    c = line(path, 200.0f * r, 100);
    const int n2 = smear3_points(path, c, r, white, 0.0f, g_out, SMEAR3_BODY_POINTS);
    const float t2 = total(g_out, n2);
    CHECK(fabsf(t2 / t1 - 1.0f) < 0.01f, "the light in all: %.4f for 100 radii, %.4f for 200", t1, t2);
    /* A bent path is followed: a right angle, the points stay on its two legs. */
    path[0] = vec3(0, 0, 0);
    path[1] = vec3(-1, 0, 0);
    path[2] = vec3(-1, 0, 1);
    n = smear3_points(path, 3, r, white, 0.0f, g_out, SMEAR3_BODY_POINTS);
    float off = 0.0f;
    for (int i = 0; i < n; i++) off = fmaxf(off, fminf(fabsf(g_out[i].z), fabsf(g_out[i].x + 1.0f)));
    CHECK(n > 2 && off < 1e-5f && fabsf(g_out[n - 1].z - 1.0f) < 1e-5f, "a bent path not followed (%.5f off)", off);
    /* Short of room: fewer points, the whole path still covered. */
    c = line(path, 100.0f * r, 50);
    n = smear3_points(path, c, r, white, 0.0f, g_out, 16);
    CHECK(n == 16 && fabsf(g_out[15].x + 100.0f * r) < 1e-4f, "with room for 16: %d points, last at %.4f", n, g_out[n - 1].x);
    /* THE FRAME'S INTERVAL. */
    Smear3Clock clock = { 0 };
    smear3_note(&clock, 1.0);
    smear3_note(&clock, 1.25);
    CHECK(fabs(smear3_span(&clock, 1.25) - 0.25) < 1e-12, "span %.4f, want 0.25", smear3_span(&clock, 1.25));
    CHECK(smear3_span(&clock, 1.3) == 0.0, "a frame not noted has a span");
    smear3_note(&clock, 1.25);   /* the time stands (paused) */
    CHECK(smear3_span(&clock, 1.25) == 0.0, "paused: span %.4f", smear3_span(&clock, 1.25));
    /* No GPU: nothing is smeared (every body plain). */
    static Smear3 set;
    smear3_begin(&set, NULL);
    c = line(path, L, 7);
    CHECK(!smear3_add(&set, path, c, r, white, 0.0f) && smear3_send(&set, NULL), "smeared with no GPU");
    if (g_failed == 0) printf("smear3d: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
