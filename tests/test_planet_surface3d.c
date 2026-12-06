/* =============================================================================
 * tests/test_planet_surface3d.c: a seeded planet's ground and its flat town
 * sites (render3d/planet_surface3d.h), with no window
 *
 * What a game relies on, checked: the same seed gives the same surface,
 * the same samples and the same sites, bit for bit; the queries agree with
 * the sample; the ground is exactly flat inside a site at every detail, and
 * continuous where the flat circle meets its blend ring and where the ring
 * meets the natural ground; adding a site is refused when it should be;
 * planet_surface3_find_sites gives land, a margin above the sea, spread
 * apart, best first, and the same places for the same seed; a beach is a
 * narrow strip of sand at the shore, and the sample's colour agrees with
 * planet_surface3_sand.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/planet_surface3d.h"

static const double RADIUS = 200000.0;   /* metres: the labs' planets' size */
static const double RELIEF = 3000.0;
static const Uint64 SEED   = 1977u;
static const double SITE_R = 400.0;      /* a town's flat circle, metres */
enum { WANT = 8, SPREAD_POINTS = 600 };

/* Directions spread over the sphere (a fixed spiral, no randomness). */
static DVec3 spread_dir(int i, int n)
{
    const double y = 1.0 - 2.0 * ((double)i + 0.5) / (double)n;
    const double ring = SDL_sqrt(SDL_max(1.0 - y * y, 0.0));
    const double a = (double)i * 2.399963229728653;   /* the golden angle */
    return dvec3(ring * SDL_cos(a), y, ring * SDL_sin(a));
}

/* A direction 'metres' from 'c' along the ground, towards 'way' (across). */
static DVec3 away(DVec3 c, DVec3 way, double metres)
{
    return dvec3_normalise(dvec3_add(c, dvec3_scale(way, metres / RADIUS)), c);
}

/* A direction across the ground at 'c' (length 1, at right angles to it). */
static DVec3 across_at(DVec3 c)
{
    return dvec3_normalise(dvec3_cross(c, dvec3(0.3, 1.0, 0.2)), dvec3(1.0, 0.0, 0.0));
}

static void test_same_seed(void)
{
    PlanetSurface3 a, b, c;
    planet_surface3_init(&a, SEED, RADIUS, RELIEF);
    planet_surface3_init(&b, SEED, RADIUS, RELIEF);
    planet_surface3_init(&c, SEED + 1u, RADIUS, RELIEF);
    CHECK(SDL_memcmp(&a, &b, sizeof a) == 0 && a.sites == 0);
    CHECK(a.frequency != c.frequency || a.seed_land != c.seed_land);
    int land = 0, differ = 0;
    for (int i = 0; i < SPREAD_POINTS; i++) {
        const DVec3 dir = spread_dir(i, SPREAD_POINTS);
        Planet3Sample sa = { 0 }, sb = { 0 }, sc = { 0 };
        planet_surface3_sample(&a, dir, 50.0, &sa);
        planet_surface3_sample(&b, dir, 50.0, &sb);
        planet_surface3_sample(&c, dir, 50.0, &sc);
        CHECK(SDL_memcmp(&sa, &sb, sizeof sa) == 0);
        CHECK(sa.height >= 0.0f && sa.height <= (float)RELIEF);
        /* The queries are the sample's: the height, the ground's radius, the sea. */
        CHECK(sa.height == (float)planet_surface3_height(&a, dir, 50.0));
        CHECK(planet_surface3_ground_radius(&a, dir, 50.0) == RADIUS + planet_surface3_height(&a, dir, 50.0));
        CHECK(planet_surface3_height(&a, dir, 50.0) == planet_surface3_natural_height(&a, dir, 50.0));   /* no sites */
        CHECK(planet_surface3_is_sea(&a, dir) == (planet_surface3_height(&a, dir, 0.0) <= 0.0));
        land += sa.height > 0.0f ? 1 : 0;
        differ += sa.height != sc.height ? 1 : 0;
    }
    CHECK(land > SPREAD_POINTS / 10 && land < SPREAD_POINTS * 9 / 10);   /* a world of land and sea */
    CHECK(differ > SPREAD_POINTS / 4);                                 /* another seed, another world */
}

