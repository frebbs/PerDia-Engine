/* =============================================================================
 * physics/rigid3d.c: the rigid body world's bookkeeping (physics/rigid3d.h)
 *
 * Starting a world in the caller's block, adding and removing bodies, hulls
 * and joints, waking, the small sums every part uses (the tangents of a
 * normal, a portable atan2) and the fingerprint. The step itself is in
 * rigid3d_step.c, the collisions in rigid3d_collide.c and rigid3d_sat.c, the
 * solver in rigid3d_solve.c and rigid3d_joint.c, the questions (rays, the
 * walking body's traces, poses) in rigid3d_query.c.
 *
 * NUMBERS, NOT POINTERS. A body is its index in the block's body array; a
 * free slot has 'used' 0 and the next rigid3_add takes the lowest free one.
 * A removed body's manifolds go at once (their list is kept in key order:
 * removing from it keeps the order) and its joints with it.
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>

/* ---- The world ------------------------------------------------------------------ */

bool rigid3_init(Rigid3World *w, Uint32 bytes, int max_bodies, int max_hulls, int max_joints, int max_manifolds)
{
    if (w == NULL || max_bodies < 1 || max_hulls < 1 || max_joints < 1 || max_manifolds < 1 || max_bodies > RIGID3_MAX_BODIES) return false;
    /* The arrays one after another, as RIGID3_STORE declares them: every
     * type's size is a multiple of 4 and every field 4 bytes or bytes in
     * fours, so the compiler leaves no gap and these sums are its offsets. */
    Uint64 off = sizeof(Rigid3World);
    const Uint64 o_bodies = off;
    off += (Uint64)max_bodies * sizeof(Rigid3Body);
    const Uint64 o_hulls = off;
    off += (Uint64)max_hulls * sizeof(Rigid3Hull);
    const Uint64 o_joints = off;
    off += (Uint64)max_joints * sizeof(Rigid3Joint);
    const Uint64 o_manifolds = off;
    off += (Uint64)max_manifolds * sizeof(Rigid3Manifold);
    const Uint64 o_slots = off;
    off += (Uint64)max_manifolds * sizeof(Sint32);
    const Uint64 o_slots2 = off;
    off += (Uint64)max_manifolds * sizeof(Sint32);
    const Uint64 o_keys = off;
    off += (Uint64)max_manifolds * sizeof(Uint32);
    const Uint64 o_order = off;
    off += (Uint64)max_bodies * sizeof(Sint32);
    if (off != bytes) return false;
    SDL_memset(w, 0, bytes);
    w->bytes = bytes;
    w->max_bodies = max_bodies;
    w->max_hulls = max_hulls;
    w->max_joints = max_joints;
    w->max_manifolds = max_manifolds;
    w->off_bodies = (Uint32)o_bodies;
    w->off_hulls = (Uint32)o_hulls;
    w->off_joints = (Uint32)o_joints;
    w->off_manifolds = (Uint32)o_manifolds;
    w->off_slots = (Uint32)o_slots;
    w->off_slots2 = (Uint32)o_slots2;
    w->off_keys = (Uint32)o_keys;
    w->off_order = (Uint32)o_order;
    w->gravity = vec3(0.0f, -9.81f, 0.0f);
    w->substeps = 4;
    w->contact_hertz = 60.0f;
    w->contact_damping = 10.0f;
    w->joint_hertz = 60.0f;
    w->joint_damping = 2.0f;
    w->restitution_speed = 1.0f;
    w->max_speed = 100.0f;
    w->max_spin = 100.0f;
    return true;
}

const Rigid3Body *rigid3_bodies(const Rigid3World *w)
{
    return r3_cbodies(w);
}

const Rigid3Body *rigid3_body(const Rigid3World *w, int id)
{
    if (id < 0 || id >= w->body_count || !r3_cbodies(w)[id].used) return NULL;
    return &r3_cbodies(w)[id];
}

const Rigid3Joint *rigid3_joints(const Rigid3World *w)
{
    return (const Rigid3Joint *)((const unsigned char *)w + w->off_joints);
}

