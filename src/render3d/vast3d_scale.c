/* =============================================================================
 * render3d/vast3d_scale.c: scale layers and the scale bar (see
 * render3d/vast3d.h)
 *
 * LAYERS. On the axis x = log10(view scale), two neighbouring layers of
 * scales L_hi > L_lo meet at the middle m = (log10 L_hi + log10 L_lo) / 2.
 * Across a band of width b round m (b at most log10 L_hi - log10 L_lo, so
 * two bands never overlap), the larger fades out as the smaller fades in:
 *     t = (x - (m - b / 2)) / b,   larger: smooth(t),   smaller: 1 - smooth(t)
 * with smooth(t) = 3t^2 - 2t^3 for t in 0..1 (the smoothstep: no step and no
 * kink, so nothing pops and nothing jerks as the zoom goes through). A
 * layer's weight is its fade-in from the larger neighbour times its fade-out
 * to the smaller; a layer that STAYS has no fade-out.
 *
 * THE UNITS, by definition (IAU 2012 and 2015): the astronomical unit is
 * 149,597,870,700 m exactly; the parsec is the distance at which 1 AU spans
 * one second of arc, 648,000 / pi AU; the light year is c (299,792,458 m/s)
 * times a Julian year (365.25 days of 86,400 s).
 * ============================================================================= */
#include "render3d/vast3d.h"

#include <SDL3/SDL_stdinc.h>

#define AU_M     149597870700.0
#define PARSEC_M (648000.0 / SDL_PI_D * AU_M)
#define LY_M     (299792458.0 * 365.25 * 86400.0)

/* ---- Layers ------------------------------------------------------------------------ */

