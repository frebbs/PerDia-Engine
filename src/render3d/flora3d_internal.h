/* =============================================================================
 * render3d/flora3d_internal.h: what the flora's files share and no game sees
 * (render3d/flora3d.h is the public side)
 *
 * The cube's faces and the cells' keys, the spots' hashes, the fields'
 * local frame, the cells' states, the jobs and the work area. Included by
 * flora3d.c (making, streaming), flora3d_place.c (where things grow),
 * flora3d_rule.c (the surface rule, the fields, the tint), flora3d_mesh.c
 * (the species' shapes and the far crowns) and flora3d_draw.c, and by
 * tests/test_flora3d.c to check the states. Nothing here allocates.
 * ============================================================================= */
#pragma once

#include "render3d/flora3d.h"

/* A cell record's state (Flora3Cell.state). */
enum Flora3CellState {
    FLORA3_CELL_BUILDING = 1,   /* its job is queued or running */
    FLORA3_CELL_READY,          /* built: its items in its slot, or its far trees in its room (or nothing grows) */
    FLORA3_CELL_STARVED,        /* far trees built but no room was free: built again when one is */
    FLORA3_CELL_DYING,          /* no longer wanted while its job runs: freed when the job is taken */
};

enum {
    FLORA3_COVER_ITEMS = 2048,                                      /* a cover cell's items at most (its spots and a margin) */
    FLORA3_SCRATCH_ITEMS = 2 * FLORA3_CELL_ITEMS,                   /* a far job's items (a THIN cell's kept share) */
    FLORA3_JOB_VERTICES = FLORA3_ROOM_BIG * FLORA3_PROXY_VERTICES,  /* a far job's crowns */
    FLORA3_SEEN = 32768,                                            /* the walk's visited keys (a power of two) */
    FLORA3_LAT = FLORA3_LATTICE + 1,                                /* rule samples along a wood cell's side */
};

/* Salts: each use of a spot's hash its own. */
enum { FLORA3_SALT_WOOD = 1, FLORA3_SALT_COVER = 2, FLORA3_SALT_HEDGE = 3, FLORA3_SALT_FIELDS = 4 };

/* The cell a key names. */
typedef struct Flora3Key {
    Flora3Layer layer;
    int         face;   /* 0..5 */
    int         i, j;   /* column (along the face's u) and row (along v), 0 .. side - 1 */
} Flora3Key;

/* One cell a walk round the eye found (flora3d.c). */
typedef struct Flora3Want {
    Uint64 key;
    float  near, far;   /* nearest and farthest of it from the eye, scaled */
    float  priority;    /* lower first: nearer, and in view */
} Flora3Want;

/* One job: a cell being built (on the queue or inline). */
typedef struct Flora3Job {
    bool              active;       /* in use */
    int               queue_slot;   /* its slot in the queue (-1: run inline) */
    int               cell;         /* the record it builds */
    Uint64            key;
    bool              done;         /* run inline and finished (a queued job asks the queue) */
    float             keep;         /* the share of trees it keeps (THIN) */
    const Flora3Desc *desc;         /* BORROWED: the flora's own desc (fixed while the flora is made) */
    const float      *height;       /* BORROWED: the kinds' mesh heights (Flora3.height) */
    Flora3Item       *items;        /* where its items go: the cell's slot (ITEMS, COVER) or its scratch (FULL, THIN) */
    int               item_room;
    Depth3Vertex     *vertices;     /* FULL, THIN: where its crowns go (FLORA3_JOB_VERTICES) */
    /* Its results, written by the job: */
    int               item_count, dropped, trees;
    DVec3             origin;
    float             lift, radius;
} Flora3Job;

/* The work area (flora3_init allocates it once, with the slots' items behind it). */
/* A record and how near it is: the draw's order is sorted from these. */
typedef struct Flora3Near {
    float  near;
    Uint16 cell;
} Flora3Near;

typedef struct Flora3Work {
    Flora3Job    jobs[FLORA3_JOBS];
    Flora3Item   scratch[FLORA3_JOBS][FLORA3_SCRATCH_ITEMS];
    Depth3Vertex vertices[FLORA3_JOBS][FLORA3_JOB_VERTICES];
    Flora3Item  *items;                         /* item_slots x FLORA3_CELL_ITEMS, behind this struct */
    Flora3Item  *cover;                         /* cover_slots x FLORA3_COVER_ITEMS, behind those */
    Uint8        item_used[FLORA3_MAX_ITEM_SLOTS];
    Uint8        cover_used[FLORA3_MAX_COVER_SLOTS];
    Flora3Want   want[FLORA3_MAX_CELLS];        /* the update's walk */
    int          want_count;
    Uint64       seen[FLORA3_SEEN];             /* the walk's visited keys (0: empty) */
    Uint64       queue[FLORA3_MAX_CELLS];       /* the walk's cells to look round */
    Uint16       fresh[FLORA3_MAX_CELLS];       /* wanted cells with no record yet: 'want' indices */
    int          fresh_count;
    Flora3Near   sorting[FLORA3_MAX_CELLS];     /* the update's order, being sorted */
} Flora3Work;

