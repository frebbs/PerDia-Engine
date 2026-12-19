/* =============================================================================
 * physics/rigid3d_joint.c: the joints' solver (physics/rigid3d.h, JOINTS)
 *
 * A joint is solved as the contacts are (rigid3d_solve.c): each part of it
 * is a constraint "this must not change", corrected by equal and opposite
 * impulses, with a stiff damped spring pulling back what has drifted (the
 * joints' spring: joint_hertz, joint_damping) and the pushes of last step
 * applied first. The parts:
 *   - POINT (ball, hinge, fixed): the anchor on a and the anchor on b stay
 *     together. Three directions at once: the 3 x 3 matrix K says how the
 *     gap's speed answers an impulse, and the impulse is K's inverse times
 *     the speed to take away.
 *       K = (ma + mb) 1 + [ra]x Ia [ra]x^T + [rb]x Ib [rb]x^T
 *     ([r]x is the matrix of "r cross"; the inertia terms say that pushing
 *     off the centre turns the body as well as moving it.)
 *   - TWO AXES (hinge): a's hinge axis stays at right angles to two
 *     directions fixed in b (so b may only turn about it). Two angular
 *     constraints, solved together as a 2 x 2.
 *   - LIMIT and MOTOR (hinge): about the axis only; the limit pushes only
 *     one way, like a contact, and the motor's torque is capped.
 *   - TURN (fixed): b's facing stays what it was seen from a; the error is
 *     the small turn between them (twice the quaternion's x, y, z).
 *   - LENGTH (distance): the anchors stay 'length' apart; a rope only pulls.
 * The anchors are followed through the substeps by each body's turn since
 * the step began (as the contacts are), and the matrices are made again at
 * every visit from the anchors as they are then.
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>

/* One side of a joint as the solver reads it; the world (b = -1) is a side
 * that does not move. */
typedef struct JointSide {
    Rigid3Body *body;      /* NULL: the world */
    Vec3        v, w, moved;
    Quat        rot, turned;
    float       m;
    Rigid3Sym   i;
} JointSide;

static JointSide side_load(Rigid3World *w, int id)
{
    JointSide s = { NULL, vec3(0, 0, 0), vec3(0, 0, 0), vec3(0, 0, 0), quat_identity(), quat_identity(), 0.0f, { 0, 0, 0, 0, 0, 0 } };
    if (id < 0) return s;
    Rigid3Body *b = &r3_bodies(w)[id];
    s.body = b;
    s.v = b->vel;
    s.w = b->spin;
    s.moved = vec3_sub(b->pos, b->prev_pos);
    s.rot = b->rot;
    s.turned = b->turned;
    if (r3_moving(b)) {
        s.m = b->inv_mass;
        s.i = b->inv_inertia;
    }
    return s;
}

static void side_store(const JointSide *s)
{
    if (s->body == NULL || !r3_moving(s->body)) return;
    s->body->vel = s->v;
    s->body->spin = s->w;
}

/* True when the joint is solved this step (one of its bodies moves). */
static bool joint_live(Rigid3World *w, const Rigid3Joint *j)
{
    if (!j->used) return false;
    if (r3_moving(&r3_bodies(w)[j->a])) return true;
    return j->b >= 0 && r3_moving(&r3_bodies(w)[j->b]);
}

/* A linear impulse p at ra (taken from a) and rb (given to b). */
static void push_linear(JointSide *a, JointSide *b, Vec3 ra, Vec3 rb, Vec3 p)
{
    a->v = vec3_sub(a->v, vec3_scale(p, a->m));
    a->w = vec3_sub(a->w, sym_mul(a->i, vec3_cross(ra, p)));
    b->v = vec3_add(b->v, vec3_scale(p, b->m));
    b->w = vec3_add(b->w, sym_mul(b->i, vec3_cross(rb, p)));
}

/* An angular impulse L (taken from a, given to b). */
static void push_angular(JointSide *a, JointSide *b, Vec3 l)
{
    a->w = vec3_sub(a->w, sym_mul(a->i, l));
    b->w = vec3_add(b->w, sym_mul(b->i, l));
}

/* [r]x I [r]x^T as a symmetric matrix: column c is r x (I (e_c x r)). */
static Rigid3Sym skew_inertia(Vec3 r, Rigid3Sym i)
{
    const Vec3 c0 = vec3_cross(r, sym_mul(i, vec3_cross(vec3(1, 0, 0), r)));
    const Vec3 c1 = vec3_cross(r, sym_mul(i, vec3_cross(vec3(0, 1, 0), r)));
    const Vec3 c2 = vec3_cross(r, sym_mul(i, vec3_cross(vec3(0, 0, 1), r)));
    return (Rigid3Sym){ c0.x, c1.y, c2.z, c1.x, c2.x, c2.y };
}

