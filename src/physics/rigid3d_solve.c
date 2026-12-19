/* =============================================================================
 * physics/rigid3d_solve.c: the contact solver (physics/rigid3d.h, "How a
 * step works", step 4)
 *
 * SEQUENTIAL IMPULSES. Each contact point is a CONSTRAINT: "the two bodies'
 * surfaces here may not move into each other" (and, for friction, "may not
 * slide, up to friction times the push"). Solving all of them at once is a
 * big system of equations; instead each is solved alone, in turn, by giving
 * the two bodies equal and opposite IMPULSES (sudden pushes, N s) that make
 * its own velocity right, and the round is repeated. Each correction spoils
 * the others a little less each time; with the pushes of last step applied
 * first (WARM STARTING) a resting stack is right after one round.
 *
 * One point's sums, with n the normal (from a to b), ra and rb from the
 * bodies' centres to the point, m the inverse masses and I the inverse
 * inertias (world axes):
 *   the speed at which the surfaces close  vn = dot(vb + wb x rb - va - wa x ra, n)
 *   how hard that is to change             k  = ma + mb + (ra x n).Ia(ra x n) + (rb x n).Ib(rb x n)
 *   the impulse that stops it              p  = -vn / k   (normal_mass is 1 / k)
 *   applied                                va -= ma p n, wa -= Ia (ra x p n); b the other way.
 * The total push of a point may never pull (it stays at or above 0): the
 * new impulse is clamped and only the change applied. Friction's two
 * tangent pushes are held inside a circle of radius friction x push.
 *
 * SOFT CONTACTS. A point sunk in by s (s < 0) also asks for a speed out:
 * bias = rate x s, a spring of contact_hertz with heavy damping, so a deep
 * overlap comes out over a few steps, not in one kick; mass_scale and
 * impulse_scale (Rigid3Soft) make the spring's sums exact for the substep.
 * A point still APART by s > 0 (speculative) asks only that the gap is not
 * closed faster than s in one substep. The relax pass after the positions
 * have moved solves again without the spring, so the push-out speed is not
 * left in the bodies. The separation is followed through the substeps from
 * how far each body has moved and turned since the step began, without a
 * new narrow phase (Box2D 3.0's soft step).
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>

/* A body's numbers as the solver reads them: a body that does not move
 * here (static, kinematic, asleep) has no inverse mass or inertia. */
typedef struct Rigid3Side {
    Vec3      v, w;          /* velocity, spin */
    float     m;             /* inverse mass */
    Rigid3Sym i;             /* inverse inertia */
    Vec3      moved;         /* how far it has moved this step */
    Quat      turned;        /* how far it has turned this step */
} Rigid3Side;

Rigid3Soft r3_soft(float hertz, float zeta, float h)
{
    if (hertz <= 0.0f) return (Rigid3Soft){ 0.0f, 1.0f, 0.0f };
    const float omega = 2.0f * SDL_PI_F * hertz;
    const float a1 = 2.0f * zeta + h * omega;
    const float a2 = h * omega * a1;
    const float a3 = 1.0f / (1.0f + a2);
    return (Rigid3Soft){ omega / a1, a2 * a3, a3 };
}

static Rigid3Side load(const Rigid3Body *b)
{
    Rigid3Side s = { b->vel, b->spin, 0.0f, { 0, 0, 0, 0, 0, 0 }, vec3_sub(b->pos, b->prev_pos), b->turned };
    if (r3_moving(b)) {
        s.m = b->inv_mass;
        s.i = b->inv_inertia;
    }
    return s;
}

static void store(Rigid3Body *b, const Rigid3Side *s)
{
    if (!r3_moving(b)) return;
    b->vel = s->v;
    b->spin = s->w;
}

/* Applies impulse 'p' at ra on a (taken away) and rb on b (given). */
static inline void apply(Rigid3Side *a, Rigid3Side *b, Vec3 ra, Vec3 rb, Vec3 p)
{
    a->v = vec3_sub(a->v, vec3_scale(p, a->m));
    a->w = vec3_sub(a->w, sym_mul(a->i, vec3_cross(ra, p)));
    b->v = vec3_add(b->v, vec3_scale(p, b->m));
    b->w = vec3_add(b->w, sym_mul(b->i, vec3_cross(rb, p)));
}

/* How fast the surfaces at ra / rb move apart along 'n'. */
static inline float rel_speed(const Rigid3Side *a, const Rigid3Side *b, Vec3 ra, Vec3 rb, Vec3 n)
{
    const Vec3 va = vec3_add(a->v, vec3_cross(a->w, ra)), vb = vec3_add(b->v, vec3_cross(b->w, rb));
    return vec3_dot(vec3_sub(vb, va), n);
}

