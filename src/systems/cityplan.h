/* =============================================================================
 * systems/cityplan.h: a town's plan from a seed: its streets, blocks and lots
 *
 * A GENERATOR: a seed and a few numbers in, DATA out. No drawing, no GPU,
 * no clock, no allocation: the same description gives the same plan, byte
 * for byte, every time (tests/test_cityplan.c checks it). A game (or a
 * host) draws the plan, puts buildings on its lots and people on its
 * streets; this module only lays the town out.
 *
 * THE FRAME. A flat local plane in metres: x east, z north (a Vec2's x and
 * y), the town's centre at the origin. A game places it on a flat site of
 * its planet and reads its own ground through the two callbacks: the
 * ground's height at (x, z) (streets keep off steep ground, lots off
 * slopes) and whether (x, z) is water (nothing is laid on it).
 *
 * HOW IT GROWS, like a real town, in the order a town grew:
 *   - THE OLD CORE: a market place (a SQUARE lot) ringed by streets, a
 *     church and a hall on it; irregular streets and lanes round it out to
 *     the core's edge, closed by an old ring road.
 *   - THE MAIN ROADS (arterials) leave the square towards other towns (the
 *     given arrivals, or three to five from the seed), bending round water
 *     and hills. Through the core the main road is the HIGH STREET, with
 *     narrow, deep shop lots built to the pavement.
 *   - LATER GROWTH: streets branch off the main roads and each other,
 *     nearest first: straight grids of terraces and semi-detached houses
 *     close in; curved streets and cul-de-sacs of semi-detached and
 *     detached houses with front gardens farther out. Density, lot size and
 *     building height fall outward; apartments and offices stand near the
 *     core and along the main roads.
 *   - INDUSTRY in one district at the edge, on a main road (towards the
 *     coast when one is given), with large lots on straight wide roads.
 *   - PARKS, SCHOOLS, car parks and allotments spread through the town.
 * Lots are laid along each street side, their FRONT EDGE on the pavement's
 * edge; their sizes are real ones (terrace frontage 4.5-6 m, semi 7-9.5 m,
 * detached 12-20 m, shop 5-8 m wide and 15-30 m deep, warehouse 30-80 m).
 *
 * THE OUTPUT, in fixed pools inside the CityPlan (counts beside them):
 *   junctions  where roads meet, bend or end (CityJunction);
 *   roads      straight segments between two junctions, with a kind, a
 *              carriageway width and a pavement width each side (CityRoad);
 *              the roads never cross except at their junctions;
 *   blocks     the areas the roads enclose (CityBlock: a ring of junctions);
 *   lots       convex polygons of up to CITYPLAN_LOT_CORNERS corners, each
 *              fronting one road on one side, with a use, a suggested
 *              height in storeys, a setback and a seed of its own (CityLot).
 * WHEN A POOL IS FULL the generator stops adding that kind of thing and
 * goes on with the rest (the town ends nearer its centre); the bit of
 * CityPlanFull says which pool filled.
 *
 * Ownership: the CityPlan is the caller's and big (about 4 MB: fixed
 * arrays, no pointer it owns): a static, or one allocation at load time,
 * never on the stack. cityplan_generate writes it whole; the other
 * functions only read it. The description's callbacks are called only
 * during cityplan_generate, with their 'ctx' handed back as given.
 *
 * Determinism: the plan depends only on the description and the
 * callbacks' answers: same seed, same bytes (floats in the same order of
 * operations; no clock, no threads, no rand()). Part: core (it needs only
 * core/math.h's Vec2, core/rng.h and core/hash.h).
 *
 * Example (from tests/test_cityplan.c, test_water_and_slopes):
 *     static CityPlan g_a;                         // about 4 MB: static
 *     CityPlanDesc d = cityplan_desc_default(21);  // a town: radius and buildings from its size
 *     d.water = wet;                               // the caller's lake and river: kept off
 *     d.height = hill;                             // and its hill: streets no steeper than d.max_grade
 *     REQUIRE(cityplan_generate(&d, &g_a));
 *     for (int i = 0; i < g_a.lot_count; i++) {
 *         const CityLot *l = &g_a.lots[i];
 *         const Vec2 c = cityplan_lot_centre(l);   // where its building goes; l->use says what it is
 *         ...
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/math.h"

/* The pools' sizes and the other fixed numbers. */
enum {
    CITYPLAN_MAX_JUNCTIONS     = 8192,
    CITYPLAN_MAX_ROADS         = 8192,
    CITYPLAN_MAX_BLOCKS        = 4096,
    CITYPLAN_MAX_BLOCK_CORNERS = 32768,   /* all blocks' corners together */
    CITYPLAN_MAX_LOTS          = 16384,
    CITYPLAN_LOT_CORNERS       = 8,       /* the most corners a lot has */
    CITYPLAN_MAX_ARRIVALS      = 8,       /* main roads arriving from outside */
    CITYPLAN_MAX_SEEDS         = 4096,    /* street starts waiting to grow (inside the generator) */
    CITYPLAN_GRID              = 64,      /* the lookup grid's cells across */
    CITYPLAN_GRID_ENTRIES      = 196608,  /* its entries (a thing is in every cell it touches) */
};

