/* =============================================================================
 * render3d/depth3d_clouds.h: a planet's cloud deck for the lit pass, seen
 * from orbit, from under it and from inside it, with its shadows on the
 * ground, the twilight's glow and the stars by night
 *
 * The ground's sky of the lit pass has a cloud layer of its own
 * (Depth3Scene.cloud_cover, Depth3Look.cloud_height): a flat sheet at one
 * height, seen from below only, gone as the eye climbs through it. A planet
 * seen from the street up to orbit needs clouds that are THERE from every
 * height. A Depth3Clouds in a planet's air (Depth3Air.clouds,
 * render3d/depth3d_air.h) is a DECK round the whole planet, between 'base'
 * and 'top' metres above the ground, and the pass draws it from anywhere:
 *   - from ORBIT, white weather systems over the planet, lit by the sunlight
 *     that crossed the air to them (red along the terminator, none on the
 *     night side), hiding the ground and its lights under them;
 *   - from BELOW, a deck lit by the sun with darker bases where a cloud is
 *     thick, a silver edge looking towards the sun, red and gold at dusk
 *     while the street is already in the planet's shadow, hazed away
 *     towards the horizon;
 *   - from INSIDE, a fog of the cloud's own light;
 *   - on the GROUND, the clouds' shadows drifting over it.
 * With the deck on, the ground's sky also gains the TWILIGHT's glow (a warm
 * band along the horizon under a sun just set, a pink belt across from it)
 * and the STARS by night where the sky is clear, and the ground sky's own
 * flat cloud layer is off (the deck replaces it).
 *
 * WHERE A CLOUD IS: one function, the COVERAGE (depth3_clouds_cover): 0
 * (clear) .. 1 (thick) for a direction from the planet's centre, in the
 * PLANET'S own frame (so the weather stays put on the planet however the
 * scene's world is turned round it: axis_x .. axis_z), from 3D value noise
 * (core/noise3d.h's idea, cheaper: a value at each corner of a cube, from
 * an integer hash, blended smoothly) in two layers:
 *   - the WEATHER: DEPTH3_CLOUDS_WEATHER_OCTAVES octaves, the first 'scale'
 *     metres across, each next one half as large, the first bending the
 *     rest (a "domain warp": it swirls). It gives the SHARE of the sky under
 *     cloud there (depth3_clouds_share): the cover, moved up where the
 *     weather is wet and down where it is dry;
 *   - the CLOUDS THEMSELVES: the rest of DEPTH3_CLOUDS_OCTAVES, the first
 *     'cell' metres across (a single cloud), down to 'finest'. Where the
 *     share is k, just the part k of this noise is cloud: a scattered sky
 *     is single clouds with clear gaps between, an overcast one a deck
 *     with a few breaks.
 * Further away fewer octaves are taken (no cell smaller than a few pixels
 * there); once no single cloud would show, the coverage is the share
 * itself, a haze of many that is on average the same. The WIND slides the
 * noise through space at 'wind' metres a second times the scene's time
 * (Depth3Scene.time): clouds drift across the planet, grow where the slide
 * comes up out of it and thin where it sinks in, so the weather changes as
 * it moves. Inside the deck a cloud's thickness grows with its coverage:
 * thin ones keep low, thick ones tower to the top (depth3_clouds_density).
 *
 * HOW IT IS DRAWN, CHEAPLY. Along a pixel's ray the pass finds the stretch
 * inside the deck (two spheres; depth3_clouds_segment) up to the face drawn
 * there: from above, it starts where the ray comes down into the top, and a
 * ray that never crosses the deck costs two sphere tests and nothing more.
 * The coverage is a function of the direction from the centre alone, so it
 * changes along the ray only as fast as the ray moves over the ground: a
 * ray looking down or up through the deck takes ONE look-up of the noise,
 * a slanting one up to DEPTH3_CLOUDS_SKY_LOOKS (a sky pixel) or
 * DEPTH3_CLOUDS_FACE_LOOKS (a face pixel), its samples reading between
 * them. The samples themselves are then cheap, so the walk takes many:
 * DEPTH3_CLOUDS_SKY_STEPS for the sky's pixels (drawn last, only where
 * nothing covers them), DEPTH3_CLOUDS_FACE_STEPS for the faces' (each runs
 * once for every face drawn over the pixel; DEPTH3_CLOUDS_INSIDE_STEPS,
 * with coarser noise, while the eye is inside the deck), kept to the heights
 * where a cloud of the coverage found can be, each shifted by a pixel's own
 * offset ("interleaved gradient noise") so that what is left of the steps'
 * banding is a grain too fine to see. A ray whose look-ups are all clear
 * takes no step. Each sample's light: the sun through the air to it
 * (render3d/depth3d_air.h's arithmetic), dimmed by the cloud above it
 * towards the sun (worked out from its coverage, no second look-up; a share
 * of it scattered more than once, which keeps the tops white a long way
 * down and the bases grey, not black), plus a share of the sky's light;
 * the samples are blended front to back, each hiding what is behind by how
 * dense it is. A shadow on the ground is one coverage look-up where the ray
 * towards the sun crosses the deck's middle. The cost is in the noise
 * (each look-up is up to DEPTH3_CLOUDS_OCTAVES octaves of eight hashed
 * corners) and in the steps. Measured on a Radeon RX 7900 XT at 3840 x 2160
 * (the CLOUDS lab's views held with PERDIA_VIEW=tour:<n>, PERDIA_PERF_GPU=1,
 * the frame with a scattered deck less the frame with a clear sky; rough:
 * the GPU was shared): about 1 ms from orbit, 0.5 ms on the ground, 2.4 ms
 * 10 km above looking down, 3.4 ms 10 km above looking out slantwise (the
 * dearest: every face pixel's ray crosses the deck far), 2.5 ms inside the
 * deck, 2.6 ms above an overcast one.
 *
 * WHAT IT NEEDS: a planet's air (Depth3Air.radius above 0): the deck is a
 * shell round that planet. Without air, or with 'on' false (as
 * depth3_air_default leaves it), nothing of this is drawn.
 *
 * NOT COVERED. Textured models (render3d/depth3d_model.h), water
 * (render3d/depth3d_water.h) and blended quads take no cloud shadow and see
 * no deck in front of them; a game high above them draws none. The clouds
 * are not in the sun's shadow maps (their shadow is the look-up above) and
 * do not light each other twice.
 *
 * OWNERSHIP: plain values. A Depth3Clouds is a part of the air, copied with
 * the scene; nothing here owns or allocates. The functions below are the
 * shader's arithmetic on the CPU (render3d/depth3d_clouds.c, a copy of
 * assets/shaders/engine_clouds3d.glsl step for step, in floats): the tests
 * hold it to the look, and a game may ask the same questions (is it
 * cloudy over this town, how much sun reaches it).
 *
 * Example (from labs/game/lab_clouds.c, lab_clouds_deck: 'clouds' is
 * &scene->air.clouds, after depth3_air_default):
 *     depth3_clouds_default(clouds);
 *     clouds->cover = COVER[SDL_clamp(weather, 0, LAB_CLOUDS_WEATHERS - 1)];   // 0 clear .. 1 overcast
 *     clouds->wind = vec3(WIND, 0.0f, WIND * 0.4f);   // metres a second, in the planet's frame
 *     depth3_clouds_turn(clouds, to_vec3(turn->x), to_vec3(turn->y), to_vec3(turn->z));   // its axes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint32 */