/* 1 / k for direction n at ra / rb (0 when nothing can move). */
static float effective_mass(const Rigid3Side *a, const Rigid3Side *b, Vec3 ra, Vec3 rb, Vec3 n)
{
    const Vec3 an = vec3_cross(ra, n), bn = vec3_cross(rb, n);
    const float k = a->m + b->m + vec3_dot(an, sym_mul(a->i, an)) + vec3_dot(bn, sym_mul(b->i, bn));
    return k > 0.0f ? 1.0f / k : 0.0f;
}

/* The manifold at position i of the key list, and its two bodies; false
 * when neither of them moves this step (a sleeping pair: left alone). */
static bool pair_at(Rigid3World *w, int i, Rigid3Manifold **m, Rigid3Body **a, Rigid3Body **b)
{
    *m = &r3_manifolds(w)[r3_slots(w)[i]];
    *a = &r3_bodies(w)[(*m)->a];
    *b = &r3_bodies(w)[(*m)->b];
    return (*m)->count > 0 && (r3_moving(*a) || r3_moving(*b));
}

void r3_prepare_contacts(Rigid3World *w)
{
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m;
        Rigid3Body *ba, *bb;
        if (!pair_at(w, i, &m, &ba, &bb)) continue;
        const Rigid3Side a = load(ba), b = load(bb);
        for (int k = 0; k < m->count; k++) {
            Rigid3Point *p = &m->points[k];
            p->normal_mass = effective_mass(&a, &b, p->ra, p->rb, m->normal);
            p->tangent_mass1 = effective_mass(&a, &b, p->ra, p->rb, m->tangent1);
            p->tangent_mass2 = effective_mass(&a, &b, p->ra, p->rb, m->tangent2);
            p->approach = rel_speed(&a, &b, p->ra, p->rb, m->normal);
            p->max_impulse = 0.0f;
        }
    }
}

void r3_warm_contacts(Rigid3World *w)
{
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m;
        Rigid3Body *ba, *bb;
        if (!pair_at(w, i, &m, &ba, &bb)) continue;
        Rigid3Side a = load(ba), b = load(bb);
        for (int k = 0; k < m->count; k++) {
            const Rigid3Point *p = &m->points[k];
            const Vec3 imp = vec3_add(vec3_scale(m->normal, p->normal_impulse),
                                      vec3_add(vec3_scale(m->tangent1, p->tangent_impulse1), vec3_scale(m->tangent2, p->tangent_impulse2)));
            apply(&a, &b, p->ra, p->rb, imp);
        }
        a.w = vec3_sub(a.w, sym_mul(a.i, m->rolling_impulse));
        b.w = vec3_add(b.w, sym_mul(b.i, m->rolling_impulse));
        store(ba, &a);
        store(bb, &b);
    }
}

/* The most one point's push may be this substep: a kinematic body's push
 * limit (force x time) shared among the manifold's points, or no limit (a
 * huge number). */
static float push_cap(const Rigid3Manifold *m, const Rigid3Body *a, const Rigid3Body *b, float h)
{
    float cap = 1.0e30f;
    if (a->motion == RIGID3_KINEMATIC && a->push_limit > 0.0f) cap = a->push_limit * h;
    if (b->motion == RIGID3_KINEMATIC && b->push_limit > 0.0f) cap = SDL_min(cap, b->push_limit * h);
    return cap / (float)m->count;
}

/* The normal pushes of one manifold (see the top). */
static void solve_normal(Rigid3Manifold *m, Rigid3Side *a, Rigid3Side *b, Rigid3Soft soft, float inv_h, bool push, float cap)
{
    for (int k = 0; k < m->count; k++) {
        Rigid3Point *p = &m->points[k];
        /* The separation now: as at the start, plus how far the two
         * anchor points have moved apart since. */
        const Vec3 pra = r3_rotate(a->turned, p->ra), prb = r3_rotate(b->turned, p->rb);
        const Vec3 d = vec3_add(vec3_sub(b->moved, a->moved), vec3_sub(prb, pra));
        const float s = vec3_dot(d, m->normal) + p->separation;
        float bias = 0.0f, mass_scale = 1.0f, impulse_scale = 0.0f;
        if (s > 0.0f) {
            bias = s * inv_h;   /* apart: may close the gap, no more */
        } else if (push) {
            bias = SDL_max(soft.bias_rate * s, -RIGID3_PUSH_OUT_SPEED);
            mass_scale = soft.mass_scale;
            impulse_scale = soft.impulse_scale;
        }
        const float vn = rel_speed(a, b, p->ra, p->rb, m->normal);
        const float imp = -p->normal_mass * mass_scale * (vn + bias) - impulse_scale * p->normal_impulse;
        const float total = SDL_min(SDL_max(p->normal_impulse + imp, 0.0f), cap);
        const float change = total - p->normal_impulse;
        p->normal_impulse = total;
        p->max_impulse = SDL_max(p->max_impulse, total);
        apply(a, b, p->ra, p->rb, vec3_scale(m->normal, change));
    }
}

