/* =============================================================================
 * physics/rigid3d_internal.h: what the rigid body files share among
 * themselves (not for games: physics/rigid3d.h is the public side)
 *
 * The world lives in one block of the caller's (RIGID3_STORE). Its arrays
 * are found from the header by byte OFFSETS, never by pointers kept in the
 * block: the accessors below add the offset to the header's own address
 * each time, so a copy of the block (somewhere else in memory) works as
 * well as the original.
 *
 * Also here: the small matrix sums on Rigid3Sym, the shape view the
 * collision code works on (Rigid3Poly: a box or a hull, its corners and
 * planes moved into some frame), and the functions one file of the solver
 * calls in another. Every function is pure apart from what it is handed.
 *
 * Example (from physics/rigid3d_step.c):
 *     Rigid3Manifold *m = &r3_manifolds(w)[r3_slots(w)[i]];   // the i-th manifold in key order
 *     const Rigid3Body *a = &r3_bodies(w)[m->a], *b = &r3_bodies(w)[m->b];
 *     Rigid3Contact c;
 *     if (r3_collide(w, a, b, margin, &c)) update_manifold(m, a, b, &c);
 * ============================================================================= */
#pragma once

#include "physics/rigid3d.h"

/* ---- The arrays in the block ------------------------------------------------------ */

/* The bodies (max_bodies of them). */
static inline Rigid3Body *r3_bodies(Rigid3World *w)
{
    return (Rigid3Body *)((unsigned char *)w + w->off_bodies);
}
/* The hulls (max_hulls). */
static inline Rigid3Hull *r3_hulls(Rigid3World *w)
{
    return (Rigid3Hull *)((unsigned char *)w + w->off_hulls);
}
/* The joints (max_joints). */
static inline Rigid3Joint *r3_joints(Rigid3World *w)
{
    return (Rigid3Joint *)((unsigned char *)w + w->off_joints);
}
/* The manifolds (max_manifolds), alive or free. */
static inline Rigid3Manifold *r3_manifolds(Rigid3World *w)
{
    return (Rigid3Manifold *)((unsigned char *)w + w->off_manifolds);
}
/* The manifolds alive in key order: their slots (manifold_count of them). */
static inline Sint32 *r3_slots(Rigid3World *w)
{
    return (Sint32 *)((unsigned char *)w + w->off_slots);
}
/* The second list of slots, where a step builds the next key order. */
static inline Sint32 *r3_slots2(Rigid3World *w)
{
    return (Sint32 *)((unsigned char *)w + w->off_slots2);
}
/* The candidate pairs' keys of this step (a * max_bodies + b). */
static inline Uint32 *r3_keys(Rigid3World *w)
{
    return (Uint32 *)((unsigned char *)w + w->off_keys);
}
/* The bodies in the sweep's order along x (order_count of them). */
static inline Sint32 *r3_order(Rigid3World *w)
{
    return (Sint32 *)((unsigned char *)w + w->off_order);
}
/* The same, read only ('const' world). */
static inline const Rigid3Body *r3_cbodies(const Rigid3World *w)
{
    return (const Rigid3Body *)((const unsigned char *)w + w->off_bodies);
}
static inline const Rigid3Hull *r3_chulls(const Rigid3World *w)
{
    return (const Rigid3Hull *)((const unsigned char *)w + w->off_hulls);
}

/* ---- Small sums ------------------------------------------------------------------- */

/* m v: a symmetric matrix times a vector. */
static inline Vec3 sym_mul(Rigid3Sym m, Vec3 v)
{
    return vec3(m.xx * v.x + m.xy * v.y + m.xz * v.z,
                m.xy * v.x + m.yy * v.y + m.yz * v.z,
                m.xz * v.x + m.yz * v.y + m.zz * v.z);
}

/* a + b. */
static inline Rigid3Sym sym_add(Rigid3Sym a, Rigid3Sym b)
{
    return (Rigid3Sym){ a.xx + b.xx, a.yy + b.yy, a.zz + b.zz, a.xy + b.xy, a.xz + b.xz, a.yz + b.yz };
}

/* The world's form of a matrix given in a body's axes: R m R^T, where the
 * columns of R are the body's axes (x, y, z) seen in the world. */
Rigid3Sym sym_rotate(Rigid3Sym m, Quat q);

/* The inverse of 'm' (all zeros when it has none, as for a body that does
 * not turn). */
Rigid3Sym sym_inverse(Rigid3Sym m);

/* quat_rotate (render3d/orient3d.h) with the same sums in the same order (so
 * the same bits), written here so the solver's inner loops can inline it. */
static inline Vec3 r3_rotate(Quat q, Vec3 v)
{
    const Vec3 u = vec3(q.x, q.y, q.z);
    const Vec3 t = vec3_scale(vec3_cross(u, v), 2.0f);
    return vec3_add(vec3_add(v, vec3_scale(t, q.w)), vec3_cross(u, t));
}

