/* =============================================================================
 * render3d/flora3d.h: nature across a whole planet (forests, trees, bushes,
 * rocks, grass, fields and hedgerows), thousands at a time by instancing
 *
 * WHAT. The plants and stones of a planet's countryside, all procedural,
 * from orbit down to walking height: woods in clumps on gentle green
 * ground, a few trees in the meadows, rocks and boulders on steep and high
 * ground, grass tufts round the eye, and (optionally) a patchwork of fields
 * with hedgerows round a town. Nothing is stored for the planet: every
 * plant is a pure function of the seed and its place, worked out when the
 * eye comes near and forgotten when it leaves.
 *
 * 1. CELLS BY DIRECTION. The sphere is cut as a cube's six faces pushed out
 *    onto it (the GNOMONIC map: a face's point (u, v), each -1..1, is the
 *    direction normalise(n + u a + v b), with u and v first warped so the
 *    squares near a face's edges are not crowded). Each face is a grid of
 *    CELLS, about Flora3Desc.cell metres a side (0.85 of it at the face's
 *    middle, a little more towards its edges). A cell is named by a KEY (Uint64: its layer,
 *    face, column and row; flora3_cell_at). Four LAYERS share the grid:
 *      ITEMS  wood cells (Flora3Desc.cell): one instanced copy a plant;
 *      FULL   the same cells: every tree merged into one mesh of far shapes;
 *      THIN   cells of FLORA3_THIN_SPAN x FLORA3_THIN_SPAN wood cells: a
 *             share of the trees (Flora3Desc.thin_keep), larger, merged;
 *      COVER  cells of a quarter of a wood cell: grass tufts and stones.
 *
 * 2. PLACEMENT (flora3_place: pure, the same bytes on every machine). A
 *    cell is a JITTERED GRID of candidate spots (FLORA3_SPOTS a side). The
 *    caller's RULE (a Flora3Rule) says, for a direction, what share of the
 *    spots there hold a tree, a bush, a rock or (in the cover) grass, and
 *    which kinds of tree; it is asked on a coarse lattice over the cell and
 *    read in between. A hash of each spot picks what grows there (or
 *    nothing), its kind, variant, turn, size and shade; the caller's GROUND
 *    (a Flora3Ground) gives the exact height it stands at; a KEEP-OUT
 *    callback says "nothing of this kind here" (a town's lots: nothing; a
 *    clearing: no tree or bush, but grass). On a
 *    face's corners, where the cells are smaller, spots are thinned so the
 *    plants per square metre stay the same. flora3_surface_rule is a rule
 *    made from a PlanetSurface3 (planet_surface3d.h): woods in clumps from
 *    noise on gentle green mid slopes, sparse trees in the open, none on
 *    sand, snow, steep rock or the sea, conifers and birches up high and
 *    towards the poles, palms on warm coasts.
 *
 * 3. FIELDS AND HEDGEROWS (Flora3Fields, optional). Round a caller-given
 *    centre, between an inner radius (the town) and an outer one, the land
 *    is a patchwork of fields (rows of plots, each a crop picked from the
 *    seed) with a hedge along every boundary: bushes every hedge_step
 *    metres with gaps for gates, and now and then a hedgerow tree. No wood
 *    grows inside a field. flora3_tint colours a planet's ground to match
 *    (crops, darker ground under the woods), for the planet's own surface.
 *
 * 4. LEVELS, by distance from the eye (Flora3Levels; distances are scaled
 *    for the picture's pixels, as town3d's):
 *      NEAR   items nearer than levels.near: a detailed mesh (a trunk,
 *             boughs and clumps of leaves);
 *      MID    items out to levels.items: a simpler mesh of the same tree;
 *      FULL   wood cells out to levels.full: every tree a low crown shape,
 *             merged, one draw a cell;
 *      THIN   out to levels.far: a share of the trees, larger, merged;
 *      COVER  grass and stones within levels.cover.
 *    Beyond levels.far the ground's own colour (flora3_tint) carries the
 *    woods on to the horizon and into orbit. Levels DISSOLVE into each
 *    other: the finer one fades in by screen-door see-through over a band
 *    (levels.band of the distance) while the coarser stays solid, and a
 *    coarse cell goes only once every finer place under it is built and
 *    solid, so nothing pops in front of the camera.
 *
 * 5. STREAMING (flora3_update). Each update gathers the cells each layer
 *    wants round the eye (a walk out from the eye's cell across the faces),
 *    lets go of the ones left behind (past a hysteresis), and builds the
 *    new ones as JOBS on the caller's queue (core/jobs.h), the nearest and
 *    those in view first; finished FULL and THIN cells are copied into a
 *    fixed pool of meshes (two room sizes, refilled: no allocation after
 *    flora3_init), at most upload_vertices of them an update.
 *
 * PLANET FRAME. Directions and the eye are in the planet's own frame (its
 * centre at the origin, metres, doubles: dvec3.h), as render3d/planet3d.h
 * has them; flora3_draw is handed the planet's centre from the eye and its
 * turn (Planet3Turn), as planet3_draw is, and places everything relative to
 * the eye, so floats keep their precision.
 *
 * THE SAME ON EVERY MACHINE: flora3_place, the rules, the fields and the
 * level choice are pure, in doubles and integer hashes (no sine, no clock).
 * WHICH cells are built at a given frame is not, with worker threads:
 * detail of the picture, never world state.
 *
 * OWNERSHIP AND LIFETIMES. The Flora3 is the caller's (a static: about
 * 1 MB of fixed arrays). flora3_init allocates, ONCE, a work area (the
 * cells' items and the jobs' buffers, about 20 MB with the defaults) and
 * the meshes (the species' shapes, and the pool's rooms at their full
 * size: about 140 MB on the GPU with the defaults); flora3_release frees
 * them all and must come before the Depth3 is shut down. The desc's
 * contexts (the rule's, the ground's, the keep-out's) and the job queue
 * are BORROWED: they must outlive the Flora3 and must not change while it
 * is made (the jobs read them on other threads). Release the Flora3, THEN
 * shut the queue down. Used from ONE thread, the queue's owner.
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) every mesh is a CPU
 * copy, so the tests make, update and draw flora with no GPU.
 *
 * Example (from labs/game/lab_forest.c):
 *     static Flora3 g_flora;                          // about 1 MB: static
 *     static Flora3SurfaceRule g_rule;                // borrowed by the jobs: static
 *     g_rule = flora3_surface_rule_default(&g_surface, SEED);
 *     g_fields = flora3_fields(s->village, VILLAGE + 40.0, FIELDS_OUT, FIELD_SIZE, SEED);
 *     Flora3Desc fd = flora3_desc_default();
 *     fd.radius = RADIUS;
 *     fd.rule = flora3_surface_rule;
 *     fd.rule_ctx = &g_rule;
 *     fd.ground = flora3_surface_ground;
 *     fd.ground_ctx = &g_rule;
 *     fd.keep_out = keep_out;                         // the village's lots and the clearing
 *     fd.keep_ctx = &g_keep;
 *     fd.fields = g_fields;
 *     fd.jobs = &g_jobs;
 *     if (!flora3_init(&g_flora, d, &fd)) { ... }
 *     ...
 *     const Flora3View fv = { .eye = eye, .forward = forward, .cone = cone, .pixels = pixels };
 *     flora3_update(&g_flora, d, &fv);
 *     flora3_draw(&g_flora, d, centre, &turn, &g_drawn);   // before depth3_end_casters: the trees cast shadows
 *     ...
 *     flora3_release(&g_flora);                       // before the queue and the pass go
 * And the planet's ground to match, in its surface function:
 *     planet_surface3_sample(&g_surface, dir, detail, out);
 *     flora3_tint(&g_rule, &g_fields, dir, out);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/dvec3.h"
#include "render3d/planet3d.h"           /* Planet3Turn, Planet3Sample */
#include "render3d/planet_surface3d.h"   /* PlanetSurface3: flora3_surface_rule's ground */

