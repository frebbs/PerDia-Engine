/* =============================================================================
 * render3d/depth3d_water.h: a sea in the lit pass, and its height for the rules
 *
 * OPTIONAL, beside the rest of the lit pass (render3d/depth3d.h): a game
 * that never calls depth3_water_init pays nothing.
 *
 * WHAT. A water surface at a level y (a sea, a lake, a harbour), drawn round
 * the eye to the horizon, its waves made on the GPU from a few numbers, and
 * the SAME waves worked out on the CPU for the rules: a ship bobs on
 * depth3_water_height_at and tilts with depth3_water_normal_at, and what the
 * player sees agrees with it.
 *
 * THE WAVES ("Gerstner" or trochoidal waves). Each wave (Depth3Wave) is a
 * long ridge travelling one way: its length crest to crest, its amplitude
 * (half its height), its speed, and its STEEPNESS. A sine wave only moves
 * points up and down; a Gerstner wave also moves them along its way, towards
 * each crest: crests become sharp, troughs wide and flat, as on a real sea.
 * A surface point that rests at (x, z) on the calm sea goes, with the waves,
 * to
 *     x + sum(H_i D_i.x cos(t_i)),  level + sum(A_i sin(t_i)),  z + sum(H_i D_i.z cos(t_i))
 * where t_i = k_i (D_i . (x, z)) - k_i c_i time, k = 2 pi / length, D the
 * way it travels, c its speed (0 asks for deep water's own: sqrt(g / k)),
 * and H_i = steepness_i / (k_i x the number of waves), so that with every
 * steepness at most 1 the surface never folds over itself.
 * depth3_water_sea fills a natural set of eight from a CALM-TO-STORM amount
 * and a wind direction (long, high, sharp waves in a storm; short low ones
 * in a calm); a game may set its own.
 *
 * DRAWN ROUND THE EYE, as the ground is (render3d/depth3d_terrain.h, whose
 * ring arithmetic it reuses: depth3_terrain_rings): nested rings of one
 * fixed grid, each twice as coarse as the one inside, ring 0 'cell' metres a
 * cell, snapped to their own grid and morphed at their edges towards the
 * ring outside so nothing cracks. There is no height field: the vertex
 * shader places each vertex by the waves. A wave shorter than about six of
 * a ring's cells would alias there, so each wave FADES OUT with distance
 * (fully kept while it is at least six cells long, gone at three); the
 * pixel shader then works the normal out per pixel from the same waves,
 * fading each by the pixel's own size, so far water is a smooth, glossier
 * mirror rather than a shimmer (the lost small waves widen the sun's
 * glitter instead). The vertex count is fixed: 'rings' rings of
 * 129 x 129 vertices.
 *
 * THE LOOK: deep and shallow colours, a FRESNEL reflection of the sky (the
 * scene's zenith and fog colours and the sun's glow: water seen
 * edge-on is a mirror, seen from above it shows its own colour), the sun's
 * glitter, the many lights' (render3d/depth3d_lights.h: the main pass's
 * own lists) light and reflections, foam on sharp crests (by the
 * waves' steepness and the storm), and, when a Depth3Terrain is given as
 * the SHORE, foam where the water is shallow over it and the ground seen
 * through the shallows (the water is drawn blended: how much of the ground
 * shows falls with the depth over it, 'clarity' metres for most of it gone;
 * depth read from the terrain's height field, so nothing extra is drawn).
 * Fog applies; the sun's shadow falls on it; it casts none (it is never
 * drawn in the shadow pass). Drawn after everything else in the main
 * pass, each ring BLOCK BY BLOCK as the ground is (8 x 8 blocks a ring):
 * a block whose box (depth3_water_block_box: the waves' reach round it)
 * is out of the camera's view is left out (render3d/depth3d_cull.h), and
 * each run of neighbouring blocks kept is one draw.
 *
 * RIPPLES (splashes, wakes): depth3_water_ripple adds a ring of small
 * waves spreading from a point (a cannon ball's splash, a ship's bow), with
 * foam at its start; at most DEPTH3_WATER_MAX_RIPPLES at once (the oldest is
 * replaced), each gone after DEPTH3_WATER_RIPPLE_LIFE seconds. They are
 * drawn only (the pixel's normal and foam): the rules' height has none.
 *
 * THE CURVE: as the ground's (depth3_terrain_drop), the water drops by
 * distance^2 / (2 x curve_radius) from the eye when the radius is above 0;
 * give it the ground's radius so the shore stays put. The rules' height has
 * no curve (the world is flat to them). A planet's sea is a sphere about
 * one fixed point of the world, its top, wherever the eye is: curve_fixed
 * measures the distance from (curve_x, curve_z) instead of the eye, so an
 * eye kilometres from the top still sees the water at the sea's level
 * (render3d/depth3d_sea.h sets it).
 *
 * PRECISION: each wave's phase k c time is worked out on the CPU in double
 * and wrapped to one turn (and measured from a point near the eye), so the
 * waves stay as smooth after hours of play, kilometres from the origin, as
 * in the first second.
 *
 * OWNERSHIP AND LIFETIME: a Depth3Water is a plain value the caller owns
 * (no pointers but the optional BORROWED shore, which must live while the
 * water is drawn). The pass owns the water's GPU objects (depth3_water_init
 * makes them once; depth3_shutdown releases them). depth3_water_draw copies
 * the water: it may change or go after the call. Nothing allocates per frame.
 *
 * HEADLESS: on a collecting pass depth3_water_init succeeds and makes
 * nothing; depth3_water_draw only counts (d->water_count). The pure
 * functions (heights, normals, the rings, the vertex shader's arithmetic:
 * depth3_water_vertex) need no pass at all.
 *
 * Example (from halls/game/water_demo.c, the proving ground):
 *     static Depth3Water g_sea;                 // the game's, for the run
 *     depth3_water_default(&g_sea);             // a gentle blue-green sea at y = 0
 *     g_sea.level = SEA_LEVEL;
 *     depth3_water_sea(&g_sea, storm, 0.6f);    // waves for the weather, round a yaw of 0.6
 *     g_sea.shore = &g_beach;                   // foam and clear shallows on the beach (optional)
 *     (void)depth3_water_init(d);               // once, on a frame with a GPU
 *     // each frame, between depth3_begin and depth3_end:
 *     depth3_water_draw(d, &g_sea, time);
 *     // the rules: a boat floats on the waves the player sees
 *     at.y = depth3_water_height_at(&g_sea, at.x, at.z, time);
 *     const Vec3 up = depth3_water_normal_at(&g_sea, at.x, at.z, time);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_terrain.h"

enum {
    DEPTH3_WATER_MAX_WAVES = 8,      /* waves a water sums at most */
    DEPTH3_WATER_MAX_RIPPLES = 16,   /* ripples (splashes, wakes) at once */
    DEPTH3_MAX_WATERS = 2,           /* water draws a frame */
};
/* Seconds a ripple lasts. */
#define DEPTH3_WATER_RIPPLE_LIFE 4.0f

