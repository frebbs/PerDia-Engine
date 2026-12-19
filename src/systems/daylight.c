/* =============================================================================
 * systems/daylight.c: the light of an hour from the sun's arc and the keys
 * (systems/daylight.h)
 *
 * Three steps, each a pure function: where the sun and the moon are (the
 * arc: spherical astronomy in doubles, then narrowed to floats), what the
 * keys say for the sun's height (a smooth step between the two keys round
 * it), and what is laid on top of that (the fades at the horizon, the
 * moonlight).
 * ============================================================================= */

#include "systems/daylight.h"

#include <SDL3/SDL.h>
#include "core/math.h"

/* A smooth step of 'x' from 'lo' (0) to 'hi' (1), clamped either side. */
static float ramp(float lo, float hi, float x)
{
    return smoothstepf(clampf((x - lo) / (hi - lo), 0.0f, 1.0f));
}

/* ---- The arc ----------------------------------------------------------------------- */

DayArc day_arc_default(void)
{
    return (DayArc){
        .latitude = 45.0f * SDL_PI_F / 180.0f,
        .declination = 0.0f,
        .heading = 0.0f,
        .moon_days = 8.0f,
        .moon_phase = 0.5f,
    };
}

float day_declination(float tilt, float year_fraction)
{
    return tilt * SDL_sinf(2.0f * SDL_PI_F * year_fraction);
}

/* The direction of a body at hour angle 'h' (radians, 0 when it is highest)
 * and declination 'dec', seen from 'arc''s latitude and turned by its
 * heading: x east, y up, z north. The rows of the rotation from the sky's
 * frame (the planet's axis) to the ground's; each has length 1, so the
 * answer has too. */
static Vec3 body_dir(const DayArc *arc, double h, double dec)
{
    const double lat = (double)arc->latitude;
    const double up = SDL_sin(lat) * SDL_sin(dec) + SDL_cos(lat) * SDL_cos(dec) * SDL_cos(h);
    const double east = -SDL_cos(dec) * SDL_sin(h);   /* before noon (h < 0) the sun is in the east */
    const double north = SDL_cos(lat) * SDL_sin(dec) - SDL_sin(lat) * SDL_cos(dec) * SDL_cos(h);
    const double c = SDL_cos((double)arc->heading), s = SDL_sin((double)arc->heading);
    return vec3((float)(east * c + north * s), (float)up, (float)(north * c - east * s));
}

/* The sun's hour angle at 'fraction' of the day: 0 at noon, -pi at midnight. */
static double sun_hour_angle(double fraction)
{
    return 2.0 * (double)SDL_PI_D * (fraction - 0.5);
}

Vec3 day_sun_dir(const DayArc *arc, double fraction)
{
    return body_dir(arc, sun_hour_angle(fraction), (double)arc->declination);
}

double day_sunrise_hour(const DayArc *arc)
{
    /* The sun's centre is on the horizon (height 0) where
     * cos(h) = -tan(lat) tan(dec): no answer when the sun never sets or
     * never rises. */
    const double x = -SDL_tan((double)arc->latitude) * SDL_tan((double)arc->declination);
    if (x <= -1.0) return 0.0;    /* up all day */
    if (x >= 1.0) return 12.0;    /* down all day */
    const double h = SDL_acos(x);   /* the hour angle of sunset, 0 .. pi */
    return 12.0 - h * 12.0 / (double)SDL_PI_D;
}

float day_daylight_of_height(float height)
{
    return ramp(DAY_DAYLIGHT_DARK, DAY_DAYLIGHT_FULL, height);
}

float day_daylight(const DayArc *arc, double fraction)
{
    return day_daylight_of_height(day_sun_dir(arc, fraction).y);
}

/* ---- The keys ---------------------------------------------------------------------- */

/* One key, written as a row of the table below. */
#define KEY(h, sun, zen, hor, amb, up, stars, ev) { (h), sun, zen, hor, amb, up, (stars), (ev) }
#define RGB(r, g, b) { (r), (g), (b), 1.0f }