/* What grows. The first FLORA3_TREE_KINDS are trees. */
typedef enum Flora3Kind {
    FLORA3_BROADLEAF,   /* an oak or beech: a trunk splitting into boughs under round clumps of leaves */
    FLORA3_CONIFER,     /* a spruce or pine: tiers of needles narrowing to a point */
    FLORA3_BIRCH,       /* slender, pale bark, a narrow light crown */
    FLORA3_PALM,        /* a curving trunk under drooping fronds (warm coasts) */
    FLORA3_BUSH,        /* round clumps of leaves (also a hedge's bushes) */
    FLORA3_ROCK,        /* a faceted stone, from a pebble to a boulder (its size) */
    FLORA3_GRASS,       /* a tuft of blades (a field's crop, a flowering tuft: its variant and tint) */
    FLORA3_KINDS
} Flora3Kind;

/* The levels of detail (section 4). */
typedef enum Flora3Level { FLORA3_NEAR, FLORA3_MID, FLORA3_FULL, FLORA3_THIN, FLORA3_NONE } Flora3Level;

/* The cells' layers (section 1): the top bits of a key. */
typedef enum Flora3Layer { FLORA3_LAYER_ITEMS, FLORA3_LAYER_FULL, FLORA3_LAYER_THIN, FLORA3_LAYER_COVER, FLORA3_LAYERS } Flora3Layer;