/* One wave: a long ridge travelling one way. */
typedef struct Depth3Wave {
    float angle;       /* radians: the way it travels, as a yaw (0: north, +z; a quarter turn: east, +x) */
    float length;      /* metres from crest to crest (> 0) */
    float amplitude;   /* metres from the calm level to a crest (half the wave's height) */
    float speed;       /* metres a second along its way; 0: deep water's own, sqrt(g x length / 2 pi) */
    float steepness;   /* 0: a rounded sine wave .. 1: sharp crests (more would fold the surface) */
} Depth3Wave;

/* A ripple spreading from a point (depth3_water_ripple). */
typedef struct Depth3WaterRipple {
    float  x, z;       /* where it started */
    double start;      /* the water's time it started (seconds) */
    float  strength;   /* 0: none; 1: a cannon ball's splash */
} Depth3WaterRipple;

/* A water surface: its level and waves (the RULES' part: what
 * depth3_water_height_at reads) and how it is drawn (the LOOK). A plain
 * value: copy it, keep it in the game's state. */
typedef struct Depth3Water {
    /* The rules' part. */
    float      level;                            /* y of the calm surface */
    Depth3Wave waves[DEPTH3_WATER_MAX_WAVES];
    int        wave_count;                       /* 0 .. DEPTH3_WATER_MAX_WAVES: a flat mirror with 0 */
    /* The look. */
    float storm;          /* 0 calm .. 1 storm: how much foam the crests carry (depth3_water_sea sets it) */
    Color deep;           /* the water's colour where it is deep */
    Color shallow;        /* ... and where it is shallow, and lit through a crest */
    Color foam;           /* the foam's colour */
    float clarity;        /* metres: how deep the eye sees into it (the ground fades over about this) */
    float shore_foam;     /* metres: foam where the water is shallower than this over the shore */
    float gloss;          /* how sharp the sun's glitter is (a specular power, 50 .. 2000) */
    float cell;           /* metres a cell of ring 0 (> 0) */
    float curve_radius;   /* metres: the water drops by distance^2 / (2 x this); 0: flat */
    bool  curve_fixed;    /* the distance is from (curve_x, curve_z), where the water is at 'level'; false: from the eye */
    float curve_x, curve_z;   /* world x, z of the curve's top (read with curve_fixed) */
    int   rings;          /* 1 .. DEPTH3_TERRAIN_MAX_RINGS */
    const Depth3Terrain *shore;   /* BORROWED, optional: the ground under the water (NULL: deep everywhere) */
    Depth3WaterRipple ripples[DEPTH3_WATER_MAX_RIPPLES];
    int   ripple_next;    /* where the next ripple goes (the oldest is replaced) */
    /* SURFACE ONLY (a planet's sea, render3d/depth3d_sea.h): false (the
     * default) draws the water whole, its body and its surface. True draws
     * the surface alone (the sky's reflection, the sun's glitter, the crests'
     * foam, as much of each as the Fresnel term says) over what is under it,
     * which the lit pass shades as seen through water (the seabed, its
     * depth's colour): the shore is then not read. */
    bool  surface_only;
    float fade_from;      /* metres from the eye: a surface-only water fades out from here ... */
    float fade_to;        /* ... to here (0: no fade), for the lit pass's own sea shading to take over */
} Depth3Water;