/* The engine's day, by the sun's height (tuned by eye in the DAY lab, not
 * derived): deep night until the sun is 17 degrees down (-0.30), twilight
 * at 6 degrees down (-0.10), sunrise at 0, low morning sun at 6 degrees
 * (0.10), day from 17 degrees (0.30), noon colours near the lit pass's own
 * default scene (depth3_scene_default) with the sun overhead. The
 * exposure lifts the night by 2.5 stops, so a moonlit night reads as
 * night and still shows the ground. */
static const DayKey DEFAULT_KEYS[] = {
    KEY(-1.00f, RGB(0, 0, 0), RGB(0.004f, 0.006f, 0.016f), RGB(0.008f, 0.011f, 0.022f),
        RGB(0.008f, 0.009f, 0.014f), RGB(0.006f, 0.008f, 0.014f), 1.0f, 2.5f),
    KEY(-0.30f, RGB(0, 0, 0), RGB(0.004f, 0.006f, 0.016f), RGB(0.008f, 0.011f, 0.022f),
        RGB(0.008f, 0.009f, 0.014f), RGB(0.006f, 0.008f, 0.014f), 1.0f, 2.5f),
    KEY(-0.10f, RGB(0, 0, 0), RGB(0.030f, 0.050f, 0.120f), RGB(0.140f, 0.095f, 0.120f),
        RGB(0.022f, 0.022f, 0.032f), RGB(0.020f, 0.026f, 0.042f), 0.5f, 2.0f),
    KEY(0.00f, RGB(1.00f, 0.42f, 0.16f), RGB(0.100f, 0.170f, 0.360f), RGB(0.820f, 0.440f, 0.250f),
        RGB(0.060f, 0.050f, 0.050f), RGB(0.060f, 0.070f, 0.100f), 0.0f, 1.0f),
    KEY(0.10f, RGB(1.25f, 0.78f, 0.44f), RGB(0.140f, 0.260f, 0.550f), RGB(0.760f, 0.560f, 0.420f),
        RGB(0.080f, 0.080f, 0.090f), RGB(0.080f, 0.100f, 0.140f), 0.0f, 0.4f),
    KEY(0.30f, RGB(1.40f, 1.15f, 0.90f), RGB(0.180f, 0.340f, 0.700f), RGB(0.520f, 0.600f, 0.720f),
        RGB(0.090f, 0.100f, 0.120f), RGB(0.100f, 0.130f, 0.180f), 0.0f, 0.1f),
    KEY(1.00f, RGB(1.55f, 1.45f, 1.30f), RGB(0.180f, 0.360f, 0.760f), RGB(0.550f, 0.650f, 0.800f),
        RGB(0.100f, 0.110f, 0.130f), RGB(0.120f, 0.160f, 0.220f), 0.0f, 0.0f),
};
#undef KEY
#undef RGB

void day_keys_default(DayKeys *keys)
{
    SDL_memset(keys, 0, sizeof *keys);
    keys->count = (int)SDL_arraysize(DEFAULT_KEYS);
    for (int i = 0; i < keys->count; i++) keys->keys[i] = DEFAULT_KEYS[i];
    keys->moonlight = (Color){ 0.030f, 0.036f, 0.055f, 1.0f };
    keys->moon_disc = (Color){ 0.60f, 0.62f, 0.66f, 1.0f };
    keys->moon_size = 0.03f;
}

static Color mix_color(Color a, Color b, float t)
{
    return (Color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f };
}

static Color add_color(Color a, Color b, float k)
{
    return (Color){ a.r + b.r * k, a.g + b.g * k, a.b + b.b * k, 1.0f };
}

/* The keys' look at sun height 'h': the two keys round it blended by a
 * smooth step (flat at both keys, so the light's rate of change is
 * continuous too, and never outside the two keys' values: no overshoot
 * into negative colours), the first or the last key beyond them. */