/* The fixed sizes. */
enum {
    FLORA3_TREE_KINDS = 4,       /* the first kinds are trees */
    FLORA3_VARIANTS = 3,         /* meshes of each kind at NEAR and MID (shapes from three seeds) */
    FLORA3_SPOTS = 20,           /* candidate spots along a wood cell's side (128 m: one every 6.4 m) */
    FLORA3_COVER_SPOTS = 40,     /* ... along a cover cell's (a quarter of a wood cell: one every 0.8 m) */
    FLORA3_LATTICE = 4,          /* the rule is asked at (FLORA3_LATTICE + 1)^2 points of a wood cell */
    FLORA3_THIN_SPAN = 4,        /* a THIN cell is this many wood cells a side */
    FLORA3_CELL_ITEMS = 1024,    /* the most items one cell holds (its spots and its hedges) */
    FLORA3_PROXY_VERTICES = 5,   /* a far tree: a tip, a ring of three and a point under it (six triangles) */
    FLORA3_ROOM_BIG = 1024,      /* far trees a big far room holds (5120 vertices) */
    FLORA3_ROOM_SMALL = 256,     /* ... a small one (1280) */
    FLORA3_MAX_ITEM_SLOTS = 512, /* the most Flora3Desc.item_slots (wood cells with their items) */
    FLORA3_MAX_COVER_SLOTS = 256,/* ... cover_slots */
    FLORA3_MAX_ROOMS = 2048,     /* the most far_big + far_small */
    FLORA3_MAX_CELLS = 8192,     /* cells known at once, every layer together (built, building or empty) */
    FLORA3_JOBS = 16,            /* cells being built at once */
    FLORA3_FIELD_CROPS = 6,      /* the crops a field may have */
};

/* The pixels a radian spans that the level distances are given for (as
 * town3d's: a 1920-pixel picture about 1.5 radians across). */
#define FLORA3_REFERENCE_PIXELS 1000.0f

/* What grows at one place: the rule's answer (all shares 0..1). */
typedef struct Flora3Here {
    float trees;                          /* the share of a wood cell's spots holding a tree */
    float bushes;                         /* ... a bush */
    float rocks;                          /* ... a rock (boulders among them) */
    float grass;                          /* the share of a cover cell's spots holding a tuft (0: bare ground) */
    float species[FLORA3_TREE_KINDS];     /* how likely each kind of tree is (weights; all 0: broadleaf) */
} Flora3Here;

/* The caller's rule: what grows at 'dir' (length 1, planet frame), written
 * into '*out' (zeroed before the call: nothing grows unless it says so).
 * Must be PURE (it runs on the queue's worker threads) and smooth enough to
 * be read between lattice points. 'ctx' is Flora3Desc.rule_ctx. */
typedef void (*Flora3Rule)(const void *ctx, DVec3 dir, Flora3Here *out);

/* The ground's distance from the planet's centre at 'dir', metres (as
 * planet_cam3d's PlanetCam3GroundFn). Pure. */
typedef double (*Flora3Ground)(const void *ctx, DVec3 dir);

/* True where a thing of 'kind' may not grow ('dir' length 1, planet
 * frame): a town's lots keep out everything, a road too, a clearing in a
 * wood its trees and bushes but not its grass. Pure. */
typedef bool (*Flora3KeepOut)(const void *ctx, DVec3 dir, Flora3Kind kind);

/* A patchwork of fields round a town (section 3). A value; outer 0: none. */
typedef struct Flora3Fields {
    DVec3  centre;       /* the town's middle: a direction, length 1, planet frame */
    double inner;        /* metres from the centre where the fields begin (the town's edge) */
    double outer;        /* ... and where they end (0: no fields) */
    float  size;         /* a field's typical side, metres */
    float  hedge_step;   /* metres between a hedge's bushes */
    float  gap;          /* the share of a hedge left open (gates, gaps) */
    float  hedge_trees;  /* the share of a hedge's places holding a tree instead of a bush */
    Uint64 seed;         /* the plots and crops */
} Flora3Fields;

