/* =============================================================================
 * render3d/building3d.h: buildings that look real, from a LOT and a USE
 *
 * A town's houses, terraces, shops, flats, offices, halls and works, made
 * from a plot of land and what the building is for, by the rules real ones
 * follow: houses stand behind front gardens, shops and terraces are built
 * to the pavement, works keep a yard and a loading apron; homes have
 * storeys of 2.6 to 3 m, a shop's ground floor is 3.5 to 4.5 m, a shed is
 * 6 to 12 m to the eaves. Windows are real openings with depth (a recessed
 * pane, a frame, a sill); panes glow only by night (depth3_material_night),
 * a share of them chosen by the seed.
 *
 * TWO STEPS, both PURE (the same lot gives the same bytes on every machine:
 * no clock, no rand(), no trigonometry from the C library):
 *   1. building3_plan(lot, &spec): the DECISIONS. A Building3Spec is a value:
 *      the building's frame on the lot, its MASSES (boxes with a roof each:
 *      a main block, a wing, a back extension, a tower) and its FEATURES
 *      (doors, porches, bay windows, chimneys, dormers, shopfronts, awnings,
 *      balconies, roof plant, roller doors, stacks, tanks, silos, fences,
 *      hedges, paths, yards). A game may change a spec before meshing it
 *      (another colour, one storey more).
 *   2. building3_mesh(spec, level, out, capacity): the GEOMETRY, flat-shaded
 *      triangles (Depth3Vertex, three a triangle) in the WORLD's metres,
 *      ready for depth3_mesh_init (render3d/depth3d_mesh.h) or
 *      depth3_vertices.
 *
 * THE LOT'S PLANE: x east, z north, y up, metres. A lot is a polygon of 3 to
 * BUILDING3_LOT_MAX_CORNERS corners (either way round; meant to be convex: a
 * lot that is not is planned inside its sampled cross-sections), its
 * FRONTAGE edge (from corner i to corner i + 1) facing the street, its
 * ground height and a seed. The building's own FRAME: 'u' along the
 * frontage, 'w' back from the street, y up; side 0 of a mass faces the
 * street, 1 is on its +u side, 2 its back, 3 its -u side.
 *
 * LEVELS OF DETAIL (Building3Level), each with a budget it never exceeds:
 *   NEAR  everything: windows cut into the walls with reveals, frames,
 *         glazing bars and sills; doors with fanlights; porches, bays,
 *         chimneys with pots, dormers, shopfronts, awnings, balconies, roof
 *         plant, loading bays, fences. At most BUILDING3_NEAR_BUDGET vertices.
 *   MID   the walls, the roof shapes, windows and doors as flat panes laid
 *         on the walls (still glowing by night), the big features (stacks,
 *         tanks, silos, towers); no small ones. At most BUILDING3_MID_BUDGET.
 *   FAR   each mass extruded with its roof shape, and the big features as
 *         plain prisms: no openings. At most BUILDING3_FAR_BUDGET.
 *
 * VARIETY: two houses side by side (two seeds) differ in their shape,
 * colours, roof and details; a TERRACE is one lot planned as one coherent
 * row (one material, one roof line, one window rhythm), each house in it
 * with its own door colour; a SEMI-DETACHED lot is a mirrored pair.
 *
 * OWNERSHIP: plain values. A Building3Lot and a Building3Spec own nothing
 * (fixed arrays inside, no pointers): copy them, keep them in a pool, write
 * them to a file. building3_mesh BORROWS the caller's vertex array for the
 * call and writes at most 'capacity' vertices into it, whole triangles
 * only; nothing is allocated.
 *
 * Example (from labs/game/lab_buildings.c: a lot on the street, planned,
 * meshed at each level and kept as retained meshes):
 *     Building3Lot lot = building3_lot_rect(row->x, kerb, row->width, row->depth, 0.0f, row->use, seed);
 *     building3_plan(&lot, spec);
 *     ...
 *     const int n = building3_mesh(&spec, (Building3Level)l, g_scratch, BUILDING3_NEAR_BUDGET);
 *     if (n >= 3 && depth3_mesh_init(&g_mesh[i][l], d, g_scratch, (Uint32)n)) g_count[i][l] = n;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>   /* Uint8, Uint64 */
#include "render3d/depth3d.h"  /* Depth3Vertex; Color and Vec3 through it */