#include "render/renderer.h"   /* Color */
#include "render3d/math3d.h"   /* Vec3 */

/* Declared, not defined, here: depth3d_air.h holds a Depth3Clouds inside its
 * Depth3Air, so it includes this header; the functions below only take a
 * pointer to one, and a pointer needs no more than the name. */
struct Depth3Air;

/* The most octaves of noise the coverage adds (the shader's CLOUDS_OCTAVES),
 * and how many of them are the weather's (WEATHER_OCTAVES): the rest are
 * the single clouds'. */
enum { DEPTH3_CLOUDS_OCTAVES = 7, DEPTH3_CLOUDS_WEATHER_OCTAVES = 3 };
/* Samples along a ray through the deck: a sky pixel's, a face pixel's, and a
 * face pixel's while the eye is inside the deck (its fog). */
enum { DEPTH3_CLOUDS_SKY_STEPS = 12, DEPTH3_CLOUDS_FACE_STEPS = 6, DEPTH3_CLOUDS_INSIDE_STEPS = 8 };
/* Look-ups of the noise along a ray at most: a sky pixel's, a face pixel's
 * (one when the ray crosses the deck over less than a quarter of a cell). */
enum { DEPTH3_CLOUDS_SKY_LOOKS = 5, DEPTH3_CLOUDS_FACE_LOOKS = 2 };