/* Where one place is in the fields (flora3_field_at). */
typedef struct Flora3Field {
    int   crop;          /* 0 .. FLORA3_FIELD_CROPS - 1 (flora3_crop_color) */
    float hedge;         /* metres to the nearest boundary of its field */
    float ring;          /* how far into the ring of fields, 0 (an edge of it) .. 1 (well inside) */
} Flora3Field;

/* Where the levels change, metres from the eye (at FLORA3_REFERENCE_PIXELS). */
typedef struct Flora3Levels {
    float near;          /* items nearer: the NEAR mesh */
    float items;         /* items out to here (MID beyond 'near'); beyond, merged FULL cells */
    float full;          /* FULL cells out to here; beyond, THIN cells */
    float far;           /* THIN cells out to here; beyond, the ground's colour alone */
    float cover;         /* grass and stones within this */
    float band;          /* a share of each distance over which two levels dissolve into each other */
    float hysteresis;    /* a share: a cell is let go only this far past its distance */
} Flora3Levels;

/* How to make the flora (start from flora3_desc_default and change what matters). */
typedef struct Flora3Desc {
    double        radius;        /* the planet's radius to the sea, metres */
    Uint64        seed;          /* every spot's hash */
    Flora3Rule    rule;          /* what grows where (never NULL) */
    const void   *rule_ctx;      /* BORROWED: handed to 'rule' */
    Flora3Ground  ground;        /* the ground's radius (never NULL) */
    const void   *ground_ctx;    /* BORROWED: handed to 'ground' */
    Flora3KeepOut keep_out;      /* nothing of a kind grows where it says true for it (NULL: none) */
    const void   *keep_ctx;      /* BORROWED: handed to 'keep_out' */
    Flora3Fields  fields;        /* fields and hedgerows (outer 0: none) */
    float         cell;          /* metres a side of a wood cell at a face's middle (32 .. 1024) */
    Flora3Levels  levels;
    float         thin_keep;     /* the share of trees a THIN cell keeps (0.05 .. 1); each is drawn larger */
    float         sink;          /* metres every plant's foot is pushed into the ground (the drawn ground is coarser) */
    int           item_slots;    /* wood cells holding their items at once (1 .. FLORA3_MAX_ITEM_SLOTS) */
    int           cover_slots;   /* cover cells (1 .. FLORA3_MAX_COVER_SLOTS) */
    int           far_big;       /* far rooms of FLORA3_ROOM_BIG vertices */
    int           far_small;     /* ... of FLORA3_ROOM_SMALL (far_big + far_small at most FLORA3_MAX_ROOMS) */
    int           upload_vertices;   /* far vertices handed to the GPU in one update (one cell always may go) */
    int           max_copies;    /* instances one draw adds at most (the pass's list is shared: DEPTH3_MAX_INSTANCES) */
    int           inline_builds; /* with no queue (or no workers): cells built inside one update at most */
    Jobs         *jobs;          /* BORROWED: the queue the cells are built on (NULL: built inside flora3_update) */
} Flora3Desc;

/* One plant or stone of a cell (flora3_place's output). A value. */
typedef struct Flora3Item {
    Vec3  pos;           /* its foot, metres from the cell's origin, along the planet frame's axes */
    Vec3  up;            /* the local up (length 1, planet frame) */
    Vec3  side;          /* where its mesh's +x points (length 1, at right angles to up): its turn */
    float scale;         /* times its mesh's size */
    Uint8 kind;          /* a Flora3Kind */
    Uint8 variant;       /* 0 .. FLORA3_VARIANTS - 1 */
    Uint8 shade;         /* 0..255: its tint's variation (128: as made) */
    Uint8 flags;         /* FLORA3_ITEM_ bits */
} Flora3Item;

/* Flora3Item.flags. */
enum { FLORA3_ITEM_HEDGE = 1, FLORA3_ITEM_CROP = 2 };

