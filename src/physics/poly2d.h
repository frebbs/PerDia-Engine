/* =============================================================================
 * physics/poly2d.h: turned convex polygons in 2D, and their collisions
 *
 * A top-down or side-view body that turns (a square spinning as it slides,
 * a triangle pointing where it goes) collides by its SHAPE, not only by an
 * axis-aligned box. This file holds the shape and the questions a game asks
 * about it:
 *   - Poly2: a convex polygon of up to POLY2_POINTS_MAX corners, held BY
 *     VALUE in a fixed array (no allocation; a pool of them is one array);
 *   - builders: a shape's own corners turned and moved (poly2_turned), a
 *     turned rectangle or square (poly2_rect), a pointed triangle
 *     (poly2_triangle), a regular polygon (poly2_regular), and a shape moved
 *     whole (poly2_translate);
 *   - questions: is a point inside (poly2_contains), which corners of one
 *     shape are inside another (poly2_points_inside: the contact points),
 *     do two shapes overlap and by how little can one be pushed out
 *     (poly2_overlap: the separating axis test, "SAT"), does a circle
 *     overlap and how is it pushed out (poly2_circle), where does a
 *     segment first enter (poly2_ray).
 *
 * The separating axis test, in short: two convex shapes do NOT overlap
 * exactly when some straight line can be drawn between them. For polygons
 * that line, if it exists, runs along one of their edges; so the test looks
 * at each edge's perpendicular (an "axis"), lays both shapes' shadows on
 * it, and asks whether the shadows overlap. One gap: no overlap. No gap on
 * any axis: they overlap, and the axis with the smallest overlap is the
 * shortest way out (the "minimum push-out vector").
 *
 * Corners may go round either way (the code reads the winding from the
 * signed area). The shapes must be CONVEX (no corner pointing inwards); a
 * Poly2 with fewer than 3 corners is empty: it contains nothing and
 * overlaps nothing.
 *
 * Pure functions with no state; every pointer is borrowed for the call: the
 * builders write only into the caller's Poly2, the questions only read
 * their shapes and write only the out-parameters they are given (each may
 * be NULL when the caller does not want it).
 *
 * Example (from labs/game/lab_poly2d.c: the player's shape pushed out of
 * each shape it runs into):
 *     for (int i = 0; i < LAB_POLY2D_SHAPES; i++) {
 *         Poly2 me, other;
 *         player_shape(s, &me);         // built afresh from s->pos and s->angle
 *         obstacle_shape(s, i, &other);
 *         Vec2 push;
 *         if (poly2_overlap(&me, &other, &push)) {
 *             s->pos = vec2_add(s->pos, push);
 *             s->push[i] = vec2_add(s->push[i], push);
 *             touching |= 1u << i;
 *         }
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"

/* The most corners one Poly2 may have. A fixed size, so sizeof(Poly2) is
 * known when compiling and a Poly2 is a plain value (copied with =, kept in
 * a struct, no pointer to free). 8 covers a triangle to an octagon. */
#define POLY2_POINTS_MAX 8

/* A convex polygon: its corners in order round the edge (either way), in
 * world units. 'count' says how many of 'points' are used; under 3 is an
 * empty shape. */
typedef struct Poly2 {
    Vec2 points[POLY2_POINTS_MAX];
    int count;
} Poly2;

/* Fills 'out' with the caller's corners 'local' (in the shape's own frame,
 * round its own origin; 'count' of them, at most POLY2_POINTS_MAX, the rest
 * dropped) turned by 'angle' radians (vec2_rotate) and moved to 'pos'. For
 * shapes that are not regular. 'local' is read only during the call. */
void poly2_turned(Poly2 *out, Vec2 pos, float angle, const Vec2 *local, int count);

/* Fills 'out' with a rectangle centred on 'pos', 'half.x' and 'half.y' from
 * its middle to its sides (in its own frame), turned by 'angle'. A square
 * is half.x == half.y. Corners: (-x, -y), (x, -y), (x, y), (-x, y), turned. */
void poly2_rect(Poly2 *out, Vec2 pos, float angle, Vec2 half);

/* Fills 'out' with a triangle that points along 'angle': its apex 'front'
 * ahead of 'pos' (points[0], first, so a game can ask about the tip), its
 * two back corners 'back' behind and 'half_width' to each side. */
void poly2_triangle(Poly2 *out, Vec2 pos, float angle, float front, float back, float half_width);

/* Fills 'out' with a regular polygon of 'sides' corners (clamped to 3 ..
 * POLY2_POINTS_MAX) round 'pos', each 'radius' from it, the first in the
 * direction 'angle' (the same corners neon_ngon draws). */
void poly2_regular(Poly2 *out, Vec2 pos, float radius, int sides, float angle);

/* Moves every corner of 'p' by 'by' (after a push-out, say). */
void poly2_translate(Poly2 *p, Vec2 by);

/* The mean of the corners: the middle of a regular shape or a rectangle
 * (and inside any convex shape). (0, 0) for a shape with no corners. */
Vec2 poly2_centre(const Poly2 *p);

/* True if 'point' is inside 'p' or on its edge. False for an empty shape. */
bool poly2_contains(const Poly2 *p, Vec2 point);

/* Writes into 'out' (room for 'max') the corners of 'a' that are inside 'b'
 * (or on its edge), in a's order, and returns how many: where two touching
 * shapes meet. Called both ways round (a in b, then b in a) it finds every
 * corner in a contact; two shapes crossing edge through edge with no corner
 * inside (rare, a deep thin cross) give none. 'out' may be NULL with max 0
 * to count only. */
int poly2_points_inside(const Poly2 *a, const Poly2 *b, Vec2 *out, int max);

/* True if 'a' and 'b' overlap (shapes that only touch do not). Then, if
 * 'push' is not NULL, '*push' is the smallest move that takes 'a' out of
 * 'b' (to touching): its direction is the axis of least overlap, its
 * length the depth. Move 'b' by the opposite to push it out of 'a' instead,
 * or each by half. '*push' is left alone when they do not overlap. */
bool poly2_overlap(const Poly2 *a, const Poly2 *b, Vec2 *push);

/* True if the circle at 'centre' of 'radius' overlaps 'p' (touching does
 * not count). Then, if 'push' is not NULL, '*push' is the smallest move
 * that takes the CIRCLE out of 'p': straight away from the nearest point of
 * the edge, or, for a centre inside the shape, out through the nearest edge.
 * Its opposite pushes the polygon off the circle. */
bool poly2_circle(const Poly2 *p, Vec2 centre, float radius, Vec2 *push);

/* Where the segment from 'from' to 'to' first enters 'p'. True on a hit:
 * '*t' (if not NULL) is how far along, 0 at 'from' to 1 at 'to', and
 * '*normal' (if not NULL) the unit direction straight out of the edge it
 * crossed. A segment that starts inside (or on the edge) hits at t = 0
 * with a zero normal when strictly inside. A shot's path of one tick, a
 * line of sight, a laser cut short by what it meets. */
bool poly2_ray(const Poly2 *p, Vec2 from, Vec2 to, float *t, Vec2 *normal);
