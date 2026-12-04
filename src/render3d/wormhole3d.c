/* =============================================================================
 * render3d/wormhole3d.c: the optics of a wormhole in the sky (see wormhole3d.h)
 *
 * The rays are traced here, on the CPU, into a table the shader reads
 * (assets/shaders/engine_wormhole3d.glsl: worm_bend is wormhole3_table_bend,
 * written the same way). Everything is in the throat's units (radius 1).
 * ============================================================================= */

#include "render3d/wormhole3d.h"

#include <SDL3/SDL.h>

/* The ray's state: where it is (l), how fast l changes (p), and how far
 * round the throat it has gone (phi). */
typedef struct WormState { float l, p, phi; } WormState;

static float lens_kept(float lens)
{
    return SDL_clamp(lens, WORMHOLE3_MIN_LENS, WORMHOLE3_MAX_LENS);
}

float wormhole3_radius(float l, float lens)
{
    const float m = lens_kept(lens);
    const float x = 2.0f * SDL_fabsf(l) / (SDL_PI_F * m);
    return 1.0f + m * (x * SDL_atanf(x) - 0.5f * SDL_logf(1.0f + x * x));
}

float wormhole3_slope(float l, float lens)
{
    const float m = lens_kept(lens);
    const float x = 2.0f * SDL_fabsf(l) / (SDL_PI_F * m);
    const float slope = 2.0f / SDL_PI_F * SDL_atanf(x);
    return l < 0.0f ? -slope : slope;
}

/* The state's rate along the ray, for impact parameter 'b'. */
static WormState rate(WormState s, float b, float m)
{
    const float r = wormhole3_radius(s.l, m);
    return (WormState){ s.p, b * b * wormhole3_slope(s.l, m) / (r * r * r), b / (r * r) };
}

/* One fourth-order Runge-Kutta step of length 'h'. */
static WormState rk4(WormState s, float h, float b, float m)
{
    const WormState k1 = rate(s, b, m);
    const WormState k2 = rate((WormState){ s.l + 0.5f * h * k1.l, s.p + 0.5f * h * k1.p, 0.0f }, b, m);
    const WormState k3 = rate((WormState){ s.l + 0.5f * h * k2.l, s.p + 0.5f * h * k2.p, 0.0f }, b, m);
    const WormState k4 = rate((WormState){ s.l + h * k3.l, s.p + h * k3.p, 0.0f }, b, m);
    return (WormState){ s.l + h / 6.0f * (k1.l + 2.0f * k2.l + 2.0f * k3.l + k4.l),
                        s.p + h / 6.0f * (k1.p + 2.0f * k2.p + 2.0f * k3.p + k4.p),
                        s.phi + h / 6.0f * (k1.phi + 2.0f * k2.phi + 2.0f * k3.phi + k4.phi) };
}

float wormhole3_distance(float angle, float lens)
{
    const float a = SDL_clamp(angle, 1e-4f, WORMHOLE3_MAX_ANGLE);
    const double target = 1.0 / SDL_sin((double)a);
    /* r grows with l, and r(l) <= 1 + l: the answer lies between 0 and
     * where r passes the target (doubled until it does). */
    double lo = 0.0, hi = target;
    while (wormhole3_radius((float)hi, lens) < target) hi *= 2.0;
    for (int i = 0; i < 60; i++) {
        const double mid = 0.5 * (lo + hi);
        if (wormhole3_radius((float)mid, lens) < target) lo = mid; else hi = mid;
    }
    return (float)(0.5 * (lo + hi));
}

Wormhole3Ray wormhole3_trace(float l0, float angle, float lens)
{
    const float m = lens_kept(lens);
    const float b = wormhole3_radius(l0, m) * SDL_sinf(angle);
    WormState s = { l0, -SDL_cosf(angle), 0.0f };   /* heading in: l falls at first if angle < pi / 2 */
    for (int i = 0; i < WORMHOLE3_STEPS; i++) {
        const float r = wormhole3_radius(s.l, m);
        s = rk4(s, WORMHOLE3_STEP * r, b, m);
        const bool away = s.l * s.p > 0.0f;   /* |l| growing */
        if (away && SDL_fabsf(s.l) >= WORMHOLE3_FAR) {
            /* It leaves along its direction there: p out along l, b / r
             * across; through the throat, the far sky is read half a turn on
             * (the header: a ray straight through goes on unbent). */
            const bool through = s.l < 0.0f;
            const float out_r = wormhole3_radius(s.l, m);
            const float heading = s.phi + SDL_atan2f(b / out_r, SDL_fabsf(s.p)) + (through ? SDL_PI_F : 0.0f);
            return (Wormhole3Ray){ through, false, heading, heading - (SDL_PI_F - angle), s.l, i + 1 };
        }
    }
    const float heading = s.phi + (s.l < 0.0f ? SDL_PI_F : 0.0f);
    return (Wormhole3Ray){ s.l < 0.0f, true, heading, heading - (SDL_PI_F - angle), s.l, WORMHOLE3_STEPS };
}