/* The anchors now (turned since the step began). */
static void anchors_now(const Rigid3Joint *j, const JointSide *a, const JointSide *b, Vec3 *ra, Vec3 *rb)
{
    *ra = quat_rotate(a->turned, j->ra);
    *rb = quat_rotate(b->turned, j->rb);
}

/* The hinge's axis on a now, in the world. */
static Vec3 hinge_axis(const Rigid3Joint *j, const JointSide *a)
{
    return quat_rotate(a->rot, j->axis_a);
}

/* The hinge's two directions on b now: u_i = b_i x axis (see the top). */
static void hinge_dirs(const Rigid3Joint *j, const JointSide *b, Vec3 axis, Vec3 *u1, Vec3 *u2, float *c1, float *c2)
{
    const Vec3 b1 = quat_rotate(b->rot, j->perp_b1), b2 = quat_rotate(b->rot, j->perp_b2);
    *u1 = vec3_cross(b1, axis);
    *u2 = vec3_cross(b2, axis);
    *c1 = vec3_dot(axis, b1);
    *c2 = vec3_dot(axis, b2);
}

/* The distance joint's direction from a's anchor to b's and its length. */
static Vec3 distance_dir(const Rigid3Joint *j, const JointSide *a, const JointSide *b, Vec3 ra, Vec3 rb, float *len)
{
    const Vec3 d = vec3_add(vec3_add(j->gap, vec3_sub(b->moved, a->moved)), vec3_sub(vec3_sub(rb, j->rb), vec3_sub(ra, j->ra)));
    *len = vec3_length(d);
    return *len > 1.0e-6f ? vec3_scale(d, 1.0f / *len) : vec3(0, 1, 0);
}

void r3_prepare_joints(Rigid3World *w, float h)
{
    (void)h;
    for (int n = 0; n < w->joint_count; n++) {
        Rigid3Joint *j = &r3_joints(w)[n];
        if (!joint_live(w, j)) continue;
        const JointSide a = side_load(w, j->a), b = side_load(w, j->b);
        const Vec3 pa = j->a >= 0 ? r3_bodies(w)[j->a].pos : vec3(0, 0, 0);
        const Vec3 pb = j->b >= 0 ? r3_bodies(w)[j->b].pos : vec3(0, 0, 0);
        j->ra = quat_rotate(a.rot, j->local_a);
        j->rb = j->b >= 0 ? quat_rotate(b.rot, j->local_b) : j->local_b;
        j->gap = vec3_sub(vec3_add(pb, j->rb), vec3_add(pa, j->ra));
    }
}

void r3_warm_joints(Rigid3World *w)
{
    for (int n = 0; n < w->joint_count; n++) {
        Rigid3Joint *j = &r3_joints(w)[n];
        if (!joint_live(w, j)) continue;
        JointSide a = side_load(w, j->a), b = side_load(w, j->b);
        Vec3 ra, rb;
        anchors_now(j, &a, &b, &ra, &rb);
        if (j->kind == RIGID3_JOINT_DISTANCE) {
            float len;
            push_linear(&a, &b, ra, rb, vec3_scale(distance_dir(j, &a, &b, ra, rb, &len), j->axial_impulse));
        } else {
            push_linear(&a, &b, ra, rb, j->linear_impulse);
        }
        if (j->kind == RIGID3_JOINT_HINGE) {
            const Vec3 axis = hinge_axis(j, &a);
            Vec3 u1, u2;
            float c1, c2;
            hinge_dirs(j, &b, axis, &u1, &u2, &c1, &c2);
            const Vec3 l = vec3_add(vec3_scale(u1, j->angular_impulse.x), vec3_scale(u2, j->angular_impulse.y));
            push_angular(&a, &b, vec3_add(l, vec3_scale(axis, j->motor_impulse + j->lower_impulse - j->upper_impulse)));
        } else if (j->kind == RIGID3_JOINT_FIXED) {
            push_angular(&a, &b, j->angular_impulse);
        }
        side_store(&a);
        side_store(&b);
    }
}

