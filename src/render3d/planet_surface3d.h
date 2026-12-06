/* =============================================================================
 * render3d/planet_surface3d.h: a whole planet's ground from one seed, with flat
 * places for towns (a Planet3Surface a game can ask questions of)
 *
 * The ground a seeded planet is made of: for any direction from the centre,
 * the height above the radius and the colour there (the callback
 * render3d/planet3d.h asks for), and the questions a game's rules ask of
 * the same ground: how high is it here, is this sea, how steep. Built on
 * core/noise3d.h, in doubles, with everything taken from the seed:
 *   CONTINENTS   fBm noise at a low frequency; below 0 is sea, above is land
 *   MOUNTAINS    ridged noise, rising inland (none on the coast)
 *   THE SEA      flat at height 0 (the radius): a sea level, so seas read flat;
 *                or, with a SEABED (planet_surface3_set_seabed), the ground
 *                goes on down under the sea: a shallow shelf along the
 *                coasts, then a slope to the deep floor, so a water
 *                surface drawn at height 0 (render3d/depth3d_sea.h) lies
 *                over ground that is below it everywhere but the coast
 *   COLOUR       by height and slope: deep and shallow sea, a sandy shore,
 *                green lowland, brown highland, snow on high gentle ground
 *                (lower towards the poles), bare rock wherever it is steep
 * The seed also sets the continents' size and how much of the planet is
 * land, so two seeds give two different worlds, not one world shifted.
 *
 * SITES: FLAT GROUND FOR TOWNS. Real towns stand on ground that was
 * levelled. A site is a circle of the planet (a centre direction and a
 * radius in metres) where the ground is perfectly flat at the site's own
 * height, and a ring round it ('blend' metres wide) over which the ground
 * eases back to the natural terrain along a smooth curve (no step, no kink).
 * A surface holds up to PLANET_SURFACE3_SITES of them, added with
 * planet_surface3_add_site; they change every height the surface gives
 * (the sample, the queries, the slope and so the colour), and leave the
 * colour of the ground itself as it was. planet_surface3_find_sites looks
 * for good places for them: on land, a margin above the sea, low slope over
 * the whole circle, near a coast if one is close, spread apart.
 *
 * DISTANCES on the ground are measured as the straight line between the
 * two directions at sea level (the chord, the radius times |a - b|): for a
 * circle of a few kilometres on a planet of hundreds it is the distance
 * along the ground to a millionth, and it needs only a square root (no
 * sine or arc cosine, whose last bits differ between C libraries).
 *
 * SLOPE. A height alone does not say how steep the ground is, so the
 * surface samples its height twice more, a run away along two directions
 * across the ground, and takes the rise over that run.
 *
 * PURE: every function here is a function of its arguments and the
 * surface's numbers, with no hidden state, so the planet's patches are
 * built on any thread and the same seed (and the same sites) gives the same
 * planet on every machine. Heights stay within 0..relief, or within
 * -sea_depth..relief with a seabed (land heights are the same either way).
 *
 * Ownership: the PlanetSurface3 is the caller's (a value of about 3 KB, no
 * pointers: copy it, keep it static or in a struct), made by
 * planet_surface3_init. Handed to a planet it is the planet's BORROWED
 * 'ctx': it must outlive the planet, and must not change (no site added)
 * while the planet is made, since the planet's jobs read it on other
 * threads. Add the sites first, then make the planet.
 *
 * Example (from labs/game/lab_planet_surface.c: the sites found and added in
 * the lab's start, then a copy of the surface handed to the planet, whose
 * surface function calls planet_surface3_sample and tints the sites):
 *     planet_surface3_init(&s->surface, SEED, RADIUS, RELIEF);
 *     PlanetSurface3Site found[LAB_PLANET_SURFACE_SITES];
 *     const int n = planet_surface3_find_sites(&s->surface, SEED, LAB_PLANET_SURFACE_SITES, SITE_RADIUS, found);
 *     for (int i = 0; i < n; i++) {
 *         (void)planet_surface3_add_site(&s->surface, found[i].centre, found[i].radius, found[i].blend, found[i].height);
 *     }
 *     ...
 *     g_surface = s->surface;   // a struct copy: the planet reads it on the queue's threads
 *     const Planet3Desc desc = {
 *         .radius = RADIUS, .relief = (float)RELIEF, .surface = tinted_surface, .ctx = &g_surface, .slots = SLOTS,
 *         .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
 *     };
 * With no sites, as gen/gen_planet.c does: '.surface = planet_surface3_sample, .ctx = &surface'.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/planet3d.h"   /* DVec3, Color, Planet3Surface, Planet3Sample */