/* What the view is this update (a value, copied). */
typedef struct Flora3View {
    DVec3 eye;           /* the eye from the planet's centre, PLANET frame (planet3_eye_in_planet) */
    DVec3 forward;       /* where it looks, planet frame, length 1 */
    float cone;          /* half the angle of a cone round 'forward' holding the view, radians (0: all round) */
    float pixels;        /* pixels a radian (as town3d's: the levels' distances grow with it; 0: the reference) */
} Flora3View;

/* What the last update did (detail of the picture: never world state). */
typedef struct Flora3Stats {
    int cells[FLORA3_LAYERS];        /* cells of each layer known (built, building, or waiting for a room) */
    int ready[FLORA3_LAYERS];        /* ... built (an empty cell counts: nothing grows there) */
    int jobs_pending;                /* the flora's jobs queued, running, or done and not yet taken */
    int built;                       /* cells taken from finished jobs by the last update */
    int uploaded;                    /* far meshes handed to the GPU by the last update */
    int rooms_used[2];               /* far rooms holding a cell: big, small */
    int starved;                     /* far cells built but left without a room (the pool is too small) */
    int items_dropped;               /* items cells had no room for, since flora3_init */
} Flora3Stats;

/* What one draw added (flora3_draw's optional out). */
typedef struct Flora3Drawn {
    int copies[FLORA3_NONE];         /* instances at NEAR, MID (plants), and far meshes FULL, THIN */
    int cover;                       /* grass and stones */
    int triangles;                   /* about how many triangles they are, before the pass's culling */
    int refused;                     /* copies left out because Flora3Desc.max_copies was reached */
} Flora3Drawn;

/* One copy of a plant a distance asks for (flora3_item_looks). */
typedef struct Flora3Look {
    Flora3Level level;               /* FLORA3_NEAR or FLORA3_MID */
    float       see_through;         /* 0 solid .. 1 gone (screen door) */
} Flora3Look;

/* ---- The flora's own state: read it, change it only through the calls ------------ */

/* A cell the flora knows: its key, how far it is built, where it is. */
typedef struct Flora3Cell {
    Uint64 key;          /* flora3_cell_at's (0: a free record) */
    Uint8  layer;        /* a Flora3Layer */
    Uint8  state;        /* building, ready, starved or dying (flora3d_internal.h) */
    bool   wanted;       /* the last update's walk round the eye still wants it */
    Sint16 job;          /* its job in Flora3Work (-1: none) */
    int    slot;         /* its item or cover slot, or its far room (-1: none) */
    int    count;        /* the items in its slot, or the far trees in its room */
    DVec3  origin;       /* its items' and mesh's origin: the cell's middle at the sea's radius, planet frame */
    Vec3   up;           /* the local up there (length 1) */
    float  lift;         /* metres above 'origin' its things stand, on average (its sphere's middle) */
    float  radius;       /* metres from that middle to its farthest corner, its plants' tops included */
    float  near, far;    /* the nearest and farthest of it from the eye at the last update, scaled */
} Flora3Cell;

/* A room of the far pool: a mesh made once, refilled with a cell's far trees. */
typedef struct Flora3Room {
    Depth3Mesh mesh;     /* OWNED: an indexed room (Flora3.numbers), refilled */
    int        cell;     /* the record it is given to (-1: free) */
    bool       big;      /* FLORA3_ROOM_BIG trees (else FLORA3_ROOM_SMALL) */
} Flora3Room;

struct Flora3Work;   /* the items, the jobs and their buffers (flora3d_internal.h): allocated by flora3_init */

/* The flora of one planet. Caller-owned (a static), zeroed = not made; its
 * fields are the flora's own: read them, change them through the calls. It
 * must not move in memory while made: its jobs hold its work area's address. */
typedef struct Flora3 {
    bool          made;
    Flora3Desc    desc;
    int           side[FLORA3_LAYERS];                  /* cells along a face's side, each layer */
    Flora3Cell    cells[FLORA3_MAX_CELLS];
    Uint16        index[FLORA3_MAX_CELLS * 2];          /* key -> record + 1 (0: empty), open addressing */
    Uint16        order[FLORA3_MAX_CELLS];              /* the records in use, nearest first (the draw's order) */
    int           order_count;
    Flora3Room    rooms[FLORA3_MAX_ROOMS];              /* far_big big ones first, then far_small small ones */
    Depth3Indices numbers[2];                           /* OWNED: the far trees' triangles, big and small rooms */
    Depth3Mesh    mesh[FLORA3_KINDS][FLORA3_VARIANTS][2];   /* OWNED: each kind's shapes at NEAR and MID */
    float         height[FLORA3_KINDS];                 /* each kind's mesh height at scale 1, metres */
    Flora3View    view;                                 /* the last update's (its eye: planet frame) */
    float         scale;                                /* the last update's: FLORA3_REFERENCE_PIXELS / its pixels */
    Uint32        frame;                                /* updates so far */
    Flora3Stats   stats;
    struct Flora3Work *work;                            /* OWNED */
} Flora3;

