/* =============================================================================
 * render3d/depth3d_cull.h: leaving out what cannot be seen (culling)
 *
 * WHY. The lit pass (render3d/depth3d.h) draws its retained meshes' copies
 * (depth3d_mesh.h) and its ground's rings (depth3d_terrain.h) on the GPU.
 * Sent as they are, every copy and every ring is drawn: behind the eye, far
 * off to the side, and again in each shadow map. The GPU then runs the
 * vertex shader for all of them and throws the triangles away only after.
 * Asking ONE question per copy on the CPU ("could this be on the picture?")
 * is far cheaper: a few multiplications instead of hundreds of vertices.
 *
 * THE VIEW is a FRUSTUM: the part of space the camera sees, a pyramid with
 * its tip at the eye, cut off at the near plane (the lit pass has no far
 * plane). Each of its sides is a PLANE, kept as four numbers (a, b, c, d):
 * a point p is on the inside when a p.x + b p.y + c p.z + d >= 0, and with
 * (a, b, c) of length 1 that sum is the point's DISTANCE from the plane.
 * The planes come straight from the view-projection matrix (each is a sum
 * or difference of two of its rows: the Gribb-Hartmann way), so they are
 * exactly the edges of what the GPU would draw.
 *
 * THE TESTS are all conservative: "outside" only when surely outside.
 *   - a SPHERE (a centre and a radius round a mesh copy) is outside when
 *     its centre is farther than its radius behind ANY one plane;
 *   - a BOX (lowest and highest corners: a block of the ground) when its
 *     corner farthest along a plane's normal is behind that plane;
 *   - a SWEPT sphere (a sphere pushed along a direction for ever: where a
 *     caster's SHADOW can fall, away from the sun) when it is behind a
 *     plane and the push leads farther behind it.
 * Something near a corner of the frustum may pass every plane and still be
 * outside: it is then drawn, which is safe (only a little work wasted).
 *
 * THE SIZE ON SCREEN (depth3_projected_radius): how many pixels of the
 * 1920 x 1080 game picture a sphere's radius covers, from its distance and
 * the field of view: what a game compares to pick a simpler shape far off
 * (a "level of detail"), and what Depth3Reach.min_pixels cuts on.
 *
 * Pure arithmetic: no GPU, no allocation, nothing kept. depth3_end uses it
 * (depth3d_cull.c); the tests and games may too.
 *
 * Example (from depth3d_cull.c, the main pass's view):
 *     float m[16];
 *     depth3_view_projection(scene, aspect, m);
 *     Depth3Frustum view;
 *     depth3_frustum_from_matrix(m, true, &view);
 *     if (!depth3_sphere_visible(&view, centre, radius)) ...   // not drawn
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"   /* RendererCull: the counts, as the benchmark gets them */
#include "render3d/math3d.h"

/* Planes a frustum has at most: left, right, bottom, top, near. */
enum { DEPTH3_FRUSTUM_PLANES = 5 };

/* A convex region as planes (a value: copy it freely). plane[i] holds
 * a, b, c, d with (a, b, c) of length 1, pointing INTO the region. */
typedef struct Depth3Frustum {
    float plane[DEPTH3_FRUSTUM_PLANES][4];
    int   count;   /* planes in use: 4 (the sides only) or 5 (and the near plane) */
} Depth3Frustum;

/* The planes of what matrix 'm' (16 floats, column by column, as
 * depth3_view_projection and depth3_shadow_matrix make) maps inside clip
 * x and y -1..1: its four sides; with 'near' also its near plane (clip z
 * <= w: the lit pass's reversed depth). Without it (a sun's map, drawn with
 * depth clipping off), the region runs for ever both ways along the view.
 * '*out' is written whole. */
void depth3_frustum_from_matrix(const float m[16], bool near, Depth3Frustum *out);

/* False when the sphere at 'centre', 'radius' is surely outside 'f'. */
bool depth3_sphere_visible(const Depth3Frustum *f, Vec3 centre, float radius);

/* False when the box from 'lo' to 'hi' (lo <= hi on each axis) is surely outside 'f'. */
bool depth3_box_visible(const Depth3Frustum *f, Vec3 lo, Vec3 hi);

