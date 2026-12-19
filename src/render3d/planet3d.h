/* =============================================================================
 * render3d/planet3d.h: a whole planet for the lit pass, finer where the eye is
 *
 * A planet is a sphere of 'radius' metres whose surface a CALLER's function
 * describes: for any direction from the centre, the height there (metres
 * above the radius) and the colour. This file turns that into triangles
 * that are as fine as the eye needs: kilometre-wide faces on the far side,
 * metres under a craft flying low.
 *
 * THE CUBE SPHERE. A cube's six faces, each square pushed out onto the
 * sphere ("spherified": every point of the face moved to the direction it
 * stands in, spread so the squares stay nearly equal in size). Each face is
 * the root of a QUADTREE: a square patch splits into four, each of those
 * into four, down to PLANET3_LEVELS levels. A patch is always the same grid
 * of PLANET3_GRID x PLANET3_GRID quads, so a patch one level down is twice
 * as fine over a quarter of the ground.
 *
 * WHICH PATCHES (planet3_update, each frame). From the six roots down: a
 * patch splits while one of its quads would span more than 'target' pixels
 * seen from the eye (its size over its distance, times the focal length),
 * and only while it can be seen: in front of the horizon, and inside a cone
 * round the view. A patch splits only when all four of its children are
 * BUILT; until then it is drawn itself and its missing children are asked
 * for. So the planet never has a hole, and a place refines a level at a
 * time as its patches arrive. At most 'builds' new patches reach the GPU
 * in one update: a patch costs about a thousand calls of the surface
 * function, and a GPU copy of 63 KB.
 *
 * THE POOL. Every patch built lives in a slot of a fixed pool of meshes,
 * each made ONCE with room for one patch (depth3_mesh_init_room_indexed)
 * and REFILLED when the slot is given to another patch (depth3_mesh_refill):
 * no allocation after planet3_init. Every patch is the same grid, so all
 * share ONE list of triangles as vertex numbers (a Depth3Indices): a patch
 * holds each of its 1,221 vertices once (63 KB, on the GPU only), and the
 * GPU shades each vertex once, not once for each of its six triangles. The
 * six roots stay; any other slot not needed this frame may be given away,
 * the one unused longest first. A full pool only stops the refining (the
 * patches are drawn coarser).
 *
 * THE JOBS. Building a patch is CPU work that must not stall a frame, so
 * the planet hands it to the host's job queue (core/jobs.h, desc.jobs):
 * one job a patch, PLANET3_JOBS of them at most in flight. The planet keeps
 * its own fixed list of jobs (which slot of the queue each is in, its patch
 * and its output buffer); each update takes the finished ones (jobs_state
 * DONE, then jobs_release), hands at most view.builds of them to the GPU,
 * cancels the waiting ones no longer asked for (jobs_cancel), and adds the
 * patches now asked for. A full queue (other users fill it too) is normal:
 * the rest are asked for again next update. The planet starts no thread:
 * the queue's workers run the surface function, so it must be pure (it is
 * given only its arguments and the const context). With no queue (NULL),
 * or a queue of 0 workers (a job then runs inside jobs_add), the patches
 * are built inside planet3_update, at most view.builds of them.
 *
 * WHAT IS THE SAME ON EVERY MACHINE. The surface is: every patch's
 * vertices are a pure function of the desc and the patch, whoever builds
 * it and whenever. WHICH patches are on the GPU at a given frame is not:
 * with worker threads it depends on when they finish, so a fast machine
 * shows a finer level a few frames sooner. That is detail of the picture,
 * never world state: a world's rules must not read the planet's patches or
 * stats. With no queue or a queue of 0 workers, everything is the same on
 * every run and machine (the tests, a headless or collecting pass).
 *
 * GROUND DETAIL. A surface may name the kind of natural ground at each
 * place (Planet3Sample.ground: render3d/depth3d_ground.h); the lit pass then
 * draws grass, fields, sand, rock or snow per pixel near the eye, anchored
 * to the planet: planet3_draw tells the pass where the planet is
 * (depth3_ground_place), so the patterns stay put as the eye moves and the
 * planet turns; with several planets drawn, the one whose ground is nearest
 * the eye holds the ground's frame (depth3_ground_choose). planet_surface3d.h's surface names it.
 *
 * GLOW: NIGHT LIGHTS. A surface may give each place a glow
 * (Planet3Sample.glow): the vertex's emissive, drawn in the desc's glow
 * colour (Planet3Desc.glow; the albedo's when 0). With the night flag in
 * the desc's pattern (depth3_material_night, render3d/depth3d_air.h) it
 * shows only where the sun is down: towns' lights on the night side.
 *
 * NO CRACKS. Where a fine patch meets a coarse one their edges do not
 * match exactly. Every patch has a SKIRT: a strip hanging from its four
 * edges towards the centre, coloured as the edge, which fills any gap.
 *
 * PRECISION. A patch's vertices are floats round the patch's own centre
 * (kept in doubles); planet3_draw places each patch relative to the eye in
 * doubles first, so a planet tens of kilometres across is drawn with the
 * float precision spent near the eye (camera-relative drawing, dvec3.h).
 *
 * THE PLANET'S TURN. Its own frame (y through its north pole) may be turned
 * in the world: Planet3Turn says where its x, y and z axes point. The eye
 * the update is given is in the PLANET'S frame (planet3_eye_in_planet).
 *
 * OWNERSHIP. The Planet3 is the caller's (a static: it is about 450 KB);
 * it owns its meshes and a work area (its jobs' outputs and scratch, about
 * 3.6 MB), made by planet3_init and freed by planet3_release (before the
 * Depth3 goes). The surface function's context and the job queue are
 * BORROWED: both must outlive the planet (release the planet, THEN shut the
 * queue down). planet3_update and planet3_draw allocate nothing. The
 * planet, like the queue, is used from ONE thread (the queue's owner).
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) the meshes are CPU
 * copies only, so the tests build, choose and draw patches with no GPU.
 *
 * THE GENERATOR ALONE. Building one patch needs no Planet3, no Depth3, no
 * pool and no GPU: planet3_build_patch is that pure function, public, so a
 * host with no window (gen/perdia_gen, which writes a whole planet to a glTF
 * file) builds patches itself, through the same code the planet's jobs
 * run. With planet3_patch_numbers it has the triangles too.
 *
 * Example (from labs/game/lab_planet3d.c):
 *     const Planet3Desc desc = {
 *         .radius = RADIUS, .relief = RELIEF, .surface = lab_planet3d_surface, .ctx = NULL,
 *         .slots = SLOTS, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), .jobs = &g_jobs,
 *     };
 *     if (!planet3_init(&g_planet, d, &desc)) return;
 *     ...
 *     planet3_update(&g_planet, d, &view);
 *     planet3_draw(&g_planet, d, dvec3_scale(eye, -1.0), &none);   // the centre (the origin) from the eye, unturned
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/jobs.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/dvec3.h"

/* Quads along a patch's side; the deepest level (a root is level 0); the
 * most slots a pool may have. A patch is PLANET3_GRID^2 quads and a skirt:
 * PLANET3_PATCH_VERTICES vertices (the grid's points and the skirt's foot),
 * 52 bytes each, on the GPU; PLANET3_PATCH_INDICES vertex numbers, shared.
 * The grid alone, with no skirt, is the first PLANET3_GRID_VERTICES of the
 * vertices and the first PLANET3_GRID_INDICES of the numbers.
 * PLANET3_SIDE: the samples along a side while a patch is built (the grid's
 * points and one more beyond each edge, for the edge's normals). */
