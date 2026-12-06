/* =============================================================================
 * render3d/town3d_internal.h: what the files of render3d/town3d.h share and
 * a game never calls
 *
 * The town's files: town3d.c (making and releasing a town, placing it,
 * drawing it), town3d_join.c (the join: plan lots to buildings),
 * town3d_ground.c (a chunk's ground mesh, the kerb corners at the
 * junctions, the furniture's places), town3d_build.c (the jobs: a chunk's
 * ground and FAR mesh, one building's NEAR or MID mesh; the furniture's
 * meshes), town3d_lod.c (the update: levels, pools, jobs, lamps lit) and
 * town3d_solids.c (the solids: heights and rays, which needs none of this).
 *
 * THE WORK AREA (Town3Work) is allocated once by town3_init and freed by
 * town3_release: the jobs, their output buffers (a NEAR job's holds a whole
 * NEAR budget, 2.4 MB) and the update's scratch lists. A job's fields are
 * written by the owner while the job is FREE, read and written by the one
 * worker that runs it, and read by the owner again once the queue says DONE
 * (core/jobs.h: the atomic state is the fence between them).
 * ============================================================================= */
#pragma once

#include "render3d/town3d.h"

/* A chunk's state (Town3Chunk.state). */
enum { TOWN3_CLOSED, TOWN3_OPENING, TOWN3_OPEN };

/* The two pools, as indices of Town3Place.slot and .ready. */
enum { TOWN3_POOL_NEAR, TOWN3_POOL_MID, TOWN3_POOLS };

/* Where a job of the town's stands (planet3d.c's pattern). */
enum { TOWN3_JOB_FREE, TOWN3_JOB_QUEUED, TOWN3_JOB_READY };

/* The ground's heights above the town's ground, metres: lots, carriageways,
 * pavements and the kerbs' tops, the road markings. */
#define TOWN3_LOT_Y      0.02f
#define TOWN3_ROAD_Y     0.04f
#define TOWN3_MARK_Y     0.05f
#define TOWN3_PAVEMENT_Y 0.15f

/* One building's NEAR or MID mesh being built. Everything the worker
 * reads is copied in (the lot, its middle, the drop), so it touches nothing
 * the owner changes meanwhile. */
typedef struct Town3Job {
    int           state;      /* TOWN3_JOB_ */
    int           slot;       /* its queue slot while QUEUED (-1: none) */
    int           building;
    int           pool;       /* TOWN3_POOL_NEAR or _MID */
    Uint32        stamp;      /* the building's stamp when it was added */
    Building3Lot  lot;        /* in: copied */
    float         cx, cz, drop;
    Depth3Vertex *out;        /* BORROWED: its buffer in the work area */
    int           capacity;
    int           count;      /* out: vertices written */
    Building3Spec spec;       /* the worker's scratch */
} Town3Job;

/* One chunk's ground and FAR mesh being built (in town3_init only). */
typedef struct Town3ChunkJob {
    int             state;
    int             slot;
    int             chunk;
    Town3          *town;     /* BORROWED: the job reads the join and the order and writes its own
                               * chunk's and buildings' entries, which nothing else touches meanwhile */
    const CityPlan *plan;     /* BORROWED: only read */
    const struct Town3Corners *corners;   /* BORROWED: the kerb corners (only read) */
    Depth3Vertex   *ground, *far;         /* BORROWED: buffers of TOWN3_CHUNK_VERTICES */
    int             ground_count, far_count;
    int             dropped;  /* vertices left out (a chunk over TOWN3_CHUNK_VERTICES) */
    Building3Spec   spec;
} Town3ChunkJob;

/* A road's end at a junction, for sorting the ends round it. */
typedef struct Town3End {
    int   junction;
    float angle;      /* a pseudo-angle (town3d_ground.c) */
    int   road, end;  /* end 0: the road's junction a; 1: its b */
} Town3End;

/* The ground's shared tables, worked out once by town3_corners (in
 * town3_init's temporary allocation; only read by the chunks' jobs). */
typedef struct Town3Corners {
    /* Where each road's pavements end at its two junctions: metres along
     * the road from the junction, out of it (negative: before it), for the
     * side on the left and on the right of the way out. */
    float    trim[CITYPLAN_MAX_ROADS][2][2];   /* [road][end a, b][left, right] */
    int      lot_chunk[CITYPLAN_MAX_LOTS];     /* the chunk each lot's middle is in */
    int      road_chunk[CITYPLAN_MAX_ROADS];   /* ... and each road's */
    Town3End ends[2 * CITYPLAN_MAX_ROADS];     /* town3_corners' scratch */
} Town3Corners;

