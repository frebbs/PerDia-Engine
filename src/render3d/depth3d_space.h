/* =============================================================================
 * render3d/depth3d_space.h: a PATTERN SPACE for streamed faces, so pictures
 * ride with a thing that moves
 *
 * OPTIONAL, beside render3d/depth3d.h: a game that never calls
 * depth3_set_space pays one small uniform block a frame.
 *
 * WHY. The lit pass places its patterns, detail pictures and textured
 * SURFACES (render3d/depth3d_surface.h) by the WORLD position of each pixel:
 * right for walls and floors, which never move, wrong for a THING. A crate
 * turned 30 degrees would show bricks cut square to the world; a door
 * sliding open would slide out from under its own plating. A retained mesh
 * solves it by being ANCHORED (render3d/depth3d_mesh.h), which needs a mesh
 * made in advance. Faces streamed every frame (depth3_polygon, the shapes,
 * the props and rigs built from them) get the same here with no mesh: the
 * game names a SPACE (a point and three axes, usually the frame the thing
 * is drawn in) and every face added while it is set has its pictures placed
 * in THAT space, so they turn, slide and tumble with the thing.
 *
 * HOW, AND WHAT IT COSTS. A vertex carries no pattern position of its own
 * (that would be six more floats in every vertex of every frame). Instead
 * the faces added under one space are a RUN of the frame's vertices, and
 * the vertex shader (engine_depth3d.vert) is given that run's 3 x 4 matrix
 * (world to space) in a uniform block before the run is drawn: so a space
 * costs one extra draw call in the main pass (two when plain faces lie
 * between two runs), nothing per vertex, nothing in the shadow passes, and
 * the fragment shader's work is the anchored meshes' (unchanged). Setting
 * the SAME space again continues its run. At most DEPTH3_MAX_SPACES runs a
 * frame (the list is allocated once, with the first); past that the faces
 * are placed by the world and counted in Depth3.spaces_dropped.
 *
 * SIZE. 'size' is how many metres of the thing one metre of the pictures
 * covers: 1 lays a surface at its own tile, 0.5 at half (a crate's planks
 * finer than a wall's), 2 at double. Give a scaled thing its scale (the
 * props do: a figure drawn at twice its size has plating twice as large).
 *
 * KNOWN LIMITS (as an anchored mesh's): what moves with time (lava, the
 * glass's ripple) and the sky stay placed by the world.
 *
 * OWNERSHIP: the Depth3 owns the list of runs (freed by depth3_shutdown);
 * a Depth3Space is a value, copied by depth3_set_space. A collecting pass
 * keeps no list: it counts the runs (Depth3.space_count), which is how a
 * test sees a prop ask for one.
 *
 * Example (as render3d/props3d_build.c draws a skinned crate):
 *     const Depth3Space space = depth3_space(f.o, f.x, f.y, f.z, 0.5f);   // the crate's own frame
 *     depth3_set_space(d, &space);
 *     depth3_set_surface(d, 3);                      // its pictures (render3d/depth3d_surface.h)
 *     shape_box_in(d, &f, vec3(0, 0.5f, 0), vec3(0.5f, 0.5f, 0.5f), white);
 *     depth3_set_surface(d, 0);
 *     depth3_set_space(d, NULL);                     // what follows is placed by the world again
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* Runs of faces with a space of their own, a frame (each one draw call). */
enum { DEPTH3_MAX_SPACES = 2048 };

/* World to a pattern space: a point p of the world is placed in the
 * pictures at (row[0].xyz . p + row[0].w, row[1]..., row[2]...). A value;
 * depth3_space makes one from a point and three axes. */
typedef struct Depth3Space {
    float row[3][4];
} Depth3Space;

/* The space of a thing standing at 'o' with axes x, y, z (length 1, at
 * right angles: a Frame3's), one metre of the pictures over 'size' metres
 * of it (<= 0 counts as 1). Pure. */
Depth3Space depth3_space(Vec3 o, Vec3 x, Vec3 y, Vec3 z, float size);

/* The same space with its pictures moved by 'shift' (in the pictures'
 * metres): two crates side by side given different shifts do not show the
 * same patch. Pure. */
Depth3Space depth3_space_shifted(Depth3Space space, Vec3 shift);

/* Where the world point 'world' is placed in 'space' (the vertex shader's
 * arithmetic on the CPU; the tests use it). 'space' is read only. */
Vec3 depth3_space_point(const Depth3Space *space, Vec3 world);

/* The world direction 'dir' in 'space', length 1 (a face's normal there:
 * it picks which way the pictures are read). 'space' is read only. */
Vec3 depth3_space_dir(const Depth3Space *space, Vec3 dir);

/* Faces added from now on (depth3_polygon, depth3_triangle, the shapes)
 * have their patterns, details and surfaces placed in 'space' (copied);
 * NULL: by the world again, as every frame begins. Nothing outside a frame.
 * A run with no faces costs nothing. */
void depth3_set_space(Depth3 *d, const Depth3Space *space);

/* The space set now into '*out' (out; may be NULL): true if one is set,
 * false (and '*out' untouched) when faces are placed by the world. So code
 * that sets a space for one thing can put back what its caller had. */
bool depth3_space_now(const Depth3 *d, Depth3Space *out);
