/* =============================================================================
 * tests/test_blackhole3d.c: the black hole's physics (render3d/blackhole3d.h),
 * headless
 *
 * The sky's shader (engine_blackhole3d.glsl) steps its rays exactly as
 * blackhole3_trace does, so what is checked here is what the GPU draws:
 * the observer's distance gives the shadow the size asked for; a ray far
 * out bends by Einstein's 4M / b (and the next term); rays inside
 * b = 3 sqrt(3) M fall in and those just outside wind round and escape; the
 * traced ray from the observer meets the weak-field formula where the
 * shader hands over to it; the redshift is the ISCO's sqrt(1/2) face on,
 * and Doppler times gravity edge on; the thin disc's temperature is 0 at
 * the ISCO and 1 at its peak; the blackbody colour is white at 6,500 K;
 * the clock is in M / c.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/blackhole3d.h"
#include "render3d/depth3d.h"

static bool near(double a, double b, double tolerance)
{
    return SDL_fabs(a - b) <= tolerance;
}

/* The distance for a shadow of a given size gives that size back. */
static void test_distance(void)
{
    static const float ANGLES[] = { 0.01f, 0.05f, 0.1f, 0.3f, 0.6f };
    for (size_t i = 0; i < SDL_arraysize(ANGLES); i++) {
        const float d = blackhole3_distance(ANGLES[i]);
        CHECK(d > 3.0f);
        const double sine = BLACKHOLE3_SHADOW_B / (double)d * SDL_sqrt(1.0 - 2.0 / (double)d);
        CHECK(near(sine, SDL_sin(ANGLES[i]), 1e-5));
        /* The ray along the shadow's edge has the critical impact parameter. */
        CHECK(near(blackhole3_impact(d, ANGLES[i]), BLACKHOLE3_SHADOW_B, 1e-3));
    }
    /* 0.05 rad: about 103 M (1e9 suns: about 1,000 AU, with M = 9.87 AU). */
    CHECK(near(blackhole3_distance(0.05f), 103.0, 1.0));
    /* Out of range is kept in range. */
    CHECK(near(blackhole3_distance(5.0f), blackhole3_distance(BLACKHOLE3_MAX_ANGLE), 1e-4));
}

/* Far out, the bending is 4M / b + 15 pi M^2 / (4 b^2): within a hundredth. */
static void test_weak_field(void)
{
    static const float B[] = { 200.0f, 500.0f, 1000.0f, 3000.0f };
    for (size_t i = 0; i < SDL_arraysize(B); i++) {
        const double b = B[i];
        const double einstein = 4.0 / b;
        const double second = einstein + 15.0 * SDL_PI_D / (4.0 * b * b);
        const float bend = blackhole3_deflection(B[i]);
        CHECK(bend > 0.0f);
        CHECK(SDL_fabs(bend - einstein) / einstein < 0.01 + 15.0 * SDL_PI_D / (16.0 * b));   /* 4M/b, its next term allowed */
        CHECK(SDL_fabs(bend - second) / einstein < 0.01);
        /* The shader's far formula, head on, is the same two terms. */
        CHECK(near(blackhole3_far_deflection(B[i], 1.0f), second, 1e-6));
    }
    /* The bending grows as the ray passes nearer. */
    float last = 0.0f;
    float b = 400.0f;   /* a while, not a for: a float is not a loop counter */
    while (b >= 6.0f) {
        const float bend = blackhole3_deflection(b);
        CHECK(bend > last);
        last = bend;
        b *= 0.8f;
    }
}

/* Inside b_c = 3 sqrt(3) M a ray falls in; just outside it winds round
 * the photon sphere and escapes, bent by more than half a turn. */