/* The most sites one surface holds; how many candidate places
 * planet_surface3_find_sites tries at most. */
enum { PLANET_SURFACE3_SITES = 32, PLANET_SURFACE3_CANDIDATES = 4096 };

/* planet_surface3_add_site's 'height' for "the natural ground's height at
 * the centre" (any negative height means it). */
#define PLANET_SURFACE3_NATURAL (-1.0)

/* One flat place (a value). */
typedef struct PlanetSurface3Site {
    DVec3  centre;   /* the middle, a direction from the planet's centre (length 1, planet frame) */
    double radius;   /* metres from the centre that are perfectly flat */
    double blend;    /* metres beyond 'radius' over which the ground eases back to the natural terrain */
    double height;   /* the flat ground's height above the radius, metres (0..relief) */
    double score;    /* how good a town place planet_surface3_find_sites found it (higher: better); 0 when added */
} PlanetSurface3Site;

/* A seeded surface: the numbers the seed chose, and the sites added (a
 * value; read the fields, change them only through the functions). */
typedef struct PlanetSurface3 {
    double radius;       /* metres, to the sea */
    double relief;       /* the highest ground above the sea, metres */
    double frequency;    /* the continents: noise cells across the unit sphere */
    double land_bias;    /* added to the continents' noise: more land the higher */
    Uint64 seed_land;    /* each noise field's own seed */
    Uint64 seed_ridges;
    double sea_depth;    /* metres: the deepest seabed below the sea (0: no seabed, the sea flat at 0) */
    PlanetSurface3Site site[PLANET_SURFACE3_SITES];   /* the first 'sites' are in use, in the order added */
    int    sites;
} PlanetSurface3;

/* The surface of 'seed' on a planet of 'radius' metres whose highest ground
 * stands 'relief' metres above its sea, with no sites. */
void planet_surface3_init(PlanetSurface3 *s, Uint64 seed, double radius, double relief);

/* Gives the sea a floor 'depth' metres deep at its deepest (0 or less: no
 * seabed, the sea flat at height 0 as before), kept within the relief (a
 * planet's patches are bounded by it: render3d/planet3d.h). Under the sea
 * the height is then below 0: 0 at the coast, a shelf a few percent of
 * 'depth' deep along it, then a slope down to 'depth' far out; the seabed's
 * colour is sand on the shelf, darker silt below it. Land is not changed
 * (the same heights, colours and sites). A game that turns it on draws a
 * water surface over it (render3d/depth3d_sea.h). Change it before the
 * planet is made, as with sites. */
void planet_surface3_set_seabed(PlanetSurface3 *s, double depth);

/* Metres of water over the ground at 'dir': 0 on land (and on a sea with no
 * seabed), else how far the ground lies below the sea ('detail' as for
 * the sample). */
double planet_surface3_water_depth(const PlanetSurface3 *s, DVec3 dir, double detail);

/* A Planet3Surface: 'ctx' is a const PlanetSurface3. The height at 'dir'
 * (0 on the sea, or the seabed below 0 with one; up to relief on land; flat
 * on a site), its colour and the
 * kind of ground (Planet3Sample.ground: sand, fields, meadow, forest, rock,
 * snow, for the lit pass's close-up detail; none on the sea) into '*out'
 * (no glow); 'detail' (metres a quad) says how many octaves are worth
 * adding (down to a micro relief half a metre wide) and how far apart the
 * slope's samples are. With no sites, the same heights as the surface
 * perdia_gen has always written, for quads coarser than the last of its
 * ten main octaves. Sand is a beach about 40 m across on any shore (its
 * top 1.5 to 4 m above the sea, by the ground's slope), fading into the
 * land, whatever the relief; the other colours go by its share. */