/* The smallest and largest radius a plan may have, metres. */
#define CITYPLAN_RADIUS_MIN 200.0f
#define CITYPLAN_RADIUS_MAX 2500.0f

/* What kind of road a segment is: its width, what lines it and who uses it. */
typedef enum CityRoadKind {
    CITYPLAN_ROAD_ARTERIAL,      /* a main road to other towns: 9 m, pavements 2.5 m */
    CITYPLAN_ROAD_HIGH_STREET,   /* the main road through the old core, and round the square: 8 m, 3.5 m */
    CITYPLAN_ROAD_RESIDENTIAL,   /* a street of houses: 6 m, 2 m */
    CITYPLAN_ROAD_LANE,          /* a narrow old lane or mews: 4.5 m, 1 m */
    CITYPLAN_ROAD_INDUSTRIAL,    /* an industrial estate's road: 8 m, 1.5 m */
    CITYPLAN_ROAD_PATH,          /* a footpath: 2.5 m, no pavement */
    CITYPLAN_ROAD_KIND_COUNT
} CityRoadKind;

/* What a lot is for. The building on it (or none) is the game's to make. */
typedef enum CityLotUse {
    CITYPLAN_USE_DETACHED,         /* a detached house, garden all round */
    CITYPLAN_USE_SEMI,             /* one half of a semi-detached pair */
    CITYPLAN_USE_TERRACE,          /* a terraced house, walls shared both sides */
    CITYPLAN_USE_APARTMENTS,       /* a block of flats */
    CITYPLAN_USE_SHOP,             /* a shop with flats above, built to the pavement */
    CITYPLAN_USE_OFFICE,
    CITYPLAN_USE_CHURCH,           /* civic */
    CITYPLAN_USE_HALL,             /* civic: the town hall, a library */
    CITYPLAN_USE_SCHOOL,           /* civic: buildings and a playing field */
    CITYPLAN_USE_LIGHT_INDUSTRY,   /* workshops, small units */
    CITYPLAN_USE_WAREHOUSE,
    CITYPLAN_USE_HEAVY_INDUSTRY,   /* works, a mill, a yard */
    CITYPLAN_USE_PARK,             /* no building */
    CITYPLAN_USE_SQUARE,           /* the market place: paved, no building */
    CITYPLAN_USE_CAR_PARK,         /* no building */
    CITYPLAN_USE_ALLOTMENT,        /* gardens: no building but sheds */
    CITYPLAN_USE_COUNT
} CityLotUse;

/* How big a town to make when the description gives no radius or no
 * number of buildings. */