/* The point part: the two anchors together. */
static void solve_point(Rigid3Joint *j, JointSide *a, JointSide *b, Rigid3Soft soft, bool push)
{
    Vec3 ra, rb;
    anchors_now(j, a, b, &ra, &rb);
    const Vec3 c = vec3_add(vec3_add(j->gap, vec3_sub(b->moved, a->moved)), vec3_sub(vec3_sub(rb, j->rb), vec3_sub(ra, j->ra)));
    const Vec3 cdot = vec3_sub(vec3_add(b->v, vec3_cross(b->w, rb)), vec3_add(a->v, vec3_cross(a->w, ra)));
    Rigid3Sym k = sym_add(skew_inertia(ra, a->i), skew_inertia(rb, b->i));
    k.xx += a->m + b->m;
    k.yy += a->m + b->m;
    k.zz += a->m + b->m;
    const Vec3 bias = push ? vec3_scale(c, soft.bias_rate) : vec3(0, 0, 0);
    const float ms = push ? soft.mass_scale : 1.0f, is = push ? soft.impulse_scale : 0.0f;
    const Vec3 want = sym_mul(sym_inverse(k), vec3_add(cdot, bias));
    const Vec3 imp = vec3_sub(vec3_scale(want, -ms), vec3_scale(j->linear_impulse, is));
    j->linear_impulse = vec3_add(j->linear_impulse, imp);
    push_linear(a, b, ra, rb, imp);
}

/* The hinge's two axes, solved together. */
static void solve_hinge_axes(Rigid3Joint *j, JointSide *a, JointSide *b, Rigid3Soft soft, bool push)
{
    const Vec3 axis = hinge_axis(j, a);
    Vec3 u1, u2;
    float c1, c2;
    hinge_dirs(j, b, axis, &u1, &u2, &c1, &c2);
    const Rigid3Sym m = sym_add(a->i, b->i);
    const float k11 = vec3_dot(u1, sym_mul(m, u1)), k12 = vec3_dot(u1, sym_mul(m, u2)), k22 = vec3_dot(u2, sym_mul(m, u2));
    const float det = k11 * k22 - k12 * k12;
    if (!(det > 1.0e-20f)) return;
    const Vec3 dw = vec3_sub(b->w, a->w);
    const float r1 = vec3_dot(dw, u1) + (push ? soft.bias_rate * c1 : 0.0f);
    const float r2 = vec3_dot(dw, u2) + (push ? soft.bias_rate * c2 : 0.0f);
    const float ms = push ? soft.mass_scale : 1.0f, is = push ? soft.impulse_scale : 0.0f;
    const float i1 = -ms * (k22 * r1 - k12 * r2) / det - is * j->angular_impulse.x;
    const float i2 = -ms * (k11 * r2 - k12 * r1) / det - is * j->angular_impulse.y;
    j->angular_impulse.x += i1;
    j->angular_impulse.y += i2;
    push_angular(a, b, vec3_add(vec3_scale(u1, i1), vec3_scale(u2, i2)));
}

/* One side of the hinge's limit: 'c' how far inside it (below 0: past it),
 * 'sign' 1 for the lower, -1 for the upper; '*acc' its total push. */
static void solve_limit_side(JointSide *a, JointSide *b, Vec3 axis, float mass, float c, float sign, float *acc, Rigid3Soft soft,
                             float inv_h, bool push)
{
    float bias = 0.0f, ms = 1.0f, is = 0.0f;
    if (c > 0.0f) {
        bias = c * inv_h;
    } else if (push) {
        bias = soft.bias_rate * c;
        ms = soft.mass_scale;
        is = soft.impulse_scale;
    }
    const float cdot = sign * vec3_dot(vec3_sub(b->w, a->w), axis);
    const float imp = -mass * ms * (cdot + bias) - is * *acc;
    const float total = SDL_max(*acc + imp, 0.0f);
    const float change = total - *acc;
    *acc = total;
    push_angular(a, b, vec3_scale(axis, sign * change));
}

/* The hinge's motor and limits, about its axis. */
static void solve_hinge_turn(Rigid3Joint *j, JointSide *a, JointSide *b, Rigid3Soft soft, float h, bool push)
{
    const Vec3 axis = hinge_axis(j, a);
    const float k = vec3_dot(axis, sym_mul(sym_add(a->i, b->i), axis));
    if (!(k > 0.0f)) return;
    const float mass = 1.0f / k;
    if (j->motor_torque > 0.0f) {
        const float cdot = vec3_dot(vec3_sub(b->w, a->w), axis);
        const float most = j->motor_torque * h;
        const float total = SDL_clamp(j->motor_impulse - mass * (cdot - j->motor_speed), -most, most);
        push_angular(a, b, vec3_scale(axis, total - j->motor_impulse));
        j->motor_impulse = total;
    }
    if (!j->limit) return;
    const Vec3 ra = quat_rotate(a->rot, j->ref_a), rb = quat_rotate(b->rot, j->ref_b);
    const float angle = rigid3_atan2(vec3_dot(vec3_cross(ra, rb), axis), vec3_dot(ra, rb));
    solve_limit_side(a, b, axis, mass, angle - j->lower, 1.0f, &j->lower_impulse, soft, 1.0f / h, push);
    solve_limit_side(a, b, axis, mass, j->upper - angle, -1.0f, &j->upper_impulse, soft, 1.0f / h, push);
}