/* False when the sphere swept from 'centre' along 'dir' (any length > 0)
 * for ever is surely outside 'f': no point of the sphere, moved any
 * distance that way, gets in. The shadow pass asks it with 'dir' pointing
 * away from the sun and 'f' the camera's view: a caster whose shadow
 * cannot fall on anything seen is left out of the shadow map. */
bool depth3_sweep_visible(const Depth3Frustum *f, Vec3 centre, float radius, Vec3 dir);

/* A sphere round everything that is 'radius' from 'centre' in a shape's
 * own space, after the shape is placed as a mesh instance is (pos + x * p.x
 * + y * p.y + z * p.z; render3d/depth3d_mesh.h): '*out_centre' and the
 * returned radius. Any basis (turned, stretched, sheared): the radius is
 * scaled by a bound on how much the basis can lengthen a vector, exactly
 * the longest axis when the axes are at right angles. */
float depth3_sphere_placed(Vec3 centre, float radius, Vec3 pos, Vec3 x, Vec3 y, Vec3 z, Vec3 *out_centre);

/* How many pixels of the 1920-wide game picture a sphere of 'radius' at
 * 'centre' spans from its middle to its edge, seen from 'eye' with a
 * horizontal field of view 'fov_x' (radians): radius / distance times the
 * picture's pixels per unit at distance 1. By the straight distance, not
 * the depth ahead, so it does not change as the eye turns (a level of
 * detail picked by it does not flicker on turning). An eye inside the
 * sphere: a very large number (always big enough). */
float depth3_projected_radius(Vec3 eye, float fov_x, Vec3 centre, float radius);

/* Passes a mesh copy or a block of ground may be drawn in: the main pass
 * and each shadow map (DEPTH3_SHADOW_CASCADES in depth3d.h; a static
 * assertion in depth3d_cull.c keeps the two equal). */
enum { DEPTH3_CULL_PASSES = 3 };
/* Lamps that cast at once, at most (DEPTH3_LAMP_SHADOW_MAX_LAMPS in depth3d_lamp_shadow.h, checked equal there). */
enum { DEPTH3_CULL_LAMPS = 32 };
/* The bit beside the passes' of a casting thing whose sphere meets a casting
 * lamp's (render3d/depth3d_lamp_shadow.h): it is drawn into that lamp's tiles. */
#define DEPTH3_CULL_LAMP_BIT (1u << DEPTH3_CULL_PASSES)

/* What depth3_end works out once a frame for the culling (depth3d_cull.c),
 * kept in the pass (Depth3.cull): read 'counts' to see what it left out,
 * change nothing else (depth3_set_culling turns it off). */
typedef struct Depth3Cull {
    Depth3Frustum view;                            /* the camera's: the main pass */
    Depth3Frustum sun[DEPTH3_CULL_PASSES - 1];     /* each shadow map's four sides */
    Vec3          away;                            /* away from the sun, length 1 (where shadows fall) */
    float         margin[DEPTH3_CULL_PASSES - 1];  /* metres a shadow's sweep is widened by (the map's filter and bias) */
    Vec3          eye;
    float         pixels;      /* game pixels across one unit seen at distance 1 (depth3_projected_radius) */
    Uint32        skip;        /* the benchmark's switches this frame (RENDERER_SKIP_*, render/renderer.h) */
    bool          off;         /* depth3_set_culling(d, false): everything drawn (to compare) */
    Uint32        pass_first[DEPTH3_CULL_PASSES];   /* where each pass's mesh copies start in the instance buffer */
    float         lamp[DEPTH3_CULL_LAMPS][4];       /* the casting lamps' spheres (x, y, z, radius): DEPTH3_CULL_LAMP_BIT */
    int           lamp_count;                       /* ... this frame's (0: no lamp casts) */
    RendererCull  counts;      /* this frame's: copies and blocks there were, and drawn (reported to the renderer) */
} Depth3Cull;

/* The pass's culling on (the default) or off: off, every mesh copy and
 * every block of the ground is drawn in every pass, as before culling (to
 * compare a picture or a time). 'd' is a Depth3 (render3d/depth3d.h). */
struct Depth3;
void depth3_set_culling(struct Depth3 *d, bool on);
