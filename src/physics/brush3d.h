/* =============================================================================
 * physics/brush3d.h: convex solids made of planes ("brushes")
 *
 * Pure functions on caller-owned fixed-size data: no state, no drawing, no
 * allocation. Beside it: physics/mover3d.h (brushes that move: doors,
 * lifts), physics/brushgrid3d.h (a grid so a trace tests only the brushes
 * near it) and physics/pmove3d.h (Quake's player movement through them).
 *
 * A BRUSH is the shape levels are made of in the 1990s first-person games:
 * a convex solid described by the PLANES round it. Each plane has a normal
 * pointing OUT of the solid and a distance: a point p is inside the brush
 * when, for every plane, dot(normal, p) <= dist. A box has 6 planes; a ramp
 * is a box with one more, slanted plane cutting a corner off; a column is a
 * prism of 8 sides and a top and bottom.
 *
 * The same planes serve twice:
 *   - DRAWING: each plane's FACE (the part of the plane on the brush) is
 *     found by starting with a big square on the plane and cutting it by
 *     every other plane (brush3_face). Faces of a convex solid are convex
 *     polygons, ready for depth3_polygon.
 *   - COLLISION: a box moved against a brush is a point moved against the
 *     planes pushed out by the box's size, the method of the Quake engine's
 *     "clip brushes" (brush3_trace_clip, below).
 *
 * Axes as in render3d/math3d.h: x east, y up, z north.
 *
 * Used by halls/ (its level is boxes and prisms, drawn face by face and
 * traced) and the engine's systems/doors3d.c and hazards3d.c. A
 * Brush3 is plain data (fixed arrays, no pointers: copy it with '='), about
 * 680 bytes; a level keeps its brushes in a fixed array of its own.
 *
 * Example (from halls/game/level.c and halls/game/world.c):
 *     Brush3 *b = &l->brushes[l->brush_count++];   // the level's fixed array
 *     brush3_box(b, lo, hi, (int)MAT_WALL);
 *     // a trace: begin, clip by each brush it may touch, finish
 *     Trace3 t;
 *     brush3_trace_begin(&t);
 *     for (int i = 0; i < l->brush_count && !t.all_solid; i++) {
 *         if (brush3_trace_may_touch(&l->brushes[i], start, end, half)) brush3_trace_clip(&t, &l->brushes[i], i, start, end, half);
 *     }
 *     brush3_trace_finish(&t, start, end);   // t.end: where the box stops
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"

/* At most this many planes round one brush, points round one face, and
 * edge bevels kept for one brush's traces (see Collision, below). */
enum { BRUSH3_MAX_PLANES = 24, BRUSH3_MAX_FACE_POINTS = 32, BRUSH3_MAX_BEVELS = 16 };

/* The points p with dot(normal, p) <= dist are on its inside. 'normal' has length 1. */
typedef struct Plane3 {
    Vec3  normal;
    float dist;
} Plane3;

/* One convex solid: the planes round it (planes[0 .. plane_count - 1]), the
 * box round it, and the caller's material number. Fill it with brush3_box
 * or brush3_prism, then brush3_cut it. */
typedef struct Brush3 {
    Plane3 planes[BRUSH3_MAX_PLANES];
    int    plane_count;
    /* The box round the whole solid, fitted to its corners after every cut.
     * It sizes the squares the faces are cut from, is a quick first test
     * for collisions, and its planes are the traces' bevels. */
    Vec3   mins, maxs;
    int    material;      /* the caller's own number (what it is made of, how it looks) */
    /* The edge bevels (bevels[0 .. bevel_count - 1]): extra planes for the
     * traces only, found by brush3_cut and brush3_prism (a box has none).
     * Drawing and brush3_contains ignore them. A brush whose planes were
     * written by hand has bevel_count 0 if it was zeroed first: it is then
     * traced without them (only near such edges does that differ). */
    Plane3 bevels[BRUSH3_MAX_BEVELS];
    int    bevel_count;
} Brush3;

/* Fills '*b' (the caller's; everything in it is overwritten) with a box from
 * corner 'mins' to corner 'maxs' (each of mins' coordinates below maxs': they
 * are not sorted, unlike collide3d's aabb3_from_corners). */
void brush3_box(Brush3 *b, Vec3 mins, Vec3 maxs, int material);

/* Cuts the brush by the plane through 'point' whose OUTWARD normal is
 * 'normal' (any length but 0): everything on the normal's side goes. False
 * (and nothing changes) if the brush already has BRUSH3_MAX_PLANES planes or
 * the normal is zero. */
bool brush3_cut(Brush3 *b, Vec3 point, Vec3 normal);

/* Fills '*b' with an upright prism: 'sides' flat sides (3 ..
 * BRUSH3_MAX_PLANES - 2; other counts are clamped) round a circle of
 * 'radius' about the vertical line through 'base' (the middle of its
 * bottom), 'height' tall. The first side faces north (+z). */