/* ---- flora3d_place.c ------------------------------------------------------------ */

/* splitmix64's finaliser: every bit of x changes every bit out. */
static inline Uint64 flora3i_mix(Uint64 x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/* A hash of a seed and three numbers. */
static inline Uint64 flora3i_hash(Uint64 seed, Uint64 a, Uint64 b, Uint64 c)
{
    return flora3i_mix(flora3i_mix(flora3i_mix(seed ^ a) ^ b) ^ c);
}

/* The k-th number 0..1 (never 1) drawn from hash h. */
static inline double flora3i_unit(Uint64 h, Uint64 k)
{
    return (double)(flora3i_mix(h + k * 0x632BE59BD9B4E019ull) >> 11) * (1.0 / 9007199254740992.0);   /* 2^53 */
}

/* The key's parts, and a key from them. */
Flora3Key flora3i_key_split(Uint64 key);
Uint64 flora3i_key(Flora3Layer layer, int face, int i, int j);

/* The direction (length 1) of point (s, t) of face 'face': the cells'
 * coordinates, -1..1 across the face, warped and then the gnomonic map
 * (flora3d_place.c); they may go past -1..1, onto the next faces. */
DVec3 flora3i_face_dir(int face, double s, double t);

/* The face holding 'dir' and its (s, t) there. */
int flora3i_face_of(DVec3 dir, double *s, double *t);

/* The ground a patch of the face covers at (s, t), over what the same
 * patch covers at the face's middle (0.7 .. 1 on the face): spots are
 * thinned by it, so the plants per square metre are the same everywhere. */
double flora3i_spread(double s, double t);

/* The cell of 'layer' next to cell 'k' by (di, dj), across a face's edge
 * if need be. */
Uint64 flora3i_neighbour(const Flora3Desc *desc, const int side[FLORA3_LAYERS], Flora3Key k, int di, int dj);

/* ---- flora3d_rule.c --------------------------------------------------------------- */

/* The fields' own frame: a flat map round their centre, turned by their seed. */
typedef struct Flora3FieldFrame {
    DVec3  centre, east, north;   /* the centre, and two ways across the ground there (length 1) */
    double c, s;                  /* the map's turn (a cosine and a sine, from the seed) */
    double radius;                /* the planet's, metres */
} Flora3FieldFrame;

void flora3i_field_frame(const Flora3Fields *fl, double radius, Flora3FieldFrame *fr);
/* 'dir' on the fields' map (metres, turned). */
void flora3i_field_map(const Flora3FieldFrame *fr, DVec3 dir, double *x, double *z);
/* The direction of map point (x, z). */
DVec3 flora3i_field_dir(const Flora3FieldFrame *fr, double x, double z);
/* The map's line between rows j - 1 and j (z), and between columns i - 1 and i of row j (x). */
double flora3i_row_edge(const Flora3Fields *fl, int j);
double flora3i_column_edge(const Flora3Fields *fl, int i, int j);
/* Row j's columns: the map's x of its column 0's middle line, and a column's width. */
void flora3i_column_span(const Flora3Fields *fl, int j, double *off, double *width);

/* ---- flora3d_mesh.c --------------------------------------------------------------- */

/* Makes the species' meshes (at NEAR and MID) and the far rooms with their
 * numbers on 'd'. Allocates a collecting pass's buffer for the call. */
bool flora3i_make_meshes(Flora3 *f, Depth3 *d);
/* The kinds' mesh heights at scale 1 (Flora3.height), metres. */
void flora3i_heights(float height[FLORA3_KINDS]);
/* The far crowns of 'count' items (trees and hedges; each placed at
 * 'shift' plus its own position, 'grow' times as wide, a third of that
 * taller: a THIN cell's) written from crown 'written' of 'vertices' on, at
 * most 'room' crowns in all; returns the crowns written. */
int flora3i_crowns(const Flora3Item *items, int count, Vec3 shift, float grow, const float height[FLORA3_KINDS],
                   Depth3Vertex *vertices, int written, int room);
/* ---- flora3d_species.c ------------------------------------------------------------- */

/* Draws a broadleaf, conifer or birch 'height' metres tall, shaped by
 * 'seed', at its MID level when 'low', standing at the origin of 'd'. */
void flora3i_species(Depth3 *d, Flora3Kind kind, float height, Uint32 seed, bool low);

/* The tint a copy of 'it' is drawn with. */
Color flora3i_tint(const Flora3Item *it);

/* ---- flora3d.c ---------------------------------------------------------------------- */

/* The record holding 'key' (Flora3.index, as the last update left it), or -1. */
int flora3i_find(const Flora3 *f, Uint64 key);
/* The distance (scaled) each layer reaches out to: levels.items, .full, .far, .cover. */
float flora3i_edge(const Flora3Levels *lv, Flora3Layer layer);
