/* =============================================================================
 * render3d/depth3d_blocks.h: a block world drawn by the lit pass, a mesh a
 *                            section, kept up to date as the grid changes
 *
 * OPTIONAL: a game with no block world pays one pointer in its Depth3 and a
 * few tests a frame for NULL; everything here is made by the first
 * depth3_blocks_draw and released by depth3_shutdown (or depth3_blocks_release).
 *
 * WHAT IT DOES, once a frame (depth3_blocks_draw, between depth3_begin and
 * depth3_end):
 *   1. FINDS WHAT CHANGED in the grid (physics/block3d.h): the sections its
 *      change list names since the last frame (block3_next_change), and
 *      columns that came or went (each column slot is compared with the
 *      position it held, so a slot reused for another column is seen too).
 *      A section is meshed again only when the cells it reads (itself and the
 *      26 round it: their hashes, Block3Section.hash) are not what it was
 *      meshed from, so a change listed twice costs one look.
 *   2. MESHES the nearest of them (to 'focus': the eye), at most
 *      Depth3BlocksConfig.sections_a_frame, on the caller's job queue
 *      (core/jobs.h; the main thread waits for them, and only for them: it
 *      takes back its own jobs no worker has started and meshes them itself,
 *      so a queue shared with long jobs of another's does not hold the frame;
 *      the grid is never read while it changes and nothing is pinned): each job reads a copy of
 *      its padded section made on the main thread (block3_near_padded) and
 *      runs the mesher (render3d/block3d_mesh.h). The rest wait for the next
 *      frame; until a section is meshed again its OLD mesh stays drawn. An
 *      edit is meshed in the frame drawn after it (edits near the eye first).
 *   3. UPLOADS the new meshes into ONE large GPU buffer (the POOL), each
 *      section in a range of whole blocks of 4 KB (first fit); the old range
 *      is given back. A mesh that finds no room is REFUSED (counted in
 *      Depth3BlocksStats.refused): its section keeps its old mesh and is
 *      meshed again once another mesh gives blocks back. The upload's budget
 *      is given out in the order of meshing (nearest the focus first, at
 *      equal distance by column x, z, then section), so which sections wait
 *      a frame is the same on every run.
 * and when the frame ends (depth3_end), for each section with a mesh:
 *   4. CULLS it against the view, the sun's two shadow maps (and the way
 *      their shadows fall) and the casting lamps' spheres (render3d/depth3d_cull.h:
 *      the same test as a mesh copy's, its box), on the CPU: one box test a
 *      section, not a face;
 *   5. DRAWS each pass's sections with ONE call (SDL_DrawGPUIndexedPrimitivesIndirect:
 *      a list of draws the CPU writes, one command a visible section, each
 *      naming the section's range of the pool and, through its first
 *      instance, its place in the world: an instance-rate vertex attribute).
 *      Calls a frame: opaque and cutout in the main pass, opaque and cutout in
 *      each shadow map, opaque and cutout in the lamps' tiles, and the clear
 *      run in the blended sub-pass in as many pieces as blended quads and
 *      volumes cut it into (below).
 *
 * HOW IT LOOKS (assets/shaders/engine_depth3d_block*.{vert,frag},
 * engine_depth3d_block_shade.glsl): a kind's VECTOR LOOK (block3d_kinds.h
 * Block3Look) worked out per pixel: its colour, each block a shade apart, its
 * second colour mottled across it, its pattern (DEPTH3_PATTERN_ROCK, SAND,
 * PANELS, GRATING, GLASS, LAVA, STRIPES, HULL, block-sized), an optional
 * shaded edge (Block3Look.edge_width, .edge_light: lighter along each cell's
 * upper edges, darker along the rest), a thin dark line where two cells
 * meet, its glow; a FACING kind (BLOCK3_STATE_FACING) shows
 * its second colour on the two faces along the way it faces (a log's ends).
 * A kind may give its top, its sides and its bottom looks of their own
 * (Block3Look.top, .side, .bottom: grass green on top, earth round it); the
 * vertex shader picks a face's look from the kind's table by the face (the
 * table holds three looks a kind, block3_face_look's).
 * Lit as everything opaque in the pass: the sun with its cascaded shadows,
 * the ambient light (or the irradiance probes where a block of them holds the
 * pixel), the lamps through their clusters with their shadows, decals, fog
 * and a planet's air. Corner shading darkens the ambient light (and a little
 * of the direct light); the sky light (B5) dims the ambient light; block light
 * adds a warm light of its own.
 *
 * CUTOUT (leaves, gratings, plants): holes cut by the kind's pattern per pixel
 * (no picture), with 'discard' in the main pass and in both shadow passes, so
 * a leaf's shadow has holes. The cut is MIP-AWARE: its edge is softened by
 * the pixel's footprint and, where the holes are smaller than a pixel, they
 * close (far leaves are a solid canopy, not shimmering noise). Not
 * alpha-to-coverage: in a frame with blended quads the pass keeps each
 * pixel's depth in its alpha (engine_lit3d.glsl's opaque_alpha). What a cut
 * kind is: a CUTOUT kind that is not SOLID is a PLANT (two crossed quads: a
 * tuft of blades, with a head of its second colour if it has one); a SOLID one
 * with pattern GLASS is a FRAME (its border and a cross bar kept), with
 * GRATING a GRATING, with any other a cube of LEAVES (clumps and holes).
 *
 * CLEAR (water, glass) is drawn in the blended sub-pass (render3d/depth3d_blend.h),
 * depth-tested and not depth-written, lit and fogged, its colour's alpha its
 * opacity. ORDER, what is guaranteed: the sections with clear faces are
 * sorted each frame by the distance from the eye to each section's centre and
 * drawn far to near, merged into the blended quads' and the volumes' own far
 * to near order by the same distance to the centre (a quad's centre, a
 * volume's): so a puff of smoke behind a lake's section is drawn before it,
 * one in front after it. Within one section the faces are drawn in the
 * mesher's order (not sorted): where two different clear kinds overlap on
 * screen inside one section (water seen through glass in the same 16 m cube),
 * the farther may be drawn last and look in front. Point sets and particles
 * are drawn before all of them whatever their distance (as before quads), so
 * sparks in front of a lake are covered by its water. Back faces are culled:
 * a lake's surface is not seen from under the water (later). A frame with a
 * clear section in view runs the whole blended sub-pass, as one with a quad.
 *
 * SHADOWS: opaque and cutout sections cast into the sun's maps and the lamps'
 * tiles (through the pass's own culling); clear ones and glowing kinds (glow
 * above 0.5, as the pass's rule for glowing things) cast nothing, so a lamp
 * block does not shadow the lamp set inside it. A section re-meshed inside a
 * casting lamp's reach changes that lamp's signature: its tiles are drawn
 * again (depth3d_lamp_shadow.h, CACHED).
 *
 * FAR FROM THE START (physics/block3d_origin.h): every place the pass draws
 * is measured from an ORIGIN cell (depth3_blocks_set_origin; the game's
 * floating origin, the same as its Block3Frame's), so a section's place, the
 * eye and the shadow maps' fit stay small floats however far out the world
 * is walked. A section's place is its corner less the origin, worked out in
 * whole numbers (exact). The PATTERNS are not drawn by those small floats
 * (they would change at every move of the origin) but by the world place,
 * wrapped: each section's corner, in the vertex shader, taken modulo
 * BLOCK3_LOOK_PERIOD (4096 cells) from its place and the origin's own wrap
 * (block3_origin_look), in whole numbers, exact as floats. So a block looks
 * the same before and after a rebase, bit for bit, and within 2048 cells of
 * the world's zero the wrap changes nothing (the patterns are as they were
 * before the origin moved). On purpose: every 4096 cells, on the lines
 * x or z = 2048 + 4096 n, the smooth patterns (blotches, leaves, lava) start
 * afresh: a seam a pixel wide where two cells meet, not a jump.
 *
 * THREADS: everything here runs on the main thread except the meshing jobs,
 * which read only their own copies. Ownership: the grid and the kinds table
 * are the caller's, BORROWED for each call (the pass keeps the pointers to
 * notice a new grid, never reads them between calls); 'jobs' is the caller's
 * (borrowed; NULL: meshed on the main thread).
 *
 * Example (from labs/game/lab_block_mesh.c):
 *     depth3_blocks_set_config(d, &c);
 *     ...
 *     depth3_blocks_draw(d, g, KINDS, LAB_KIND_COUNT, scene.eye, g_jobs_made ? &g_jobs : NULL);
 *     ...
 *     depth3_end(d, r, &scene);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_stream.h"
#include "physics/blocklight3d.h"
#include "render3d/math3d.h"

struct Depth3;

/* The pass's sizes (depth3_blocks_set_config; depth3_blocks_config_default's
 * are fit for a ring of radius 16 round the eye, 512 cells tall). */