typedef enum CitySize {
    CITYPLAN_SIZE_VILLAGE,      /* radius 350 m, about 250 buildings */
    CITYPLAN_SIZE_TOWN,         /* 800 m, about 2000 */
    CITYPLAN_SIZE_LARGE_TOWN,   /* 1300 m, about 5000 */
    CITYPLAN_SIZE_CITY,         /* 2000 m, as many as the pools hold */
    CITYPLAN_SIZE_COUNT
} CitySize;

/* Which pool filled during cityplan_generate (CityPlan.full: bits). */
typedef enum CityPlanFull {
    CITYPLAN_FULL_JUNCTIONS = 1 << 0,
    CITYPLAN_FULL_ROADS     = 1 << 1,
    CITYPLAN_FULL_BLOCKS    = 1 << 2,
    CITYPLAN_FULL_LOTS      = 1 << 3,
    CITYPLAN_FULL_SEEDS     = 1 << 4,
    CITYPLAN_FULL_GRID      = 1 << 5,   /* the lookup fell back to looking at everything: slower, same answers */
} CityPlanFull;

/* A lot's side walls that touch its neighbour's (CityLot.attached: bits).
 * START is the side at its front edge's first corner (corners[3] to
 * corners[0]); END the side at its second (corners[1] to corners[2]). */
enum { CITYPLAN_ATTACHED_START = 1, CITYPLAN_ATTACHED_END = 2 };

/* The ground's height at (x, z), metres; 'ctx' is the caller's, handed back. */
typedef float (*CityHeightFn)(const void *ctx, float x, float z);

/* True when (x, z) is water (sea, river, lake); 'ctx' is the caller's. */
typedef bool (*CityWaterFn)(const void *ctx, float x, float z);

/* What to make. Start from cityplan_desc_default and change what matters. */
typedef struct CityPlanDesc {
    Uint64       seed;
    CitySize     size;               /* gives 'radius' and 'target_buildings' when they are 0 */
    float        radius;             /* metres from the centre to the town's edge (0: the size's);
                                      * CITYPLAN_RADIUS_MIN .. CITYPLAN_RADIUS_MAX */
    int          target_buildings;   /* lots with a building to stop at (0: the size's); the town then
                                      * ends nearer its centre and streets nothing fronts are removed */
    CityHeightFn height;             /* NULL: flat ground */
    const void  *height_ctx;
    CityWaterFn  water;              /* NULL: no water */
    const void  *water_ctx;
    float        max_grade;          /* the steepest a street may climb, rise over run (0.12) */
    float        max_lot_slope;      /* the most a lot's ground may fall across it, rise over run (0.2) */
    Vec2         arrivals[CITYPLAN_MAX_ARRIVALS];   /* directions (x east, y north) of main roads arriving
                                                     * from other towns; length 1 or not, any order */
    int          arrival_count;      /* 0: three to five from the seed */
    bool         has_coast;          /* there is a coast that way: industry and the docks go there */
    Vec2         coast;              /* the coast's direction from the centre */
} CityPlanDesc;

/* Where roads meet, bend or end. */
typedef struct CityJunction {
    Vec2 pos;      /* metres, the town's frame */
    int  degree;   /* how many roads end here (1: a dead end, 2: a bend) */
} CityJunction;

/* One straight segment of road between junctions 'a' and 'b'. */
typedef struct CityRoad {
    int          a, b;          /* its two junctions */
    CityRoadKind kind;
    float        width;         /* the carriageway, metres from kerb to kerb */
    float        pavement;      /* each side's pavement, metres (0: none) */
    int          street;        /* the street it is part of: segments laid as one run share it */
    int          block_left;    /* the block on its left going a to b, -1: open land beyond the town */
    int          block_right;   /* ... and on its right */
} CityRoad;

/* An area enclosed by roads: the ring of junctions round it, anticlockwise
 * (a dead end inside it is walked up one side and down the other). */