const Rigid3Manifold *rigid3_manifold_at(const Rigid3World *w, int i)
{
    if (i < 0 || i >= w->manifold_count) return NULL;
    const Sint32 *slots = (const Sint32 *)((const unsigned char *)w + w->off_slots);
    return &((const Rigid3Manifold *)((const unsigned char *)w + w->off_manifolds))[slots[i]];
}

const Rigid3Hull *rigid3_hull(const Rigid3World *w, int hull)
{
    if (hull < 0 || hull >= w->hull_count) return NULL;
    return &r3_chulls(w)[hull];
}

/* FNV-1a over 'n' bytes, onto 'h'. */
static Uint64 fnv(Uint64 h, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

Uint64 rigid3_fingerprint(const Rigid3World *w)
{
    Uint64 h = 14695981039346656037ull;
    h = fnv(h, &w->steps, sizeof w->steps);
    for (int i = 0; i < w->body_count; i++) {
        const Rigid3Body *b = &r3_cbodies(w)[i];
        if (!b->used) continue;
        h = fnv(h, &b->pos, sizeof b->pos);
        h = fnv(h, &b->rot, sizeof b->rot);
        h = fnv(h, &b->vel, sizeof b->vel);
        h = fnv(h, &b->spin, sizeof b->spin);
        h = fnv(h, &b->asleep, sizeof b->asleep);
    }
    return h;
}

/* ---- Small sums ------------------------------------------------------------------- */

float rigid3_atan2(float y, float x)
{
    const float ax = SDL_fabsf(x), ay = SDL_fabsf(y);
    const float hi = SDL_max(ax, ay), lo = SDL_min(ax, ay);
    if (hi == 0.0f) return 0.0f;
    /* atan(z) for z in 0 .. 1 by a polynomial in z^2 (Abramowitz and
     * Stegun 4.4.49 style, error about 1e-5), then the octant. */
    const float z = lo / hi, z2 = z * z;
    float a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f + z2 * -0.01172120f)))));
    if (ay > ax) a = 0.5f * SDL_PI_F - a;
    if (x < 0.0f) a = SDL_PI_F - a;
    return y < 0.0f ? -a : a;
}

void rigid3_tangents(Vec3 n, Vec3 *t1, Vec3 *t2)
{
    /* Cross n with the axis it is least along (more than about 0.577 of a
     * unit vector is along one axis at least): never near zero. */
    Vec3 t = SDL_fabsf(n.x) >= 0.57735f ? vec3(n.y, -n.x, 0.0f) : vec3(0.0f, n.z, -n.y);
    t = vec3_scale(t, 1.0f / vec3_length(t));
    *t1 = t;
    *t2 = vec3_cross(n, t);
}

/* ---- Bodies ----------------------------------------------------------------------- */

Rigid3BodyDef rigid3_body_def(Rigid3Shape shape, Vec3 size)
{
    return (Rigid3BodyDef){
        .motion = RIGID3_DYNAMIC, .shape = shape, .size = size, .hull = -1, .rot = quat_identity(), .density = 500.0f,
        .friction = 0.6f, .linear_damping = 0.0f, .angular_damping = 0.05f, .rolling = 0.01f, .category = 1u, .mask = 0xFFFFFFFFu, .user = -1,
    };
}

/* True when the definition can make a body. */
static bool def_usable(const Rigid3World *w, const Rigid3BodyDef *d)
{
    if (d->shape == RIGID3_HULL) return d->hull >= 0 && d->hull < w->hull_count;
    if (!(d->size.x > 0.0f)) return false;
    if (d->shape == RIGID3_CAPSULE) return d->size.y >= 0.0f;
    if (d->shape == RIGID3_BOX) return d->size.y > 0.0f && d->size.z > 0.0f;
    return d->shape == RIGID3_SPHERE;
}