typedef struct Depth3BlocksConfig {
    Uint32 max_meshes;         /* sections with a mesh at once (each costs 64 bytes of the CPU's) */
    Uint32 pool_megabytes;     /* the GPU buffer of their vertices (8 bytes a vertex, 4 a quad) */
    Uint32 sections_a_frame;   /* sections meshed at most a frame (at most JOBS_MAX) */
    Uint32 upload_kilobytes;   /* bytes of new meshes uploaded at most a frame */
} Depth3BlocksConfig;

/* What the pass holds and did in the last frame (depth3_blocks_stats; a readout's numbers). */
typedef struct Depth3BlocksStats {
    Uint32 meshes;              /* sections with a mesh */
    Uint32 quads[3];            /* their quads, by run (opaque, cutout, clear) */
    Uint32 faces;               /* the unit faces those quads cover (what an unmerged mesh would have as quads) */
    Uint64 pool_bytes;          /* the pool's bytes in use (whole blocks) ... */
    Uint64 pool_capacity;       /* ... and its size */
    Uint64 gpu_bytes;           /* every GPU buffer of the pass (pool, indices, places, lists, looks) */
    Uint32 pending;             /* sections waiting to be meshed */
    Uint32 meshed;              /* meshed in the last frame */
    Uint32 refused;             /* meshes that found no room in the pool, ever (should stay 0) */
    Uint32 draw_calls;          /* indirect calls issued in the last frame (all passes) */
    Uint32 draws[4];            /* sections drawn last frame: main pass (opaque and cutout), shadow maps, lamps, clear */
    double mesh_ms;             /* the main thread's wait for the last frame's meshing */
    Uint64 meshed_ever;         /* sections meshed since the pass was made */
} Depth3BlocksStats;