enum {
    PLANET3_GRID = 32,
    PLANET3_LEVELS = 18,
    PLANET3_SLOTS_MAX = 4096,
    PLANET3_GRID_VERTICES = (PLANET3_GRID + 1) * (PLANET3_GRID + 1),
    PLANET3_GRID_INDICES = PLANET3_GRID * PLANET3_GRID * 6,
    PLANET3_PATCH_VERTICES = PLANET3_GRID_VERTICES + 4 * (PLANET3_GRID + 1),
    PLANET3_PATCH_INDICES = PLANET3_GRID_INDICES + 4 * PLANET3_GRID * 6,
    PLANET3_SIDE = PLANET3_GRID + 3,
    PLANET3_ASK_MAX = 96,     /* patches asked for in one update, the most needed kept */
    PLANET3_JOBS = 48,        /* patches being built at once (each a job in the queue) */
};

/* What the surface is at one place: what the surface function writes. The
 * planet fills it before each call (height 0, a mid grey, no glow, no kind
 * of ground, the sea's water level), so a surface writes only what it has. */
typedef struct Planet3Sample {
    float height;   /* metres above the radius */
    Color albedo;   /* the ground's own colour, 0..1 (a is unused) */
    float glow;     /* its own light, 0 = none: the vertex's emissive (Depth3Vertex.emissive), drawn in the
                     * desc's glow colour (or the albedo's when that is 0), unlit; with the night flag in the
                     * desc's pattern (depth3_material_night, render3d/depth3d_air.h) only where the sun is
                     * down: city lights on the night side. May exceed 1 (it blooms) */
    float ground;   /* the KIND of natural ground here, for its close-up detail (depth3_ground_code,
                     * render3d/depth3d_ground.h: grass, fields, sand, rock, snow, with a blend);
                     * 0: none, the colour alone. Carried in the vertex's see_through (still solid) */
    float water;    /* the level of the water over this place, metres above the sea's level (a sea drawn at
                     * the planet's radius: the same zero as 'height'): 0 the sea itself; a LAKE's surface
                     * where it is higher. Every point of the faces below it is drawn under water by the
                     * sea's shading (Depth3Vertex.water, render3d/depth3d_sea.h: see "Raised water" there
                     * for what a place on land beside a lake must give) */
} Planet3Sample;

