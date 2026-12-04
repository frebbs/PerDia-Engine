/* =============================================================================
 * physics/sdf3d.h: SIGNED DISTANCES to simple solids that may move or spin
 *
 * Each shape answers one question about a point: "how far is it from my
 * surface (below 0: inside), which way is out, and how fast does my surface
 * move there?" (an Sdf3Hit). That is enough to keep a craft out of a big
 * structure built of a few shapes (a ring station, an asteroid, a ship)
 * without brushes or triangles, and to ask whether a straight way past it
 * is clear (render3d/flight3d.h, flight3_way_clear).
 *
 * The shapes (Sdf3Shape, a TAGGED UNION: 'kind' says which member of the
 * union is the live one):
 *   SDF3_BOX: a box in its own axes (an axis-aligned one is given the
 *     world's): a panel, a mast, a hangar.
 *   SDF3_CAPSULE: a segment with a radius round it: a spoke, a pipe, a beam.
 *   SDF3_SECTION: a rectangle in the SECTION of an axis, swept all round
 *     it: radius r0..r1 from the axis, z0..z1 along it. A ring's hull, a
 *     hub; with r0 at or below 0 a solid cylinder.
 * The way out is of length 1. Outside, the distance is exact (Euclidean);
 * inside, it is the depth to the nearest face, so a push of -dist along
 * 'out' puts the point on the surface.
 *
 * MOTION: a shape is given where it is NOW (a spinning spoke is placed at
 * this tick's turn by the caller); its motion only gives the surface's
 * velocity, 'vel' + 'spin' x (p - 'spin_centre'), which a push-out uses so
 * that a craft resting on a spinning hull is carried along, not scraped.
 * A section spinning about its own axis looks the same at every turn: only
 * its velocity changes.
 *
 * sdf3_nearest takes a caller's array of shapes and gives the one nearest
 * (most inside) a point; sdf3_push moves a ball out of every shape it is
 * in and takes away only its speed INTO the surface, measured against the
 * surface's own motion: the speed along the surface is kept.
 *
 * Ownership: every shape, array and result is the caller's (locals, or its
 * World); nothing here keeps a pointer past the call, allocates, draws or
 * reads a clock. Pure functions of their arguments.
 *
 * Example (from labs/game/lab_distances.c, a spinning ring of a section
 * and capsules, a craft kept out of it):
 *     const Vec3 axis = vec3(0.0f, 0.0f, 1.0f), spin = vec3_scale(axis, SPIN);
 *     out[n++] = sdf3_spinning(sdf3_section(STATION_AT, axis, RING_IN, RING_OUT, -RING_HALF, RING_HALF), STATION_AT, spin);
 *     out[n++] = sdf3_spinning(sdf3_capsule(hub_end, rim_end, SPOKE_RADIUS), STATION_AT, spin);
 *     ...
 *     flight3_update(&s->craft, &in, &tune, vec3(0.0f, 1.0f, 0.0f), &still, t->dt);
 *     const Sdf3List now = { shapes, station(s->time, false, shapes) };
 *     s->pushes += sdf3_push(&s->craft.pos, &s->craft.vel, CRAFT_RADIUS, now.shapes, now.count, PUSH_PASSES);
 * ============================================================================= */
#pragma once

#include "render3d/math3d.h"   /* Vec3 */

/* What sdf3_nearest gives when there are no shapes: "nothing near". */
#define SDF3_FAR 1e30f

/* The answer at a point: 'dist' from the surface (below 0: inside, by
 * that much), 'out' the way out (length 1), 'vel' the surface's velocity
 * there (m/s; zero for a still shape). */
typedef struct Sdf3Hit {
    float dist;
    Vec3  out;
    Vec3  vel;
} Sdf3Hit;

/* A box: its middle, its own x and y axes (length 1, at right angles; its
 * z is x cross y) and its HALF sizes along them. */
typedef struct Sdf3Box {
    Vec3 centre;
    Vec3 axis_x, axis_y;
    Vec3 half;
} Sdf3Box;

/* A capsule: every point within 'radius' of the segment 'a'..'b'. */
typedef struct Sdf3Capsule {
    Vec3  a, b;
    float radius;
} Sdf3Capsule;

