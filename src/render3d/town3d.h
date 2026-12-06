/* =============================================================================
 * render3d/town3d.h: a whole town drawn in the lit pass, with levels of detail
 *
 * WHAT. A town's PLAN (systems/cityplan.h: its roads, blocks and lots, each
 * lot with a use) turned into something to look at from 25 km up down to a
 * pavement: the ground (lots coloured by use, carriageways, raised kerbs,
 * pavements, centre lines on the main roads, the paved square), a BUILDING
 * on every lot that has one (render3d/building3d.h: houses, terraces, shops,
 * flats, offices, civic buildings, works), street lamps that light the
 * streets by night and trees along the residential streets and in the
 * parks. Built once from the plan; each frame only chooses what is drawn.
 *
 * 1. THE JOIN (town3_join, pure: no GPU, the same plan gives the same bytes).
 *    Each plan lot with a building becomes a Building3Lot, its front edge
 *    the lot's corners[0] -> [1], its seed the lot's. Lots whose walls touch
 *    (CityLot.attached) are joined as real ones are built: the two halves of
 *    a semi-detached pair become ONE lot planned as a SEMI (a mirrored pair
 *    under one roof); a run of terraced lots along one road becomes one ROW
 *    (or a few, at most TOWN3_ROW_LOTS houses each); a run of attached shops
 *    becomes a PARADE (at most TOWN3_PARADE_LOTS). A church, a hall and a
 *    school are CIVIC with their kind kept (Building3Lot.civic). Parks, the
 *    square, car parks and allotments get no building. An edge a lot shares
 *    with another lot is fenced by the one with the lower number only
 *    (Building3Lot.shared_edges), so no fence is doubled.
 *
 * 2. CHUNKS. The town is cut into square CHUNKS (Town3Desc.chunk metres a
 *    side). Each chunk has two meshes made ONCE, in town3_init: its GROUND,
 *    and the FAR level of all its buildings merged into one mesh (one draw
 *    for a hundred buildings seen from afar). Making them is CPU work, so
 *    each chunk is a job on the caller's queue (core/jobs.h); town3_init
 *    waits for its own jobs and uploads them.
 *
 * 3. LEVELS OF DETAIL, by distance (town3_level_choose: pure, with
 *    HYSTERESIS, so a building at the boundary does not flicker between two
 *    levels). A chunk farther than levels.mid is drawn as its merged FAR
 *    mesh. A nearer one OPENS: each of its buildings gets a MID mesh of its
 *    own, in a fixed POOL of meshes (Town3Desc.mid_slots), and the nearest
 *    buildings (nearer than levels.near) a NEAR one from a second pool
 *    (near_slots). Those meshes are built as JOBS and uploaded a few a frame
 *    (Town3Desc.upload_vertices), so moving the eye never stalls a frame.
 *    A building is drawn at exactly ONE level at a time and never vanishes:
 *    a chunk keeps drawing its merged FAR mesh until EVERY one of its
 *    buildings has its MID mesh, then switches all at once; a building keeps
 *    its MID mesh until its NEAR one is on the GPU. When the pools cannot
 *    hold everything near, the nearest chunks and buildings win; the rest
 *    stay at the coarser level they have.
 *
 * 4. STREET FURNITURE: lamp posts along the roads (both sides of the main
 *    roads, alternate sides elsewhere) and trees along the residential
 *    streets and scattered in the parks, placed from the plan's seeds. Each
 *    is a copy of one of a few meshes made once (render3d/props3d.h), drawn
 *    within Town3Desc.furniture metres of the eye. By night (town3_draw's
 *    'night') the lamps' heads glow and the nearest Town3Desc.lights of
 *    them light the street (depth3_add_light, render3d/depth3d_lights.h).
 *
 * 5. PLACEMENT. The town's own frame: x east, y up, z north, metres, its
 *    centre at the origin and its ground at y = 0 (the plan's x and y are
 *    this frame's x and z). The caller says where that frame is in the world
 *    each frame (town3_place: an origin and a turn about y, as
 *    depth3_instance turns), so a game drawing camera-relative moves the
 *    origin, not the town. An optional DROP (Town3Desc.drop: a planet's
 *    radius) draws every point down by (x^2 + z^2) / (2 drop), so a flat
 *    town lies on a sphere's curve. The eye town3_update is given is in the
 *    town's frame (town3_to_town turns a world point into it).
 *
 * 6. SOLIDS (render3d/town3d_solids.c: pure, no GPU). What a camera or a ray
 *    must not pass through: each building's MASSES as boxes whose tops are
 *    cut by their roofs' slopes (a gable, a hip, a mansard: building3d.h's
 *    roof shapes, ridge for ridge), and its tall things (chimneys, roof
 *    plant, stacks, tanks, silos) as boxes, in a grid of cells.
 *    town3_height_at gives the highest point at a place (a roof's ridge
 *    over the ridge, the ground's 0 in a street); town3_ray the first solid
 *    face a ray meets. A town makes its own (Town3.solids); a game's rules
 *    with no GPU make them from a join alone (town3_solids_make), the same
 *    bytes either way. A camera keeps clear of them through
 *    town3_solids_height's SPREAD: a smooth cover over the buildings, never
 *    below them (render3d/planet_cam3d.h's obstacles).
 *
 * THE SAME ON EVERY MACHINE: the join, the chunks' meshes and every
 * building's meshes are pure functions of the plan and the desc. WHICH
 * buildings are at which level on a given frame is not, with worker
 * threads (a fast machine gets its NEAR meshes a frame or two sooner):
 * detail of the picture, never world state. With no queue, or one of 0
 * workers, everything is the same on every run.
 *
 * OWNERSHIP AND LIFETIMES. The Town3 is the caller's and big (about 4 MB of
 * fixed arrays: a static, never on the stack). town3_init also allocates,
 * ONCE, a work area for its jobs (their output buffers, about 33 MB), for
 * the call only a scratch area (about 55 MB: the chunks' jobs' buffers),
 * and the meshes (the pools' rooms are made at their full size then, so an
 * update allocates nothing): with the default 96 NEAR and 512 MID slots
 * the rooms hold about 1.8 million vertices (86 MB on the GPU, and as much
 * again in the meshes' CPU copies), a town of 2000 lots' ground and FAR
 * meshes about 0.2 million; and its SOLIDS (Town3.solids: about 70 bytes a
 * solid, some 0.3 MB for 2000 buildings). town3_release frees them all and must come
 * before the Depth3 is shut down. The plan is only READ during town3_init
 * (the town keeps what it needs). The job queue is BORROWED: it must
 * outlive the town (release the town, THEN shut the queue down);
 * town3_release takes the town's own jobs out of it first. A Town3 is
 * used from ONE thread, the queue's owner.
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) every mesh is a
 * CPU copy, so the tests make, update and draw a town with no GPU.
 *
 * Example (from labs/game/lab_town.c):
 *     static CityPlan g_plan;                       // about 4 MB: static
 *     static Town3 g_town;                          // about 4 MB: static
 *     ...
 *     Town3Desc desc = town3_desc_default();
 *     desc.jobs = &g_jobs;                          // borrowed: shut down after town3_release
 *     if (!town3_init(&g_town, d, &g_plan, &desc)) return;
 *     ...
 *     town3_update(&g_town, d, town3_to_town(&g_town, scene->eye), scene->view.forward, pixels);
 *     town3_draw(&g_town, d, s->night ? 1.0f : 0.0f);   // between depth3_begin and depth3_end_casters
 *     ...
 *     town3_release(&g_town);                       // before the queue and the pass go
 *
 * Example (from labs/game/lab_town_camera.c: the solids alone, for a camera's rules):
 *     (void)town3_join(&g_plan, &g_join);
 *     if (!town3_solids_make(&g_solids, &g_join)) return;
 *     ...
 *     return (double)town3_solids_height(&g_solids, (float)x, (float)z, (float)spread);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "render3d/building3d.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "systems/cityplan.h"

/* The fixed sizes. */
enum {
    TOWN3_MAX_BUILDINGS  = CITYPLAN_MAX_LOTS,   /* buildings: at most one a lot */
    TOWN3_MAX_CHUNKS     = 1024,                /* chunks (a 5 km city in 200 m chunks is 625) */
    TOWN3_MAX_LAMPS      = 8192,
    TOWN3_MAX_TREES      = 16384,
    TOWN3_ROW_LOTS       = 8,                   /* terraced houses in one row at most */
    TOWN3_PARADE_LOTS    = 4,                   /* shops in one parade at most */
    TOWN3_MAX_NEAR_SLOTS = 256,                 /* the most Town3Desc.near_slots may be */
    TOWN3_MAX_MID_SLOTS  = 2048,                /* the most Town3Desc.mid_slots may be */
    TOWN3_NEAR_JOBS      = 8,                   /* NEAR meshes being built at once */
    TOWN3_MID_JOBS       = 24,                  /* MID meshes being built at once */
    TOWN3_CHUNK_VERTICES = 131072,              /* the most vertices of one chunk's ground, and of its FAR mesh */
    TOWN3_CLASSES        = 3,                   /* a pool's rooms come in three sizes */
    TOWN3_TREE_KINDS     = 4,                   /* tree meshes (two broadleaves, a small one, a pine) */
};