/* What a building is for: it decides everything else. */
typedef enum Building3Use {
    BUILDING3_DETACHED,     /* a house alone on its plot, behind a front garden */
    BUILDING3_SEMI,         /* two houses sharing one wall, mirrored, under one roof */
    BUILDING3_TERRACE,      /* a row of narrow houses on one lot, one roof line */
    BUILDING3_APARTMENTS,   /* a block of flats, four to eight storeys, balconies */
    BUILDING3_SHOP,         /* shops with flats above: a parade of shopfronts on the pavement */
    BUILDING3_OFFICE,       /* an office block: curtain-wall or ribbon glazing, roof plant */
    BUILDING3_CIVIC,        /* a hall, a school or a church (the seed chooses) */
    BUILDING3_WORKSHOP,     /* light industry: a small shed with a roller door and a yard */
    BUILDING3_WAREHOUSE,    /* a big low-pitched shed with loading bays and a service yard */
    BUILDING3_HEAVY,        /* heavy industry: a sawtooth-roofed hall, stacks, tanks and silos */
    BUILDING3_USE_COUNT
} Building3Use;

/* Which civic building a CIVIC lot gets (Building3Lot.civic). */
typedef enum Building3Civic {
    BUILDING3_CIVIC_ANY,      /* the seed chooses (0: what a zeroed lot asks for) */
    BUILDING3_CIVIC_HALL,     /* a town hall or a library */
    BUILDING3_CIVIC_SCHOOL,
    BUILDING3_CIVIC_CHURCH,
} Building3Civic;

/* A building's level of detail (see LEVELS OF DETAIL above). */
typedef enum Building3Level {
    BUILDING3_NEAR,
    BUILDING3_MID,
    BUILDING3_FAR,
    BUILDING3_LEVEL_COUNT
} Building3Level;

/* The most vertices building3_mesh writes at each level, whatever the
 * capacity it is given (a multiple of 3). A lot of up to 120 x 120 m stays
 * within them; on a larger one the last triangles are left out. */
enum {
    BUILDING3_NEAR_BUDGET = 49152,   /* 16,384 triangles */
    BUILDING3_MID_BUDGET  = 12288,   /*  4,096 */
    BUILDING3_FAR_BUDGET  = 1536,    /*    512 */
};

enum {
    BUILDING3_LOT_MAX_CORNERS = 8,    /* corners of a lot */
    BUILDING3_MAX_MASSES      = 18,   /* boxes with a roof in one building (a terrace of 8 with outriggers) */
    BUILDING3_MAX_FEATURES    = 72,   /* features in one building */
};

/* A corner of a lot, metres on the lot's plane (x east, z north). */
typedef struct Building3Corner {
    float x, z;
} Building3Corner;

/* A plot of land and what goes on it: the INPUT (a value, copied). */
typedef struct Building3Lot {
    Building3Corner corners[BUILDING3_LOT_MAX_CORNERS];
    int    corner_count;   /* 3 .. BUILDING3_LOT_MAX_CORNERS */
    int    front_edge;     /* the edge from corners[front_edge] to the next one faces the street */
    float  ground;         /* the ground's height, metres (y) */
    Building3Use use;
    Uint64 seed;           /* the same seed and lot: the same building */
    Uint8  shared_edges;   /* bit i: edge i is fenced by the lot beside it (no fence of this lot's own) */
    Uint8  civic;          /* a CIVIC lot's kind (a Building3Civic; 0: the seed chooses); the others ignore it */
} Building3Lot;

/* The shape of a mass's roof. */
typedef enum Building3Roof {
    BUILDING3_ROOF_FLAT,       /* flat behind a parapet */
    BUILDING3_ROOF_GABLE,      /* two slopes, the walls at the ends rising to the ridge */
    BUILDING3_ROOF_HIP,        /* four slopes (a pyramid, a spire, on a square mass) */
    BUILDING3_ROOF_MANSARD,    /* a steep lower slope round a low top: an attic storey */
    BUILDING3_ROOF_PORTAL,     /* a shed's low-pitched gable on a steel portal frame */
    BUILDING3_ROOF_SAWTOOTH,   /* a factory's teeth: a slope and a glazed face each */
} Building3Roof;

