/* =============================================================================
 * gen/planet_surface.h: a whole planet's ground from one seed (a Planet3Surface)
 *
 * The surface perdia_gen's planet is made of: for any direction from the
 * centre, the height above the radius and the colour there (the callback
 * render3d/planet3d.h asks for). Built on core/noise3d.h, in doubles, in
 * the style of the planet lab's surface (labs/game/lab_planet3d.c), with
 * everything taken from the seed:
 *   CONTINENTS   fBm noise at a low frequency; below 0 is sea, above is land
 *   MOUNTAINS    ridged noise, rising inland (none on the coast)
 *   THE SEA      flat at height 0 (the radius): a sea level, so seas read flat
 *   COLOUR       by height and slope: deep and shallow sea, a sandy shore,
 *                green lowland, brown highland, snow on high gentle ground
 *                (lower towards the poles), bare rock wherever it is steep
 * The seed also sets the continents' size and how much of the planet is
 * land, so two seeds give two different worlds, not one world shifted.
 *
 * SLOPE. A height alone does not say how steep the ground is, so the
 * surface samples its height twice more, a quad's width away along two
 * directions across the ground, and takes the rise over that run. Three
 * heights a sample: the price of cliffs that show.
 *
 * Kept apart from the lab's surface on purpose: the lab's picture is
 * replayed by its test, and this one has slope colours and a seed the lab's
 * has not. They share noise3d, not code.
 *
 * PURE: a function of its context and arguments only, with no state, so
 * the planet's patches are built on any thread and the same seed gives the
 * same planet on every machine. Heights stay within 0..relief.
 *
 * Ownership: the GenSurface is the caller's (a value: a few numbers), made
 * by gen_surface_init and handed to the planet as its BORROWED 'ctx'.
 *
 * Example (from gen/gen_planet.c):
 *     GenSurface surface;
 *     gen_surface_init(&surface, o->seed, o->radius, o->relief);
 *     const Planet3Desc desc = { .radius = o->radius, .relief = (float)o->relief, .surface = gen_surface_sample,
 *                                .ctx = &surface };
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "render3d/planet3d.h"   /* DVec3, Color, Planet3Surface */

/* A seeded surface: the numbers the seed chose (a value). */
typedef struct GenSurface {
    double radius;       /* metres, to the sea */
    double relief;       /* the highest ground above the sea, metres */
    double frequency;    /* the continents: noise cells across the unit sphere */
    double land_bias;    /* added to the continents' noise: more land the higher */
    Uint64 seed_land;    /* each noise field's own seed */
    Uint64 seed_ridges;
} GenSurface;

/* The surface of 'seed' on a planet of 'radius' metres whose highest
 * ground stands 'relief' metres above its sea. */
void gen_surface_init(GenSurface *s, Uint64 seed, double radius, double relief);

/* A Planet3Surface: 'ctx' is a const GenSurface. The height at 'dir' (0 on
 * the sea, up to relief on land) and its colour; 'detail' (metres a quad)
 * says how many octaves are worth adding and how far apart the slope's
 * samples are. */
void gen_surface_sample(const void *ctx, DVec3 dir, double detail, float *height, Color *albedo);
