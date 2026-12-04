/* =============================================================================
 * physics/scatter.h: props scattered over a height map, and hitting them
 *
 * Trees, rocks, crystals, ruins: things that stand on the land where a
 * NOISE says they grow (woods, fields of stones), with gaps a hash picks,
 * never in the sea, on steep ground, on or beside a landing pad, nor where
 * the game's own 'avoid' test says no. At most ONE per tile, a little off
 * the tile's middle so they do not line up. Everything comes from the seed
 * alone: the same seed and rules always plant the same spots, in the same
 * order (row by row, south to north, west to east).
 *
 * What is planted (its kind, size, turn) and how it looks stay the game's:
 * scatter gives back WHERE (a ScatterSpot: the place on the ground and its
 * tile), and the game hashes the tile for the rest.
 *
 * Hitting them: a ScatterGrid sorts the spots into coarse buckets once, so
 * "is this point inside a prop?" looks at the few buckets round the point
 * instead of every spot. A prop is solid as an UPRIGHT CYLINDER (a radius,
 * from its base up to a top) that the game gives for each spot through a
 * callback, so a burnt tree can stop counting. The world wraps: the
 * nearest copy of each prop counts.
 *
 * For the same seed and numbers it gives the same spots to the last bit,
 * and the same hit as a scan of every prop (tests/test_world3d.c checks
 * both against a reference copy of the arithmetic).
 *
 * Ownership: the caller owns the spot array (its length is the 'max' it
 * passes) and the ScatterGrid, plain data with fixed arrays (about 50 KB:
 * keep it in static memory or in the World). Nothing is allocated.
 *
 * Used by tests/test_land3d.c (trees on a small game's land).
 * scatter_rules_default gives woods to start from; a game changes the
 * fields it tunes (salts of its own must keep clear of the height map's,
 * physics/heightmap.h).
 *
 * Example (from tests/test_land3d.c):
 *     ScatterRules rules = scatter_rules_default();   // woods, made thinner
 *     rules.density = 0.4f;
 *     h->tree_count = scatter_plant(h->trees, HILLS_TREE_MAX, &h->map, seed, &rules);
 *     scatter_grid_build(&h->grid, h->trees, h->tree_count, &h->map, 4, HILLS_TREE_RADIUS);
 *     // a hit test: -1 when 'p' is in no standing tree
 *     return scatter_grid_hit(&h->grid, h->trees, p, hills_tree_solid, h) >= 0;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/heightmap.h"
#include "render3d/math3d.h"

/* One planted spot: where it meets the ground, and the tile it grew in
 * (hash the tile for the prop's kind, size and turn). */
typedef struct ScatterSpot {
    Vec3 pos;
    int  i, j;
} ScatterSpot;

/* The game's own "not here" test for tile (i, j) (a road, a crater, a
 * site), or NULL for none. 'ctx' is the game's, handed back as it was. */
typedef bool (*ScatterAvoid)(const void *ctx, int i, int j);

/* Where props grow, and how thickly. */
typedef struct ScatterRules {
    int   salt_density;   /* the noise layer saying where the woods are (core/noise.h's salt) */
    int   salt_chance;    /* the hash layer picking which tiles of the woods hold one */
    int   salt_jitter_x;  /* the hash layers moving a prop off its tile's middle, east */
    int   salt_jitter_z;  /* ... and north */
    int   period;         /* the density noise's period, in corners */
    float edge;           /* density noise below this: none; rising to the most at 1 */
    float density;        /* the share of tiles holding one where the woods are thickest, 0..1 */
    float jitter;         /* how far off the middle, a share of the tile (0.6: up to 0.3 each way) */
    float max_slope;      /* the steepest ground (height change across a tile, per unit) a prop stands on */
    int   pad_margin;     /* tiles kept clear round every pad (-1: pads are not avoided) */
    ScatterAvoid avoid;   /* may be NULL */
    const void  *avoid_ctx;
} ScatterRules;

/* Woods for heightmap_shape_default's world, returned by value: salts 20,
 * 21, 22 and 23 (clear of the height map's 0 .. octaves - 1 and
 * HEIGHTMAP_SALT_OUTPOST), a density noise of period 16 with its edge at
 * 0.55, up to 0.55 of the tiles planted, jitter 0.6, ground no steeper
 * than 1, 4 tiles kept clear round every pad (heightmap_shape_default's
 * ramp of 3, and 1), and no 'avoid' test. A game changes what it tunes:
 *     ScatterRules rules = scatter_rules_default();
 *     rules.density = tune.rock_density;
 *     rules.avoid = on_road;
 *     rules.avoid_ctx = w; */
ScatterRules scatter_rules_default(void);

/* Plants the props of the land 'm' made from 'seed' into 'out' (room for
 * 'max'), and returns how many. Stops when 'out' is full. */
int scatter_plant(ScatterSpot *out, int max, const HeightMap *m, Uint64 seed, const ScatterRules *rules);

/* The share of the woods at corner (i, j), 0 (none) .. 1 (the thickest):
 * the density noise past the edge, stretched. */
float scatter_woods(const HeightMap *m, Uint64 seed, const ScatterRules *rules, int i, int j);

/* The coarse lookup. Spots beyond SCATTER_GRID_ITEMS are not indexed. */
enum { SCATTER_GRID_MAX = 64, SCATTER_GRID_ITEMS = 16384 };

/* The coarse buckets over the spots, filled by scatter_grid_build. It keeps
 * spot NUMBERS, not pointers: the spot array stays the caller's. */
typedef struct ScatterGrid {
    int    cells;          /* buckets across (and down) */
    int    bucket_tiles;   /* tiles across a bucket */
    int    span;           /* buckets looked at each way round a point */
    int    size;           /* the height map's corners across */
    float  tile, world;    /* a tile's width and the world's, units */
    int    count;          /* spots indexed */
    int    first[SCATTER_GRID_MAX * SCATTER_GRID_MAX + 1];   /* bucket b holds order[first[b] .. first[b + 1] - 1] */
    Uint16 order[SCATTER_GRID_ITEMS];                        /* spot numbers, rising within each bucket */
} ScatterGrid;

/* What the game says about spot 'n' for a hit test: false if it does not
 * count now (burnt, gone); else its cylinder's radius and the height of its
 * top (the bottom is the spot's pos.y), written through the two out
 * pointers. 'ctx' is the game's, handed back as it was. */
typedef bool (*ScatterSolid)(const void *ctx, int n, float *radius, float *top);

/* Sorts 'count' spots of the land 'm' into buckets of about 'bucket_tiles'
 * tiles (rounded to a power of two dividing the land). 'reach' is the
 * widest radius any spot will have: the hit test looks far enough round a
 * point for it. 'spots' is read during the call only; the grid keeps
 * numbers, so the same array must be handed to scatter_grid_hit. */
void scatter_grid_build(ScatterGrid *g, const ScatterSpot *spots, int count, const HeightMap *m, int bucket_tiles, float reach);

/* The lowest-numbered spot whose cylinder holds the point 'p' (its nearest
 * copy round the wrapping world: the fmod form of physics/wrap.h, so 'p'
 * must be inside the world or within half a width of it), or -1. */
int scatter_grid_hit(const ScatterGrid *g, const ScatterSpot *spots, Vec3 p, ScatterSolid solid, const void *ctx);

/* The same answer by looking at every spot: for a few spots, or a test. */
int scatter_hit_scan(const ScatterSpot *spots, int count, float world, Vec3 p, ScatterSolid solid, const void *ctx);