/* ---- Making, streaming, drawing ------------------------------------------------- */

/* The engine's flora: 128 m wood cells; NEAR within 50 m, items within
 * 350 m, FULL within 1.1 km, THIN within 4.5 km, grass within 25 m; 15 %
 * bands, 10 % hysteresis; THIN keeps a fifth of the trees; feet 0.5 m into
 * the ground; 128 item and 96 cover slots, 384 big and 768 small far rooms
 * (about 140 MB on the GPU);
 * 120,000 far vertices uploaded an update; 16,000 copies a draw; 6 cells
 * built inline an update; no fields, no rule, no ground, no keep-out, no
 * queue (set radius, rule and ground at least). */
Flora3Desc flora3_desc_default(void);

/* Makes the flora on pass 'd' (borrowed for the call: the meshes keep its
 * device): the species' meshes, the far pool's rooms, the work area. Builds
 * no cell yet (the first update asks for them). Allocates, once. False
 * (logged; 'f' left zeroed): bad numbers (no rule or ground, a radius of 0,
 * counts out of range), no memory, or the GPU refused. */
bool flora3_init(Flora3 *f, Depth3 *d, const Flora3Desc *desc);

/* Takes the flora's jobs out of the queue (the waiting ones cancelled, the
 * running ones waited for), frees every mesh and the work area, and zeroes
 * 'f'; safe on a zeroed one, and twice. Before the queue and the pass go. */
void flora3_release(Flora3 *f);

/* Streams for view 'v': takes finished cells (uploading at most
 * desc.upload_vertices of far trees through 'd'), lets go of cells left
 * behind, and starts jobs for the cells now wanted, nearest and in view
 * first. With no queue, builds at most desc.inline_builds itself.
 * Allocates nothing. */
void flora3_update(Flora3 *f, Depth3 *d, const Flora3View *v);

/* Updates for 'v' until every cell wanted is built or 'most' updates have
 * run: the first view whole before it is shown. Blocks (waits for the
 * flora's jobs): call it once, at the start. */
void flora3_settle(Flora3 *f, Depth3 *d, const Flora3View *v, int most);

/* Adds this frame's copies to 'd' (between depth3_begin and depth3_end;
 * before depth3_end_casters for shadows): the planet's centre at 'centre'
 * (world frame, from where the eye is drawn, as planet3_draw's) turned by
 * 't'. The eye is the last update's. 'out' (may be NULL) gets the counts. */
void flora3_draw(const Flora3 *f, Depth3 *d, DVec3 centre, const Planet3Turn *t, Flora3Drawn *out);

/* ---- The pure parts --------------------------------------------------------------- */

/* Cells along a face's side for 'layer' of a planet of 'radius' metres
 * with wood cells of about 'cell' metres (a face's side is a quarter turn
 * of the sphere): a multiple of FLORA3_THIN_SPAN for the wood layers, a
 * quarter as many THIN, four times as many COVER. */
int flora3_cells_per_side(double radius, float cell, Flora3Layer layer);

/* The key of the cell of 'layer' holding direction 'dir' (any length but
 * 0, planet frame). Never 0. */
Uint64 flora3_cell_at(double radius, float cell, Flora3Layer layer, DVec3 dir);

/* The middle of cell 'key' (a direction, length 1, planet frame), and the
 * metres from it to its farthest corner at the sea's radius into '*radius'
 * (may be NULL). */
DVec3 flora3_cell_middle(double radius, float cell, Uint64 key, double *corner);

/* What grows in cell 'key' (any layer: a FULL or ITEMS key gives the wood
 * cell's plants, a THIN key every wood cell's in it, a COVER key its grass
 * and stones), written into 'out' (room for 'max'); its origin (the cell's
 * middle at the sea's radius, planet frame) into '*origin'. 'keep' (0..1]
 * keeps that share of the trees and hedges (by each one's hash, so a
 * smaller share keeps a subset) and nothing else; 1 keeps everything.
 * Items past 'max' are counted into '*dropped' (may be NULL). PURE: reads
 * only its arguments and what the desc's callbacks read; the same key gives
 * the same bytes on every machine and thread. Returns the items written. */