float wormhole3_deflection(float b, float lens)
{
    const float r = wormhole3_radius(WORMHOLE3_FAR, lens);
    if (b >= r) return 0.0f;
    const float angle = SDL_asinf(b / r);
    const Wormhole3Ray ray = wormhole3_trace(WORMHOLE3_FAR, angle, lens);
    return ray.through || ray.trapped ? -1.0f : ray.bend;
}

static float edge_kept(float edge)
{
    return SDL_clamp(edge, WORMHOLE3_ROW_MIN, WORMHOLE3_MAX_ANGLE);
}

float wormhole3_row_edge(int i)
{
    const float k = (float)SDL_clamp(i, 0, WORMHOLE3_ROWS - 1) / (float)(WORMHOLE3_ROWS - 1);
    return WORMHOLE3_ROW_MIN * SDL_powf(WORMHOLE3_MAX_ANGLE / WORMHOLE3_ROW_MIN, k);
}

void wormhole3_rows(float lens, float *out)
{
    for (int i = 0; i < WORMHOLE3_ROWS; i++) {
        wormhole3_table(wormhole3_row_edge(i), lens, out + (size_t)i * WORMHOLE3_TABLE);   /* row i starts i tables in */
    }
}

void wormhole3_table_at(const float *rows, float edge, float *out)
{
    const float at = SDL_logf(edge_kept(edge) / WORMHOLE3_ROW_MIN) / SDL_logf(WORMHOLE3_MAX_ANGLE / WORMHOLE3_ROW_MIN)
                   * (float)(WORMHOLE3_ROWS - 1);
    const int i = SDL_clamp((int)at, 0, WORMHOLE3_ROWS - 2);
    const float k = SDL_clamp(at - (float)i, 0.0f, 1.0f);
    const float *lo = rows + (size_t)i * WORMHOLE3_TABLE, *hi = lo + WORMHOLE3_TABLE;   /* two rows side by side */
    for (int n = 0; n < WORMHOLE3_TABLE; n++) out[n] = lo[n] * (1.0f - k) + hi[n] * k;
}

float wormhole3_table_angle(int i, float edge)
{
    const float e = edge_kept(edge);
    const int half = WORMHOLE3_TABLE_HALF;
    if (i < half) {
        const float q = (float)i / (float)(half - 1);
        return e * (1.0f - SDL_powf(WORMHOLE3_EDGE, q));
    }
    const float q = (float)(i - half) / (float)(half - 1);
    const float d = WORMHOLE3_EDGE * e, span = SDL_PI_F - e;
    return e + d * (SDL_powf(1.0f + span / d, q) - 1.0f);
}

void wormhole3_table(float edge, float lens, float *out)
{
    const float e = edge_kept(edge);
    const float l0 = wormhole3_distance(e, lens);
    for (int i = 0; i < WORMHOLE3_TABLE; i++) {
        out[i] = wormhole3_trace(l0, wormhole3_table_angle(i, e), lens).bend;
    }
}

float wormhole3_table_bend(const float *table, float edge, float t)
{
    const float e = edge_kept(edge);
    const int half = WORMHOLE3_TABLE_HALF;
    float q;
    int first;
    if (t < e) {   /* inside: t = e (1 - EDGE^q), so q = ln(1 - t / e) / ln EDGE */
        q = SDL_logf(SDL_max(1.0f - t / e, WORMHOLE3_EDGE)) / SDL_logf(WORMHOLE3_EDGE);
        first = 0;
    } else {       /* outside: t = e + d ((1 + span / d)^q - 1) */
        const float d = WORMHOLE3_EDGE * e, span = SDL_PI_F - e;
        q = SDL_logf(1.0f + SDL_max(t - e, 0.0f) / d) / SDL_logf(1.0f + span / d);
        first = half;
    }
    const float at = SDL_clamp(q, 0.0f, 1.0f) * (float)(half - 1);
    const int i = SDL_min((int)at, half - 2);
    const float k = at - (float)i;
    return table[first + i] * (1.0f - k) + table[first + i + 1] * k;
}