/* The fixed joint's turn: b keeps its facing seen from a. */
static void solve_fixed_turn(Rigid3Joint *j, JointSide *a, JointSide *b, Rigid3Soft soft, bool push)
{
    Quat e = quat_mul(b->rot, quat_conjugate(quat_mul(a->rot, j->rel_rot)));
    if (e.w < 0.0f) e = (Quat){ -e.x, -e.y, -e.z, -e.w };
    const Vec3 c = vec3(2.0f * e.x, 2.0f * e.y, 2.0f * e.z);
    const Vec3 cdot = vec3_sub(b->w, a->w);
    const Vec3 bias = push ? vec3_scale(c, soft.bias_rate) : vec3(0, 0, 0);
    const float ms = push ? soft.mass_scale : 1.0f, is = push ? soft.impulse_scale : 0.0f;
    const Vec3 want = sym_mul(sym_inverse(sym_add(a->i, b->i)), vec3_add(cdot, bias));
    const Vec3 imp = vec3_sub(vec3_scale(want, -ms), vec3_scale(j->angular_impulse, is));
    j->angular_impulse = vec3_add(j->angular_impulse, imp);
    push_angular(a, b, imp);
}

/* The distance joint: the length kept (a rope: only not longer). */
static void solve_distance(Rigid3Joint *j, JointSide *a, JointSide *b, Rigid3Soft soft, float inv_h, bool push)
{
    Vec3 ra, rb;
    anchors_now(j, a, b, &ra, &rb);
    float len;
    const Vec3 n = distance_dir(j, a, b, ra, rb, &len);
    const Vec3 an = vec3_cross(ra, n), bn = vec3_cross(rb, n);
    const float k = a->m + b->m + vec3_dot(an, sym_mul(a->i, an)) + vec3_dot(bn, sym_mul(b->i, bn));
    if (!(k > 0.0f)) return;
    const float c = len - j->length;
    const float cdot = vec3_dot(vec3_sub(vec3_add(b->v, vec3_cross(b->w, rb)), vec3_add(a->v, vec3_cross(a->w, ra))), n);
    float bias = 0.0f, ms = 1.0f, is = 0.0f;
    if (j->rope && c < 0.0f) {
        bias = c * inv_h;   /* slack: may tighten up to its length, no more */
    } else if (push) {
        bias = soft.bias_rate * c;
        ms = soft.mass_scale;
        is = soft.impulse_scale;
    }
    const float imp = -ms * (cdot + bias) / k - is * j->axial_impulse;
    float total = j->axial_impulse + imp;
    if (j->rope) total = SDL_min(total, 0.0f);   /* a rope pulls (b towards a) only */
    const float change = total - j->axial_impulse;
    j->axial_impulse = total;
    push_linear(a, b, ra, rb, vec3_scale(n, change));
}

void r3_solve_joints(Rigid3World *w, float h, bool push)
{
    const Rigid3Soft soft = r3_soft(SDL_min(w->joint_hertz, 0.25f / h), w->joint_damping, h);
    for (int n = 0; n < w->joint_count; n++) {
        Rigid3Joint *j = &r3_joints(w)[n];
        if (!joint_live(w, j)) continue;
        JointSide a = side_load(w, j->a), b = side_load(w, j->b);
        if (j->kind == RIGID3_JOINT_DISTANCE) {
            solve_distance(j, &a, &b, soft, 1.0f / h, push);
        } else {
            if (j->kind == RIGID3_JOINT_HINGE) solve_hinge_turn(j, &a, &b, soft, h, push);
            if (j->kind == RIGID3_JOINT_HINGE) solve_hinge_axes(j, &a, &b, soft, push);
            if (j->kind == RIGID3_JOINT_FIXED) solve_fixed_turn(j, &a, &b, soft, push);
            solve_point(j, &a, &b, soft, push);
        }
        side_store(&a);
        side_store(&b);
    }
}
