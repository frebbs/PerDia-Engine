/* =============================================================================
 * render3d/blackhole3d.c: the physics of a black hole in the sky (see blackhole3d.h)
 *
 * The ray stepping here is the shader's (assets/shaders/engine_blackhole3d.glsl:
 * hole_rk4 and the loop in hole_image), written the same way so the tests
 * check what the GPU draws. Everything is in the hole's units (M = 1).
 * ============================================================================= */

#include "render3d/blackhole3d.h"

#include <SDL3/SDL.h>

/* The orbit equation as two first-order ones: the state is (u, u') and
 * its rate with phi is (u', 3u^2 - u). */
typedef struct HoleState { float u, w; } HoleState;

static HoleState rate(HoleState s)
{
    return (HoleState){ s.w, 3.0f * s.u * s.u - s.u };
}

/* One fourth-order Runge-Kutta step of 'h' radians: four rates taken across
 * the step, weighted 1, 2, 2, 1. Its error per step is about h^5. */
static HoleState rk4(HoleState s, float h)
{
    const HoleState k1 = rate(s);
    const HoleState k2 = rate((HoleState){ s.u + 0.5f * h * k1.u, s.w + 0.5f * h * k1.w });
    const HoleState k3 = rate((HoleState){ s.u + 0.5f * h * k2.u, s.w + 0.5f * h * k2.w });
    const HoleState k4 = rate((HoleState){ s.u + h * k3.u, s.w + h * k3.w });
    return (HoleState){ s.u + h / 6.0f * (k1.u + 2.0f * k2.u + 2.0f * k3.u + k4.u),
                        s.w + h / 6.0f * (k1.w + 2.0f * k2.w + 2.0f * k3.w + k4.w) };
}

/* The shadow's sine seen from distance d: (b_c / d) sqrt(1 - 2 / d). */
static double shadow_sine(double d)
{
    return (double)BLACKHOLE3_SHADOW_B / d * SDL_sqrt(1.0 - 2.0 / d);
}

float blackhole3_distance(float angle)
{
    const double a = SDL_clamp((double)angle, 1e-4, (double)BLACKHOLE3_MAX_ANGLE);
    const double target = SDL_sin(a);
    /* shadow_sine falls from 1 at d = 3 (the photon sphere) towards 0: bisect. */
    double lo = 3.0, hi = 1e7;
    for (int i = 0; i < 80; i++) {
        const double mid = 0.5 * (lo + hi);
        if (shadow_sine(mid) > target) lo = mid; else hi = mid;
    }
    return (float)(0.5 * (lo + hi));
}

float blackhole3_impact(float distance, float angle)
{
    return distance * SDL_sinf(angle) / SDL_sqrtf(1.0f - 2.0f / distance);
}

Blackhole3Ray blackhole3_trace(float u_start, float b)
{
    /* u' at the start, from the orbit's first integral (u')^2 = 1/b^2 - u^2 (1 - 2u). */
    const float w0 = 1.0f / (b * b) - u_start * u_start * (1.0f - 2.0f * u_start);
    HoleState s = { u_start, SDL_sqrtf(SDL_max(w0, 0.0f)) };
    float phi = 0.0f;
    for (int i = 0; i < BLACKHOLE3_STEPS; i++) {
        const HoleState next = rk4(s, BLACKHOLE3_STEP);
        if (next.u >= 0.5f) {
            return (Blackhole3Ray){ true, phi + BLACKHOLE3_STEP, next.u, next.w, i + 1 };
        }
        if (next.u <= 0.0f) {
            /* Out to infinity (u = 0): where, between the two steps (a straight line). */
            const float k = s.u / SDL_max(s.u - next.u, 1e-12f);
            return (Blackhole3Ray){ false, phi + BLACKHOLE3_STEP * k, 0.0f, next.w, i + 1 };
        }
        s = next;
        phi += BLACKHOLE3_STEP;
    }
    return (Blackhole3Ray){ true, phi, s.u, s.w, BLACKHOLE3_STEPS };   /* still winding: counted as captured */
}

float blackhole3_deflection(float b)
{
    const Blackhole3Ray ray = blackhole3_trace(0.0f, b);
    /* A straight line turns pi round the hole from infinity to infinity; the rest is the bending. */
    return ray.captured ? -1.0f : ray.phi - SDL_PI_F;
}

float blackhole3_far_deflection(float b, float cos_angle)
{
    const float k = 1.0f + cos_angle;   /* 2 head on, 0 looking straight away */
    return 2.0f / b * k + 15.0f * SDL_PI_F / 8.0f / (b * b) * k;
}

float blackhole3_redshift(float r, float lz, float distance)
{
    const float omega = 1.0f / SDL_sqrtf(r * r * r);   /* sqrt(M / r^3), M = 1 */
    return SDL_sqrtf(1.0f - 3.0f / r) / ((1.0f - omega * lz) * SDL_sqrtf(1.0f - 2.0f / distance));
}

float blackhole3_disc_temperature(float r)
{
    if (r <= BLACKHOLE3_ISCO) return 0.0f;
    /* (r^-3 (1 - sqrt(6 / r)))^(1/4), over its value at r = 49/6 (0.12726...). */
    const float peak = BLACKHOLE3_PEAK_R;
    const float top = SDL_powf((1.0f - SDL_sqrtf(BLACKHOLE3_ISCO / peak)) / (peak * peak * peak), 0.25f);
    return SDL_powf((1.0f - SDL_sqrtf(BLACKHOLE3_ISCO / r)) / (r * r * r), 0.25f) / top;
}

/* Planck's curve at wavelength 'microns' and 'kelvin', without its constant
 * factor: lambda^-5 / (exp(c2 / (lambda T)) - 1), c2 = hc / k = 14,388 um K.
 * The exponent is kept below 80 (a float's exp overflows near 88). */
static float planck(float microns, float kelvin)
{
    const float x = SDL_min(14388.0f / (microns * kelvin), 80.0f);
    return 1.0f / (SDL_powf(microns, 5.0f) * (SDL_expf(x) - 1.0f));
}

Color blackhole3_blackbody(float kelvin)
{
    if (kelvin <= 0.0f) return (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    const float white = 6500.0f;
    return (Color){ planck(0.610f, kelvin) / planck(0.610f, white), planck(0.550f, kelvin) / planck(0.550f, white),
                    planck(0.465f, kelvin) / planck(0.465f, white), 1.0f };
}

float blackhole3_clock_m(double seconds, float mass_suns)
{
    const double mass = mass_suns > 0.0f ? (double)mass_suns : 1e9;
    return (float)(seconds / (BLACKHOLE3_SECONDS_PER_M_SUN * mass));
}