/* The pixels a radian spans that the level distances are given for: a
 * 1920-pixel-wide picture 1.5 radians across, about. A narrower view (more
 * pixels a radian) sees things bigger, so its distances grow in proportion. */
#define TOWN3_REFERENCE_PIXELS 1000.0f

/* Where the levels change, metres from the eye (at TOWN3_REFERENCE_PIXELS). */
typedef struct Town3Levels {
    float near;         /* a building nearer than this is drawn at NEAR */
    float mid;          /* a chunk nearer than this opens: its buildings at MID (or NEAR); farther, FAR */
    float hysteresis;   /* a share: a level is left only this much past its distance (0.15: 15 %) */
} Town3Levels;

/* How to make a town (start from town3_desc_default and change what matters). */
typedef struct Town3Desc {
    Jobs       *jobs;              /* BORROWED: the queue the meshes are built on (NULL: built inside the calls) */
    Vec3        origin;            /* where the town's centre is in the world (town3_place moves it) */
    float       yaw;               /* its turn about y (0: its north is the world's +z; as depth3_instance) */
    float       drop;              /* a planet's radius, metres: points drawn down by (x^2+z^2)/(2 drop); 0: flat */
    Town3Levels levels;
    float       chunk;             /* metres a side of a chunk (50 .. 1000) */
    int         near_slots;        /* NEAR meshes kept at once (1 .. TOWN3_MAX_NEAR_SLOTS) */
    int         mid_slots;         /* MID meshes kept at once (1 .. TOWN3_MAX_MID_SLOTS) */
    int         upload_vertices;   /* vertices handed to the GPU in one update, at most (one mesh always may go) */
    int         lights;            /* lamps lit by night, the nearest (0 .. DEPTH3_MAX_FRAME_LIGHTS) */
    float       furniture;         /* metres from the eye within which lamps and trees are drawn */
} Town3Desc;

