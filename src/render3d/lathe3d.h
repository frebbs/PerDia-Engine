/* =============================================================================
 * render3d/lathe3d.h: solids of revolution, swept beams and window rows
 * for the lit pass
 *
 * Three ways of making detailed hard-surface shapes out of a few numbers,
 * all drawing triangles into a Depth3 (usually a COLLECTING pass, whose
 * vertices then become a retained mesh: render3d/depth3d_mesh.h):
 *
 *   LATHE: a PROFILE, a list of points (r, y) in a half-plane, turned round
 *     the y axis. A domed core, a cone, a spire, or (with a CLOSED profile)
 *     a ring of any cross-section. Each step of the profile is one band of
 *     faces with its own normal, so a sharp edge in the profile stays sharp;
 *     round the axis the normals are smooth.
 *   SWEEP: a rectangle of changing size carried along a path of points: a
 *     beam, a bridge, a curved pylon; capped at both ends.
 *   WINDOW ROW: small glowing rectangles round a circle, standing just off a
 *     lathed surface, some lit and some dark (by a hash of 'seed', so the
 *     same seed gives the same windows).
 *
 * THE PROFILE'S SIDE: walk the profile from its first point to its last
 * with the SOLID ON YOUR RIGHT (r to the right, y up). Going down the outside
 * of a core, the axis is on the right; going outwards along the top of a
 * ring, the ring is below. The faces' normals then point out of the solid.
 * (The lit pass draws both sides of a face, so a profile walked the wrong
 * way still shows; it is only lit as if from inside.)
 *
 * THE COST: a lathe is two triangles for each of its 'segments' steps round
 * the axis for each edge of the profile (one where an end of the edge lies
 * on the axis), so a fine circle on a long profile quickly reaches tens of
 * thousands of triangles. That is why such a shape is drawn ONCE into a
 * collecting pass and kept as a mesh, then placed every frame by instances.
 *
 * Everything is built round the origin, y up: an instance places it. Pure
 * functions of their arguments (the Depth3 is only written to), no
 * allocation. The caller owns every array it passes; they are only read
 * during the call. Used by the labs' LATHE 3D.
 *
 * Example (from labs/game/lab_lathe3d.c, a rib; then a sketch: the shape
 * kept as a mesh, which the lab does with depth3_mesh_refill):
 *     const Lathe3Point p[4] = { { r, y + 0.25f }, { r + 0.35f, y + 0.25f }, { r + 0.35f, y - 0.25f }, { r, y - 0.25f } };
 *     return lathe3_draw(d, p, 4, true, segments, HULL_DARK, plain());
 *     // into a collecting pass round the origin, then one retained mesh
 *     depth3_begin_collect(&c, verts, cap);
 *     (void)depth3_begin(&c, NULL);
 *     (void)lathe3_draw(&c, p, 4, true, 64, paint, pattern);
 *     depth3_end(&c, NULL, NULL);
 *     (void)depth3_mesh_init(&mesh, d, verts, c.count);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"
#include "render3d/shape3d.h"   /* Paint: a colour and a glow */

/* One point of a profile: its distance from the axis (>= 0) and height. */
typedef struct Lathe3Point {
    float r, y;
} Lathe3Point;

/* The profile 'pts' ('count' points, at least 2) turned round the y axis in
 * 'segments' steps (3 or more) over the whole circle. 'closed': the last
 * point joins the first again (a ring). 'pattern' is a material code
 * (depth3_material_code). Returns the triangles drawn (two a step of each
 * profile edge that has any length; a point on the axis makes thin ones,
 * which are skipped). */
int lathe3_draw(Depth3 *d, const Lathe3Point *pts, int count, bool closed, int segments, Paint p, float pattern);

/* A rectangular beam along 'path' ('count' points, at least 2). At point i
 * its cross-section is 2 * half_w[i] wide and 2 * half_h[i] tall, square to
 * the path; 'up' says which way its height points (any direction not along
 * the path; it is made square to the path at each point). Both ends are
 * capped. Returns the triangles drawn. */
int sweep3_draw(Depth3 *d, const Vec3 *path, const float *half_w, const float *half_h, int count, Vec3 up, Paint p,
                float pattern);

/* What a row of windows looks like (a value, copied). */
typedef struct Window3Row {
    float r, y;           /* the circle they stand on: its radius and height */
    float lean;           /* how far the surface they stand on leans out from vertical, radians (0: a wall) */
    float stand_off;      /* how far out from the surface, metres (a little: no flicker with the hull) */
    int   count;          /* windows round the whole circle */
    float half_w, half_h; /* a window's half size, metres */
    float lit_share;      /* 0..1: the share of windows lit (the rest are dark glass) */
    Color lit, dark;      /* a lit window's colour (its glow is 'glow' times it) and a dark one's */
    float glow;           /* a lit window's emissive (above 1 it blooms) */
    Uint32 seed;          /* which windows are lit */
} Window3Row;

/* The row of windows 'w' describes. Returns the triangles drawn. */
int window3_row_draw(Depth3 *d, const Window3Row *w);