/* What the surface is at 'dir' (length 1, in the planet's frame), written
 * into '*out' (pre-filled, see Planet3Sample). 'detail' is the size in
 * metres of the quads being built: features much smaller than it may be
 * left out (they would not show, and cost the most). Must be a pure
 * function of its arguments (it runs on the queue's worker threads), and
 * continuous: two patches sample the same direction at their shared edge. */
typedef void (*Planet3Surface)(const void *ctx, DVec3 dir, double detail, Planet3Sample *out);

/* What planet3_init makes (a value, copied). */
typedef struct Planet3Desc {
    double         radius;    /* metres, to the zero of the heights */
    float          relief;    /* the most the surface rises above or sinks below the radius, metres */
    Planet3Surface surface;   /* the caller's surface */
    const void    *ctx;       /* BORROWED: passed to 'surface'; must outlive the planet */
    int            slots;     /* the pool: 6 to PLANET3_SLOTS_MAX patches (each 63 KB on the GPU) */
    float          pattern;   /* the faces' material code (depth3_material_code; depth3_material_night for
                               * a glow by night only) */
    Color          glow;      /* the colour the surface's glow is drawn in (HDR, times each vertex's glow);
                               * 0, 0, 0: the albedo's own colour. a is unused */
    Jobs          *jobs;      /* BORROWED: the host's queue, shared with whatever else uses it; NULL: patches
                               * are built inside planet3_update. Must outlive the planet. */
} Planet3Desc;

/* Where the planet's own axes point in the world: length 1, at right
 * angles (a turn). */
typedef struct Planet3Turn {
    DVec3 x, y, z;
} Planet3Turn;