/* Fills '*w' (out) with: level 0, a gentle sea (depth3_water_sea(w, 0.25,
 * 0)), a blue-green water, 4 m clarity, foam in the last 0.6 m over a
 * shore, gloss 600, 0.5 m cells, 10 rings (about 16 km to the outer
 * edge), flat, no shore, no ripples, drawn whole (not surface only, no fade). */
void depth3_water_default(Depth3Water *w);

/* Fills w->waves with eight natural waves for 'storm' (0 calm: lengths 0.3
 * to 8 m, a few centimetres high; 1 storm: 2.5 to 70 m, crests over a
 * metre and sharp), travelling round 'wind_angle' (a yaw, as Depth3Wave.angle), and
 * sets w->storm. The rest of '*w' is kept. */
void depth3_water_sea(Depth3Water *w, float storm, float wind_angle);

/* Adds a ripple at (x, z) starting at 'time' (the water's seconds, as given
 * to depth3_water_draw), 'strength' 0..1 (1: a cannon ball); replaces the
 * oldest when all DEPTH3_WATER_MAX_RIPPLES are in use. */
void depth3_water_ripple(Depth3Water *w, float x, float z, double time, float strength);

/* Makes the pass's water objects (its pipeline, the ring grid, a stand-in
 * shore), once: later calls do nothing. True on a collecting pass (nothing
 * made). False (logged) if the GPU refused; the water is then not drawn.
 * Released by depth3_shutdown. Allocates (once). */
bool depth3_water_init(Depth3 *d);

/* Draws 'w' this frame round the scene's eye at 'time' seconds (between
 * depth3_begin and depth3_end; 'w' is copied, its shore borrowed until
 * depth3_end). At most DEPTH3_MAX_WATERS a frame; without depth3_water_init
 * or outside a frame it is refused (d->instances_dropped). A collecting
 * pass only counts it (d->water_count). */
void depth3_water_draw(Depth3 *d, const Depth3Water *w, double time);

/* ---- Pure helpers (the CPU side: the rules, the tests) ----------------------- */

/* The height of the surface over the world point (x, z) at 'time': every
 * wave, at full strength (the rules' sea: no fade, no curve, no ripples).
 * What is drawn agrees with it near the eye: a wave is drawn whole within
 * about five of its lengths of the eye (if it is at least six of ring 0's
 * cells long: shorter ones only shade the pixels), so the long waves that
 * lift a ship are drawn whole far out, the short ones only close by. */
float depth3_water_height_at(const Depth3Water *w, float x, float z, double time);

/* The height of the surface as DRAWN seen from 'eye': each wave faded by
 * its distance from the eye as the vertex shader fades it (no curve, no
 * ripples). For DRAWING a far floating thing so it sits on the water the
 * player sees; the rules use depth3_water_height_at. */
float depth3_water_height_seen(const Depth3Water *w, Vec3 eye, float x, float z, double time);

/* The surface's normal (length 1, pointing up) over (x, z) at 'time', as
 * depth3_water_height_at: a floating thing's tilt. */
Vec3 depth3_water_normal_at(const Depth3Water *w, float x, float z, double time);

/* The rings drawn for 'w' seen from 'eye', into 'out' (room for
 * DEPTH3_TERRAIN_MAX_RINGS): the ground's rings (depth3_terrain_rings) for
 * cells of w->cell; returns how many (w->rings, clamped). */
int depth3_water_rings(const Depth3Water *w, Vec3 eye, Depth3TerrainRing *out);

/* A box round block (bx, bz) (0 .. DEPTH3_TERRAIN_BLOCKS - 1 each) of
 * 'ring' seen from 'eye', into '*lo' and '*hi' (out): its cells widened by
 * how far the waves move the surface sideways, from the calm level less
 * the waves' height and the curve's drop to the level plus the waves'
 * height. What the culling tests a block against (it holds every vertex
 * of the block, the waves and the morph's included). */
void depth3_water_block_box(const Depth3Water *w, Vec3 eye, const Depth3TerrainRing *ring, int bx, int bz, Vec3 *lo, Vec3 *hi);

/* Vertex (i, j) (0 .. DEPTH3_TERRAIN_GRID each) of 'ring' as the vertex
 * shader places it seen from 'eye' at 'time': its world position, the
 * waves faded by distance, morphed towards the ring outside and dropped by
 * the curve (assets/shaders/engine_water3d.glsl does the same: change the two
 * together). */
Vec3 depth3_water_vertex(const Depth3Water *w, Vec3 eye, const Depth3TerrainRing *ring, int i, int j, double time);