int rigid3_add(Rigid3World *w, const Rigid3BodyDef *def)
{
    if (def == NULL || !def_usable(w, def)) return -1;
    Rigid3Body *bodies = r3_bodies(w);
    int id = 0;
    while (id < w->body_count && bodies[id].used) id++;
    if (id >= w->max_bodies) return -1;
    Rigid3Body *b = &bodies[id];
    SDL_zerop(b);
    b->used = 1;
    b->motion = (Uint32)def->motion;
    b->shape = (Uint32)def->shape;
    b->hull = def->shape == RIGID3_HULL ? def->hull : -1;
    b->size = def->shape == RIGID3_HULL ? vec3(0, 0, 0) : def->size;
    b->pos = b->prev_pos = def->pos;
    b->rot = b->prev_rot = quat_normalise(def->rot);
    b->turned = quat_identity();
    b->vel = def->vel;
    b->spin = def->spin;
    if (def->motion == RIGID3_DYNAMIC) {
        float mass;
        Rigid3Sym inertia;
        r3_mass_props(w, def->shape, b->size, b->hull, def->density, &mass, &inertia);
        if (def->mass > 0.0f && mass > 0.0f) {   /* the same shape of mass, scaled to the mass asked */
            const float k = def->mass / mass;
            inertia = (Rigid3Sym){ inertia.xx * k, inertia.yy * k, inertia.zz * k, inertia.xy * k, inertia.xz * k, inertia.yz * k };
            mass = def->mass;
        }
        b->inv_mass = mass > 0.0f ? 1.0f / mass : 0.0f;
        b->inv_inertia_local = sym_inverse(inertia);
        b->inv_inertia = sym_rotate(b->inv_inertia_local, b->rot);
    }
    if (def->motion == RIGID3_STATIC) b->vel = b->spin = vec3(0, 0, 0);
    b->friction = def->friction;
    b->restitution = def->restitution;
    b->linear_damping = def->linear_damping;
    b->angular_damping = def->angular_damping;
    b->push_limit = def->push_limit;
    b->rolling = SDL_max(def->rolling, 0.0f);
    b->extent = r3_extent(w, def->shape, b->size, b->hull);
    b->island = -1;
    b->category = def->category;
    b->mask = def->mask;
    b->box = r3_shape_bounds(w, b);
    b->user = def->user;
    if (id == w->body_count) w->body_count++;
    r3_order(w)[w->order_count++] = id;   /* the sweep sorts it into place */
    return id;
}

/* Wakes the bodies in the manifolds of body 'id'. */
static void wake_touching(Rigid3World *w, int id)
{
    for (int i = 0; i < w->manifold_count; i++) {
        const Rigid3Manifold *m = &r3_manifolds(w)[r3_slots(w)[i]];
        if (m->a == id) rigid3_wake(w, m->b);
        if (m->b == id) rigid3_wake(w, m->a);
    }
}

void rigid3_remove(Rigid3World *w, int id)
{
    if (rigid3_body(w, id) == NULL) return;
    wake_touching(w, id);
    /* Its manifolds go, the list keeping its order. */
    Sint32 *slots = r3_slots(w);
    int kept = 0;
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m = &r3_manifolds(w)[slots[i]];
        if (m->a == id || m->b == id) {
            SDL_zerop(m);
            continue;
        }
        slots[kept++] = slots[i];
    }
    w->manifold_count = kept;
    for (int j = 0; j < w->joint_count; j++) {
        const Rigid3Joint *jt = &r3_joints(w)[j];
        if (jt->used && (jt->a == id || jt->b == id)) rigid3_remove_joint(w, j);
    }
    Sint32 *order = r3_order(w);
    int n = 0;
    for (int i = 0; i < w->order_count; i++) {
        if (order[i] != id) order[n++] = order[i];
    }
    w->order_count = n;
    SDL_zerop(&r3_bodies(w)[id]);
    while (w->body_count > 0 && !r3_bodies(w)[w->body_count - 1].used) w->body_count--;
}

/* True when every plane of 'b' faces along an axis (it is a box). */
static bool brush_is_box(const Brush3 *b)
{
    if (b->plane_count != 6) return false;
    for (int i = 0; i < 6; i++) {
        const Vec3 n = b->planes[i].normal;
        const float big = SDL_max(SDL_fabsf(n.x), SDL_max(SDL_fabsf(n.y), SDL_fabsf(n.z)));
        if (big < 0.99999f) return false;
    }
    return true;
}