/* What this frame's choice is made from (a value, copied). */
typedef struct Planet3View {
    DVec3 eye;       /* the eye, from the planet's centre, in the PLANET'S frame (planet3_eye_in_planet) */
    DVec3 forward;   /* where the camera looks, in the planet's frame, length 1 */
    float cone;      /* half the angle of a cone round 'forward' holding the whole view, radians;
                      * 0: no cone (refine all round the eye) */
    float pixels;    /* the focal length: pixels across one metre seen one metre away (real pixels of
                      * the picture, so a bigger screen refines further) */
    float target;    /* a patch splits while one of its quads would span more pixels than this */
    int   builds;    /* at most this many patches handed to the GPU by this update (and, with no
                      * worker threads, at most this many built by it) */
} Planet3View;

/* What the last update chose and did (a readout of the detail and its
 * cost; with worker threads it depends on their timing: never world state). */
typedef struct Planet3Stats {
    int    drawn;       /* patches drawn */
    int    triangles;   /* their triangles, skirts included */
    int    deepest;     /* the deepest level drawn */
    int    built;       /* patches handed to the GPU by the update */
    int    asked;       /* patches asked for and not yet given to a job */
    int    building;    /* the planet's jobs in the queue, or finished and not yet on the GPU */
    int    used;        /* slots holding a patch */
} Planet3Stats;

/* One slot of the pool: a mesh and the patch it holds. */
typedef struct Planet3Patch {
    Depth3Mesh mesh;        /* OWNED: room for one patch, refilled */
    Uint64     key;         /* the patch it holds (0: none) */
    DVec3      centre;      /* the patch's origin, from the planet's centre, planet frame */
    Uint32     last_used;   /* the update that last needed it */
} Planet3Patch;

/* A planet: the pool, the index of its patches, this frame's choice. The
 * caller owns the struct (static); the fields are the planet's own: read
 * them, change nothing. Zeroed: no planet (planet3_draw draws nothing).
 * It must not move in memory while it is made: its jobs in the queue hold
 * its address. */
typedef struct Planet3 {
    Planet3Desc   desc;
    Planet3Patch  patch[PLANET3_SLOTS_MAX];
    Uint16        index[PLANET3_SLOTS_MAX * 2];   /* key -> slot + 1 (0: empty), open addressing */
    Depth3Indices numbers;                         /* OWNED: the patch grid's triangles, shared by every slot */
    struct Planet3Work *work;                      /* OWNED: the jobs, their outputs and scratch
                                                    * (private to planet3d.c: planet3d_internal.h) */
    Uint16        draw[PLANET3_SLOTS_MAX];         /* this frame's patches: slots */
    int           draw_count;
    Uint32        frame;                           /* updates so far */
    Planet3Stats  stats;
    bool          made;
} Planet3;

/* Makes the pool on pass 'd' (one with a GPU, or a collecting pass) and
 * builds the six roots (here, in the caller's thread). Allocates (once).
 * False (logged, 'p' zeroed): bad numbers, no memory, or the GPU refused. */
bool planet3_init(Planet3 *p, Depth3 *d, const Planet3Desc *desc);

/* Takes the planet's jobs out of the queue (the waiting ones cancelled,
 * the running ones waited for), frees every mesh, the numbers and the work
 * area, and zeroes 'p'; safe on a zeroed one. Blocks while one of its jobs
 * runs (a patch: about a millisecond). */
void planet3_release(Planet3 *p);

/* Chooses this frame's patches for 'v', takes the finished jobs and hands
 * at most v->builds patches to the GPU (refilling slots of the pool
 * through 'd'), cancels the waiting jobs no longer asked for and adds jobs
 * for the patches now asked for. With no queue or no workers, builds up to
 * v->builds of them itself. */
void planet3_update(Planet3 *p, Depth3 *d, const Planet3View *v);

/* Updates for 'v' until nothing more is asked for or building, or 'most'
 * patches are built: the first view complete before it is shown. Waits for
 * the planet's own jobs only (it blocks: call it once, at the start). */
void planet3_settle(Planet3 *p, Depth3 *d, const Planet3View *v, int most);