void planet_surface3_sample(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* How much of the ground at 'dir' is the beach's sand, 0..1: 1 on the
 * beach, fading to 0 just above it, 0 inland and 0 in the sea ('detail' as
 * for the sample, whose colour and kind of ground use the same answer).
 * What grows on a planet asks this (render3d/flora3d.h), so nothing stands
 * on drawn sand. */
double planet_surface3_sand(const PlanetSurface3 *s, DVec3 dir, double detail);

/* The ground's height above the radius at 'dir' (length 1, planet frame),
 * metres, sites included; 'detail' as for the sample (0: the finest the
 * surface has). */
double planet_surface3_height(const PlanetSurface3 *s, DVec3 dir, double detail);

/* The ground's distance from the planet's centre at 'dir': the radius plus
 * planet_surface3_height. */
double planet_surface3_ground_radius(const PlanetSurface3 *s, DVec3 dir, double detail);

/* The natural ground's height at 'dir', as if there were no sites. */
double planet_surface3_natural_height(const PlanetSurface3 *s, DVec3 dir, double detail);

/* True where 'dir' is sea: the continents are below the sea there and no
 * site raises the ground. */
bool planet_surface3_is_sea(const PlanetSurface3 *s, DVec3 dir);

/* The ground's steepness at 'dir' (sites included): rise over run, 0 flat,
 * 1 a 45-degree slope, measured over 'run' metres (at least a millionth of
 * the radius). */
double planet_surface3_slope(const PlanetSurface3 *s, DVec3 dir, double run);

/* How much of a site's flatness 'dir' has: 1 inside a site's radius, easing
 * to 0 across its blend, 0 elsewhere; the strongest site's number into
 * '*which' (-1: none; 'which' may be NULL). Where a town's buildings may
 * stand: 1. */
double planet_surface3_site_weight(const PlanetSurface3 *s, DVec3 dir, int *which);

/* Adds a site: flat within 'radius' metres of 'centre' (any length but 0,
 * made length 1), easing back to the natural ground over 'blend' metres
 * more. 'height': the flat ground's height, clamped to 0..relief, or
 * PLANET_SURFACE3_NATURAL for the natural height at the centre (the finest
 * detail). Sites that overlap are applied in the order added, each over
 * the ground the ones before made. Returns its number, or -1 (nothing
 * changed) when the surface is full or a number is bad (radius 0 or less,
 * blend less than 0, a zero centre). */
int planet_surface3_add_site(PlanetSurface3 *s, DVec3 centre, double radius, double blend, double height);

/* Removes every site: the natural ground again. */
void planet_surface3_clear_sites(PlanetSurface3 *s);

/* Looks for up to 'want' (1..PLANET_SURFACE3_SITES) good town places of
 * 'min_radius' metres, and writes them into 'out' (room for 'want'), the
 * best first: on land, every point of the circle and its blend ring at
 * least a margin above the sea, a low average slope over the circle, a
 * bonus near a coast, each at least a few circles (and a share of the
 * planet) from the others. Each is a site ready for planet_surface3_add_site:
 * its radius 'min_radius', its blend as wide, its height the circle's mean
 * natural height, and its score. Tries candidate places drawn from 'seed'
 * (another seed, other places): pure, the same answer on every machine.
 * Reads the natural ground (the surface's own sites are not looked at, and
 * not changed). Returns how many it found (0..want; fewer on a planet of
 * little or steep land). */
int planet_surface3_find_sites(const PlanetSurface3 *s, Uint64 seed, int want, double min_radius, PlanetSurface3Site *out);
