/* =============================================================================
 * physics/collide3d.h: does this touch that, in 3D?
 *
 * Small questions about simple solid shapes in space, each answered by one
 * pure function: "is this point in that ball?", "where does this ray meet
 * that box?", "this ball moves that far this tick: when does it first touch
 * the wall, and which way does the wall face there?", "this ball is sunk
 * into the wall: which way out is shortest?". Nothing here draws, remembers
 * anything between calls or knows a game: numbers in, numbers out.
 *
 * The shapes are small structs passed BY VALUE (a copy of 16 to 28 bytes is
 * cheaper than following a pointer, and the function cannot change the
 * caller's shape). The one pointer is the result: functions that have more
 * to say than yes or no write it through 'Hit3 *hit' (or 'Vec3 *push'),
 * memory the CALLER owns, usually a local variable. Pass NULL when only the
 * yes or no matters. On a "no" a Hit3 is left exactly as it was; a push is
 * set to (0, 0, 0).
 *
 * Axes as everywhere in render3d: x east, y up, z north.
 *
 * Rules every function here keeps:
 *   - Touching counts: a point ON a surface is in, two balls that just
 *     touch overlap, a ray that grazes a ball hits it.
 *   - A radius or height below zero is taken as zero.
 *   - A box must have min <= max on each axis (aabb3_from_corners sorts
 *     two corners for you). A box with min above max holds no point and
 *     overlaps nothing; rays and sweeps against one are not meaningful.
 *   - A start already inside is a hit at time 0 (see Hit3).
 *   - Nothing divides by zero. A direction or movement of (nearly) zero
 *     length, a segment whose ends coincide, a ray parallel to a surface
 *     and a triangle with no area all have a stated answer below.
 *   - Finite input never gives NaN. Coordinates so large that their squares
 *     do not fit a float (beyond about 1e18) may be answered "no", or with
 *     an infinite distance, rather than exactly.
 *
 * Used by orbit/ (the station's walls and spokes, rocks, shots swept into
 * foes), halls/ (a hitscan ray against a body's box) and the engine's
 * systems/hazards3d.c. Pure functions of their arguments: no state, nothing
 * allocated, nothing kept.
 *
 * Example (from orbit/game/station.c, a ball pushed out of the hub's walls,
 * and halls/game/combat.c, a shot's ray against a body's box):
 *     for (int k = 0; k < STATION_WALLS; k++) {
 *         Vec3 push;   // written only on a "yes"
 *         if (!sphere3_resolve_aabb((Sphere3){ *pos, radius }, station_wall(k), &push)) continue;
 *         *pos = vec3_add(*pos, push);
 *     }
 *     Hit3 hit;   // the caller's memory: a local
 *     if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t < len) { ... }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"   /* Vec3 */

/* A ball. */
typedef struct Sphere3 {
    Vec3  center;
    float radius;
} Sphere3;

/* A box whose faces line up with the axes ("axis-aligned bounding box"),
 * given by its lowest corner (west, bottom, south) and its highest. */
typedef struct Aabb3 {
    Vec3 min, max;
} Aabb3;

/* A ray: from 'origin', onwards along 'dir' without end. 'dir' may have any
 * length; times are counted in multiples of it, so with a dir of length 1
 * a hit's time is its distance. */
typedef struct Ray3 {
    Vec3 origin, dir;
} Ray3;

/* A pill: every point within 'radius' of the segment from a to b. With
 * a == b it is a ball. */
typedef struct Capsule3 {
    Vec3  a, b;
    float radius;
} Capsule3;

/* A cylinder standing upright (a tree trunk, a post): 'base' is the middle
 * of its bottom disc, and it reaches from base.y up to base.y + height. */
typedef struct Cylinder3 {
    Vec3  base;
    float radius, height;
} Cylinder3;

/* Where and how something was hit.
 *   t       for a ray: how many 'dir's along it (the distance, if dir has
 *           length 1), never below 0. For a sweep: the part of the tick's
 *           movement made before touching, 0 .. 1.
 *   point   for a ray: where it meets the surface (the origin itself when
 *           that is inside). For a sweep: the point of the MOVING ball's
 *           surface that touches the obstacle.
 *   normal  length 1, at right angles to the surface that was hit, pointing
 *           out of it towards where the ray or ball came from.
 * A start already inside gives t = 0 and the normal of the nearest way out
 * (from a ball's or capsule's middle; a box's nearest face); exactly in the
 * middle, where no way is nearest, the normal is up. */
typedef struct Hit3 {
    float t;
    Vec3  point;
    Vec3  normal;
} Hit3;

/* A box from two opposite corners in any order. */
Aabb3 aabb3_from_corners(Vec3 a, Vec3 b);

/* A box from its middle and its half sizes (below zero: taken as zero). */
Aabb3 aabb3_from_center(Vec3 center, Vec3 half);

/* --- Overlap: yes or no ----------------------------------------------------- */

/* True if point p is in (or on) ball s. */
bool point3_in_sphere(Vec3 p, Sphere3 s);
/* True if point p is in (or on) box b; never for a box with min above max. */
bool point3_in_aabb(Vec3 p, Aabb3 b);
/* True if the two balls overlap or touch (centres no further apart than the radii added). */
bool sphere3_overlap_sphere(Sphere3 a, Sphere3 b);
/* True if ball s overlaps or touches box b (the box's nearest point is within the radius). */
bool sphere3_overlap_aabb(Sphere3 s, Aabb3 b);
/* True if the two boxes share at least a point (a shared face counts). */
bool aabb3_overlap_aabb(Aabb3 a, Aabb3 b);
/* True if ball s overlaps or touches capsule c (its segment within the two radii). */
bool sphere3_overlap_capsule(Sphere3 s, Capsule3 c);

