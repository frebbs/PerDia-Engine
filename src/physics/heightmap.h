/* =============================================================================
 * physics/heightmap.h: land as a square grid of heights that wraps (a torus)
 *
 * A HEIGHT MAP is a grid of 'size' x 'size' corner heights. Tile (i, j) is
 * the square between corners (i, j) and (i + 1, j + 1). The grid WRAPS:
 * corner 'size' is corner 0 again, so the world has no edge: flying off one
 * side brings a craft back on the other (physics/wrap.h).
 *
 * Axes: x runs east, z runs north, y is height (up). Corner (i, j) stands at
 * (i * tile, height, j * tile) in the world.
 *
 * heightmap_generate makes the land from a seed and a HeightMapShape (the
 * numbers: the game maps its tuning values into one):
 *   1. fractal value noise at every corner (core/noise.h), octave o with
 *      salt o;
 *   2. stretched so the lowest corner is 0 and the highest 1, raised to a
 *      power (above 1: wide valleys, sharp peaks), times the highest height;
 *   3. everything below the sea level raised to it: flat sea;
 *   4. a flat square HOME PAD in the middle of the world, then up to
 *      'outposts' more pads at places picked by the seed's hash, on dry
 *      land and far apart; each pad sits on a plateau with a ramp round it.
 * For the same seed and numbers it gives the same heights, to the last bit
 * (tests/test_world3d.c checks it against a reference copy of the
 * arithmetic, written for a fixed grid of 256).
 *
 * Ownership: a HeightMap is plain data, fixed arrays and no pointers (no
 * malloc, nothing to free), so it can be embedded in a World and copied
 * with '='. It holds HEIGHTMAP_MAX x HEIGHTMAP_MAX floats whatever size is
 * in use (256 KB), so keep it in static memory or inside another struct
 * that is (a World), never on the stack. Like physics/spread.h, a smaller
 * grid uses only the top-left corner of the arrays.
 *
 * Used by render3d/landdraw.c (drawing the land), physics/scatter.h (props
 * planted on it) and tests/test_land3d.c (a small game's land, put together
 * as a game would). The pattern: a shape struct (heightmap_shape_default
 * gives a green, rolling world to start from; a game sets the numbers it
 * tunes), one generate call, then pure questions on the result.
 *
 * Example (from tests/test_land3d.c):
 *     HeightMapShape shape = heightmap_shape_default();   // a green, rolling world...
 *     shape.size = 128;                                   // ...made smaller,
 *     shape.sea_share = 0.2f;                             // with more sea
 *     shape.outposts = 4;                                 // and fewer landing pads
 *     heightmap_generate(&h->map, seed, &shape);          // h->map: in static memory
 *     if (p.y <= heightmap_height_at(&h->map, p.x, p.z)) return true;   // crashed
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint64 */
#include "physics/wrap.h"

/* The largest grid (corners across), and the most pads: the home pad and
 * its outposts. A grid's size must be a power of two no bigger. */
enum { HEIGHTMAP_MAX = 256, HEIGHTMAP_PADS_MAX = 16 };

/* The hash salt the outposts' places are drawn with (the noise uses salts
 * 0 .. octaves - 1). Other layers a game hashes over the same seed should
 * keep clear of both. */
enum { HEIGHTMAP_SALT_OUTPOST = 40 };

/* The numbers that make one land. All are copied: nothing here is kept as
 * a pointer. */
typedef struct HeightMapShape {
    int   size;             /* corners across (and down): a power of two, 2 .. HEIGHTMAP_MAX */
    float tile;             /* a tile's width in world units */
    int   octaves;          /* noise layers added */
    int   base_period;      /* the coarsest layer's period in corners (rounded down to a power of two) */
    float roughness;        /* each finer layer's weight, times the one before (0.5: half as strong) */
    float shape;            /* the power the stretched noise is raised to (1: as it is) */
    float height_max;       /* the highest a corner can be, world units */
    float sea_share;        /* the sea's height as a share of height_max, 0..1 */
    int   pad_radius;       /* a pad is the square of pad_radius tiles each way round its middle corner */
    int   pad_ramp;         /* corners past the pad eased towards its height */
    float pad_height;       /* a pad is at least this far above the sea */
    int   outposts;         /* pads wanted besides the home pad (at most HEIGHTMAP_PADS_MAX - 1) */
    int   outpost_spacing;  /* tiles (each way, round the wrapping world) between any two pads, at least */
} HeightMapShape;

/* A green, rolling first world (VERDANT), returned by value: 256 x 256
 * corners 120 units apart, 4 octaves from a period of 32, roughness 0.5,
 * raised to the power 1.6, up to 1100 high with the sea at 0.14 of that,
 * pads 3 tiles each way with a ramp of 3, at least 60 above the sea, and 8
 * outposts at least 32 tiles apart. A game changes what it tunes:
 *     HeightMapShape shape = heightmap_shape_default();
 *     shape.size = 128;
 *     shape.sea_share = tune.land_sea_level; */
HeightMapShape heightmap_shape_default(void);

/* One generated land: the heights and the pads, filled by heightmap_generate
 * (and read, never changed, by everything else here). */
typedef struct HeightMap {
    float height[HEIGHTMAP_MAX][HEIGHTMAP_MAX];   /* [j][i]: row j (north), column i (east); only [0..size-1][0..size-1] is used */
    int   size;            /* corners across in use (a power of two) */
    float tile;            /* a tile's width, world units */
    float height_max;      /* the shape's highest height */
    float sea_level;       /* the height of the sea: no corner is lower */
    int   pad_radius;      /* the shape's pad radius, for heightmap_pad_at */
    int   pad_count;       /* pads in use: the home pad (0), then the outposts */
    int   pads_i[HEIGHTMAP_PADS_MAX], pads_j[HEIGHTMAP_PADS_MAX];   /* each pad's middle corner */
} HeightMap;

/* Fills '*m' from 'seed' and the numbers in '*shape' (read only during the
 * call). A size that is not a power of two in 2 .. HEIGHTMAP_MAX is taken
 * as HEIGHTMAP_MAX. Every pad is flat: a safe landing spot. */
void heightmap_generate(HeightMap *m, Uint64 seed, const HeightMapShape *shape);

/* Any whole number wrapped into 0 .. size - 1 (negative ones too). */
static inline int heightmap_wrap(const HeightMap *m, int i)
{
    return wrap_int_pow2(i, m->size);
}

/* The signed distance from 'a' to 'b' round the grid (-size/2 .. size/2 - 1). */
static inline int heightmap_delta(const HeightMap *m, int a, int b)
{
    return wrap_int_delta_pow2(a, b, m->size);
}

/* The height of corner (i, j); any i and j, wrapped. */
float heightmap_corner(const HeightMap *m, int i, int j);

/* The height under the world point (x, z), between the four corners round
 * it (bilinear). Any x and z, wrapped. */
float heightmap_height_at(const HeightMap *m, float x, float z);

/* True if tile (i, j) is sea: all four of its corners at the sea level. */
bool heightmap_tile_is_sea(const HeightMap *m, int i, int j);

/* The pad that tile (i, j) is part of (0 = the home pad), or -1. */
int heightmap_pad_at(const HeightMap *m, int i, int j);

/* True if tile (i, j) is within 'margin' tiles of any pad's tiles. */
bool heightmap_near_pad(const HeightMap *m, int i, int j, int margin);

/* The width (and depth) of the whole world, world units: size * tile. */
float heightmap_world_size(const HeightMap *m);
