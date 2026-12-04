/* =============================================================================
 * gen/planet_surface.c: a whole planet's ground from one seed (see
 * planet_surface.h)
 *
 * One height, three steps (height_at):
 *   1. the continents: fBm at the surface's frequency, stretched, plus the
 *      seed's land bias. At or below 0: sea, height 0, nothing more.
 *   2. the mountains: ridged noise at twice the frequency, weighed by how
 *      far inland the point is (the continents' value), so coasts are low.
 *   3. low rolling ground everywhere on land, then the sum clamped to 0..1
 *      and times the relief.
 * The octaves stop where they would be finer than the quads being built
 * ('detail'): the first is about radius / frequency across, each next one
 * half that.
 * ============================================================================= */

#include "planet_surface.h"

#include <SDL3/SDL.h>
#include "core/noise3d.h"

enum { MAX_OCTAVES = 10, CONTINENT_OCTAVES = 5 };

/* Colours: art direction, so they stay in code. */
static const Color DEEP    = { 0.03f, 0.10f, 0.26f, 1.0f };
static const Color SHALLOW = { 0.10f, 0.32f, 0.46f, 1.0f };
static const Color SAND    = { 0.70f, 0.64f, 0.46f, 1.0f };
static const Color GRASS   = { 0.24f, 0.46f, 0.18f, 1.0f };
static const Color FOREST  = { 0.13f, 0.30f, 0.12f, 1.0f };
static const Color HIGH    = { 0.45f, 0.38f, 0.28f, 1.0f };
static const Color ROCK    = { 0.36f, 0.33f, 0.31f, 1.0f };
static const Color SNOW    = { 0.93f, 0.95f, 0.97f, 1.0f };

/* The numbers of the look, as fractions of the relief or of 1. */
static const double LAND_STRETCH = 2.4;   /* the continents' noise is crowded round 0: spread it */
static const double SHORE        = 0.025; /* sand below this height */
static const double LOWLAND      = 0.30;  /* grass to highland brown from here ... */
static const double HIGHLAND     = 0.55;  /* ... to here */
static const double SNOW_LINE    = 0.70;  /* snow above this at the equator, ... */
static const double POLAR_SNOW   = 0.45;  /* ... this much lower at a pole */
static const double STEEP        = 0.45;  /* rise over run where bare rock begins ... */
static const double CLIFF        = 1.10;  /* ... and where it is all rock */

/* SplitMix64: a 64-bit number to a well-mixed other, for the seed's
 * choices (each a different step from the seed). */
static Uint64 mix64(Uint64 x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/* A number 0..1 from a mixed one (its top 53 bits: what a double holds). */
static double unit(Uint64 x)
{
    return (double)(x >> 11) * (1.0 / 9007199254740992.0);
}

void gen_surface_init(GenSurface *s, Uint64 seed, double radius, double relief)
{
    s->radius = radius;
    s->relief = relief;
    s->frequency = 1.6 + 1.4 * unit(mix64(seed));         /* a few big continents to many small ones */
    s->land_bias = -0.10 + 0.30 * unit(mix64(seed + 1u));  /* mostly sea to mostly land */
    s->seed_land = mix64(seed + 2u);
    s->seed_ridges = mix64(seed + 3u);
}

static Color mix(Color a, Color b, double t)
{
    const float k = (float)SDL_clamp(t, 0.0, 1.0);
    return (Color){ a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k, 1.0f };
}

/* Octaves worth adding for quads 'detail' metres wide. */
static int octaves_for(const GenSurface *s, double detail)
{
    int octaves = 1;
    for (double size = s->radius / s->frequency; size > detail * 2.0 && octaves < MAX_OCTAVES; size *= 0.5) octaves++;
    return octaves;
}

/* The height at 'dir' in metres (0 on the sea); the continents' value
 * (above 0: land) into '*land'. */
static double height_at(const GenSurface *s, DVec3 dir, int octaves, double *land)
{
    const double f = s->frequency;
    const double x = dir.x * f, y = dir.y * f, z = dir.z * f;
    *land = noise3d_fbm(s->seed_land, x, y, z, SDL_min(octaves, CONTINENT_OCTAVES), 2.0, 0.5) * LAND_STRETCH + s->land_bias;
    if (*land <= 0.0) return 0.0;
    const double inland = SDL_min(*land * 4.0, 1.0);
    const double ridges = noise3d_ridged(s->seed_ridges, x * 2.0, y * 2.0, z * 2.0, octaves, 2.0, 0.5);
    const double k = SDL_min(*land * 1.5, 1.0) * 0.20 + ridges * ridges * 0.95 * inland * inland;   /* squared: peaks, not plateaus */
    return SDL_clamp(k, 0.0, 1.0) * s->relief;
}

/* Rise over run at 'dir', from two more heights 'run' metres away across
 * the ground (along two directions at right angles to 'dir' and each other). */
static double slope_at(const GenSurface *s, DVec3 dir, double h, int octaves, double run)
{
    const DVec3 pole = SDL_fabs(dir.y) < 0.9 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    const DVec3 t1 = dvec3_normalise(dvec3_cross(dir, pole), dvec3(1.0, 0.0, 0.0));
    const DVec3 t2 = dvec3_cross(dir, t1);   /* length 1: two unit vectors at right angles */
    const double step = run / s->radius;      /* the run as an angle */
    double unused;
    const double h1 = height_at(s, dvec3_normalise(dvec3_add(dir, dvec3_scale(t1, step)), dir), octaves, &unused);
    const double h2 = height_at(s, dvec3_normalise(dvec3_add(dir, dvec3_scale(t2, step)), dir), octaves, &unused);
    const double a = (h1 - h) / run, b = (h2 - h) / run;
    return SDL_sqrt(a * a + b * b);
}

/* The colour of land 'k' (height over relief) high and 'slope' steep;
 * 'polar' is 0 at the equator, 1 at a pole (the direction's |y|). */
static Color land_color(double k, double slope, double polar)
{
    Color c;
    if (k < SHORE) {
        c = SAND;
    } else if (k < LOWLAND) {
        c = mix(GRASS, FOREST, (k - SHORE) / (LOWLAND - SHORE));
    } else {
        c = mix(FOREST, HIGH, (k - LOWLAND) / (HIGHLAND - LOWLAND));
    }
    c = mix(c, ROCK, (slope - STEEP) / (CLIFF - STEEP));
    const double snow_line = SNOW_LINE - POLAR_SNOW * polar * polar;
    const double snow = (k - snow_line) / 0.08 - SDL_max(slope - CLIFF, 0.0) * 4.0;   /* none on a cliff face */
    return mix(c, SNOW, snow);
}

void gen_surface_sample(const void *ctx, DVec3 dir, double detail, float *height, Color *albedo)
{
    const GenSurface *s = ctx;   /* the void pointer back to what the planet's desc was given */
    const int octaves = octaves_for(s, detail);
    double land;
    const double h = height_at(s, dir, octaves, &land);
    *height = (float)h;
    if (land <= 0.0) {
        *albedo = mix(DEEP, SHALLOW, 1.0 + land * 8.0);   /* lighter in the shallows near a coast */
        return;
    }
    const double run = SDL_max(detail, s->radius * 1e-6);
    const double slope = slope_at(s, dir, h, octaves, run);
    *albedo = land_color(s->relief > 0.0 ? h / s->relief : 0.0, slope, SDL_fabs(dir.y));
}