/* How a mass's walls are pierced. */
typedef enum Building3Windows {
    BUILDING3_WINDOWS_NONE,      /* blank walls */
    BUILDING3_WINDOWS_SASH,      /* upright windows with glazing bars (homes, shops' flats) */
    BUILDING3_WINDOWS_CASEMENT,  /* wider windows with a mullion (later houses, schools) */
    BUILDING3_WINDOWS_WIDE,      /* broad windows of flats */
    BUILDING3_WINDOWS_RIBBON,    /* a band of glass along each storey (offices) */
    BUILDING3_WINDOWS_CURTAIN,   /* a curtain wall: the whole face glass between fins */
    BUILDING3_WINDOWS_TALL,      /* tall narrow windows (a church, a hall) */
    BUILDING3_WINDOWS_HIGH,      /* a strip high under the eaves (sheds and halls) */
} Building3Windows;

/* Side numbers of a mass and bits of its masks: 0 faces the street (-w). */
enum {
    BUILDING3_FRONT = 0, BUILDING3_RIGHT = 1, BUILDING3_BACK = 2, BUILDING3_LEFT = 3,
};

/* A box of the building with a roof on it, in the building's frame (u, w
 * on the plane, y above the lot's ground). Its storeys: the first is
 * 'ground_storey' high, each above it 'storey'. */
typedef struct Building3Mass {
    float u0, u1, w0, w1;      /* its footprint (u0 < u1, w0 < w1) */
    float base;                /* its floor above the ground (0; a tower's top stage, a roof box) */
    float ground_storey;       /* the first storey's height */
    float storey;              /* each storey's above it */
    int   storeys;
    float eaves;               /* the walls' top above the ground (on a flat roof, the roof's level) */
    float ridge;               /* the roof's highest point above the ground */
    float parapet;             /* a flat roof's parapet above 'eaves' (0: none) */
    float pitch;               /* a sloped roof's rise per metre across */
    float overhang;            /* the roof past the walls, metres */
    float plinth;              /* the height of a base band in 'trim' (0: none) */
    Uint8 roof;                /* a Building3Roof */
    Uint8 windows;             /* a Building3Windows */
    bool  ridge_along_w;       /* the ridge runs back from the street (else along it) */
    bool  teeth_back;          /* a sawtooth's glazing faces +w or +u (else -w, -u) */
    Uint8 shared;              /* bit per side: a wall shared with a neighbour (not drawn, no overhang) */
    Uint8 blind;               /* bit per side: a wall with no windows */
    Uint8 units;               /* houses or shops along its front (1 most often): each gets its own layout */
    float window_w, window_h;  /* a window's size */
    float sill;                /* a window's bottom above its storey's floor */
    float bay;                 /* the spacing of window columns along a wall */
    float lit;                 /* the share of its windows lit by night, 0..1 */
    Color wall, roof_color, trim, frame;
} Building3Mass;

/* What a feature is. Its fields mean (see Building3Feature):
 * on a WALL (mass 'mass', side 'side'): 'at' along the wall (the
 * wall's own u or w), 'y' its bottom, 'size' its width, height and
 * how far it stands out (or how deep it is);
 * STANDING (u, w the middle of its foot): 'size' x across, y up, z deep
 * (a round one: x its radius);
 * on an EDGE of the lot ('side' the edge): 'at' and 'size.z' the start
 * and end along it (0..1), 'size.y' its height. */
typedef enum Building3FeatureKind {
    BUILDING3_DOOR,          /* wall: a front or back door */
    BUILDING3_PORCH,         /* wall: a hood on brackets, or a little porch with its own roof */
    BUILDING3_BAY,           /* wall: a canted bay window, one or two storeys */
    BUILDING3_CHIMNEY,       /* standing: a stack through the roof, with pots */
    BUILDING3_DORMER,        /* wall: a window in the roof's front slope, its own little gable */
    BUILDING3_SHOPFRONT,     /* wall: big glazing, a stallriser, a door, pilasters, a sign band */
    BUILDING3_AWNING,        /* wall: a sloped canvas blind over a shopfront */
    BUILDING3_BALCONY,       /* wall: a slab and a balustrade, a French window behind */
    BUILDING3_ENTRANCE,      /* wall: a flat canopy over a block's or a shed's main door */
    BUILDING3_PORTICO,       /* wall: columns and a pediment (a civic front) */
    BUILDING3_ROLLER,        /* wall: a roller door with its coil box (a loading bay) */
    BUILDING3_PLANT,         /* standing: a box of roof plant (on a roof: y its base) */
    BUILDING3_WATER_TANK,    /* standing: a round tank on legs (roof) */
    BUILDING3_STACK,         /* standing: a tall tapering chimney stack */
    BUILDING3_TANK,          /* standing: a storage tank */
    BUILDING3_SILO,          /* standing: a silo on legs with a hopper and a cone */
    BUILDING3_FENCE,         /* edge: a close-boarded or a mesh fence */
    BUILDING3_WALL,          /* edge: a low garden wall with a coping */
    BUILDING3_HEDGE,         /* edge: a clipped hedge */
    BUILDING3_PAVING,        /* standing: a paved path, drive or yard (size x, z: its half sizes) */
    BUILDING3_FEATURE_KIND_COUNT
} Building3FeatureKind;