static void test_capture(void)
{
    CHECK(near(BLACKHOLE3_SHADOW_B, 3.0 * SDL_sqrt(3.0), 1e-6));
    static const float INSIDE[] = { 0.5f, 2.0f, 4.0f, 5.0f, 5.15f, 5.19f };
    for (size_t i = 0; i < SDL_arraysize(INSIDE); i++) {
        CHECK(blackhole3_deflection(INSIDE[i]) < 0.0f);
        const Blackhole3Ray ray = blackhole3_trace(1.0f / 103.0f, INSIDE[i]);
        /* Through the horizon, or (just inside b_c) still winding round after every step. */
        CHECK(ray.captured && (ray.u >= 0.5f || ray.steps == BLACKHOLE3_STEPS));
    }
    CHECK(blackhole3_deflection(5.3f) > SDL_PI_F);   /* once more round the hole */
    CHECK(blackhole3_deflection(5.6f) > 0.0f && blackhole3_deflection(5.6f) < blackhole3_deflection(5.3f));
    const Blackhole3Ray out = blackhole3_trace(1.0f / 103.0f, 6.0f);
    CHECK(!out.captured && out.du < 0.0f && out.u == 0.0f);
}

/* The bending of the ray traced from the observer, as the shader works it
 * out: it set out at angle pi - 'angle' in its plane (from the hole towards
 * the eye: 0) and leaves along its asymptote, the angle phi where u = 0. */
static float traced_bend(float distance, float angle)
{
    const float b = blackhole3_impact(distance, angle);
    const Blackhole3Ray ray = blackhole3_trace(1.0f / distance, b);
    if (ray.captured) return -1.0f;
    return ray.phi - (SDL_PI_F - angle);
}

/* Where the shader stops tracing (b about 34 M for a 0.05 rad shadow) the
 * traced ray and the weak-field formula agree to a few thousandths of a
 * radian (the blend between them hides the rest); nearer, the traced ray
 * bends more, as the strong field does. */
static void test_hand_over(void)
{
    const float d = blackhole3_distance(0.05f);
    const float lapse = SDL_sqrtf(1.0f - 2.0f / d);
    static const float B[] = { 27.0f, 34.0f, 60.0f };
    for (size_t i = 0; i < SDL_arraysize(B); i++) {
        const float angle = SDL_asinf(B[i] * lapse / d);
        const float traced = traced_bend(d, angle);
        const float far = blackhole3_far_deflection(B[i], SDL_cosf(angle));
        CHECK(traced > 0.0f && near(traced, far, 0.005));
    }
    const float angle = SDL_asinf(8.0f * lapse / d);
    CHECK(traced_bend(d, angle) > blackhole3_far_deflection(8.0f, SDL_cosf(angle)));
}

/* g: the ISCO face on, sqrt(1/2) from far away; edge on, the lapse
 * sqrt(1 - 2M/r) times the Doppler factor sqrt((1 + v) / (1 - v)) of the
 * local orbital speed v = sqrt(M / (r - 2M)) (0.5 c at the ISCO). */
static void test_redshift(void)
{
    CHECK(near(blackhole3_redshift(6.0f, 0.0f, 1e9f), SDL_sqrt(0.5), 1e-5));
    static const float R[] = { 6.0f, 8.0f, 15.0f, 40.0f };
    for (size_t i = 0; i < SDL_arraysize(R); i++) {
        const double r = R[i];
        const double v = SDL_sqrt(1.0 / (r - 2.0));
        const double lapse = SDL_sqrt(1.0 - 2.0 / r);
        const float b = (float)(r / lapse);   /* sent along the orbit: tangential, as the local observer sees it */
        const float towards = blackhole3_redshift(R[i], b, 1e9f), away = blackhole3_redshift(R[i], -b, 1e9f);
        CHECK(near(towards, lapse * SDL_sqrt((1.0 + v) / (1.0 - v)), 1e-4));
        CHECK(near(away, lapse * SDL_sqrt((1.0 - v) / (1.0 + v)), 1e-4));
        CHECK(towards > 1.0f);   /* the approaching side is bluer even at the ISCO: Doppler beats the well */
        CHECK(away < towards);
    }
    CHECK(near(blackhole3_redshift(6.0f, 6.0f / (float)SDL_sqrt(2.0 / 3.0), 1e9f), SDL_sqrt(2.0), 1e-4));
    /* The observer at D sees it a little bluer: light falling into its well. */
    CHECK(near(blackhole3_redshift(10.0f, 0.0f, 103.0f) / blackhole3_redshift(10.0f, 0.0f, 1e9f),
               1.0 / SDL_sqrt(1.0 - 2.0 / 103.0), 1e-5));
}