static double smooth(double t)
{
    t = SDL_clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/* The share of the larger of two neighbours, 'hi' and 'lo' (log10 of their
 * scales), at x: 1 above the band, 0 below it. */
static double larger_share(double hi, double lo, double band, double x)
{
    const double b = SDL_min(band, hi - lo);
    const double m = 0.5 * (hi + lo);
    if (b <= 0.0) return x >= m ? 1.0 : 0.0;
    return smooth((x - (m - 0.5 * b)) / b);
}

bool vast3_layer_weights(const Vast3Layer *layers, int count, double view, double band, float *weights)
{
    if (weights == NULL || count < 1 || count > VAST3_MAX_LAYERS) return false;
    for (int i = 0; i < count; i++) weights[i] = 0.0f;
    if (layers == NULL || !(view > 0.0)) return false;
    double logs[VAST3_MAX_LAYERS];
    for (int i = 0; i < count; i++) {
        if (!(layers[i].scale > 0.0)) return false;
        logs[i] = SDL_log10(layers[i].scale);
        if (i > 0 && !(logs[i] < logs[i - 1])) return false;   /* the scales must fall */
    }
    const double x = SDL_log10(view);
    const double b = band > 0.0 ? band : 1.0;
    for (int i = 0; i < count; i++) {
        const double in = i > 0 ? 1.0 - larger_share(logs[i - 1], logs[i], b, x) : 1.0;
        const double out = (i < count - 1 && !layers[i].stays) ? larger_share(logs[i], logs[i + 1], b, x) : 1.0;
        weights[i] = (float)(in * out);
    }
    return true;
}

/* ---- Units ------------------------------------------------------------------------- */

/* A unit, and the least length told in it (shorter goes to the next one). */
typedef struct LengthUnit {
    const char *name;
    double metres;
    double from;
} LengthUnit;

enum { UNIT_COUNT = 7 };

static const LengthUnit PARSEC_UNITS[UNIT_COUNT] = {
    { "Gpc", PARSEC_M * 1e9, PARSEC_M * 1e9 }, { "Mpc", PARSEC_M * 1e6, PARSEC_M * 1e6 },
    { "kpc", PARSEC_M * 1e3, PARSEC_M * 1e3 }, { "pc", PARSEC_M, PARSEC_M * 0.1 },
    { "AU", AU_M, AU_M * 0.01 },               { "km", 1e3, 1e3 },
    { "m", 1.0, 0.0 },
};
static const LengthUnit LY_UNITS[UNIT_COUNT] = {
    { "Gly", LY_M * 1e9, LY_M * 1e9 }, { "Mly", LY_M * 1e6, LY_M * 1e6 },
    { "kly", LY_M * 1e3, LY_M * 1e3 }, { "ly", LY_M, LY_M * 0.1 },
    { "AU", AU_M, AU_M * 0.01 },       { "km", 1e3, 1e3 },
    { "m", 1.0, 0.0 },
};

/* The unit 'metres' is told in: the largest whose 'from' it reaches. */
static const LengthUnit *unit_for(double metres, Vast3Units units)
{
    const LengthUnit *list = units == VAST3_UNITS_LIGHT_YEARS ? LY_UNITS : PARSEC_UNITS;
    for (int i = 0; i < UNIT_COUNT - 1; i++) {
        if (metres >= list[i].from) return &list[i];
    }
    return &list[UNIT_COUNT - 1];
}

/* 'value' written with 'decimals' places, and a comma between each three
 * figures of a whole number from 1,000 up: "20,000", "0.05". */
static void write_number(double value, int decimals, char *out, int size)
{
    if (decimals > 0 || value < 1000.0) {
        SDL_snprintf(out, (size_t)size, "%.*f", SDL_max(decimals, 0), value);
        return;
    }
    char digits[32];
    SDL_snprintf(digits, sizeof digits, "%.0f", value);
    const int n = (int)SDL_strlen(digits);
    int w = 0;
    for (int i = 0; i < n && w < size - 1; i++) {
        if (i > 0 && (n - i) % 3 == 0 && w < size - 2) out[w++] = ',';
        out[w++] = digits[i];
    }
    out[w] = '\0';
}

/* Strips the zeros a fixed number of decimals leaves at the end ("0.500"
 * to "0.5", "2.00" to "2"). */
static void strip_zeros(char *s)
{
    if (SDL_strchr(s, '.') == NULL) return;
    size_t n = SDL_strlen(s);
    while (n > 0 && s[n - 1] == '0') s[--n] = '\0';
    if (n > 0 && s[n - 1] == '.') s[n - 1] = '\0';
}

/* ---- The scale bar ------------------------------------------------------------------ */

Vast3ScaleBar vast3_scale_bar(double metres_per_pixel, float max_pixels, Vast3Units units)
{
    Vast3ScaleBar bar;
    SDL_memset(&bar, 0, sizeof bar);
    const double longest = metres_per_pixel * (double)max_pixels;
    if (!(longest > 0.0)) return bar;
    const LengthUnit *u = unit_for(longest, units);
    const double most = longest / u->metres * (1.0 + 1e-9);   /* a hair over: 5.0 that came out 4.9999999 */
    const double ten = SDL_pow(10.0, SDL_floor(SDL_log10(most)));
    const double value = most >= 5.0 * ten ? 5.0 * ten : most >= 2.0 * ten ? 2.0 * ten : ten;
    bar.value = value;
    bar.unit = u->name;
    bar.metres = value * u->metres;
    bar.pixels = (float)(bar.metres / metres_per_pixel);
    char number[24];
    write_number(value, value < 1.0 ? (int)-SDL_floor(SDL_log10(value) + 1e-9) : 0, number, (int)sizeof number);
    SDL_snprintf(bar.text, sizeof bar.text, "%s %s", number, u->name);
    return bar;
}

void vast3_format_length(double metres, Vast3Units units, char *out, int size)
{
    if (out == NULL || size < 1) return;
    if (!(metres > 0.0)) {
        SDL_snprintf(out, (size_t)size, "0 m");
        return;
    }
    const LengthUnit *u = unit_for(metres, units);
    const double value = metres / u->metres;
    /* Three figures: the place of the first, and the decimals that leaves. */
    const int first = (int)SDL_floor(SDL_log10(value));
    char number[32];
    if (first >= 2) {
        const double step = SDL_pow(10.0, (double)(first - 2));
        write_number(SDL_round(value / step) * step, 0, number, (int)sizeof number);
    } else {
        write_number(value, 2 - first, number, (int)sizeof number);
        strip_zeros(number);
    }
    SDL_snprintf(out, (size_t)size, "%s %s", number, u->name);
}