/* --- Closest points ---------------------------------------------------------- */

/* The point of the segment a-b nearest to p. A segment of no length
 * (a == b) is the point a. */
Vec3 segment3_closest_point(Vec3 a, Vec3 b, Vec3 p);

/* How far p is from the segment a-b (from a, if a == b). */
float segment3_point_distance(Vec3 a, Vec3 b, Vec3 p);

/* The point of the solid box nearest to p: p itself when p is inside. */
Vec3 aabb3_closest_point(Aabb3 b, Vec3 p);

/* --- Rays ------------------------------------------------------------------- */

/* All of these: a ray pointing away from the shape misses it, however near.
 * A ray whose dir is (nearly) zero is a point: it hits a ball, box or
 * capsule its origin is inside (at t = 0) and nothing else. */

/* The first place 'ray' meets ball s. True on a hit, and *hit (NULL: not
 * written) gets the time, the point and the normal pointing out from the
 * ball's middle; an origin inside is a hit at t = 0. */
bool ray3_sphere(Ray3 ray, Sphere3 s, Hit3 *hit);

/* The "slab method": a box is where three slabs cross (west to east, bottom
 * to top, south to north); the ray is inside the box while it is inside all
 * three at once. A ray parallel to a slab must start between its two faces
 * (on a face counts) or it misses. */
bool ray3_aabb(Ray3 ray, Aabb3 b, Hit3 *hit);

/* The first place 'ray' meets capsule c: the nearest of its round side and
 * its two end balls. True on a hit, *hit (may be NULL) as for ray3_sphere. */
bool ray3_capsule(Ray3 ray, Capsule3 c, Hit3 *hit);

/* The triangle a, b, c (Moller-Trumbore). Its FRONT is the side from which
 * a, b, c run anticlockwise: the side cross(b - a, c - a) points to. With
 * 'one_sided' false either side is hit and the normal faces the ray's
 * origin; with it true only a ray arriving at the front hits. A hit on an
 * edge or corner counts. A miss: a ray parallel to the triangle (also one
 * lying in its plane), a triangle with no area (two corners the same, or
 * all three in a line), a ray of no length. */
bool ray3_triangle(Ray3 ray, Vec3 a, Vec3 b, Vec3 c, bool one_sided, Hit3 *hit);

/* The level ground y = h, from above (normal up) or from below (normal
 * down). A level ray (dir.y of zero) never crosses it and misses, even one
 * lying in the ground; any other ray starting exactly on it hits at t = 0. */
bool ray3_ground(Ray3 ray, float h, Hit3 *hit);

/* --- Sweeps: a ball moving in a straight line for one tick -------------------- */

/* All of these: 'moving' is the ball at the start of the tick, 'move' how
 * far it goes this tick (velocity * dt). True if it touches the obstacle
 * on the way; hit->t is then how much of 'move' it may make: put it at
 * center + move * t. A ball that stops short misses. A ball that already
 * touches or overlaps at the start hits at t = 0 whichever way it moves
 * (push it out first with a sphere3_resolve_ function, or it stays stuck).
 * A 'move' of zero hits only in that case. */

/* Ball against a ball standing still (a ray against the still ball grown by
 * the moving one's radius). *hit (may be NULL) is the caller's. */
bool sweep3_sphere_sphere(Sphere3 moving, Vec3 move, Sphere3 still, Hit3 *hit);
/* Ball against a box: the box grown by the radius, with rounded edges and
 * corners, so a ball passing a corner is not stopped early. */
bool sweep3_sphere_aabb(Sphere3 moving, Vec3 move, Aabb3 box, Hit3 *hit);
/* Ball against a capsule standing still (the capsule grown by the radius). */
bool sweep3_sphere_capsule(Sphere3 moving, Vec3 move, Capsule3 still, Hit3 *hit);

/* --- Getting out again, and sliding ------------------------------------------- */

/* All of these: true if ball 's' is sunk into the obstacle, and *push is
 * then the shortest movement of s.center that leaves the two just touching
 * (add it to the ball's position). False, and a push of (0, 0, 0), if they
 * are apart or only touch. A center inside a box or cylinder is pushed out
 * through the nearest face; two shapes with the same middle are pushed
 * apart upwards. Moving a ball and then pushing it out every tick makes it
 * slide along walls: the push only takes away the part of the movement
 * that went INTO the wall. */
bool sphere3_resolve_sphere(Sphere3 s, Sphere3 other, Vec3 *push);
bool sphere3_resolve_aabb(Sphere3 s, Aabb3 b, Vec3 *push);
bool sphere3_resolve_cylinder(Sphere3 s, Cylinder3 c, Vec3 *push);

/* 'move' without its part going into a surface whose normal (length 1) is
 * 'normal': what is left runs along the surface. A move that already leads
 * away from the surface is returned unchanged. For the rest of a tick after
 * a sweep hit: slide the remaining move * (1 - t) along hit.normal. */
Vec3 collide3_slide(Vec3 move, Vec3 normal);

/* --- Upright cylinders -------------------------------------------------------- */

/* True if point p is in (or on) the upright cylinder c, its discs included. */
bool point3_in_cylinder(Vec3 p, Cylinder3 c);

/* The point of the solid cylinder nearest to p: p itself when inside. */
Vec3 cylinder3_closest_point(Cylinder3 c, Vec3 p);

/* True if ball s overlaps or touches the upright cylinder c (its nearest point within the radius). */
bool sphere3_overlap_cylinder(Sphere3 s, Cylinder3 c);