/* The sizes for a ring of radius 16 (1089 columns of 32 sections): 8192
 * meshes, a pool of 96 MB, 48 sections and 8 MB of uploads a frame. */
Depth3BlocksConfig depth3_blocks_config_default(void);

/* Sets the sizes. Changing them drops every mesh (they are made again). */
void depth3_blocks_set_config(struct Depth3 *d, const Depth3BlocksConfig *config);

/* THIS FRAME'S BLOCK WORLD: between depth3_begin and depth3_end, each frame
 * the world is drawn. Reads what changed in 'g' since the last call, meshes
 * the nearest of it to 'focus' on 'jobs' (NULL: here), uploads it, and asks
 * depth3_end to draw every section with a mesh. A frame with no call draws no
 * block world. A different grid (another address, or the same address
 * made anew) drops every mesh and starts again. False (logged once) when the
 * pass's objects could not be made, or on a collecting pass (no GPU). */
bool depth3_blocks_draw(struct Depth3 *d, const Block3Grid *g, const Block3Kind *kinds, Uint32 kind_count, Vec3 focus,
                        Jobs *jobs);

/* What the mesher leaves out (render3d/block3d_mesh.h's BLOCK3_MESH_NO_MERGE,
 * BLOCK3_MESH_NO_SHADE: to compare); a change meshes every section again. */