int rigid3_add_brush(Rigid3World *w, const Brush3 *b, float friction, float restitution, int user)
{
    if (b == NULL) return -1;
    Rigid3BodyDef def = rigid3_body_def(RIGID3_BOX, vec3_scale(vec3_sub(b->maxs, b->mins), 0.5f));
    def.motion = RIGID3_STATIC;
    def.pos = vec3_scale(vec3_add(b->mins, b->maxs), 0.5f);
    def.friction = friction;
    def.restitution = restitution;
    def.user = user;
    if (!brush_is_box(b)) {
        def.shape = RIGID3_HULL;
        def.hull = rigid3_add_hull(w, b, &def.pos);
        if (def.hull < 0) return -1;
    }
    return rigid3_add(w, &def);
}

void rigid3_wake(Rigid3World *w, int id)
{
    if (rigid3_body(w, id) == NULL) return;
    Rigid3Body *b = &r3_bodies(w)[id];
    b->asleep = 0;
    b->sleep_time = 0.0f;
}

void rigid3_set_pose(Rigid3World *w, int id, Vec3 pos, Quat rot, Vec3 vel, Vec3 spin)
{
    if (rigid3_body(w, id) == NULL) return;
    wake_touching(w, id);
    Rigid3Body *b = &r3_bodies(w)[id];
    b->pos = b->prev_pos = pos;
    b->rot = b->prev_rot = quat_normalise(rot);
    b->turned = quat_identity();
    if (b->motion != RIGID3_STATIC) {
        b->vel = vel;
        b->spin = spin;
    }
    if (b->motion == RIGID3_DYNAMIC) b->inv_inertia = sym_rotate(b->inv_inertia_local, b->rot);
    b->box = r3_shape_bounds(w, b);
    rigid3_wake(w, id);
}

void rigid3_move_kinematic(Rigid3World *w, int id, Vec3 pos, Quat rot, float dt)
{
    if (rigid3_body(w, id) == NULL || !(dt > 0.0f)) return;
    Rigid3Body *b = &r3_bodies(w)[id];
    if (b->motion != RIGID3_KINEMATIC) return;
    b->vel = vec3_scale(vec3_sub(pos, b->pos), 1.0f / dt);
    /* The turn from now to 'rot', short way round: for a small turn its
     * quaternion's (x, y, z) is the axis times half the angle. */
    Quat d = quat_mul(quat_normalise(rot), quat_conjugate(b->rot));
    if (d.w < 0.0f) d = (Quat){ -d.x, -d.y, -d.z, -d.w };
    b->spin = vec3_scale(vec3(d.x, d.y, d.z), 2.0f / dt);
}

void rigid3_apply_impulse(Rigid3World *w, int id, Vec3 impulse, Vec3 at)
{
    if (rigid3_body(w, id) == NULL) return;
    Rigid3Body *b = &r3_bodies(w)[id];
    if (b->motion != RIGID3_DYNAMIC) return;
    b->vel = vec3_add(b->vel, vec3_scale(impulse, b->inv_mass));
    b->spin = vec3_add(b->spin, sym_mul(b->inv_inertia, vec3_cross(vec3_sub(at, b->pos), impulse)));
    rigid3_wake(w, id);
}

/* ---- Joints ----------------------------------------------------------------------- */

Rigid3JointDef rigid3_joint_def(Rigid3JointKind kind, int a, int b, Vec3 anchor)
{
    return (Rigid3JointDef){ .kind = kind, .a = a, .b = b, .anchor = anchor, .anchor_b = anchor, .axis = vec3(0, 1, 0) };
}

/* A point of the world in body 'id''s own axes (b = -1: the world itself). */
static Vec3 to_local(const Rigid3World *w, int id, Vec3 p)
{
    if (id < 0) return p;
    const Rigid3Body *b = &r3_cbodies(w)[id];
    return quat_rotate(quat_conjugate(b->rot), vec3_sub(p, b->pos));
}