static void test_add_site(void)
{
    PlanetSurface3 s;
    planet_surface3_init(&s, SEED, RADIUS, RELIEF);
    const DVec3 up = dvec3(0.0, 1.0, 0.0);
    CHECK(planet_surface3_add_site(&s, up, 0.0, 10.0, 5.0) == -1);                  /* no radius */
    CHECK(planet_surface3_add_site(&s, up, 10.0, -1.0, 5.0) == -1);                 /* a blend below 0 */
    CHECK(planet_surface3_add_site(&s, dvec3(0, 0, 0), 10.0, 10.0, 5.0) == -1);     /* no direction */
    CHECK(s.sites == 0);
    /* The natural height at the centre by default; the centre made length 1; heights kept in 0..relief. */
    CHECK(planet_surface3_add_site(&s, dvec3(0.0, 3.0, 0.0), 300.0, 300.0, PLANET_SURFACE3_NATURAL) == 0);
    CHECK(s.site[0].height == planet_surface3_natural_height(&s, up, 0.0) && s.site[0].centre.y == 1.0);
    CHECK(planet_surface3_add_site(&s, dvec3(1.0, 0.0, 0.0), 300.0, 0.0, RELIEF * 2.0) == 1 && s.site[1].height == RELIEF);
    while (s.sites < PLANET_SURFACE3_SITES) (void)planet_surface3_add_site(&s, spread_dir(s.sites, 64), 100.0, 50.0, 1.0);
    CHECK(planet_surface3_add_site(&s, up, 100.0, 50.0, 1.0) == -1);   /* full */
    planet_surface3_clear_sites(&s);
    PlanetSurface3 fresh;
    planet_surface3_init(&fresh, SEED, RADIUS, RELIEF);
    CHECK(SDL_memcmp(&s, &fresh, sizeof s) == 0);   /* cleared: the natural ground again */
    /* A site over the sea raises it: no longer sea there, its colour the land's. */
    DVec3 sea = up;
    for (int i = 0; i < SPREAD_POINTS && !planet_surface3_is_sea(&s, sea); i++) sea = spread_dir(i, SPREAD_POINTS);
    REQUIRE(planet_surface3_is_sea(&s, sea));
    Planet3Sample before = { 0 }, after = { 0 };
    planet_surface3_sample(&s, sea, 10.0, &before);
    CHECK(planet_surface3_add_site(&s, sea, 500.0, 200.0, 20.0) == 0);
    planet_surface3_sample(&s, sea, 10.0, &after);
    CHECK(!planet_surface3_is_sea(&s, sea) && after.height == 20.0f && after.albedo.r > before.albedo.r);
}

/* Inside a site: exactly its height, at every detail, and no slope;
 * across both edges of the ring: no step. */