/* A section swept round an axis: 'centre' on the axis, 'axis' its way
 * (length 1); radius 'r0'..'r1' from the axis (r0 <= 0: a solid cylinder),
 * 'z0'..'z1' along it from 'centre'. */
typedef struct Sdf3Section {
    Vec3  centre, axis;
    float r0, r1, z0, z1;
} Sdf3Section;

/* Which member of Sdf3Shape's union holds the shape. */
typedef enum Sdf3Kind { SDF3_BOX, SDF3_CAPSULE, SDF3_SECTION } Sdf3Kind;

/* One solid and its motion. 'kind' names the live member of the union
 * (reading another is a bug); make one with sdf3_box, sdf3_capsule or
 * sdf3_section, which leave it still, and sdf3_spinning or sdf3_moving to
 * give it a motion. 'vel' + 'spin' x (p - 'spin_centre') is its surface's
 * velocity at p ('spin': the axis times rad/s, right-hand rule). */
typedef struct Sdf3Shape {
    Sdf3Kind kind;
    union {
        Sdf3Box     box;
        Sdf3Capsule capsule;
        Sdf3Section section;
    } as;
    Vec3 vel, spin, spin_centre;
} Sdf3Shape;

/* A still box round 'centre' with its own axes 'axis_x', 'axis_y' (made
 * length 1 here; y is made square to x) and half sizes 'half'. An
 * axis-aligned box: vec3(1, 0, 0) and vec3(0, 1, 0). */
Sdf3Shape sdf3_box(Vec3 centre, Vec3 axis_x, Vec3 axis_y, Vec3 half);

/* A still capsule: the segment 'a'..'b' and 'radius' round it. */
Sdf3Shape sdf3_capsule(Vec3 a, Vec3 b, float radius);

/* A still section round the axis through 'centre' along 'axis' (made
 * length 1 here): radius 'r0'..'r1' (r0 <= 0: solid), 'z0'..'z1' along it. */
Sdf3Shape sdf3_section(Vec3 centre, Vec3 axis, float r0, float r1, float z0, float z1);

/* 'shape' spinning at 'spin' (axis x rad/s) about 'centre'; returned by value. */
Sdf3Shape sdf3_spinning(Sdf3Shape shape, Vec3 centre, Vec3 spin);

/* 'shape' moving at 'vel' (m/s), on top of any spin; returned by value. */
Sdf3Shape sdf3_moving(Sdf3Shape shape, Vec3 vel);

/* The shape's surface velocity at 'p'. */
Vec3 sdf3_velocity(const Sdf3Shape *shape, Vec3 p);

/* The distance, the way out and the surface's velocity at 'p'. */
Sdf3Hit sdf3_hit(const Sdf3Shape *shape, Vec3 p);

/* The nearest (most inside) of 'count' shapes at 'p'; '*which' (may be
 * NULL) its index. No shapes: dist SDF3_FAR, out up, '*which' -1. */
Sdf3Hit sdf3_nearest(const Sdf3Shape *shapes, int count, Vec3 p, int *which);

/* PUSH-OUT of a ball of 'radius' at '*pos': while it is less than 'radius'
 * from the nearest shape (at most 'passes' times: one push may lead into
 * the next shape), it is moved out along the way out to the surface plus
 * 'radius', and the part of '*vel' (may be NULL) going INTO the surface,
 * relative to the surface's own velocity, is taken away; the speed along
 * the surface is kept. Returns how many pushes there were (0: it was
 * clear). The ball may still touch after the last pass in a tight corner. */
int sdf3_push(Vec3 *pos, Vec3 *vel, float radius, const Sdf3Shape *shapes, int count, int passes);

/* A caller's array of shapes, for a distance callback (below). */
typedef struct Sdf3List {
    const Sdf3Shape *shapes;
    int count;
} Sdf3List;

/* A DISTANCE CALLBACK over an Sdf3List ('list' points to one): the nearest
 * shape's distance at 'p', and its way out in '*out' (may be NULL). Its
 * form is flight3d.h's Flight3Distance, so a list can be handed to the
 * autopilot's way checks: (Flight3Way){ .distance = sdf3_list_distance, .user = &list, ... }. */
float sdf3_list_distance(const void *list, Vec3 p, Vec3 *out);