typedef struct CityBlock {
    int   first;    /* its first corner in CityPlan.block_corners */
    int   count;    /* how many corners (junction indices) */
    float area;     /* square metres, to the roads' centre lines */
    Vec2  centre;   /* the centroid of that ring */
} CityBlock;

/* One lot: a convex polygon, anticlockwise, its corners[0] to corners[1]
 * the FRONT EDGE along the road's pavement; corners[2] and on are behind. */
typedef struct CityLot {
    Vec2       corners[CITYPLAN_LOT_CORNERS];   /* metres, the town's frame */
    int        corner_count;                    /* 3 .. CITYPLAN_LOT_CORNERS (4 for most) */
    int        road;        /* the road its front edge faces */
    int        side;        /* 0: on that road's left going a to b; 1: on its right */
    int        block;       /* the block it lies in, -1: on a road out at the town's edge */
    CityLotUse use;
    Uint32     seed;        /* its own seed, for the building's details */
    float      setback;     /* metres from the front edge to the building's front (a front garden) */
    int        storeys;     /* a suggested height for its building (0: no building) */
    int        attached;    /* CITYPLAN_ATTACHED_START / _END: walls shared with neighbours */
} CityLot;

/* A street waiting to grow, inside the generator (CityPlan's scratch). */
typedef struct CityPlanSeed {
    int   junction;   /* where it starts */
    Vec2  dir;        /* which way, length 1 */
    int   style;      /* how it grows (cityplan_roads.c) */
    int   gen;        /* 0: off a main road; one more for each street it branches off */
    float dist;       /* its distance from the centre: the nearest grows first */
} CityPlanSeed;

/* A number and the thing it belongs to, for sorting (CityPlan's scratch). */
typedef struct CityPlanKey {
    float key;
    int   id;
} CityPlanKey;

/* A plan: the output of cityplan_generate, and the lookup grid built over it. */
typedef struct CityPlan {
    Uint64 seed;
    float  radius;            /* the town's radius as made, metres */
    float  core_radius;       /* the old core's, metres */
    Vec2   industry_dir;      /* the industrial district's direction from the centre (length 1) */
    float  town_radius;       /* the farthest lot's distance, metres */
    int    full;              /* CityPlanFull bits: which pools filled */
    int    building_count;    /* lots with a building (storeys > 0) */

    int          junction_count;
    CityJunction junctions[CITYPLAN_MAX_JUNCTIONS];
    int          road_count;
    CityRoad     roads[CITYPLAN_MAX_ROADS];
    int          block_count;
    CityBlock    blocks[CITYPLAN_MAX_BLOCKS];
    int          block_corner_count;
    int          block_corners[CITYPLAN_MAX_BLOCK_CORNERS];   /* junction indices; CityBlock.first .. + count */
    int          lot_count;
    CityLot      lots[CITYPLAN_MAX_LOTS];

    /* The lookup grid (the generator's and cityplan_road_at's; read only
     * through the functions below). Things are numbered roads first
     * (0 .. CITYPLAN_MAX_ROADS - 1), then lots. */
    Vec2   grid_origin;       /* the south-west corner of cell (0, 0) */
    float  grid_cell;         /* a cell's side, metres */
    int    grid_head[CITYPLAN_GRID * CITYPLAN_GRID];   /* each cell's first entry, -1: none */
    int    grid_item[CITYPLAN_GRID_ENTRIES];
    int    grid_next[CITYPLAN_GRID_ENTRIES];
    int    grid_used;
    bool   grid_overflow;     /* an entry did not fit: queries look at everything */
    Uint32 grid_stamp;        /* the query counter, for marking things seen once */
    Uint32 seen[CITYPLAN_MAX_ROADS + CITYPLAN_MAX_LOTS];
    int    found[CITYPLAN_MAX_ROADS + CITYPLAN_MAX_LOTS];

    /* The generator's own scratch (meaningless after it returns). */
    int          seed_count;
    CityPlanSeed seeds[CITYPLAN_MAX_SEEDS];
    CityPlanKey  keys[2 * CITYPLAN_MAX_ROADS];          /* road sides by distance; half-edges by junction and angle */
    int          half_pos[2 * CITYPLAN_MAX_ROADS];      /* a half-edge's place in 'keys' */
    int          half_face[2 * CITYPLAN_MAX_ROADS];     /* the block on its left, -1: none */
    int          junction_first[CITYPLAN_MAX_JUNCTIONS + 1];   /* a junction's first half-edge in 'keys' */
    int          road_lots[CITYPLAN_MAX_ROADS];         /* lots fronting each road */
    int          remap[CITYPLAN_MAX_JUNCTIONS];         /* old index to new, when roads are removed */
    int          road_remap[CITYPLAN_MAX_ROADS];
} CityPlan;