static void test_flat_and_continuous(void)
{
    PlanetSurface3 s;
    planet_surface3_init(&s, SEED, RADIUS, RELIEF);
    PlanetSurface3Site found[WANT];
    REQUIRE(planet_surface3_find_sites(&s, SEED, WANT, SITE_R, found) > 0);
    const PlanetSurface3Site f = found[0];
    REQUIRE(planet_surface3_add_site(&s, f.centre, f.radius, f.blend, f.height) == 0);
    const DVec3 way = across_at(f.centre);
    static const double DETAILS[4] = { 0.0, 2.0, 60.0, 5000.0 };
    bool flat = true;
    for (int i = 0; i <= 40; i++) {
        const DVec3 other = dvec3_normalise(dvec3_cross(f.centre, way), way);   /* the second way across */
        const double t = (double)i / 40.0, metres = f.radius * 0.999 * t;
        const DVec3 dir = away(f.centre, dvec3_normalise(dvec3_add(dvec3_scale(way, 1.0 - t), dvec3_scale(other, t)), way), metres);
        for (int k = 0; k < 4; k++) {
            Planet3Sample out = { 0 };
            planet_surface3_sample(&s, dir, DETAILS[k], &out);
            flat = flat && out.height == (float)f.height && planet_surface3_height(&s, dir, DETAILS[k]) == f.height;
        }
        flat = flat && planet_surface3_site_weight(&s, dir, NULL) == 1.0;
    }
    CHECK(flat);
    CHECK(planet_surface3_slope(&s, f.centre, 5.0) == 0.0);
    int which = 7;
    CHECK(planet_surface3_site_weight(&s, f.centre, &which) == 1.0 && which == 0);
    CHECK(planet_surface3_site_weight(&s, away(f.centre, way, f.radius + f.blend + 1.0), &which) == 0.0 && which == -1);
    /* Both edges, sampled a millimetre either side, in several directions. */
    const double EPS = 0.001, STEP = 0.05;   /* metres; the largest change allowed across 2 mm */
    for (int a = 0; a < 6; a++) {
        const DVec3 w = dvec3_normalise(dvec3_add(dvec3_scale(way, (double)(a - 2)), dvec3_cross(f.centre, way)), way);
        const double edges[2] = { f.radius, f.radius + f.blend };
        for (int e = 0; e < 2; e++) {
            const double in = planet_surface3_height(&s, away(f.centre, w, edges[e] - EPS), 0.0);
            const double out = planet_surface3_height(&s, away(f.centre, w, edges[e] + EPS), 0.0);
            CHECK(SDL_fabs(in - out) < STEP);
        }
        /* Beyond the ring: the natural ground, to the bit. */
        const DVec3 past = away(f.centre, w, f.radius + f.blend + 2.0);
        CHECK(planet_surface3_height(&s, past, 0.0) == planet_surface3_natural_height(&s, past, 0.0));
        /* Across the ring, metre by metre: no jump bigger than the slope allows. */
        double last = planet_surface3_height(&s, away(f.centre, w, f.radius), 0.0);
        bool smooth = true;
        for (double m = f.radius + 1.0; m <= f.radius + f.blend; m += 1.0) {
            const double h = planet_surface3_height(&s, away(f.centre, w, m), 0.0);
            smooth = smooth && SDL_fabs(h - last) < 2.0;
            last = h;
        }
        CHECK(smooth);
    }
}

static void test_find_sites(void)
{
    PlanetSurface3 s;
    planet_surface3_init(&s, SEED, RADIUS, RELIEF);
    PlanetSurface3Site a[WANT], b[WANT], c[WANT];
    const int na = planet_surface3_find_sites(&s, SEED, WANT, SITE_R, a);
    const int nb = planet_surface3_find_sites(&s, SEED, WANT, SITE_R, b);
    const int nc = planet_surface3_find_sites(&s, SEED + 5u, WANT, SITE_R, c);
    REQUIRE(na >= WANT / 2 && na <= WANT);
    CHECK(na == nb && SDL_memcmp(a, b, sizeof a[0] * (size_t)na) == 0);   /* the same seed: the same places */
    CHECK(nc > 0 && SDL_memcmp(a, c, sizeof a[0]) != 0);                  /* another seed: others */
    CHECK(s.sites == 0);                                                   /* the surface is only read */
    for (int i = 0; i < na; i++) {
        const PlanetSurface3Site *p = &a[i];
        CHECK(SDL_fabs(dvec3_length(p->centre) - 1.0) < 1e-12 && p->radius == SITE_R && p->blend == SITE_R);
        CHECK(!planet_surface3_is_sea(&s, p->centre) && p->height > 0.0 && p->height <= RELIEF);
        /* Land all round the circle and its ring, above the sea. */
        const DVec3 way = across_at(p->centre);
        for (int k = 0; k < 4; k++) {
            const DVec3 w = k < 2 ? way : dvec3_normalise(dvec3_cross(p->centre, way), way);
            const DVec3 edge = away(p->centre, k % 2 == 0 ? w : dvec3_scale(w, -1.0), p->radius);
            CHECK(planet_surface3_natural_height(&s, edge, 0.0) > 1.0);
        }
        if (i > 0) CHECK(a[i - 1].score >= p->score);   /* best first */
        for (int j = 0; j < i; j++) {
            CHECK(dvec3_distance(a[j].centre, p->centre) * RADIUS > 6.0 * (SITE_R + SITE_R));   /* spread apart */
        }
    }
    /* Bad asks: nothing. */
    CHECK(planet_surface3_find_sites(&s, SEED, 0, SITE_R, a) == 0);
    CHECK(planet_surface3_find_sites(&s, SEED, WANT, 0.0, a) == 0);
    CHECK(planet_surface3_find_sites(&s, SEED, WANT, RADIUS * 2.0, a) == 0);
}