int flora3_place(const Flora3Desc *desc, Uint64 key, float keep, Flora3Item *out, int max, DVec3 *origin, int *dropped);

/* The share of a copy left out at 'distance' when it fades out past 'edge'
 * over 'band' metres: 0 up to 'edge', rising to 1 at edge + band. Pure. */
float flora3_fade(float distance, float edge, float band);

/* The copies of one plant a (scaled) distance asks for, into 'out' (room
 * for 2), and how many (0..2): within levels.near the NEAR mesh; across a
 * band beyond it the MID mesh solid and the NEAR one fading in over it;
 * then MID alone; across a band beyond levels.items MID fading out. Pure. */
int flora3_item_looks(float distance, const Flora3Levels *lv, Flora3Look out[2]);

/* Where 'dir' (length 1, planet frame) is in the fields 'fl' of a planet of
 * 'radius' metres, into '*out'; false outside the ring of fields (or with
 * none). Pure: the plots, crops and hedges are the fields' seed's. */
bool flora3_field_at(const Flora3Fields *fl, double radius, DVec3 dir, Flora3Field *out);

/* The colour of crop 'crop' (0 .. FLORA3_FIELD_CROPS - 1: wheat, barley,
 * pasture, hay, rapeseed, ploughed earth). */
Color flora3_crop_color(int crop);

/* Fields of 'size' metres round 'centre' from 'inner' to 'outer' metres,
 * hedges every 2.2 m with 12 % gaps and one place in 14 a tree, from 'seed'. */
Flora3Fields flora3_fields(DVec3 centre, double inner, double outer, float size, Uint64 seed);

/* ---- A rule from a planet's surface ------------------------------------------------ */

/* The numbers of flora3_surface_rule (a value; the surface BORROWED: it
 * must outlive every Flora3 and job that reads this rule, and not change). */
typedef struct Flora3SurfaceRule {
    const PlanetSurface3 *surface;   /* BORROWED: the ground */
    Uint64 seed;                     /* the woods' noise */
    float  wood_cover;               /* about the share of green land under woods, 0..1 */
    float  wood_size;                /* metres across a typical wood */
    float  wood_density;             /* the share of a wood's spots with a tree */
    float  open_trees;               /* the share of open ground's spots with a tree */
    float  bushes;                   /* the share of spots with a bush at a wood's edge */
    float  tree_line;                /* height over the relief above which no tree grows (at the equator) */
    float  max_slope;                /* rise over run past which no tree grows */
    float  rock_slope;               /* rise over run where rocks begin */
    float  detail;                   /* metres: the finest ground detail read (the ground's octaves) */
} Flora3SurfaceRule;

/* The rule for 's': woods over about 40 % of the green land, 900 m across,
 * 45 % of their spots a tree, 1.2 % in the open, bushes at the woods'
 * edges; trees up to half the relief, on slopes under 0.7; rocks from 0.35. */
Flora3SurfaceRule flora3_surface_rule_default(const PlanetSurface3 *s, Uint64 seed);

/* A Flora3Rule ('ctx' a const Flora3SurfaceRule): nothing in the sea, on
 * sand (planet_surface3_sand; palms stand behind a warm beach), on snow or steep rock; woods in clumps
 * from noise on gentle green ground, fewer and more conifers higher and
 * towards the poles, birches between; bushes at the woods' edges; rocks on
 * steep and high ground and a few boulders anywhere; grass on green land. */
void flora3_surface_rule(const void *ctx, DVec3 dir, Flora3Here *out);

/* A Flora3Ground ('ctx' a const Flora3SurfaceRule): the surface's ground
 * radius at the rule's detail. */
double flora3_surface_ground(const void *ctx, DVec3 dir);

/* Colours a planet's ground sample to match the flora (for a Planet3Surface
 * that calls planet_surface3_sample first): darker under the woods, the
 * crops in the fields ('fields' may be NULL) with their hedges' lines. Only
 * green land changes. Pure: the planet's jobs may call it. */
void flora3_tint(const Flora3SurfaceRule *rule, const Flora3Fields *fields, DVec3 dir, Planet3Sample *s);
