/* =============================================================================
 * systems/cityplan_internal.h: what the town plan's files share, and no one else
 *
 * cityplan_generate (cityplan.c) runs four steps, each in a file of its own:
 *   cityplan_roads.c   the square, the main roads, the old core, and the
 *                      streets that grow off them (cp_roads_build);
 *   cityplan_lots.c    the lots along every street side (cp_lots_place);
 *   cityplan_graph.c   the lookup grid, removing streets nothing fronts,
 *                      and the blocks the roads enclose (cp_graph_finish);
 * and the geometry they all use is here, or in cityplan_graph.c.
 *
 * CityGen is the generator's working state: the description, the numbers
 * worked out from it and the random stream. It lives on cityplan_generate's
 * stack for the one call and points at the caller's CityPlan (borrowed).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"
#include "core/rng.h"
#include "systems/cityplan.h"

/* The generator's working state, for one call of cityplan_generate. */
typedef struct CityGen {
    const CityPlanDesc *desc;   /* borrowed: the caller's */
    CityPlan *plan;             /* borrowed: written by the steps */
    Rng   rng;                  /* the one random stream, in the steps' order */
    float radius;               /* the town's edge, metres */
    float core_r;               /* the old core's edge */
    float build_r;              /* the specials (parks, schools) stay inside this */
    Vec2  industry_dir;         /* the industrial district's direction, length 1 */
    float industry_cos;         /* the cosine of its half angle */
    float industry_r0;          /* it starts this far out */
    int   target;               /* buildings to stop at */
    int   streets;              /* street numbers handed out */
    int   main_street[2];       /* the streets of the main road through the core (-1: none) */
    int   square_street;        /* the street round the market place */
    Vec2  ring[8];              /* the junctions round it, anticlockwise ... */
    int   ring_n;               /* ... and how many */
    float max_grade, max_lot_slope;
    bool  stopped;              /* the target was reached (or the lots ran out): the fill stopped early */
    float fill_edge;            /* how far out the fill reached, metres */
} CityGen;

/* Each road kind's widths, and how far its centre line must keep from a
 * road it does not meet (cityplan.c). */
typedef struct CityKindRule {
    float width, pavement, clear;
} CityKindRule;
extern const CityKindRule CP_KINDS[CITYPLAN_ROAD_KIND_COUNT];

/* ---- Geometry (cityplan_graph.c) ------------------------------------------ */

/* Where segments p-q and a-b cross: true with '*t' along p-q and '*u'
 * along a-b (both 0..1). Parallel segments never cross here. */
bool cp_segments_cross(Vec2 p, Vec2 q, Vec2 a, Vec2 b, float *t, float *u);

/* The shortest distance between segments p-q and a-b (0 when they cross). */
float cp_segment_distance(Vec2 p, Vec2 q, Vec2 a, Vec2 b);

/* True when convex polygons 'a' and 'b' (anticlockwise) overlap by more
 * than 'tolerance' metres (touching edges do not). */
bool cp_convex_overlap(const Vec2 *a, int na, const Vec2 *b, int nb, float tolerance);

/* The distance from segment p-q to convex polygon 'poly' (0: touching or
 * inside). */
float cp_polygon_segment_distance(const Vec2 *poly, int n, Vec2 p, Vec2 q);

/* True when 'p' is inside convex polygon 'poly' (anticlockwise), edges included. */
bool cp_point_in_convex(const Vec2 *poly, int n, Vec2 p);

/* The road's half footprint: half its carriageway and one pavement. */
float cp_road_reach(const CityRoad *r);

/* ---- The lookup grid (cityplan_graph.c) ----------------------------------- */

/* Empties the grid and sizes it for a town of 'radius'. */
void cp_grid_reset(CityPlan *plan, float radius);

/* The cells the box lo..hi covers, columns x0..x1 and rows y0..y1, clamped
 * to the grid (each 0 .. CITYPLAN_GRID - 1, whatever lo and hi are). */
void cp_grid_cells(const CityPlan *plan, Vec2 lo, Vec2 hi, int *x0, int *y0, int *x1, int *y1);

/* Adds thing 'item' (a road, or CITYPLAN_MAX_ROADS + a lot) over the box lo..hi. */
void cp_grid_add(CityPlan *plan, int item, Vec2 lo, Vec2 hi);

/* The things whose boxes may touch lo..hi, each once, into plan->found;
 * returns how many. Every thing when the grid overflowed. */
int cp_grid_query(CityPlan *plan, Vec2 lo, Vec2 hi);

/* Adds road 'r' and lot 'l' to the grid (their boxes). */
void cp_grid_add_road(CityPlan *plan, int r);
void cp_grid_add_lot(CityPlan *plan, int l);

/* ---- The ground (cityplan.c) ---------------------------------------------- */

/* The caller's ground at p: water, and height (0 with no callback). */
bool  cp_water(const CityGen *g, Vec2 p);
float cp_height(const CityGen *g, Vec2 p);

/* True when 'p' lies in the industrial district. */
bool cp_in_industry(const CityGen *g, Vec2 p);

/* A number in 0..1 from the plan's seed, a salt and two integers: the same
 * every call (for a street's character). */
float cp_hash(const CityGen *g, int salt, int i, int j);

/* ---- The steps ------------------------------------------------------------ */

/* cityplan_roads.c: the square, main roads, the core and the growth. */
void cp_roads_build(CityGen *g);

/* cityplan_lots.c: the square's lot, the civic lots, the specials and the fill. */
void cp_lots_place(CityGen *g);

/* cityplan_graph.c: removes what nothing fronts (when the target stopped the
 * town), finds the blocks, fills the junctions' degrees and rebuilds the grid. */
void cp_graph_finish(CityGen *g);