/* One building of the join: what building3_plan is given, and the plan's
 * lots it stands on. A value. */
typedef struct Town3Building {
    Building3Lot lot;          /* in the town's frame (x east, z north), its ground at 0 */
    CityLotUse   use;          /* its lots' use in the plan */
    int          first_lot;    /* its plan lots: Town3Join.lots[first_lot .. first_lot + lot_count) */
    int          lot_count;    /* 1, 2 for a semi-detached pair, up to TOWN3_ROW_LOTS for a row */
} Town3Building;

/* The join's output (town3_join): every building of a plan. A value with
 * no pointers (about 2 MB: static, or inside a Town3). */
typedef struct Town3Join {
    int           building_count;
    Town3Building buildings[TOWN3_MAX_BUILDINGS];
    int           lot_count;                   /* entries of 'lots' used */
    int           lots[CITYPLAN_MAX_LOTS];     /* plan lot numbers, building after building */
    int           lot_building[CITYPLAN_MAX_LOTS];   /* the building each plan lot is part of (-1: none) */
    int           next[CITYPLAN_MAX_LOTS];     /* the join's scratch: the lot beyond each one's END wall (-1) */
    Uint8         has_prev[CITYPLAN_MAX_LOTS]; /* ... and whether a lot is some lot's 'next' */
    int           chain[CITYPLAN_MAX_LOTS];    /* ... and one chain of lots */
} Town3Join;

/* What happened in the last update and what the next draw draws. */
typedef struct Town3Stats {
    int buildings;                          /* in the town */
    int at_level[BUILDING3_LEVEL_COUNT];    /* buildings drawn at NEAR, MID and FAR */
    int chunks, chunks_open;                /* chunks; those drawn building by building */
    int triangles;                          /* about how many the draw hands the pass (before its culling) */
    int jobs_pending;                       /* the town's jobs queued, running, or done and not yet uploaded */
    int uploaded;                           /* meshes handed to the GPU in the last update */
    int near_used, mid_used;                /* pool slots holding (or waiting for) a building's mesh */
    int furniture;                          /* lamps and trees drawn */
    int lamps_lit;                          /* lamps lighting the street (by night) */
} Town3Stats;

