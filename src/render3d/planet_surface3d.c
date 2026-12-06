/* =============================================================================
 * render3d/planet_surface3d.c: a whole planet's ground from one seed, with flat
 * places for towns (see planet_surface3d.h)
 *
 * One natural height, three steps (height_at):
 *   1. the continents (land_at): fBm at the surface's frequency, stretched,
 *      plus the seed's land bias. At or below 0: sea, height 0, nothing more
 *      (or, with a seabed, the floor under the sea: seabed_at).
 *   2. the mountains: ridged noise at twice the frequency, weighed by how
 *      far inland the point is (the continents' value), so coasts are low.
 *   3. low rolling ground everywhere on land, then the sum clamped to 0..1
 *      and times the relief.
 * The octaves stop where they would be finer than the quads being built
 * ('detail'): the first is about radius / frequency across, each next one
 * half that. Past the ten main octaves, MICRO RELIEF (micro_relief): more
 * octaves of plain noise, each as high as a share of its own width (more on
 * high, rough ground than on meadows), down to half a metre: the hummocks
 * and knolls the big octaves leave smooth, so ground near the eye is not a
 * polished curve. Never on the sea, and never deep enough to take land
 * below it. With no sites, heights are the bytes perdia_gen has always
 * written wherever the quads are coarser than the last main octave.
 *
 * THE BEACH is a strip about 40 m across on any shore (shore_of,
 * sand_share): not a share of the relief (on a planet of 5 km relief that
 * makes every coastal plain under 125 m a desert of sand) and not a fixed
 * height (a flat plain a few metres up runs kilometres inland); the other
 * colours stay shares of the relief above it.
 *
 * The KIND of ground (ground_value, for the lit pass's close-up detail,
 * render3d/depth3d_ground.h): sand on the shore; in the lowlands soil
 * (fields), grass or forest as a broad noise of land use says, more forest
 * higher up; highland giving way to rock; snow above the snow line. Steep
 * faces need no kind of their own: the pass draws rock on them.
 *
 * Then the sites (with_sites): each site in the order added pulls the
 * height towards its own flat height, all the way inside its radius and
 * less and less across its blend ring, by smoothstep (3t^2 - 2t^3: its
 * slope is 0 at both edges of the ring, so neither edge shows as a crease).
 * A point no site reaches keeps its natural height to the bit, which is why
 * a surface with no sites gives the bytes it always gave.
 *
 * Finding sites (planet_surface3_find_sites) is at the end of the file.
 * ============================================================================= */

#include "render3d/planet_surface3d.h"

#include <SDL3/SDL.h>
#include "core/noise3d.h"
#include "render3d/depth3d_ground.h"   /* depth3_ground_code: the kind of ground in a sample */

enum { MAX_OCTAVES = 10, CONTINENT_OCTAVES = 5, MICRO_OCTAVES = 16 };

/* Colours: art direction, so they stay in code. */
static const Color DEEP    = { 0.03f, 0.10f, 0.26f, 1.0f };
static const Color SHALLOW = { 0.10f, 0.32f, 0.46f, 1.0f };
static const Color SAND    = { 0.70f, 0.64f, 0.46f, 1.0f };
static const Color GRASS   = { 0.24f, 0.46f, 0.18f, 1.0f };
static const Color FOREST  = { 0.13f, 0.30f, 0.12f, 1.0f };
static const Color HIGH    = { 0.45f, 0.38f, 0.28f, 1.0f };
static const Color ROCK    = { 0.36f, 0.33f, 0.31f, 1.0f };
static const Color SNOW    = { 0.93f, 0.95f, 0.97f, 1.0f };
static const Color SEA_SAND = { 0.60f, 0.56f, 0.42f, 1.0f };   /* the seabed on the shelf ... */
static const Color SEA_SILT = { 0.26f, 0.27f, 0.24f, 1.0f };   /* ... and in the deep */