/* A planet's cloud deck (Depth3Air.clouds; a value). All zero: none. */
typedef struct Depth3Clouds {
    bool   on;          /* the deck is drawn (depth3_clouds_default sets it) */
    float  cover;       /* 0 clear .. 1 overcast: how much of the planet is under cloud (0: none, but the
                         * twilight's glow and the stars still show) */
    float  base, top;   /* metres above the ground: the deck's bottom and top */
    float  scale;       /* metres across the weather's largest cells (the first octave) */
    float  cell;        /* metres across a single cloud's largest cells (the clouds' own first octave) */
    float  finest;      /* metres across the finest cells drawn (fewer octaves when a pixel is larger) */
    float  density;     /* how much of the light a metre of thick cloud takes away (the fog inside) */
    float  shadow;      /* 0..1: how much of the sun a thick cloud's shadow takes from the ground */
    Vec3   wind;        /* metres a second the weather slides, in the PLANET'S frame (times Depth3Scene.time) */
    Color  light;       /* the sunlight on the clouds above the air, HDR rgb (the air reddens it on its way) */
    float  stars;       /* how bright the stars are in the ground's clear night sky (0: none) */
    float  glow;        /* how strong the twilight's glow along the horizon is (0: none) */
    Uint32 seed;        /* which weather (the low 24 bits count) */
    Vec3   axis_x, axis_y, axis_z;   /* the planet's own axes in the scene's world (length 1, at right angles;
                                      * all zero: the world's own) */
} Depth3Clouds;

/* Fills '*clouds' (out: every byte written) with a deck that is on: cover
 * 0.45, from 1,500 to 3,200 m, weather cells 80 km across, single clouds
 * from cells 2 km across down to 150 m,
 * 0.006 of the light a metre inside, shadows taking 0.6 of the sun, a
 * 10 m/s wind along the planet's x, white sunlight 1.2 bright, stars and
 * twilight at 1, seed 1, the world's own axes. */
void depth3_clouds_default(Depth3Clouds *clouds);

/* Gives the deck the planet's own axes 'x', 'y' and 'z' in the scene's
 * world (a Planet3Turn's, as floats: render3d/planet3d.h), so the weather
 * stays on the planet however the world is turned round it. */
void depth3_clouds_turn(Depth3Clouds *clouds, Vec3 x, Vec3 y, Vec3 z);

/* THE COVERAGE, 0 (clear) .. 1 (thick): above the direction 'dir' (length
 * 1) from the centre of a planet of 'radius' metres, in the PLANET'S frame,
 * at 'time' seconds (the wind's slide), with 'octaves' of noise (1 ..
 * DEPTH3_CLOUDS_OCTAVES; a fraction fades the last one in). 0 when the cover
 * is 0 or the deck is off. The shader's clouds_cover, in floats: pure, the
 * same on every machine. */
float depth3_clouds_cover(const Depth3Clouds *clouds, float radius, Vec3 dir, float time, float octaves);

/* The WEATHER'S SHARE of cloud above 'dir' (as for depth3_clouds_cover),
 * 0..1: the cover moved up or down by the weather's noise ('octaves' of
 * it, 1 .. DEPTH3_CLOUDS_WEATHER_OCTAVES). Over many single clouds, the
 * share of them that is cloud: the coverage seen from far away. 0 when the
 * cover is 0 or the deck is off. The shader's clouds_share. */
float depth3_clouds_share(const Depth3Clouds *clouds, float radius, Vec3 dir, float time, float octaves);

/* How dense a cloud of coverage 'cover' (0..1) is at 'height' (0 the deck's
 * base .. 1 its top), 0..1 of the deck's density: as the square of the
 * coverage (a cloud's thin edge lets the sky through), thin ones low, thick
 * ones up to the top, soft at the bottom and the top. */
float depth3_clouds_density(float cover, float height);

/* The coverage over a point of the scene's WORLD (any height: the
 * direction from the planet's centre counts), all octaves. 0 with no air or
 * no deck. */
float depth3_clouds_cover_at(const struct Depth3Air *air, Vec3 point, float time);

/* How much of the sun the clouds let reach 'point' (in the scene's world),
 * the sun towards 'sun_dir' (length 1): 1 (none in the way) .. 1 - shadow
 * (thick cloud): the shader's clouds_shadow, with its most octaves (two: a
 * soft shadow). 1 above the deck's middle, with no air or no deck. */
float depth3_clouds_sun(const struct Depth3Air *air, Vec3 point, Vec3 sun_dir, float time);

/* Whether the ray from 'eye' along 'dir' (length 1; both in the scene's
 * world) crosses the deck before 't_end' metres and the ground: true with
 * the stretch inside it in '*t0' .. '*t1' (out: metres from the eye, both
 * written, 0 when false). From above the deck the stretch starts where the
 * ray comes down into its top and ends at its base (or where it leaves the
 * top again, grazing); from below, from the base up to the top; from
 * inside, from the eye. False with no air or no deck, or a ray that misses
 * it (looking up from above, or out past it). The shader's clouds_segment,
 * in floats. */
bool depth3_clouds_segment(const struct Depth3Air *air, Vec3 eye, Vec3 dir, float t_end, float *t0, float *t1);
