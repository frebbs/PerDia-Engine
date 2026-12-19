/* =============================================================================
 * render3d/props3d_hulls_parts.h: the pieces the prop hull builders share
 * (inside the engine's render3d/props3d_hulls*.c only; a game includes
 * render3d/props3d_hulls.h)
 *
 * A HULL WRITER (Props3HullOut) is how one prop's hulls are made: the
 * caller's array and its size, the prop's foot, and a count that goes on
 * rising past the array's end (so the caller learns how many it needs). A
 * builder asks for the next brush with props3i_hull_next, shapes it in the
 * prop's own frame (x to its right, y up from its foot, z the way it
 * faces) as if the prop stood unturned at its foot, and props3i_hull_end
 * turns the lot about the foot by the prop's yaw. A brush past the array's
 * end is built in a spare and thrown away.
 * The 'props3i_' prefix marks these as internal: they may change with no
 * notice in the CHANGELOG.
 *
 * Example (from props3_barrel_hulls in props3d_hulls.c):
 *     Props3HullOut o = props3i_hull_begin(base, out, max);
 *     props3i_hull_prism(&o, vec3(0, 0, 0), 0.0f, b->height, b->radius * 1.04f, sides);
 *     return props3i_hull_end(&o, yaw);
 * ============================================================================= */
#pragma once

#include "physics/brush3d.h"
#include "render3d/props3d.h"

typedef struct Props3HullOut {
    Brush3 *list;      /* BORROWED: the caller's array */
    int     max;       /* its size */
    int     count;     /* hulls asked for so far (may pass 'max') */
    Vec3    at;        /* the prop's foot: the frame's origin, and the pivot of the yaw */
    Brush3  spare;     /* where a hull past the array's end is built */
} Props3HullOut;

/* A writer for a prop at 'at', filling 'list' (room for 'max'; may be NULL with 0). */
Props3HullOut props3i_hull_begin(Vec3 at, Brush3 *list, int max);
/* The next brush to fill (the spare once the array is full). Counts it. */
Brush3 *props3i_hull_next(Props3HullOut *o);
/* Turns the hulls written about the foot by 'yaw'; returns how many the prop has. */
int props3i_hull_end(Props3HullOut *o, float yaw);

/* A box from 'lo' to 'hi' in the prop's frame. */
Brush3 *props3i_hull_box(Props3HullOut *o, Vec3 lo, Vec3 hi);
/* The prop's solid (a box: centre and half sizes) as a hull. */
Brush3 *props3i_hull_solid(Props3HullOut *o, Props3Solid s);
/* A box turned about its own centre 'c': its edges along 'ax', 'ay' and 'az'
 * (unit, at right angles), half sizes 'h' along them. */
Brush3 *props3i_hull_oriented(Props3HullOut *o, Vec3 c, Vec3 ax, Vec3 ay, Vec3 az, Vec3 h);
/* Cuts '*b' by the plane through 'point' (the prop's frame) whose outward normal is 'normal'. */
void props3i_hull_cut(const Props3HullOut *o, Brush3 *b, Vec3 point, Vec3 normal);
/* An upright prism of 'sides' sides standing at 'centre' (x and z; its y is
 * ignored) from height 'y0' to 'y1', its CORNERS 'radius' from the middle, a
 * corner on the frame's x: shape_prism_in's prism. */
Brush3 *props3i_hull_prism(Props3HullOut *o, Vec3 centre, float y0, float y1, float radius, int sides);