/* The numbers of the look, as fractions of the relief or of 1. */
static const double LAND_STRETCH = 2.4;   /* the continents' noise is crowded round 0: spread it */
/* The beach: a strip of about the same WIDTH on every shore, not a share
 * of the relief (a plain a hundred metres up is meadow and wood on any
 * planet) and not a fixed height either (a flat plain a few metres above
 * the sea runs kilometres inland: it is meadow, not a beach). The strip's
 * top is the height the ground gains across that width (the width times
 * the slope), kept between two heights; the sand fades into the land
 * across a little more. */
static const double BEACH_WIDTH = 40.0;   /* metres across, about */
static const double BEACH_LOW   = 1.5;    /* metres above the sea its top is at least (a flat shore: the waves' reach,
                                           * so nothing grows where a moderate sea washes; depth3d_sea.h) ... */
static const double BEACH_HIGH  = 4.0;    /* ... and at most (a steep one) */
static const double BEACH_EDGE  = 0.3;    /* the sand fades out across this share of the band, above it */
static const double LOWLAND      = 0.30;  /* grass to highland brown from here ... */
static const double HIGHLAND     = 0.55;  /* ... to here */
static const double SNOW_LINE    = 0.70;  /* snow above this at the equator, ... */
static const double POLAR_SNOW   = 0.45;  /* ... this much lower at a pole */
static const double STEEP        = 0.45;  /* rise over run where bare rock begins ... */
static const double CLIFF        = 1.10;  /* ... and where it is all rock */

/* The seabed (planet_surface3_set_seabed): the continents' value below 0 is
 * how far out to sea a point is. */
static const double SHELF_SHARE = 0.03;   /* the shelf's depth at its edge, a share of the deepest */
static const double SHELF_END   = 0.06;   /* the continents' value (below 0) where the shelf ends ... */
static const double ABYSS_END   = 0.40;   /* ... and where the slope reaches the deep floor */
/* Micro relief: metres. */
static const double MICRO_SMALLEST = 0.5;    /* its finest octave's width, at least */
static const double MICRO_ROUGH    = 0.08;   /* an octave's height over its width (times the roughness) */
static const double MICRO_LOW      = 0.3;    /* the roughness of lowland; highland's is 1 */
static const double MICRO_SEA      = 50.0;   /* land lower than this many metres gets proportionally less */

/* The kind of ground: the land use's noise cells across the unit sphere
 * (times the radius over 1,000 km: a few kilometres wide on any planet),
 * and how much forest the height adds over the lowland. */
static const double USE_SCALE   = 6000.0;   /* metres a cell of land use, about */
static const double FOREST_RISE = 0.8;      /* the kind's value added from the shore to the top of the lowland */
static const Uint64 USE_SEED    = 0x6C616E64u;   /* mixed with the ridges' seed: the land use's own field */
static const Uint64 MICRO_SEED  = 0x6D696372u;   /* ... and the micro relief's */

/* Finding sites: the numbers of a good town place. */
static const double FIND_DETAIL    = 0.25;   /* the ground is read with detail this share of the circle's radius */
static const double SEA_MARGIN     = 0.004;  /* every point of a site at least this share of the relief above the sea ... */
static const double SEA_MARGIN_MIN = 1.0;    /* ... and at least this many metres */
static const double MAX_SLOPE      = 0.15;   /* the steepest average rise over run a site may have */
static const double COAST_NEAR     = 4.0;    /* sea within this many radii: the full coast bonus ... */
static const double COAST_FAR      = 10.0;   /* ... within this many: a smaller one */
static const double COAST_BONUS    = 0.5;    /* added to the score for sea near (the far ring gets 60% of it) */
static const double LOW_GROUND     = 0.3;    /* taken from the score at the relief's height: towns like low ground */
static const double SPREAD_REACH   = 3.0;    /* sites at least this many (circle + blend) widths apart ... */
static const double SPREAD_SHARE   = 0.25;   /* ... and this share of the spacing that would cover the sphere */
static const double FOUR_PI        = 12.566370614359172;
static const double R2             = 0.70710678118654752;   /* the square root of a half: 45 degrees */
enum { CANDIDATES_PER_SITE = 128, DRAW_TRIES = 16, RING = 8 };