/* ---- The town's own state: read it, change it only through the calls ---------- */

/* A chunk: its meshes and where it is. */
typedef struct Town3Chunk {
    Depth3Mesh ground;            /* OWNED: its ground, made once (zeroed: none) */
    Depth3Mesh far;               /* OWNED: its buildings at FAR, merged, made once (zeroed: none) */
    float      cx, cz;            /* its middle, the town's frame: its meshes' origin */
    Vec3       lo, hi;            /* the box round everything in it, the town's frame */
    int        first, count;      /* its buildings: Town3.order[first .. first + count) */
    int        lamp_first, lamp_count, tree_first, tree_count;   /* its furniture in Town3.lamps, .trees */
    int        need[TOWN3_CLASSES];   /* its buildings' MID meshes by the smallest room class that holds them */
    int        state;             /* closed, opening or open (town3d_internal.h) */
    int        missing;           /* opening: its buildings still without a MID mesh */
    float      distance;          /* from the eye at the last update, scaled to the reference */
} Town3Chunk;

/* What the town knows of one building besides its lot. */
typedef struct Town3Place {
    float  cx, cz;                /* its middle, the town's frame: its own meshes' origin */
    float  radius, top;           /* the circle round its footprint; its highest point above the ground */
    int    chunk;
    int    size[BUILDING3_LEVEL_COUNT];   /* the vertices of its mesh at each level (worked out once) */
    int    slot[2];               /* its NEAR and MID pool slots (-1: none) */
    bool   ready[2];              /* ... and whether that slot holds its mesh yet */
    bool   in_job[2];             /* a job is building its NEAR or MID mesh */
    Uint32 stamp;                 /* changed whenever a slot is taken from it: a late job's result is dropped */
    float  distance;              /* from the eye at the last update, scaled */
} Town3Place;

/* A slot of a pool: a mesh made once with room for 'room' vertices. */
typedef struct Town3Slot {
    Depth3Mesh mesh;              /* OWNED: refilled whenever the slot is given to another building */
    int        room;              /* vertices it holds at most (its size class) */
    int        building;          /* the building it is given to, -1: free */
} Town3Slot;

/* A lamp post or a tree, the town's frame. */
typedef struct Town3Thing {
    float x, z;                   /* its foot, the town's frame */
    float dx, dz;                 /* the way its mesh's +z faces (length 1): a turn kept without trigonometry */
    float scale;                  /* its size, 1: as made */
    int   kind;                   /* a tree's mesh, 0 .. TOWN3_TREE_KINDS - 1 (a lamp: 0) */
    int   chunk;                  /* the chunk it stands in */
} Town3Thing;

/* ---- The solids (section 6) ------------------------------------------------------ */

/* The most solids one building has: its masses and a few tall features. */
enum { TOWN3_SOLIDS_PER_BUILDING = BUILDING3_MAX_MASSES + 8 };

/* One solid: a box on a footprint in its building's frame (building3d.h: u
 * along the street, w back from it), its top cut by up to four roof
 * slopes, each rising from 'eaves' at a wall: the height over (u, w) inside
 * the footprint is min(top, eaves + slope_u * (u - u0), eaves + slope_u *
 * (u1 - u), and the same in w); a slope of 0 is no slope. A value, in the
 * town's frame (x east, z north, y up from the town's ground). */
typedef struct Town3Solid {
    float ox, oz;             /* the building frame's origin, the town's frame */
    float ux, uz, wx, wz;     /* its u and w directions (length 1, at right angles) */
    float u0, u1, w0, w1;     /* the footprint in that frame (u0 &lt; u1, w0 &lt; w1) */
    float base, eaves, top;   /* metres up: its floor, where its slopes start, its highest point */
    float slope_u, slope_w;   /* the roof's rise a metre in from the walls at u0 and u1, w0 and w1 */
    float cx, cz, radius;     /* the circle round the footprint, the town's frame (a quick test) */
    int   building;           /* the join's building it is part of */
} Town3Solid;

/* A town's solids and the grid that finds them. Caller-owned (zeroed: none);
 * the arrays are OWNED, allocated once by town3_solids_make and freed by
 * town3_solids_release. Read it; change it only through the calls. */