void depth3_blocks_set_mesh_flags(struct Depth3 *d, Uint32 flags);

/* Draws the quads' edges over the picture (a wireframe of the merged faces). */
void depth3_blocks_set_wire(struct Depth3 *d, bool on);

/* B3's events. A column loaded: its sections and its neighbours' are meshed
 * before anything farther (the change list finds them anyway). A column
 * about to be unloaded: its meshes are given back now (the next frame would
 * find it gone anyway). Safe before the first draw (nothing to do). */
void depth3_blocks_column_loaded(struct Depth3 *d, Sint32 cx, Sint32 cz);
void depth3_blocks_column_unloading(struct Depth3 *d, Sint32 cx, Sint32 cz);

/* B5's: the light of section (cx, sy, cz) changed (meshed again, soon). */
void depth3_blocks_light_changed(struct Depth3 *d, Sint32 cx, Sint32 sy, Sint32 cz);

/* The kinds table changed in place (a picture pack, a new look): every
 * section is meshed again and the looks sent to the GPU again. */
void depth3_blocks_kinds_changed(struct Depth3 *d);

/* The cell the pass draws round: the game's floating origin
 * (physics/block3d_origin.h; the same as its Block3Frame's), subtracted from
 * every section's place, so places near the eye stay small floats. Set it
 * each frame before depth3_blocks_draw; when it moves, every section's place
 * is written again with the next upload (no meshing). (0, 0, 0) by default. */
void depth3_blocks_set_origin(struct Depth3 *d, Block3Pos origin);

/* What the pass holds and did (all zero before the first draw). */
Depth3BlocksStats depth3_blocks_stats(const struct Depth3 *d);

/* Passes left out, to measure them (a bit each: 1 the main pass's opaque and
 * cutout, 2 the shadow maps and lamps' tiles, 4 the clear run). 0 by default. */
void depth3_blocks_set_skip(struct Depth3 *d, Uint32 skip);

/* Releases every object of the pass (its meshes, buffers, pipelines). The
 * next depth3_blocks_draw makes them again. Safe with none. */
void depth3_blocks_release(struct Depth3 *d);

/* ---- Light, the hour, the ring ------------------------------------------------------------------------ */

/* THIS FRAME'S LIGHT (physics/blocklight3d.h), before depth3_blocks_draw; NULL: none (each face sky 15 and its
 * own kind's light, as with no light pass). The light is read on the main thread as each section is meshed
 * (blocklight3_near_padded), and a section whose light changed is meshed again (the light's change list). A
 * new light (or none) meshes every section again. Borrowed for the frame. */
void depth3_blocks_set_light(struct Depth3 *d, const BlockLight3 *light);

/* The SKY TERM's factor, 0 to 1 (1 by default): a uniform, so the hour costs no meshing. A game whose scene's
 * ambient already follows the hour (day3_apply, systems/daylight3d.h: its ambient carries the moonlight at night)
 * leaves it at 1, or the hour is counted twice; a game that keeps one ambient all day gives DayLight.daylight. */
void depth3_blocks_set_daylight(struct Depth3 *d, float daylight);

/* What the ring's hooks need: the pass, borrowed (it must outlive the ring's steps). */
typedef struct Depth3BlocksRing {
    struct Depth3 *d;
} Depth3BlocksRing;

/* THE RING (physics/block3d_stream.h): registers the meshes with the streamer's hooks ('ring' is filled in and
 * must stay where it is while the streamer steps) and puts the pass on a ring: a column is meshed only once its
 * eight neighbours are loaded and, with a light given, once its light is READY (blocklight3_ready: in, and its
 * borders joined), so a column is not meshed with borders of nothing or before its light is in and meshed again
 * a tick later; its meshes are given back as it unloads. The pass's jobs share the ring's queue (it adds at most
 * sections_a_frame jobs and meshes on the main thread what finds no free slot). False when the streamer has no
 * hook left. */
bool depth3_blocks_stream_attach(Block3Stream *s, Depth3BlocksRing *ring, struct Depth3 *d);
