/* =============================================================================
 * render3d/depth3d_sea.h: a planet's sea in the lit pass, from orbit down to
 * a beach, all procedural
 *
 * OPTIONAL, beside the rest of the lit pass (render3d/depth3d.h): a game that
 * never calls depth3_sea_init pays nothing (the lit pass reads a sea block of
 * zeros: no sea).
 *
 * WHAT. The water of a planet whose ground goes on below the sea (a SEABED:
 * planet_surface3_set_seabed, render3d/planet_surface3d.h), drawn in two
 * parts that hand over to each other with the eye's distance:
 *   NEAR THE EYE, a water mesh: the rings of render3d/depth3d_water.h round
 *     the eye, dropped by the planet's curve, moved by Gerstner waves of
 *     several lengths that fade out where the mesh grows too coarse for
 *     them, and drawn SURFACE ONLY (Depth3Water.surface_only): the sky's
 *     reflection, the sun's glitter and the crests' foam, as much of each as
 *     the Fresnel term says, over the seabed. It fades out towards its reach.
 *   EVERYWHERE, in the lit pass's own pixel shader (engine_sea3d.glsl), any
 *     point BELOW THE SEA (the seabed's faces) is shaded as seen through the
 *     water above it: the seabed dimmed by the depth (clear in the
 *     shallows), the water's own colour from turquoise shallows to deep
 *     blue, foam where it is shallow along the coasts, wet sand just above
 *     the sea (a soft shoreline, no seam). Beyond the mesh's reach (and with
 *     no mesh: from high up, from orbit) the same pixels also take the
 *     surface: the reflection of the sky, the sun's glint, the same waves'
 *     normals per pixel (each wave fading out when it grows finer than the
 *     pixel; the slope the faded waves had widens the glint, so from orbit
 *     the sun's glint is a broad bright patch, as on a real sea).
 * By night (the sun behind the planet where the point is) there is no glint
 * and no sky to reflect: the sea is dark.
 *
 * THE SEA LEVEL is a sphere of 'radius' round 'centre' (the scene's world, as
 * Depth3Air's); a point's height above it is worked out without the loss of
 * a float's last digits (depth3_sea_altitude), so the coast is exact to
 * centimetres on a planet of thousands of kilometres. The near mesh needs
 * the world placed as depth3_air.h's convenient one: the planet's centre
 * straight below the world's origin (centre = (0, -radius, 0)) with the eye
 * near the top, as planet3_turn_below gives; the waves are fixed in that
 * world, so keep the turn while the eye wanders a few kilometres. The mesh
 * drops by distance^2 / (2 radius), whose error grows as distance^4: its
 * reach is kept where that error is under a few centimetres.
 *
 * NO Z-FIGHTING at the coast: the seabed is below the water everywhere but
 * at the coastline itself, and far away there is no water mesh at all: the
 * shading is the seabed's own pixels.
 *
 * COST. The mesh is the water's (12 rings of 129 x 129 vertices at most,
 * one blended layer); the shading runs only on pixels below the sea (a
 * uniform test for every other pixel), and works out the waves' normal and
 * the glint only where the mesh does not draw the surface. The shadow map is
 * read once for a pixel (the lit pass's own answer is reused).
 *
 * OWNERSHIP AND LIFETIME: a Depth3Sea is a plain value the caller owns (no
 * pointers). The pass owns the sea's frame copy (made once by
 * depth3_sea_init, released by depth3_shutdown); depth3_sea_draw copies the
 * sea. Nothing allocates per frame.
 *
 * HEADLESS: on a collecting pass depth3_sea_init succeeds and makes nothing;
 * depth3_sea_draw only counts (d->sea_count, and the water's d->water_count).
 * The pure functions below (the altitude, the near mesh, the waves' normal,
 * the shoreline, the hand-over) need no pass: they are the shader's
 * arithmetic on the CPU, for the tests and for a game's rules.
 *
 * Example (from labs/game/lab_planet_sea.c):
 *     static Depth3Sea g_sea;
 *     depth3_sea_default(&g_sea, vec3(0.0f, -(float)RADIUS, 0.0f), (float)RADIUS);
 *     depth3_water_sea(&g_sea.water, STORM, WIND);     // the waves
 *     (void)depth3_sea_init(d);                         // once, on a frame with a GPU
 *     // each frame, between depth3_begin and depth3_end:
 *     depth3_sea_draw(d, &g_sea, scene.eye, time);
 * and the planet's surface made with a seabed:
 *     planet_surface3_set_seabed(&surface, SEA_DEPTH);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_water.h"

/* Draws of a sea a frame (one: a scene has one sea level). */
enum { DEPTH3_MAX_SEAS = 1 };

/* A planet's sea (a value: copy it, keep it in the game's state). */
typedef struct Depth3Sea {
    Vec3  centre;            /* the planet's centre in the scene's world, metres */
    float radius;            /* the sea level's radius, metres (0: no sea) */
    /* The waves (the rules' part: depth3_water_height_at reads them) and the
     * near mesh's look: its foam colour, gloss, rings and ring 0's cell. Its
     * level, curve, shore and surface-only fields are set by depth3_sea_near. */
    Depth3Water water;
    Color shallow;           /* the water's own colour where it is shallow (turquoise) ... */
    Color deep;              /* ... and where it is deep */
    float colour_depth;      /* metres over which the shallow colour turns deep */
    float clarity;           /* metres: how deep the eye sees the seabed (most of it gone by then) */
    float shore_foam;        /* metres: foam where the water is shallower than this */
    float wet_sand;          /* metres above the sea over which the shore is wet (darker) */
    float roughness;         /* the slope's variance of ripples too small for any wave (widens the glint) */
    Color sky_horizon;       /* the sky the sea mirrors by day, seen from high up: at its horizon ... */
    Color sky_zenith;        /* ... and straight up (the scene's own sky is mirrored near the ground) */
    float near_top;          /* metres above the sea: higher eyes get no near mesh (the shading alone) */
    float near_reach;        /* metres: the farthest the near mesh reaches (also kept by the curve's error) */
} Depth3Sea;