/* A description to start from: 'seed', a TOWN (radius and buildings from
 * the size), flat dry ground, streets no steeper than 0.12, lots no
 * steeper than 0.2, main roads and coast from the seed. */
CityPlanDesc cityplan_desc_default(Uint64 seed);

/* Makes the plan 'desc' describes into 'plan' (written whole, out). False
 * when 'desc' is NULL or asks for what cannot be made (a radius outside
 * CITYPLAN_RADIUS_MIN .. MAX, a negative target, a size out of range):
 * 'plan' is then empty. A plan whose centre is under water or too steep
 * still returns true, with what could be laid (perhaps nothing). */
bool cityplan_generate(const CityPlanDesc *desc, CityPlan *plan);

/* Junction, road, block or lot 'i' of 'plan', or NULL when 'i' is out of
 * range. The pointer is into 'plan': valid while 'plan' is. */
const CityJunction *cityplan_junction(const CityPlan *plan, int i);
const CityRoad     *cityplan_road(const CityPlan *plan, int i);
const CityBlock    *cityplan_block(const CityPlan *plan, int i);
const CityLot      *cityplan_lot(const CityPlan *plan, int i);

/* The corners of block 'i' as places (out: 'out', room for 'max'), in
 * order; returns how many were written (0: no such block). */
int cityplan_block_polygon(const CityPlan *plan, int i, Vec2 *out, int max);

/* The polygon of lot 'i' in metres (out: 'out', room for
 * CITYPLAN_LOT_CORNERS); returns its corner count (0: no such lot). */
int cityplan_lot_polygon(const CityPlan *plan, int i, Vec2 out[CITYPLAN_LOT_CORNERS]);

/* The centroid of a lot's polygon (where its middle is by area). */
Vec2 cityplan_lot_centre(const CityLot *lot);

/* A lot's area, square metres. */
float cityplan_lot_area(const CityLot *lot);

/* A lot's frontage (the length of its front edge) and depth (from the
 * front edge to its farthest corner), metres. */
float cityplan_lot_frontage(const CityLot *lot);
float cityplan_lot_depth(const CityLot *lot);

/* The road nearest to 'p' (its centre line), or -1 when the plan has none;
 * '*distance' (may be NULL) is how far, metres. Looks in the grid first. */
int cityplan_road_at(const CityPlan *plan, Vec2 p, float *distance);

/* The lot 'p' lies in, or -1: on a road, or open ground. */
int cityplan_lot_at(const CityPlan *plan, Vec2 p);

/* True for the uses with a building on them (not a park, square, car park
 * or allotment); for the civic ones (church, hall, school); for the
 * industrial ones (light, warehouse, heavy). */
bool cityplan_use_has_building(CityLotUse use);
bool cityplan_use_is_civic(CityLotUse use);
bool cityplan_use_is_industry(CityLotUse use);

/* A use's and a road kind's name in capitals ("TERRACE", "HIGH STREET"),
 * for a HUD or a log; "?" for a value out of range. Static strings. */
const char *cityplan_use_name(CityLotUse use);
const char *cityplan_road_kind_name(CityRoadKind kind);