/* Eight directions round a point, as (across t1, across t2): a fixed
 * table, so no sine or cosine is needed. */
static const double RING_DIR[RING][2] = {
    { 1.0, 0.0 }, { R2, R2 }, { 0.0, 1.0 }, { -R2, R2 }, { -1.0, 0.0 }, { -R2, -R2 }, { 0.0, -1.0 }, { R2, -R2 },
};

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

void planet_surface3_init(PlanetSurface3 *s, Uint64 seed, double radius, double relief)
{
    SDL_zerop(s);   /* no sites */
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

/* The width of the first micro octave: half the last main one's. */
static double micro_first(const PlanetSurface3 *s)
{
    return s->radius / s->frequency / (double)(1 << MAX_OCTAVES);
}

/* Octaves worth adding for quads 'detail' metres wide (0: the most): one
 * more while the last one's size is more than twice the detail, up to
 * MAX_OCTAVES main ones (octave k is the first one's size halved k times;
 * SDL_scalbn(x, -k) is x times 2 to the -k, exact in floating point, so
 * the loop counts with an int), then micro ones down to MICRO_SMALLEST. */
static int octaves_for(const PlanetSurface3 *s, double detail)
{
    const double first = s->radius / s->frequency;
    int octaves = 1;
    for (int k = 0; k < MAX_OCTAVES - 1 && SDL_scalbn(first, -k) > detail * 2.0; k++) octaves++;
    if (octaves < MAX_OCTAVES) return octaves;
    for (double size = micro_first(s); size > detail * 2.0 && size >= MICRO_SMALLEST && octaves < MAX_OCTAVES + MICRO_OCTAVES;
         size *= 0.5) {
        octaves++;
    }
    return octaves;
}

/* MICRO RELIEF at 'dir': 'extra' octaves past the main ones, each a noise
 * field 'size' metres across and MICRO_ROUGH x 'rough' of that high, on land
 * 'h' metres high (less on low land: it never reaches the sea). */
static double micro_relief(const PlanetSurface3 *s, DVec3 dir, int extra, double h, double rough)
{
    if (extra <= 0 || h <= 0.0) return 0.0;
    double sum = 0.0, size = micro_first(s);
    for (int o = 0; o < extra; o++) {
        const double f = s->radius / size;   /* noise cells across the unit sphere */
        sum += noise3d(s->seed_ridges ^ (MICRO_SEED + (Uint64)o), dir.x * f, dir.y * f, dir.z * f) * size * MICRO_ROUGH * rough;
        size *= 0.5;
    }
    /* Each octave stays within its height, so the sum is under twice the first's: kept below 'h' by the share. */
    const double most = micro_first(s) * MICRO_ROUGH * 2.0;
    return SDL_clamp(sum, -most, most) * SDL_min(h / SDL_max(MICRO_SEA, most * 1.01), 1.0);
}

/* The continents' value at 'dir': above 0, land. */
static double land_at(const PlanetSurface3 *s, DVec3 dir, int octaves)
{
    const double f = s->frequency;
    return noise3d_fbm(s->seed_land, dir.x * f, dir.y * f, dir.z * f, SDL_min(octaves, CONTINENT_OCTAVES), 2.0, 0.5) * LAND_STRETCH +
           s->land_bias;
}

/* The seabed's height (0 or below) where the continents' value is 'land'
 * (0 or below): 0 at the coast, falling at once (a beach's slope, not a
 * flat: (1 - (1 - t)^2) starts steep) to the shelf's depth, then by
 * smoothstep to the deepest. 0 everywhere with no seabed: the same bytes
 * as before seabeds. */
static double seabed_at(const PlanetSurface3 *s, double land)
{
    if (!(s->sea_depth > 0.0)) return 0.0;
    const double out = -land;   /* how far out to sea: 0 at the coast */
    const double t = SDL_min(out / SHELF_END, 1.0);
    const double shelf = SHELF_SHARE * s->sea_depth * (1.0 - (1.0 - t) * (1.0 - t));
    const double u = SDL_clamp((out - SHELF_END) / (ABYSS_END - SHELF_END), 0.0, 1.0);
    const double slope = (1.0 - SHELF_SHARE) * s->sea_depth * u * u * (3.0 - 2.0 * u);
    return -(shelf + slope);
}

/* The natural height at 'dir' in metres (0 on the sea, or its seabed);
 * the continents' value (above 0: land) into '*land'. */
static double height_at(const PlanetSurface3 *s, DVec3 dir, int octaves, double *land)
{
    const double f = s->frequency;
    const double x = dir.x * f, y = dir.y * f, z = dir.z * f;
    *land = land_at(s, dir, octaves);
    if (*land <= 0.0) return seabed_at(s, *land);
    const double inland = SDL_min(*land * 4.0, 1.0);
    const double ridges = noise3d_ridged(s->seed_ridges, x * 2.0, y * 2.0, z * 2.0, SDL_min(octaves, MAX_OCTAVES), 2.0, 0.5);
    const double k = SDL_min(*land * 1.5, 1.0) * 0.20 + ridges * ridges * 0.95 * inland * inland;   /* squared: peaks, not plateaus */
    const double h = SDL_clamp(k, 0.0, 1.0) * s->relief;
    const double high = SDL_clamp((SDL_clamp(k, 0.0, 1.0) - LOWLAND) / (HIGHLAND - LOWLAND), 0.0, 1.0);
    return h + micro_relief(s, dir, octaves - MAX_OCTAVES, h, MICRO_LOW + (1.0 - MICRO_LOW) * high);
}

/* How much of site 'site' covers 'dir': 1 inside its radius, smoothstep
 * down to 0 across its blend, 0 beyond. Squared distances are compared
 * first, so a site far away costs no square root. */
static double site_weight(const PlanetSurface3 *s, const PlanetSurface3Site *site, DVec3 dir)
{
    const DVec3 d = dvec3_sub(dir, site->centre);
    const double dist2 = dvec3_dot(d, d) * s->radius * s->radius;   /* the chord, metres, squared */
    const double outer = site->radius + site->blend;
    if (dist2 >= outer * outer) return 0.0;
    if (dist2 <= site->radius * site->radius) return 1.0;
    const double t = (SDL_sqrt(dist2) - site->radius) / site->blend;   /* 0 at the circle's edge .. 1 at the ring's */
    return 1.0 - t * t * (3.0 - 2.0 * t);
}

/* The natural height 'h' at 'dir' with every site applied, in order. */
static double with_sites(const PlanetSurface3 *s, DVec3 dir, double h)
{
    for (int i = 0; i < s->sites; i++) {
        const PlanetSurface3Site *site = &s->site[i];
        const double w = site_weight(s, site, dir);
        if (w >= 1.0) {
            h = site->height;   /* exactly: h + (flat - h) * 1 may round off it */
        } else if (w > 0.0) {
            h += (site->height - h) * w;
        }
    }
    return h;
}

/* The ground's height at 'dir', sites included; the continents' value into '*land'. */
static double ground_at(const PlanetSurface3 *s, DVec3 dir, int octaves, double *land)
{
    return with_sites(s, dir, height_at(s, dir, octaves, land));
}

/* Two directions across the ground at 'dir', at right angles to it and to
 * each other, both length 1. */
static void across(DVec3 dir, DVec3 *t1, DVec3 *t2)
{
    const DVec3 pole = SDL_fabs(dir.y) < 0.9 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    *t1 = dvec3_normalise(dvec3_cross(dir, pole), dvec3(1.0, 0.0, 0.0));
    *t2 = dvec3_cross(dir, *t1);   /* length 1: two unit vectors at right angles */
}

/* The direction 'metres' from 'dir' along the ground, towards (a, b) of the
 * frame (t1, t2). */
static DVec3 step_along(const PlanetSurface3 *s, DVec3 dir, DVec3 t1, DVec3 t2, double a, double b, double metres)
{
    const DVec3 way = dvec3_add(dvec3_scale(t1, a), dvec3_scale(t2, b));
    return dvec3_normalise(dvec3_add(dir, dvec3_scale(way, metres / s->radius)), dir);
}

/* Rise over run at 'dir', from two more heights 'run' metres away across
 * the ground (along two directions at right angles to 'dir' and each other). */
static double slope_at(const PlanetSurface3 *s, DVec3 dir, double h, int octaves, double run)
{
    DVec3 t1, t2;
    across(dir, &t1, &t2);
    const double step = run / s->radius;      /* the run as an angle */
    double unused;
    const double h1 = ground_at(s, dvec3_normalise(dvec3_add(dir, dvec3_scale(t1, step)), dir), octaves, &unused);
    const double h2 = ground_at(s, dvec3_normalise(dvec3_add(dir, dvec3_scale(t2, step)), dir), octaves, &unused);
    const double a = (h1 - h) / run, b = (h2 - h) / run;
    return SDL_sqrt(a * a + b * b);
}

/* The top of the beach as a share of the relief, on ground 'slope' steep:
 * the height gained across BEACH_WIDTH, between BEACH_LOW and BEACH_HIGH. */
static double shore_of(const PlanetSurface3 *s, double slope)
{
    if (!(s->relief > 0.0)) return 0.0;
    const double metres = SDL_clamp(BEACH_WIDTH * slope, BEACH_LOW, BEACH_HIGH);
    return SDL_min(metres / s->relief, LOWLAND * 0.5);
}

/* How much of land 'k' (height over relief) high is the beach's sand, the
 * beach's top at 'shore': all of it up to the top, none from BEACH_EDGE of
 * the band above it. The ONE answer to "is this sand?": the colour, the
 * kind of ground and planet_surface3_sand all ask it. */
static double sand_share(double k, double shore)
{
    if (!(shore > 0.0)) return 0.0;
    return SDL_clamp((shore * (1.0 + BEACH_EDGE) - k) / (shore * BEACH_EDGE), 0.0, 1.0);
}

/* The colour of land 'k' (height over relief) high and 'slope' steep, the
 * beach's top at 'shore' (shore_of); 'polar' is 0 at the equator, 1 at a
 * pole (the direction's |y|). */
static Color land_color(double k, double shore, double slope, double polar)
{
    Color c;
    if (k < LOWLAND) {
        c = mix(GRASS, FOREST, (k - shore) / (LOWLAND - shore));
    } else {
        c = mix(FOREST, HIGH, (k - LOWLAND) / (HIGHLAND - LOWLAND));
    }
    c = mix(c, SAND, sand_share(k, shore));
    c = mix(c, ROCK, (slope - STEEP) / (CLIFF - STEEP));
    const double snow_line = SNOW_LINE - POLAR_SNOW * polar * polar;
    const double snow = (k - snow_line) / 0.08 - SDL_max(slope - CLIFF, 0.0) * 4.0;   /* none on a cliff face */
    return mix(c, SNOW, snow);
}

/* The kind of ground (depth3_ground_code) on land 'k' (height over relief)
 * high at 'dir'; 'shore' and 'polar' as land_color's. The kinds are numbers in their
 * order (render3d/depth3d_ground.h), so a value between two is a blend. */
static float ground_value(const PlanetSurface3 *s, DVec3 dir, double k, double shore, double polar)
{
    /* The lowland's use: fields (SOIL), meadows (GRASS) or forest, by a broad noise, more forest higher up. */
    const double f = s->radius / USE_SCALE;
    const double use = noise3d_fbm(s->seed_ridges ^ USE_SEED, dir.x * f, dir.y * f, dir.z * f, 2, 2.0, 0.5) * 3.0;
    const double rise = SDL_clamp((k - shore) / (LOWLAND - shore), 0.0, 1.0) * FOREST_RISE;
    const double lowland = SDL_clamp((double)DEPTH3_GROUND_GRASS + use + rise, (double)DEPTH3_GROUND_SOIL, (double)DEPTH3_GROUND_FOREST);
    double v;
    if (k < LOWLAND) {
        v = lowland + ((double)DEPTH3_GROUND_SAND - lowland) * sand_share(k, shore);   /* sand where the colour is sand */
    } else {
        v = lowland + ((double)DEPTH3_GROUND_ROCK - lowland) * SDL_clamp((k - LOWLAND) / (HIGHLAND - LOWLAND), 0.0, 1.0);
    }
    const double snow_line = SNOW_LINE - POLAR_SNOW * polar * polar;
    v += ((double)DEPTH3_GROUND_SNOW - v) * SDL_clamp((k - snow_line) / 0.08, 0.0, 1.0);
    const double kind = SDL_floor(v);
    return depth3_ground_code((Depth3GroundKind)(int)kind, (float)(v - kind));
}

void planet_surface3_sample(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)
{
    const PlanetSurface3 *s = ctx;   /* the void pointer back to what the planet's desc was given */
    const int octaves = octaves_for(s, detail);
    double land;
    const double h = ground_at(s, dir, octaves, &land);
    out->height = (float)h;
    if (land <= 0.0 && h <= 0.0) {
        if (s->sea_depth > 0.0) {   /* the seabed: sand on the shelf, silt in the deep */
            out->albedo = mix(SEA_SAND, SEA_SILT, -h / (SHELF_SHARE * s->sea_depth * 2.0));
        } else {
            out->albedo = mix(DEEP, SHALLOW, 1.0 + land * 8.0);   /* lighter in the shallows near a coast */
        }
        return;
    }
    const double run = SDL_max(detail, s->radius * 1e-6);
    const double slope = slope_at(s, dir, h, octaves, run);
    const double k = s->relief > 0.0 ? h / s->relief : 0.0;
    const double shore = shore_of(s, slope);
    out->albedo = land_color(k, shore, slope, SDL_fabs(dir.y));
    out->ground = ground_value(s, dir, k, shore, SDL_fabs(dir.y));
}

double planet_surface3_sand(const PlanetSurface3 *s, DVec3 dir, double detail)
{
    const int octaves = octaves_for(s, detail);
    double land;
    const double h = ground_at(s, dir, octaves, &land);
    if (h <= 0.0 || !(s->relief > 0.0)) return 0.0;   /* the sea (its bed is under water), or a planet with no land */
    const double slope = slope_at(s, dir, h, octaves, SDL_max(detail, s->radius * 1e-6));   /* as the sample's */
    return sand_share(h / s->relief, shore_of(s, slope));
}

double planet_surface3_height(const PlanetSurface3 *s, DVec3 dir, double detail)
{
    double land;
    return ground_at(s, dir, octaves_for(s, detail), &land);
}

void planet_surface3_set_seabed(PlanetSurface3 *s, double depth)
{
    s->sea_depth = SDL_clamp(depth, 0.0, s->relief);
    if (!(s->sea_depth > 0.0)) s->sea_depth = 0.0;   /* a NaN passes the clamp's compares: none */
}

double planet_surface3_water_depth(const PlanetSurface3 *s, DVec3 dir, double detail)
{
    return SDL_max(-planet_surface3_height(s, dir, detail), 0.0);
}

double planet_surface3_ground_radius(const PlanetSurface3 *s, DVec3 dir, double detail)
{
    return s->radius + planet_surface3_height(s, dir, detail);
}

double planet_surface3_natural_height(const PlanetSurface3 *s, DVec3 dir, double detail)
{
    double land;
    return height_at(s, dir, octaves_for(s, detail), &land);
}

bool planet_surface3_is_sea(const PlanetSurface3 *s, DVec3 dir)
{
    double land;
    const double h = ground_at(s, dir, MAX_OCTAVES, &land);
    return land <= 0.0 && h <= 0.0;
}

double planet_surface3_slope(const PlanetSurface3 *s, DVec3 dir, double run)
{
    run = SDL_max(run, s->radius * 1e-6);
    const int octaves = octaves_for(s, run);
    double land;
    return slope_at(s, dir, ground_at(s, dir, octaves, &land), octaves, run);
}

double planet_surface3_site_weight(const PlanetSurface3 *s, DVec3 dir, int *which)
{
    double best = 0.0;
    int best_site = -1;
    for (int i = 0; i < s->sites; i++) {
        const double w = site_weight(s, &s->site[i], dir);
        if (w > best) {
            best = w;
            best_site = i;
        }
    }
    if (which != NULL) *which = best_site;
    return best;
}

int planet_surface3_add_site(PlanetSurface3 *s, DVec3 centre, double radius, double blend, double height)
{
    if (s->sites >= PLANET_SURFACE3_SITES || !(radius > 0.0) || !(blend >= 0.0) || dvec3_length(centre) <= 0.0) return -1;
    const DVec3 c = dvec3_normalise(centre, dvec3(0.0, 1.0, 0.0));
    double land;
    if (height < 0.0) height = height_at(s, c, octaves_for(s, 0.0), &land);   /* PLANET_SURFACE3_NATURAL: the finest */
    PlanetSurface3Site *site = &s->site[s->sites];
    *site = (PlanetSurface3Site){ .centre = c, .radius = radius, .blend = blend, .height = SDL_clamp(height, 0.0, s->relief) };
    return s->sites++;
}

void planet_surface3_clear_sites(PlanetSurface3 *s)
{
    SDL_zeroa(s->site);
    s->sites = 0;
}

/* ---- Finding sites ------------------------------------------------------------- */

/* What one candidate place is worth: false when it is no place for a town
 * (sea, too near the sea, too steep), else its score and mean height. */
static bool judge_place(const PlanetSurface3 *s, DVec3 c, double r, int octaves, double margin, double *score, double *mean)
{
    double land;
    if (land_at(s, c, octaves) <= 0.0) return false;   /* the cheap test first: most of a planet is sea */
    const double h0 = height_at(s, c, octaves, &land);
    if (h0 < margin) return false;
    DVec3 t1, t2;
    across(c, &t1, &t2);
    /* The circle: rings at half and the whole radius (the slope and the
     * mean); the blend ring's edge (no sea under it). */
    static const double RINGS[3] = { 0.5, 1.0, 2.0 };
    double sum = h0, rise = 0.0;
    int counted = 1;
    for (int ring = 0; ring < 3; ring++) {
        for (int k = 0; k < RING; k++) {
            const double metres = r * RINGS[ring];
            const double h = height_at(s, step_along(s, c, t1, t2, RING_DIR[k][0], RING_DIR[k][1], metres), octaves, &land);
            if (land <= 0.0 || h < margin) return false;
            if (ring < 2) {
                sum += h;
                rise += SDL_fabs(h - h0) / metres;
                counted++;
            }
        }
    }
    const double slope = rise / (double)(counted - 1);   /* the average rise over run from the centre */
    if (slope > MAX_SLOPE) return false;
    *mean = sum / (double)counted;
    /* The coast: sea on a near ring is worth the whole bonus, on a far one some of it. */
    double coast = 0.0;
    for (int k = 0; k < RING && coast < COAST_BONUS; k++) {
        if (land_at(s, step_along(s, c, t1, t2, RING_DIR[k][0], RING_DIR[k][1], r * COAST_NEAR), octaves) <= 0.0) {
            coast = COAST_BONUS;
        } else if (land_at(s, step_along(s, c, t1, t2, RING_DIR[k][0], RING_DIR[k][1], r * COAST_FAR), octaves) <= 0.0) {
            coast = SDL_max(coast, COAST_BONUS * 0.6);
        }
    }
    *score = 1.0 - slope / MAX_SLOPE + coast - LOW_GROUND * (s->relief > 0.0 ? *mean / s->relief : 0.0);
    return true;
}

/* A direction from the seed's sequence, spread evenly over the sphere: a
 * point in the cube round it, kept only when inside the ball (so every
 * direction is as likely), then made length 1. False after DRAW_TRIES
 * misses (rare: half of the cube is inside the ball). */
static bool draw_direction(Uint64 *state, DVec3 *out)
{
    for (int i = 0; i < DRAW_TRIES; i++) {
        *state += 3u;
        const DVec3 p = dvec3(unit(mix64(*state)) * 2.0 - 1.0, unit(mix64(*state + 1u)) * 2.0 - 1.0, unit(mix64(*state + 2u)) * 2.0 - 1.0);
        const double len2 = dvec3_dot(p, p);
        if (len2 > 1e-6 && len2 <= 1.0) {
            *out = dvec3_scale(p, 1.0 / SDL_sqrt(len2));
            return true;
        }
    }
    return false;
}

/* Puts a place into 'best' (n of them, the best first, room for 'want'),
 * keeping them 'spacing' apart (a chord of the unit sphere): a better one
 * nearby turns it away; worse ones nearby are dropped for it. Returns the
 * new count. */
static int keep_place(PlanetSurface3Site *best, int n, int want, const PlanetSurface3Site *place, double spacing)
{
    const double spacing2 = spacing * spacing;
    int kept = 0;
    for (int i = 0; i < n; i++) {
        const DVec3 d = dvec3_sub(best[i].centre, place->centre);
        if (dvec3_dot(d, d) < spacing2) {
            if (best[i].score >= place->score) return n;   /* a better one is too close: keep what there was */
            continue;                                       /* a worse one too close: dropped */
        }
        best[kept++] = best[i];   /* kept >= ... <= i: a copy down the array, never past it */
    }
    n = kept;
    if (n == want) {
        if (best[n - 1].score >= place->score) return n;   /* full of better ones */
        n--;                                                /* the worst gives way */
    }
    int at = n;
    while (at > 0 && best[at - 1].score < place->score) {   /* sorted best first: ties keep the older first */
        best[at] = best[at - 1];
        at--;
    }
    best[at] = *place;
    return n + 1;
}

int planet_surface3_find_sites(const PlanetSurface3 *s, Uint64 seed, int want, double min_radius, PlanetSurface3Site *out)
{
    if (want < 1 || !(min_radius > 0.0) || !(s->radius > min_radius)) return 0;
    want = SDL_min(want, PLANET_SURFACE3_SITES);
    const int octaves = octaves_for(s, min_radius * FIND_DETAIL);
    const double margin = SDL_max(SEA_MARGIN * s->relief, SEA_MARGIN_MIN);
    const double blend = min_radius;
    const double spacing = SDL_max(SPREAD_REACH * (min_radius + blend) / s->radius, SPREAD_SHARE * SDL_sqrt(FOUR_PI / (double)want));
    const int candidates = SDL_min(want * CANDIDATES_PER_SITE, (int)PLANET_SURFACE3_CANDIDATES);
    Uint64 state = mix64(seed ^ 0x5172E5u);   /* the places' own sequence: not the ground's seed */
    int n = 0;
    for (int i = 0; i < candidates; i++) {
        DVec3 c;
        double score, mean;
        if (!draw_direction(&state, &c) || !judge_place(s, c, min_radius, octaves, margin, &score, &mean)) continue;
        const PlanetSurface3Site place = { .centre = c, .radius = min_radius, .blend = blend, .height = mean, .score = score };
        n = keep_place(out, n, want, &place, spacing);
    }
    return n;
}