typedef struct Town3Solids {
    int         count;            /* solids, building after building */
    Town3Solid *solids;           /* OWNED: 'count' of them */
    float       top;              /* the highest top of all, metres (0: none) */
    float       grid_x, grid_z;   /* the grid's south-west corner, the town's frame */
    float       cell;             /* a cell's side, metres */
    int         cells_x, cells_z;
    int        *cell_first;       /* OWNED: cells_x * cells_z + 1 entries: cell c's solids are */
    int        *index;            /*   index[cell_first[c] .. cell_first[c + 1]) (OWNED: solid numbers) */
    float      *cell_top;         /* OWNED: the highest top in each cell */
} Town3Solids;

/* Where a ray met a solid (a value). */
typedef struct Town3Hit {
    float t;          /* metres along the ray from its origin */
    Vec3  point;      /* the town's frame */
    Vec3  normal;     /* the face's outward normal (length 1); a ray starting inside: -dir */
    int   building;   /* the join's building */
    int   solid;      /* its number in Town3Solids.solids */
} Town3Hit;

struct Town3Work;   /* the jobs' work area (town3d_internal.h): allocated by town3_init */

/* A town. Caller-owned (a static), zeroed = not made; its fields are the
 * town's own: read them, change them through the calls. */
typedef struct Town3 {
    bool        made;
    Town3Desc   desc;
    Town3Join   join;                                 /* the buildings */
    Town3Place  place[TOWN3_MAX_BUILDINGS];           /* ... and what the town knows of each */
    int         order[TOWN3_MAX_BUILDINGS];           /* building numbers, chunk by chunk */
    int         chunk_count, chunks_x, chunks_z;
    float       grid_x, grid_z;                       /* the south-west corner of chunk (0, 0) */
    Town3Chunk  chunks[TOWN3_MAX_CHUNKS];
    int         lamp_count, tree_count;
    Town3Thing  lamps[TOWN3_MAX_LAMPS];               /* chunk by chunk */
    Town3Thing  trees[TOWN3_MAX_TREES];               /* chunk by chunk */
    Depth3Mesh  lamp_mesh;                            /* OWNED: one lamp post, round its foot */
    Depth3Mesh  tree_mesh[TOWN3_TREE_KINDS][2];       /* OWNED: the trees round their feet, full and low */
    Depth3Light lamp_light;                           /* a lamp's light, its place from the post's foot (yaw 0) */
    Town3Slot   near[TOWN3_MAX_NEAR_SLOTS];           /* the pools (desc.near_slots, desc.mid_slots used) */
    Town3Slot   mid[TOWN3_MAX_MID_SLOTS];
    Vec3        axis_x, axis_z;                       /* where the town's x and z point in the world (town3_place) */
    Vec3        eye;                                  /* the last update's, the town's frame */
    float       scale;                                /* the last update's: TOWN3_REFERENCE_PIXELS / its pixels a radian */
    int         lit[TOWN3_MAX_LAMPS];                 /* the lamps the draw lights, nearest first */
    int         lit_count;
    Uint32      frame;                                /* updates so far */
    Town3Stats  stats;
    Town3Solids solids;                               /* OWNED: what a camera or a ray must not pass through */
    struct Town3Work *work;                           /* OWNED: the jobs and their buffers */
} Town3;

/* The engine's town: chunks of 200 m; NEAR within 110 m, MID within 380 m,
 * 15 % hysteresis; 96 NEAR and 512 MID slots; 98,304 vertices uploaded an
 * update; 192 lamps lit; furniture within 700 m; flat, at the origin,
 * unturned, no queue. */
Town3Desc town3_desc_default(void);

/* Makes the town from 'plan' (only read, during the call) on pass 'd'
 * (borrowed for the call: the meshes keep its device). Joins the lots,
 * places the furniture, builds every chunk's ground and FAR meshes (as jobs
 * on desc->jobs, waited for) and makes the pools' meshes. Allocates, once.
 * False (logged; 't' left zeroed): bad arguments, more chunks than
 * TOWN3_MAX_CHUNKS, no memory, or the GPU refused. */
bool town3_init(Town3 *t, Depth3 *d, const CityPlan *plan, const Town3Desc *desc);

/* Moves the town: its centre to 'origin', turned 'yaw' about y. Cheap. */
void town3_place(Town3 *t, Vec3 origin, float yaw);

/* A world point in the town's frame (undoes town3_place; not the drop). */
Vec3 town3_to_town(const Town3 *t, Vec3 world);