/* T ~ r^(-3/4) (1 - sqrt(6/r))^(1/4): 0 at the ISCO, 1 at 49/6 M, falling outwards. */
static void test_temperature(void)
{
    CHECK(blackhole3_disc_temperature(BLACKHOLE3_ISCO) == 0.0f);
    CHECK(blackhole3_disc_temperature(4.0f) == 0.0f);
    CHECK(near(blackhole3_disc_temperature(BLACKHOLE3_PEAK_R), 1.0, 1e-5));
    CHECK(blackhole3_disc_temperature(6.01f) < 0.5f);
    for (int i = 0; i < 1079; i++) {   /* r from 6.05 to 59.95, a step of 0.05 */
        const float r = 6.05f + 0.05f * (float)i;
        CHECK(blackhole3_disc_temperature(r) <= 1.0f + 1e-5f);
    }
    CHECK(blackhole3_disc_temperature(BLACKHOLE3_PEAK_R - 0.3f) < 1.0f);
    CHECK(blackhole3_disc_temperature(BLACKHOLE3_PEAK_R + 0.3f) < 1.0f);
    const double ratio = blackhole3_disc_temperature(1000.0f) / blackhole3_disc_temperature(2000.0f);
    CHECK(near(ratio, SDL_pow(2.0, 0.75), 0.03));
}

/* 6,500 K is white; cooler is redder and dimmer, hotter bluer and brighter. */
static void test_blackbody(void)
{
    const Color white = blackhole3_blackbody(6500.0f);
    CHECK(near(white.r, 1.0, 1e-5) && near(white.g, 1.0, 1e-5) && near(white.b, 1.0, 1e-5));
    const Color warm = blackhole3_blackbody(3000.0f), hot = blackhole3_blackbody(20000.0f);
    CHECK(warm.r > warm.g && warm.g > warm.b && warm.g < 1.0f);
    CHECK(hot.b > hot.g && hot.g > hot.r && hot.g > 1.0f);
    const Color none = blackhole3_blackbody(0.0f);
    CHECK(none.r == 0.0f && none.g == 0.0f && none.b == 0.0f);
}

/* The clock in M / c: 4,925.491 s is one for 1e9 suns; an inner orbit
 * (2 pi 6^1.5 M / c) takes about 5.3 days. */
static void test_clock(void)
{
    CHECK(near(blackhole3_clock_m(4925.491, 1e9f), 1.0, 1e-5));
    CHECK(near(blackhole3_clock_m(4925.491, 0.0f), 1.0, 1e-5));
    CHECK(near(blackhole3_clock_m(4.925491e-6, 1.0f), 1.0, 1e-5));
    const double orbit_days = 2.0 * SDL_PI_D * SDL_pow(6.0, 1.5) * BLACKHOLE3_SECONDS_PER_M_SUN * 1e9 / 86400.0;
    CHECK(orbit_days > 5.0 && orbit_days < 5.5);
}

/* The scene's hole is off unless a game turns it on; the default is a
 * 0.05 rad shadow with a disc tilted towards the eye. */
static void test_defaults(void)
{
    Depth3Scene scene;
    depth3_scene_default(&scene);
    CHECK(scene.hole.radius == 0.0f);
    Depth3BlackHole hole;
    depth3_black_hole_default(&hole);
    CHECK(near(hole.radius, 0.05, 1e-6) && hole.disc_outer > BLACKHOLE3_ISCO && hole.brightness > 0.0f);
    CHECK(near(vec3_length(hole.dir), 1.0, 1e-5) && near(vec3_length(hole.disc_normal), 1.0, 1e-5));
    /* 15 degrees from edge on, its near side seen from above. */
    CHECK(near(-vec3_dot(hole.disc_normal, hole.dir), SDL_sin(15.0 * SDL_PI_D / 180.0), 1e-4));
}

int main(void)
{
    printf("test_blackhole3d\n");
    test_distance();
    test_weak_field();
    test_capture();
    test_hand_over();
    test_redshift();
    test_temperature();
    test_blackbody();
    test_clock();
    test_defaults();
    return test_finish();
}