/* The friction pushes of one manifold, inside their circle. */
static void solve_friction(Rigid3Manifold *m, Rigid3Side *a, Rigid3Side *b)
{
    for (int k = 0; k < m->count; k++) {
        Rigid3Point *p = &m->points[k];
        const float most = m->friction * p->normal_impulse;
        float t1 = p->tangent_impulse1 - p->tangent_mass1 * rel_speed(a, b, p->ra, p->rb, m->tangent1);
        float t2 = p->tangent_impulse2 - p->tangent_mass2 * rel_speed(a, b, p->ra, p->rb, m->tangent2);
        const float len2 = t1 * t1 + t2 * t2;
        if (len2 > most * most) {
            const float k2 = most / SDL_sqrtf(len2);
            t1 *= k2;
            t2 *= k2;
        }
        const Vec3 imp = vec3_add(vec3_scale(m->tangent1, t1 - p->tangent_impulse1), vec3_scale(m->tangent2, t2 - p->tangent_impulse2));
        p->tangent_impulse1 = t1;
        p->tangent_impulse2 = t2;
        apply(a, b, p->ra, p->rb, imp);
    }
}

/* Rolling resistance: a turning push against the two bodies' turning apart
 * (rolling, and spinning on the spot), at most rolling x the push holding
 * them together. */
static void solve_rolling(Rigid3Manifold *m, Rigid3Side *a, Rigid3Side *b)
{
    if (m->rolling <= 0.0f) return;
    float total = 0.0f;
    for (int k = 0; k < m->count; k++) total += m->points[k].normal_impulse;
    const float most = m->rolling * total;
    const Rigid3Sym k = sym_inverse(sym_add(a->i, b->i));
    const Vec3 want = vec3_sub(m->rolling_impulse, sym_mul(k, vec3_sub(b->w, a->w)));
    const float len = vec3_length(want);
    const Vec3 now = len > most ? vec3_scale(want, most / len) : want;
    const Vec3 change = vec3_sub(now, m->rolling_impulse);
    m->rolling_impulse = now;
    a->w = vec3_sub(a->w, sym_mul(a->i, change));
    b->w = vec3_add(b->w, sym_mul(b->i, change));
}

void r3_solve_contacts(Rigid3World *w, float h, bool push)
{
    const float hertz = SDL_min(w->contact_hertz, 0.25f / h);
    const Rigid3Soft soft = r3_soft(hertz, w->contact_damping, h);
    const float inv_h = 1.0f / h;
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m;
        Rigid3Body *ba, *bb;
        if (!pair_at(w, i, &m, &ba, &bb)) continue;
        Rigid3Side a = load(ba), b = load(bb);
        solve_normal(m, &a, &b, soft, inv_h, push, push_cap(m, ba, bb, h));
        solve_friction(m, &a, &b);
        solve_rolling(m, &a, &b);
        store(ba, &a);
        store(bb, &b);
    }
}

void r3_restitution(Rigid3World *w)
{
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m;
        Rigid3Body *ba, *bb;
        if (!pair_at(w, i, &m, &ba, &bb) || m->restitution == 0.0f) continue;
        Rigid3Side a = load(ba), b = load(bb);
        for (int k = 0; k < m->count; k++) {
            Rigid3Point *p = &m->points[k];
            if (p->approach > -w->restitution_speed || p->max_impulse == 0.0f) continue;
            /* Leave as fast as it came, times the restitution. */
            const float vn = rel_speed(&a, &b, p->ra, p->rb, m->normal);
            const float imp = -p->normal_mass * (vn + m->restitution * p->approach);
            const float total = SDL_max(p->normal_impulse + imp, 0.0f);
            const float change = total - p->normal_impulse;
            p->normal_impulse = total;
            p->max_impulse = SDL_max(p->max_impulse, total);
            apply(&a, &b, p->ra, p->rb, vec3_scale(m->normal, change));
        }
        store(ba, &a);
        store(bb, &b);
    }
}