/* A direction of the world in body 'id''s own axes. */
static Vec3 dir_local(const Rigid3World *w, int id, Vec3 d)
{
    return id < 0 ? d : quat_rotate(quat_conjugate(r3_cbodies(w)[id].rot), d);
}

/* Fills the hinge's axes and its angle's zero direction. */
static void hinge_frames(const Rigid3World *w, Rigid3Joint *j, Vec3 axis)
{
    Vec3 p1, p2;
    rigid3_tangents(axis, &p1, &p2);
    j->axis_a = dir_local(w, j->a, axis);
    j->axis_b = dir_local(w, j->b, axis);
    j->perp_b1 = dir_local(w, j->b, p1);
    j->perp_b2 = dir_local(w, j->b, p2);
    j->ref_a = dir_local(w, j->a, p1);
    j->ref_b = dir_local(w, j->b, p1);
}

int rigid3_add_joint(Rigid3World *w, const Rigid3JointDef *def)
{
    if (def == NULL || rigid3_body(w, def->a) == NULL || def->a == def->b) return -1;
    if (def->b >= 0 && rigid3_body(w, def->b) == NULL) return -1;
    const bool dyn_a = r3_cbodies(w)[def->a].motion == RIGID3_DYNAMIC;
    const bool dyn_b = def->b >= 0 && r3_cbodies(w)[def->b].motion == RIGID3_DYNAMIC;
    if (!dyn_a && !dyn_b) return -1;
    int id = 0;
    while (id < w->joint_count && r3_joints(w)[id].used) id++;
    if (id >= w->max_joints) return -1;
    Rigid3Joint *j = &r3_joints(w)[id];
    SDL_zerop(j);
    j->used = 1;
    j->kind = (Uint32)def->kind;
    j->a = def->a;
    j->b = def->b;
    j->rope = def->rope;
    j->limit = def->limit;
    j->collide = def->collide;
    j->local_a = to_local(w, j->a, def->anchor);
    j->local_b = to_local(w, j->b, def->kind == RIGID3_JOINT_DISTANCE ? def->anchor_b : def->anchor);
    j->length = vec3_length(vec3_sub(def->anchor_b, def->anchor));
    j->lower = SDL_min(def->lower, 0.0f);
    j->upper = SDL_max(def->upper, 0.0f);
    j->motor_speed = def->motor_speed;
    j->motor_torque = SDL_max(def->motor_torque, 0.0f);
    hinge_frames(w, j, vec3_normalise(def->axis, vec3(0, 1, 0)));
    const Quat qa = r3_cbodies(w)[j->a].rot, qb = j->b >= 0 ? r3_cbodies(w)[j->b].rot : quat_identity();
    j->rel_rot = quat_mul(quat_conjugate(qa), qb);
    if (id == w->joint_count) w->joint_count++;
    rigid3_wake(w, def->a);
    rigid3_wake(w, def->b);
    return id;
}

void rigid3_remove_joint(Rigid3World *w, int id)
{
    if (id < 0 || id >= w->joint_count || !r3_joints(w)[id].used) return;
    Rigid3Joint *j = &r3_joints(w)[id];
    rigid3_wake(w, j->a);
    rigid3_wake(w, j->b);
    SDL_zerop(j);
    while (w->joint_count > 0 && !r3_joints(w)[w->joint_count - 1].used) w->joint_count--;
}

float rigid3_hinge_angle(const Rigid3World *w, int id)
{
    if (id < 0 || id >= w->joint_count) return 0.0f;
    const Rigid3Joint *j = &rigid3_joints(w)[id];
    if (!j->used || j->kind != RIGID3_JOINT_HINGE) return 0.0f;
    const Quat qa = r3_cbodies(w)[j->a].rot, qb = j->b >= 0 ? r3_cbodies(w)[j->b].rot : quat_identity();
    const Vec3 axis = quat_rotate(qa, j->axis_a), ra = quat_rotate(qa, j->ref_a), rb = quat_rotate(qb, j->ref_b);
    return rigid3_atan2(vec3_dot(vec3_cross(ra, rb), axis), vec3_dot(ra, rb));
}