/* What the shoreline does at a point (depth3_sea_shore). */
typedef struct Depth3SeaShore {
    float water;   /* 0 dry land .. 1 under the water: how much the sea's look covers the point */
    float foam;    /* 0 .. 1: the shore foam's share before it is broken up (shallow water only) */
    float wet;     /* 0 .. 1: how wet the sand is (just above the sea only) */
} Depth3SeaShore;

/* Fills '*sea' (out: every byte written) with a sea round 'centre' of
 * 'radius' metres: a moderate sea (depth3_water_sea(water, 0.3, 0)), clear
 * turquoise shallows to deep blue (colour over 30 m, the seabed seen to
 * 12 m), foam in the last 0.5 m, sand wet 0.4 m up, a blue sky, a near
 * mesh up to 4 km above the sea reaching at most 20 km. */
void depth3_sea_default(Depth3Sea *sea, Vec3 centre, float radius);

/* Makes the pass's sea objects (the frame's copy) and the water's
 * (depth3_water_init), once. True on a collecting pass. False (logged) on
 * failure; the sea is then not drawn. Released by depth3_shutdown. */
bool depth3_sea_init(Depth3 *d);

/* Draws 'sea' this frame seen from 'eye' (the scene's) at 'time' seconds:
 * the near mesh (when depth3_sea_near gives one: one of the frame's
 * DEPTH3_MAX_WATERS) and the shading of everything below the sea. Between
 * depth3_begin and depth3_end; 'sea' is copied. A second sea in a frame, a
 * call outside a frame or before depth3_sea_init is refused
 * (d->instances_dropped). */
void depth3_sea_draw(Depth3 *d, const Depth3Sea *sea, Vec3 eye, double time);

/* ---- Pure helpers (the shader's arithmetic on the CPU) --------------------------- */

/* Metres from the sea level up to 'p' (below the sea: negative), worked out
 * so that a point near the eye keeps centimetres on a planet of any size:
 * (|q|^2 + 2 R (q . n)) / (|q + R n| + R), q measured from the sea level's
 * point 'foot' under 'eye' and n the way up there. No sea (radius 0): 0. */
float depth3_sea_altitude(const Depth3Sea *sea, Vec3 eye, Vec3 p);

/* The near water mesh for an eye at 'eye', into '*out': the sea's waves and
 * look, at the sea level over the centre, the planet's curve, drawn surface
 * only, ring 0's cell grown with the eye's height (a power of two times
 * the sea's own), as many rings as reach the horizon or near_reach (and no
 * farther than the curve's error allows), fading out over its last 40 %.
 * False ('*out' untouched) when no mesh is wanted: no sea, or the eye is
 * above near_top (the shading alone then); and when it is REFUSED: numbers
 * that are not finite, an eye more than 100 km off the world's top (x, z),
 * or a mesh that fails depth3_sea_near_sane. depth3_sea_draw logs a refusal
 * once a pass (d->sea_refused counts them) and draws the sea by its shading
 * alone. */
bool depth3_sea_near(const Depth3Sea *sea, Vec3 eye, Depth3Water *out);

/* The near mesh's last gate (depth3_sea_near calls it on what it made):
 * true when every number of 'w' that sizes the mesh or its shading lies in
 * bounds: level, curve and fades finite (fades 0 .. 1000 km, in order), the
 * cell 0.05 .. 256 m, 1 .. DEPTH3_TERRAIN_MAX_RINGS rings, at most
 * DEPTH3_WATER_MAX_WAVES waves of finite numbers. A mesh that fails is never
 * drawn. Pure. */
bool depth3_sea_near_sane(const Depth3Water *w);

/* How much of the SURFACE the lit pass's sea shading adds at 'dist' metres
 * from the eye: 0 where the near mesh draws it (nearer than 'fade_from'),
 * 1 beyond 'fade_to' (where it is gone), smooth between; 1 everywhere when
 * fade_to is 0 (no mesh). Pure: the shader's own. */
float depth3_sea_handover(float fade_from, float fade_to, float dist);

/* The shoreline at a point 'altitude' metres above the sea (below: under
 * water): how much water covers it, the shore foam's share (shallower than
 * shore_foam) and the sand's wetness (higher than the sea by less than
 * wet_sand). Continuous everywhere: no seam where land meets sea. Pure. */
Depth3SeaShore depth3_sea_shore(const Depth3Sea *sea, float altitude);

/* The water's normal (length 1, in the world's axes, up +y near the top)
 * over world (x, z) at 'time', seen with pixels 'pixel' metres across: each
 * wave whole while at least 8 pixels long, gone at 4 (as the water's own
 * pixel shader fades them); the slope the faded waves had, squared and
 * summed, into '*lost' (may be NULL): what widens the glint. The phases are
 * measured from the point near 'eye' the water uses. Pure: the same numbers
 * give the same normal on every machine. */
Vec3 depth3_sea_normal(const Depth3Sea *sea, Vec3 eye, float x, float z, double time, float pixel, float *lost);