/* The beach: from a shore found between a sea point and a land point,
 * sand a few metres inland, none two kilometres inland nor at sea; the
 * sample's colour says the same (sand is redder than green, land greener). */
static void test_beach(void)
{
    PlanetSurface3 s;
    planet_surface3_init(&s, SEED, RADIUS, RELIEF);
    int shores = 0, sand_near = 0, sand_far = 0, colour_agrees = 0;
    for (int i = 0; i + 1 < SPREAD_POINTS && shores < 40; i++) {
        DVec3 sea = spread_dir(i, SPREAD_POINTS), land = spread_dir(i + 1, SPREAD_POINTS);
        if (planet_surface3_is_sea(&s, sea) == planet_surface3_is_sea(&s, land)) continue;
        if (!planet_surface3_is_sea(&s, sea)) { const DVec3 t = sea; sea = land; land = t; }
        for (int k = 0; k < 40; k++) {   /* halve the way between them down to the shoreline */
            const DVec3 mid = dvec3_normalise(dvec3_add(sea, land), land);
            if (planet_surface3_is_sea(&s, mid)) sea = mid; else land = mid;
        }
        const DVec3 inland = dvec3_normalise(dvec3_sub(land, sea), across_at(land));   /* across the shore, to the land */
        const DVec3 way = dvec3_normalise(dvec3_sub(inland, dvec3_scale(land, dvec3_dot(inland, land))), across_at(land));
        const DVec3 near = away(land, way, 3.0), far = away(land, way, 2000.0);
        if (planet_surface3_is_sea(&s, near) || planet_surface3_is_sea(&s, far)) continue;   /* a spit or a cove: not this one */
        shores++;
        Planet3Sample a = { 0 }, b = { 0 };
        planet_surface3_sample(&s, near, 2.0, &a);
        planet_surface3_sample(&s, far, 2.0, &b);
        const bool near_sand = planet_surface3_sand(&s, near, 2.0) > 0.5, far_sand = planet_surface3_sand(&s, far, 2.0) > 0.5;
        sand_near += near_sand ? 1 : 0;
        sand_far += far_sand ? 1 : 0;
        colour_agrees += ((a.albedo.r > a.albedo.g) == near_sand && (b.albedo.r > b.albedo.g) == far_sand) ? 1 : 0;
        CHECK(planet_surface3_sand(&s, sea, 2.0) == 0.0 || !planet_surface3_is_sea(&s, sea));
    }
    printf("  beach: %d shores, sand 3 m inland at %d, 2 km inland at %d, colour agrees at %d\n", shores, sand_near, sand_far, colour_agrees);
    CHECK(shores >= 10 && sand_near * 10 >= shores * 9 && sand_far * 10 <= shores && colour_agrees * 10 >= shores * 9);
}

int main(void)
{
    printf("test_planet_surface3d\n");
    test_same_seed();
    test_add_site();
    test_flat_and_continuous();
    test_find_sites();
    test_beach();
    return test_finish();
}