/* A point of the town's frame in the world, drawn down by the drop. */
Vec3 town3_to_world(const Town3 *t, Vec3 town);

/* Once a frame, before town3_draw: chooses each chunk's and building's
 * level for 'eye' (the town's frame) looking along 'forward' (the world's
 * way, turned into the town's here; what is ahead is built first) with
 * 'pixels' pixels a radian (0: TOWN3_REFERENCE_PIXELS); takes the finished
 * jobs, hands at most desc.upload_vertices of them to the GPU (refilling
 * pool meshes on 'd'), and adds the jobs now needed. Allocates nothing. */
void town3_update(Town3 *t, Depth3 *d, Vec3 eye, Vec3 forward, float pixels);

/* Draws the town as the last update chose, between depth3_begin and
 * depth3_end (before depth3_end_casters: it casts shadows). 'night' 0..1:
 * the lamps' heads glow and the chosen lamps light the street that much
 * (0: neither). The windows' night glow is the scene's (the sun's) doing. */
void town3_draw(const Town3 *t, Depth3 *d, float night);

/* Takes the town's jobs out of the queue (waiting ones cancelled, running
 * ones waited for), frees its meshes and work area and zeroes 't'. Safe on
 * a zeroed town, and twice. Before the Depth3 and the queue go. */
void town3_release(Town3 *t);

/* The level a building (or a chunk) at 'distance' metres (scaled to the
 * reference) is drawn at, when it is drawn at 'current' now: a finer level
 * is taken as soon as the distance is under its boundary, a coarser one only
 * once it is past the boundary by the hysteresis. Pure. */
Building3Level town3_level_choose(Building3Level current, float distance, const Town3Levels *levels);

/* THE JOIN: every building of 'plan' into 'out' (written whole), as section
 * 1 above says. Returns the buildings. Pure. */
int town3_join(const CityPlan *plan, Town3Join *out);

/* The building use a plan lot's use maps to (*civic: the civic kind, 0 for
 * the rest); false for the uses with no building. Pure. */
bool town3_building_use(CityLotUse use, Building3Use *out, Building3Civic *civic);

/* ---- The solids (section 6) ----------------------------------------------------- */

/* The solids of a planned building ('spec', only read): its masses with
 * their roofs, then its chimneys, roof plant, stacks, tanks and silos, at
 * most 'room' (TOWN3_SOLIDS_PER_BUILDING holds them all), each marked as
 * building 'building'. Writes 'out' (the caller's); returns how many. Pure. */
int town3_solids_of(const Building3Spec *spec, int building, Town3Solid *out, int room);

/* Makes the solids of every building of 'join' (only read during the call:
 * each building is planned again) into 's' (zeroed first), and its grid.
 * Allocates, once. Pure: the same join gives the same bytes. False (logged;
 * 's' left zeroed) when there is no memory. */
bool town3_solids_make(Town3Solids *s, const Town3Join *join);

/* Frees the solids' arrays and zeroes 's'. Safe on a zeroed one, and twice. */
void town3_solids_release(Town3Solids *s);

/* The highest point of the solids over (x, z) of the town's frame, metres
 * above its ground (0: nothing there). 'spread' 0: exactly what stands
 * there (a roof's slope where it slopes). Above 0, a smooth COVER: each
 * solid counts beside its footprint too, its top less 1 / spread metres a
 * metre away from it, and over its footprint its whole top; never below
 * the exact height, it changes by at most 1 / spread metres a metre. Pure;
 * allocates nothing. */
float town3_solids_height(const Town3Solids *s, float x, float z, float spread);

/* The first solid the ray from 'origin' along 'dir' (any length but 0; the
 * town's frame) meets within 'length' metres: true and '*hit' (the
 * caller's) set, or false. A ray starting inside a solid hits at t = 0.
 * Walks the grid's cells along the ray. Pure; allocates nothing. */
bool town3_solids_ray(const Town3Solids *s, Vec3 origin, Vec3 dir, float length, Town3Hit *hit);

/* The town's highest point over (x, z) of its frame: town3_solids_height
 * of its own solids, exactly (spread 0). */
float town3_height_at(const Town3 *t, float x, float z);

/* The first of the town's solids the ray meets: town3_solids_ray of its own. */
bool town3_ray(const Town3 *t, Vec3 origin, Vec3 dir, float length, Town3Hit *hit);