/* A thing with a distance, for sorting (the update's lists). */
typedef struct Town3Key {
    float key;
    int   id;
} Town3Key;

/* The work area. */
typedef struct Town3Work {
    Town3Job     jobs[TOWN3_NEAR_JOBS + TOWN3_MID_JOBS];   /* NEAR jobs first, then MID */
    Depth3Vertex near_out[TOWN3_NEAR_JOBS][BUILDING3_NEAR_BUDGET];
    Depth3Vertex mid_out[TOWN3_MID_JOBS][BUILDING3_MID_BUDGET];
    Town3Key     keys[TOWN3_MAX_BUILDINGS];                /* the update's sorting */
    float        lit_distance[TOWN3_MAX_LAMPS];            /* the lamps lit, their distances (a heap) */
} Town3Work;

/* ---- town3d_ground.c ------------------------------------------------------------ */

/* Writes triangles into a caller's array, round a middle (cx, cz) and drawn
 * down by the drop: the vertices of one mesh. BORROWS 'out'. */
typedef struct Town3Writer {
    Depth3Vertex *out;
    int   capacity, count, dropped;   /* room; written; left out for want of room */
    float cx, cz, drop;
    float material;                   /* the material code the next triangles get */
} Town3Writer;

/* A triangle (a, b, c anticlockwise seen from the side 'normal' points to),
 * of colour 'c' (the town's frame; the writer moves and drops it). */
void town3_tri(Town3Writer *w, Vec3 a, Vec3 b, Vec3 c, Vec3 normal, Color color);

/* A four-cornered face (two triangles). */
void town3_quad(Town3Writer *w, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 normal, Color color);

/* The drop at (x, z): (x^2 + z^2) / (2 r), 0 when r is 0. */
static inline float town3_drop_at(float r, float x, float z)
{
    return r > 0.0f ? (x * x + z * z) / (2.0f * r) : 0.0f;
}

/* Works out every road end's pavement corners and the chunk of every lot
 * and road of 'plan' for town 't' (its grid made) (out: 'c'). Pure. */
void town3_corners(const Town3 *t, const CityPlan *plan, struct Town3Corners *c);

/* The pavement's run along road 'r' (metres from its junction a): s0 .. s1
 * on its left (side 0) or right (side 1). */
void town3_pavement_run(const CityPlan *plan, const struct Town3Corners *c, int r, int side, float *s0, float *s1);

/* Writes chunk 'chunk' of 't''s ground (its lots and roads, those whose
 * middle is in it) into 'out' (room for 'capacity'), round the chunk's
 * middle and drawn down by 'drop'. Returns the vertices written; '*dropped'
 * grows by those left out. Pure. */
int town3_ground_chunk(const Town3 *t, const CityPlan *plan, const struct Town3Corners *c, int chunk, Depth3Vertex *out,
                       int capacity, int *dropped);

/* Places the lamps and trees of 'plan' into 't' (chunk by chunk). Pure. */
void town3_place_furniture(Town3 *t, const CityPlan *plan, const struct Town3Corners *c);

/* The chunk point (x, z) falls in (clamped to the grid). */
int town3_chunk_at(const Town3 *t, float x, float z);

/* ---- town3d_build.c ---------------------------------------------------------------- */

/* The job function for a Town3Job (a building's NEAR or MID mesh). */
void town3_building_job(void *data, int worker);

/* The job function for a Town3ChunkJob. */
void town3_chunk_job(void *data, int worker);

/* Makes the lamp's and the trees' meshes on 'd', drawn through 'collect'
 * (the caller's collecting pass, BORROWED) into 'scratch' (room for
 * 'capacity' vertices, BORROWED). False when the GPU refused. */
bool town3_make_furniture_meshes(Town3 *t, Depth3 *d, Depth3 *collect, Depth3Vertex *scratch, int capacity);

/* ---- town3d_lod.c --------------------------------------------------------------------- */

/* The room of class 'c' of a pool (TOWN3_POOL_NEAR or _MID), vertices. */
int town3_class_room(int pool, int c);

/* How many slots of class 'c' a pool of 'slots' has. */
int town3_class_slots(int pool, int slots, int c);

/* The smallest class of 'pool' that holds 'vertices' (TOWN3_CLASSES - 1 for more). */
int town3_class_of(int pool, int vertices);

/* Takes every job of the town's out of the queue (planet3d.c's take_jobs_back). */
void town3_take_jobs_back(Town3 *t);