/* x^2: shorter to read in sums. */
static inline float r3_sq(float x)
{
    return x * x;
}

/* ---- Shapes as the collision code sees them --------------------------------------- */

/* A box or a hull, its corners and face planes moved into one frame (a body's
 * own, another's, or the world), its faces and edges by number. 'hull' points
 * at the topology for the length of one call (a hull of the world, or the
 * box's fixed one): never kept. */
typedef struct Rigid3Poly {
    const Rigid3Hull *hull;                       /* faces' corner lists and the edges */
    int    corner_count, face_count, edge_count;
    Vec3   corners[RIGID3_HULL_CORNERS];
    Plane3 planes[RIGID3_HULL_FACES];
    Vec3   centre;                                /* the centre of mass, in the same frame */
} Rigid3Poly;

/* The hull of a box of half size 'half', in its own axes (its faces and
 * edges in the order of every box). Writes '*out' (the caller's). */
void r3_box_hull(Vec3 half, Rigid3Hull *out);

/* '*p' as body 'b''s shape (a box or a hull) in the frame where the body's
 * centre is at 'pos' and it faces 'rot'. 'box_store' is the caller's room for
 * a box's hull (used when b is a box; 'p->hull' then points at it). */
void r3_poly(Rigid3Poly *p, const Rigid3World *w, const Rigid3Body *b, Vec3 pos, Quat rot, Rigid3Hull *box_store);

/* The box round body 'b' standing at its pos and rot (not grown). */
Rigid3Box r3_shape_bounds(const Rigid3World *w, const Rigid3Body *b);

/* Mass and inertia (about the centre, the body's own axes) of a shape at
 * 'density' kg per cubic metre: writes the mass and the inertia. */
void r3_mass_props(const Rigid3World *w, Rigid3Shape shape, Vec3 size, int hull, float density, float *mass,
                   Rigid3Sym *inertia);

/* The farthest point of a shape from its centre. */
float r3_extent(const Rigid3World *w, Rigid3Shape shape, Vec3 size, int hull);

/* ---- The narrow phase ------------------------------------------------------------- */

/* A manifold's geometry, as the narrow phase finds it (world frame). */
typedef struct Rigid3Contact {
    int   count;
    Vec3  normal;                   /* from a towards b */
    Vec3  point[RIGID3_POINTS];     /* half way between the two surfaces */
    float separation[RIGID3_POINTS];
} Rigid3Contact;

/* The contact between bodies a and b (in that order: the normal points from
 * a to b), keeping points up to 'margin' apart. False when none. */
bool r3_collide(const Rigid3World *w, const Rigid3Body *a, const Rigid3Body *b, float margin, Rigid3Contact *out);

/* Two convex polyhedra 'pa' and 'pb' in ONE frame: their contact, normal
 * from a to b (rigid3d_sat.c). */
bool r3_collide_polys(const Rigid3Poly *pa, const Rigid3Poly *pb, float margin, Rigid3Contact *out);

/* The closest points of segments p0-p1 and q0-q1: '*s' on the first, '*t' on
 * the second. */
void r3_segments_closest(Vec3 p0, Vec3 p1, Vec3 q0, Vec3 q1, Vec3 *s, Vec3 *t);

/* ---- The solver ------------------------------------------------------------------- */

/* Sets the manifolds' and joints' numbers for this step (anchors, masses,
 * approach speeds) from the bodies at the step's start. 'h' is one substep's
 * seconds. Manifolds of sleeping pairs are left alone. */
void r3_prepare_contacts(Rigid3World *w);
void r3_prepare_joints(Rigid3World *w, float h);

/* One substep's parts: warm start, solve (with the push-out spring when
 * 'push'), and after the substeps the bounce. */
void r3_warm_contacts(Rigid3World *w);
void r3_solve_contacts(Rigid3World *w, float h, bool push);
void r3_restitution(Rigid3World *w);
void r3_warm_joints(Rigid3World *w);
void r3_solve_joints(Rigid3World *w, float h, bool push);

/* True when body 'b' is moved by the solver this step (dynamic and awake). */
static inline bool r3_moving(const Rigid3Body *b)
{
    return b->used && b->motion == RIGID3_DYNAMIC && !b->asleep;
}

/* The spring of a soft constraint for a substep of 'h' seconds (Box2D 3.0's
 * b2MakeSoft): 'hertz' how fast it pulls back, 'zeta' its damping (1: just
 * enough not to overshoot). */
typedef struct Rigid3Soft {
    float bias_rate, mass_scale, impulse_scale;
} Rigid3Soft;
/* The spring for 'hertz', damping 'zeta' and a substep of 'h' seconds. */
Rigid3Soft r3_soft(float hertz, float zeta, float h);