void brush3_prism(Brush3 *b, Vec3 base, float radius, float height, int sides, int material);

/* Turns the solid about the upright line through 'pivot' by 'yaw' radians
 * (seen from above, north (+z) turns towards east (+x): a yaw as a walker
 * has one). Its planes are turned, its box and its edge bevels found
 * again. A box turned by anything but a quarter turn is no longer a box:
 * its 'mins' and 'maxs' are the box round the turned solid. */
void brush3_turn(Brush3 *b, Vec3 pivot, float yaw);

/* The face on plane 'plane' of the brush: its corners written to 'out' (an
 * array of the caller's with room for BRUSH3_MAX_FACE_POINTS; a local array
 * is fine), counter-clockwise seen from OUTSIDE (from the side
 * the normal points to). Returns how many: 0 when the plane does not touch
 * the solid (a cut that removed nothing, or a plane made useless by others). */
int brush3_face(const Brush3 *b, int plane, Vec3 *out);

/* True if 'p' is inside the brush, deeper than 'margin' from every plane
 * (a negative margin also counts points that far outside). */
bool brush3_contains(const Brush3 *b, Vec3 p, float margin);

/* The height of the brush's top straight over (x, z): true when the point is
 * inside the brush seen from above and the top face there slopes no more
 * than 'min_normal_y' allows (that face's normal y at least that: 0.7 is
 * about 45 degrees, 1 is flat only); '*top' is then the height. The top is the
 * lowest of the planes that face up; a brush with none, or one the point's
 * column misses, answers false and '*top' stays as it was. Pure; the walking
 * map asks it for every brush over a column (brushgrid3_floors). */
bool brush3_top_at(const Brush3 *b, float x, float z, float min_normal_y, float *top);

/* The area of a flat polygon of 'count' points (for tests and level checks). */
float brush3_polygon_area(const Vec3 *points, int count);

/* ---- Collision: a box swept through brushes ("traces") ----------------------
 *
 * A TRACE moves an upright box (its centre and half size) in a straight
 * line from 'start' to 'end' and says how far it got before touching a
 * brush. The Quake way: a box touching the brush is its centre inside the
 * brush grown by the box, so every plane moves out by dot(|normal|, half)
 * and the box becomes a point. The point's line enters the grown solid
 * where it has crossed in through every plane: the LAST plane it enters
 * by, before it leaves by any. The six planes of the brush's own box
 * (mins, maxs) are always tested too ("bevels"): without them the grown
 * planes of a slanted face would stick out past its corners. So are the
 * brush's EDGE bevels (Brush3.bevels): where two faces slanted off the
 * axes meet, the plane through their edge parallel to an axis, so a box
 * slides past such an edge as close as it really can (Quake's edge
 * bevels). On purpose: a brush with more than BRUSH3_MAX_BEVELS of them
 * keeps the first ones; near the others a box may stop a little early.
 *
 * The box always stops BRUSH3_TRACE_EPSILON short of a surface, so the
 * next trace starts outside it; one with start == end tests whether a box
 * fits where it is (start_solid). */
#define BRUSH3_TRACE_EPSILON (1.0f / 256.0f)

/* The answer of a trace: filled by brush3_trace_begin, narrowed by every
 * _clip, completed by _finish. The caller owns it (usually a local). */
typedef struct Trace3 {
    float fraction;      /* 0..1: the share of the move made before the first touch (1: nothing touched) */
    Vec3  end;           /* where the box's centre stops */
    Vec3  normal;        /* the outward normal of the surface touched (when fraction < 1) */
    int   hit;           /* the caller's number of the brush touched, -1 none */
    bool  start_solid;   /* the box started inside a brush */
    bool  all_solid;     /* ... and never got out of it: the move is refused (fraction 0) */
} Trace3;

/* Starts trace '*t': nothing touched yet (fraction 1, hit -1, no solid flags). */
void brush3_trace_begin(Trace3 *t);

/* Clips the move of the box (centre start..end, 'half' its half size) by
 * one brush, numbered 'index' by the caller: a nearer touch replaces the
 * trace's. Call it for every brush the move might touch, then finish. It
 * does NOT do the cheap box test itself: call brush3_trace_may_touch first
 * (mover3_clip and brushgrid3_trace do both). '*b' is only read. */
void brush3_trace_clip(Trace3 *t, const Brush3 *b, int index, Vec3 start, Vec3 end, Vec3 half);

/* Works out t->end from the fraction: 'end' itself when nothing was touched.
 * Pass the same start and end as to the clips. */
void brush3_trace_finish(Trace3 *t, Vec3 start, Vec3 end);

/* True if the box round the move (start..end grown by 'half') overlaps the
 * brush's own box: the cheap test before brush3_trace_clip. */
bool brush3_trace_may_touch(const Brush3 *b, Vec3 start, Vec3 end, Vec3 half);