/* One feature of a building (a value). Which fields mean what: see
 * Building3FeatureKind. 'style' is a small number the kind reads (a
 * porch's kind, a fence's, a sign's lettering...). */
typedef struct Building3Feature {
    Uint8 kind;        /* a Building3FeatureKind */
    Uint8 mass;        /* the mass it belongs to (a wall feature's wall) */
    Uint8 side;        /* the side of that mass, or the edge of the lot */
    Uint8 style;
    float at;          /* along the wall or the edge */
    float u, w;        /* a standing feature's middle */
    float y;           /* its bottom above the ground */
    Vec3  size;        /* see Building3FeatureKind */
    Color color, color2;
} Building3Feature;

/* A planned building (building3_plan's output; a value, about 7 KB). */
typedef struct Building3Spec {
    Building3Use use;
    Uint64 seed;
    float  origin_x, origin_z;   /* the frame's origin on the lot's plane */
    float  ux, uz;               /* the unit direction of +u (along the street) */
    float  wx, wz;               /* the unit direction of +w (back from it; u, y, w turn as x, y, z) */
    float  ground;               /* the lot's ground height */
    float  lot_u[BUILDING3_LOT_MAX_CORNERS], lot_w[BUILDING3_LOT_MAX_CORNERS];   /* the lot in the frame */
    int    lot_count;
    int    front_index;          /* the lot's frontage edge (lot corner front_index to the next) */
    Uint8  shared_edges;         /* the lot's: edges fenced by the neighbour */
    int    variant;              /* a use's variant (civic: 0 hall, 1 school, 2 church: Building3Lot.civic - 1 when given) */
    Building3Mass    masses[BUILDING3_MAX_MASSES];
    int              mass_count;
    Building3Feature features[BUILDING3_MAX_FEATURES];
    int              feature_count;
} Building3Spec;

/* A rectangular lot: corners (x0, z0) .. (x0 + width, z0 + depth), its
 * frontage the south edge (z = z0, facing -z), for a street along x. */
Building3Lot building3_lot_rect(float x0, float z0, float width, float depth, float ground, Building3Use use, Uint64 seed);

/* Plans the building for 'lot' (only read) into 'out' (zeroed first, then
 * filled). Pure and deterministic. A lot too small for its use gets a
 * smaller building of the same kind (at the least a 3 m box); a lot with
 * fewer than 3 corners, or a frontage of no length, gets no masses. */
void building3_plan(const Building3Lot *lot, Building3Spec *out);

/* Writes the building's triangles at 'level' into 'out' (BORROWED, room for
 * 'capacity' vertices), in the world's metres. Returns the vertices written,
 * a multiple of 3: never more than 'capacity' or the level's budget. When
 * the building needs more, the last triangles are left out: compare with
 * building3_mesh_size. 'out' may be NULL when 'capacity' is 0. */
int building3_mesh(const Building3Spec *spec, Building3Level level, Depth3Vertex *out, int capacity);

/* The vertices building3_mesh would write at 'level' with room enough (it
 * may be above the budget: then the mesh is cut at the budget). */
int building3_mesh_size(const Building3Spec *spec, Building3Level level);

/* The box round everything building3_mesh writes at any level, in the
 * world (out: 'lo' and 'hi'): to cull a building and to place things near it. */
void building3_bounds(const Building3Spec *spec, Vec3 *lo, Vec3 *hi);

/* The world height (y) of the main mass's eaves: where its walls end and
 * its roof begins (a flat roof's level). The ground's when it has no masses. */
float building3_eaves_height(const Building3Spec *spec);

/* The world height (y) of the highest roof of its masses (a ridge, a
 * spire's tip, a parapet's top), not counting stacks and plant. */
float building3_ridge_height(const Building3Spec *spec);

/* True when the building has at least one feature of 'kind'. */
bool building3_has_feature(const Building3Spec *spec, Building3FeatureKind kind);

/* The use's name in capitals ("DETACHED HOUSE"), for labels. */
const char *building3_use_name(Building3Use use);