static DayKey keyed(const DayKeys *keys, float h)
{
    const int n = SDL_clamp(keys->count, 1, DAY_KEYS_MAX);
    if (h <= keys->keys[0].height) return keys->keys[0];
    for (int i = 0; i + 1 < n; i++) {
        const DayKey *a = &keys->keys[i], *b = &keys->keys[i + 1];
        if (h >= b->height) continue;
        const float span = b->height - a->height;
        const float t = span > 0.0f ? ramp(0.0f, 1.0f, (h - a->height) / span) : 1.0f;
        DayKey k;
        k.height = h;
        k.sun = mix_color(a->sun, b->sun, t);
        k.zenith = mix_color(a->zenith, b->zenith, t);
        k.horizon = mix_color(a->horizon, b->horizon, t);
        k.ambient = mix_color(a->ambient, b->ambient, t);
        k.sky_up = mix_color(a->sky_up, b->sky_up, t);
        k.stars = a->stars + (b->stars - a->stars) * t;
        k.ev = a->ev + (b->ev - a->ev) * t;
        return k;
    }
    return keys->keys[n - 1];
}

/* ---- The light ----------------------------------------------------------------------- */

/* The moon on day 'day' at 'fraction': its direction, and its phase (0..1). */
static Vec3 moon_place(const DayArc *arc, Uint64 day, double fraction, double *phase)
{
    const double days = (double)day + fraction;
    double p = SDL_fmod((double)arc->moon_phase + days / (double)arc->moon_days, 1.0);
    if (p < 0.0) p += 1.0;
    *phase = p;
    const double turn = 2.0 * (double)SDL_PI_D * p;
    /* Behind the sun by its phase (a full moon opposite it), and on the
     * other side of the equator from it when full. */
    return body_dir(arc, sun_hour_angle(fraction) - turn, (double)arc->declination * SDL_cos(turn));
}

void day_light_at(const DayKeys *keys, const DayArc *arc, Uint64 day, double fraction, DayLight *out)
{
    DayKeys own_keys;
    if (keys == NULL || keys->count <= 0) {
        day_keys_default(&own_keys);
        if (keys != NULL) {   /* the game's moon, the engine's keys */
            own_keys.moonlight = keys->moonlight;
            own_keys.moon_disc = keys->moon_disc;
            own_keys.moon_size = keys->moon_size;
        }
        keys = &own_keys;
    }
    const DayArc own_arc = day_arc_default();
    if (arc == NULL) arc = &own_arc;
    SDL_memset(out, 0, sizeof *out);
    out->day = day;
    out->hour = fraction * 24.0;
    out->sun_dir = day_sun_dir(arc, fraction);
    out->sun_height = out->sun_dir.y;
    out->daylight = day_daylight_of_height(out->sun_height);

    const DayKey k = keyed(keys, out->sun_height);
    out->sun = color_scale(k.sun, ramp(DAY_SUN_FADE_LOW, DAY_SUN_FADE_HIGH, out->sun_height));
    out->sun.a = 1.0f;
    out->zenith = k.zenith;
    out->horizon = k.horizon;
    out->ambient = k.ambient;
    out->sky_up = k.sky_up;
    out->stars = k.stars;
    out->ev = k.ev;

    if (arc->moon_days > 0.0f) {
        double phase;
        out->moon_dir = moon_place(arc, day, fraction, &phase);
        out->moon_height = out->moon_dir.y;
        out->moon_lit = (float)(0.5 - 0.5 * SDL_cos(2.0 * (double)SDL_PI_D * phase));
        /* Moonlight: up and lit, and only where the day does not drown it. */
        const float k_moon = out->moon_lit * ramp(DAY_SUN_FADE_LOW, DAY_SUN_FADE_HIGH, out->moon_height)
                           * (1.0f - out->daylight);
        out->moonlight = color_scale(keys->moonlight, k_moon);
        out->moonlight.a = 1.0f;
        out->ambient = add_color(out->ambient, keys->moonlight, k_moon);
        out->moon_disc = keys->moon_disc;
        out->moon_size = keys->moon_size;
    } else {
        out->moon_dir = vec3(0.0f, -1.0f, 0.0f);
        out->moon_height = -1.0f;
    }
}

void day_light(const DayKeys *keys, const DayArc *arc, const DayClock *c, float alpha, DayLight *out)
{
    Uint64 day;
    const double f = day_clock_fraction(c, alpha, &day);
    day_light_at(keys, arc, day, f, out);
}