/* Adds the chosen patches to this frame of 'd': the planet's centre at
 * 'centre' (from the eye, metres, world frame), turned by 't'. */
void planet3_draw(const Planet3 *p, Depth3 *d, DVec3 centre, const Planet3Turn *t);

/* The world point 'eye' in the frame of a planet centred at 'centre' and
 * turned by 't': what Planet3View.eye wants. */
DVec3 planet3_eye_in_planet(const Planet3Turn *t, DVec3 centre, DVec3 eye);

/* A world direction in the planet's frame (the turn undone). */
DVec3 planet3_dir_in_planet(const Planet3Turn *t, DVec3 dir);

/* The turn that puts the planet's point at latitude 'lat' and longitude
 * 'lon' (radians; longitude round from +z towards +x) straight under world
 * +y, with the planet's north towards world +z (north) there. */
Planet3Turn planet3_turn_below(double lat, double lon);

/* The direction (length 1, planet frame) of point (u, v) of cube face
 * 'face' (0..5), u and v from -1 to 1 across it: the cube sphere's map. */
DVec3 planet3_face_dir(int face, double u, double v);

/* ---- The generator alone: one patch, no planet, no GPU ---------------------------- */

/* The memory one patch is built in: its samples round the patch's centre,
 * their directions, normals, colours and glows (about 69 KB: too big for a
 * worker's small stack, so the caller keeps it, one for each thread that
 * builds at the same time). Its contents mean nothing between calls. */
typedef struct Planet3Scratch {
    Vec3  pos[PLANET3_SIDE * PLANET3_SIDE];
    Vec3  dir[PLANET3_SIDE * PLANET3_SIDE];
    Vec3  normal[PLANET3_SIDE * PLANET3_SIDE];
    Color color[PLANET3_SIDE * PLANET3_SIDE];
    float glow[PLANET3_SIDE * PLANET3_SIDE];
    float ground[PLANET3_SIDE * PLANET3_SIDE];   /* Planet3Sample.ground */
    float water[PLANET3_SIDE * PLANET3_SIDE];    /* Planet3Sample.water */
} Planet3Scratch;

/* Builds patch (face, level, i, j) of the planet 'desc' describes (its
 * radius, relief, surface, ctx and pattern; its slots and jobs are not
 * read): face 0..5, level 0..PLANET3_LEVELS-1, i (the column, along the
 * face's u) and j (the row, along v) 0..2^level-1. Its vertices go into
 * 'out', positions relative to the patch's own centre, which is written to
 * '*centre' (from the planet's centre, planet frame, doubles). 'skirt'
 * false leaves the skirt out: 'out' then needs room for
 * PLANET3_GRID_VERTICES, else PLANET3_PATCH_VERTICES (the first
 * PLANET3_GRID_VERTICES are the grid either way, row by row: vertex
 * b * (PLANET3_GRID + 1) + a, 'a' along u). Triangles through
 * planet3_patch_numbers face out of the planet, counter-clockwise seen
 * from outside. Pure: reads only its arguments, the desc and what its
 * surface reads; writes only 'scratch', 'out' and '*centre'; allocates
 * nothing. So several threads may call it at once, each with its own
 * scratch, and the same arguments give the same bytes on every machine.
 * Returns the vertices written; 0 (nothing written) for a patch that does
 * not exist or a desc with no surface or radius. */
int planet3_build_patch(const Planet3Desc *desc, int face, int level, Uint32 i, Uint32 j, bool skirt,
                        Planet3Scratch *scratch, Depth3Vertex *out, DVec3 *centre);

/* The vertex numbers every patch is drawn through, the same for every
 * patch: two triangles a quad of the grid (the first PLANET3_GRID_INDICES:
 * the grid alone, for a patch built with no skirt), then two a piece of
 * skirt. Writes PLANET3_PATCH_INDICES of them into 'out'. */
void planet3_patch_numbers(Uint16 *out);
