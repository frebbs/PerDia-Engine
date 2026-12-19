/* =============================================================================
 * physics/rigid3d_step.c: one step of the rigid body world (rigid3_step)
 *
 * The order of a step (physics/rigid3d.h tells why each part is there):
 *   1. every body's prev_pos and prev_rot become where it is (for drawing,
 *      and as the start the solver measures its moves from);
 *   2. the box round each body, grown by how far it may move this step;
 *   3. SORT AND SWEEP: the bodies' order along x is kept from step to step
 *      and sorted again by INSERTION SORT (nearly sorted already, so nearly
 *      free; ties go to the lower number, so the order is always the same);
 *      sweeping it, each box is tested against the ones that start before
 *      it ends: the candidate pairs, as KEYS a * max_bodies + b (a < b);
 *   4. the keys sorted and walked beside last step's manifolds (also in key
 *      order): a pair in both keeps its manifold (and its pushes), a new one
 *      gets a free slot (the lowest), one no longer near frees its slot
 *      unless both its bodies sleep (then it is kept, asleep);
 *   5. the narrow phase for every manifold with a body awake; points found
 *      again keep last step's pushes (warm starting);
 *   6. islands (union-find over touching pairs and joints) wake or stay
 *      asleep as a whole;
 *   7. the solver's substeps; 8. bouncing; 9. who goes to sleep.
 * Every loop runs over bodies by number or manifolds by key: the same order
 * on every run (the determinism in physics/rigid3d.h rests on it).
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"

static const float MATCH = 0.05f;   /* m: a new point this near an old one (on body a) is the same point */

/* True when a body moves this step: dynamic and awake, or kinematic and moving. */
static bool active(const Rigid3Body *b)
{
    if (!b->used || b->motion == RIGID3_STATIC) return false;
    if (b->motion == RIGID3_DYNAMIC) return !b->asleep;
    return vec3_dot(b->vel, b->vel) > 0.0f || vec3_dot(b->spin, b->spin) > 0.0f;
}

/* How far a body's surface may move in 'dt' (its speed and its spin's). */
static float reach(const Rigid3Body *b, float dt)
{
    if (b->motion == RIGID3_STATIC) return 0.0f;
    return (vec3_length(b->vel) + b->extent * vec3_length(b->spin)) * dt;
}

/* ---- Broad phase ------------------------------------------------------------------ */

/* The boxes round the bodies, grown by the speculative margin and their reach. */
static void update_boxes(Rigid3World *w, float dt)
{
    Rigid3Body *bodies = r3_bodies(w);
    for (int i = 0; i < w->body_count; i++) {
        Rigid3Body *b = &bodies[i];
        if (!b->used) continue;
        b->prev_pos = b->pos;
        b->prev_rot = b->rot;
        b->turned = quat_identity();
        if (b->motion == RIGID3_STATIC || (b->motion == RIGID3_DYNAMIC && b->asleep)) continue;   /* its box stands */
        const float grow = RIGID3_SPECULATIVE + SDL_min(reach(b, dt), 2.0f);
        const Rigid3Box box = r3_shape_bounds(w, b);
        const Vec3 g = vec3(grow, grow, grow);
        b->box = (Rigid3Box){ vec3_sub(box.lo, g), vec3_add(box.hi, g) };
    }
}

/* True when the sweep should test bodies a and b (a < b) as a pair. */
static bool may_pair(const Rigid3World *w, const Rigid3Body *a, const Rigid3Body *b, int ia, int ib)
{
    if (a->motion != RIGID3_DYNAMIC && b->motion != RIGID3_DYNAMIC) return false;
    if (!active(a) && !active(b)) return false;
    if (!(a->category & b->mask) || !(b->category & a->mask)) return false;
    for (int j = 0; j < w->joint_count; j++) {
        const Rigid3Joint *jt = &((const Rigid3Joint *)((const unsigned char *)w + w->off_joints))[j];
        if (jt->used && !jt->collide && ((jt->a == ia && jt->b == ib) || (jt->a == ib && jt->b == ia))) return false;
    }
    return true;
}

static int compare_keys(const void *pa, const void *pb)
{
    const Uint32 a = *(const Uint32 *)pa, b = *(const Uint32 *)pb;
    return (a > b) - (a < b);
}

/* Sorts the sweep order by the boxes' lowest x (ties: lower number first),
 * then sweeps it into candidate keys; returns how many. */
static int sweep(Rigid3World *w)
{
    Rigid3Body *bodies = r3_bodies(w);
    Sint32 *order = r3_order(w);
    for (int i = 1; i < w->order_count; i++) {   /* insertion sort: last step's order is nearly right */
        const Sint32 id = order[i];
        const float x = bodies[id].box.lo.x;
        int k = i - 1;
        while (k >= 0 && (bodies[order[k]].box.lo.x > x || (bodies[order[k]].box.lo.x == x && order[k] > id))) {
            order[k + 1] = order[k];
            k--;
        }
        order[k + 1] = id;
    }
    Uint32 *keys = r3_keys(w);
    int count = 0;
    for (int i = 0; i < w->order_count; i++) {
        const int ia = order[i];
        const Rigid3Body *a = &bodies[ia];
        for (int k = i + 1; k < w->order_count; k++) {
            const int ib = order[k];
            const Rigid3Body *b = &bodies[ib];
            if (b->box.lo.x > a->box.hi.x) break;
            if (b->box.lo.y > a->box.hi.y || b->box.hi.y < a->box.lo.y || b->box.lo.z > a->box.hi.z || b->box.hi.z < a->box.lo.z) continue;
            const int lo = SDL_min(ia, ib), hi = SDL_max(ia, ib);
            if (!may_pair(w, &bodies[lo], &bodies[hi], lo, hi)) continue;
            if (count == w->max_manifolds) {
                w->pairs_dropped++;
                continue;
            }
            keys[count++] = (Uint32)lo * (Uint32)w->max_bodies + (Uint32)hi;
        }
    }
    sort_array(keys, (size_t)count, sizeof *keys, compare_keys);
    return count;
}

/* The lowest free manifold slot from '*cursor' on, or -1. */
static int take_slot(Rigid3World *w, int *cursor)
{
    Rigid3Manifold *ms = r3_manifolds(w);
    while (*cursor < w->max_manifolds && ms[*cursor].used) (*cursor)++;
    if (*cursor >= w->max_manifolds) return -1;
    return (*cursor)++;
}

/* Walks last step's manifolds and this step's keys together (both in key
 * order) into the new list (see the top, step 4). */
static void merge_pairs(Rigid3World *w, int candidates)
{
    Rigid3Manifold *ms = r3_manifolds(w);
    const Rigid3Body *bodies = r3_bodies(w);
    const Sint32 *old = r3_slots(w);
    Sint32 *fresh = r3_slots2(w);
    const Uint32 *keys = r3_keys(w);
    const Uint32 nb = (Uint32)w->max_bodies;
    int i = 0, j = 0, n = 0, cursor = 0;
    while (i < w->manifold_count || j < candidates) {
        const Uint64 ko = i < w->manifold_count ? (Uint64)ms[old[i]].a * nb + (Uint64)ms[old[i]].b : ~0ull;
        const Uint64 kc = j < candidates ? (Uint64)keys[j] : ~0ull;
        if (ko < kc) {
            Rigid3Manifold *m = &ms[old[i++]];
            if (!active(&bodies[m->a]) && !active(&bodies[m->b])) fresh[n++] = (Sint32)(m - ms);   /* asleep: kept */
            else SDL_zerop(m);
        } else if (kc < ko) {
            j++;
            const int s = take_slot(w, &cursor);
            if (s < 0) {
                w->pairs_dropped++;
                continue;
            }
            SDL_zerop(&ms[s]);
            ms[s].used = 1;
            ms[s].a = (Sint32)(kc / nb);
            ms[s].b = (Sint32)(kc % nb);
            fresh[n++] = s;
        } else {
            fresh[n++] = old[i++];
            j++;
        }
    }
    SDL_memcpy(r3_slots(w), fresh, (size_t)n * sizeof *fresh);
    w->manifold_count = n;
}

/* ---- Narrow phase ----------------------------------------------------------------- */

/* Fills manifold 'm' from contact 'c', keeping the pushes of points found again. */
static void update_manifold(Rigid3Manifold *m, const Rigid3Body *a, const Rigid3Body *b, const Rigid3Contact *c)
{
    const Rigid3Manifold old = *m;
    const bool same_way = old.count > 0 && vec3_dot(old.normal, c->normal) > 0.95f;
    bool taken[RIGID3_POINTS] = { false };
    m->count = c->count;
    m->normal = c->normal;
    rigid3_tangents(c->normal, &m->tangent1, &m->tangent2);
    m->friction = SDL_sqrtf(a->friction * b->friction);
    m->restitution = SDL_max(a->restitution, b->restitution);
    m->rolling = SDL_max(a->rolling, b->rolling);
    if (!same_way) m->rolling_impulse = vec3(0, 0, 0);
    const Quat inv_a = quat_conjugate(a->rot);
    for (int k = 0; k < c->count; k++) {
        Rigid3Point *p = &m->points[k];
        SDL_zerop(p);
        p->ra = vec3_sub(c->point[k], a->pos);
        p->rb = vec3_sub(c->point[k], b->pos);
        p->local_a = quat_rotate(inv_a, p->ra);
        p->separation = c->separation[k] - vec3_dot(vec3_sub(p->rb, p->ra), c->normal);
        int best = -1;
        float best_d2 = MATCH * MATCH;
        for (int o = 0; o < old.count; o++) {
            const Vec3 d = vec3_sub(old.points[o].local_a, p->local_a);
            if (!taken[o] && vec3_dot(d, d) < best_d2) {
                best_d2 = vec3_dot(d, d);
                best = o;
            }
        }
        if (best < 0) continue;
        taken[best] = true;
        p->normal_impulse = old.points[best].normal_impulse;
        if (same_way) {
            p->tangent_impulse1 = old.points[best].tangent_impulse1;
            p->tangent_impulse2 = old.points[best].tangent_impulse2;
        }
    }
}

/* The narrow phase for every manifold with a moving body. */
static void narrow_phase(Rigid3World *w, float dt)
{
    Rigid3Manifold *ms = r3_manifolds(w);
    const Rigid3Body *bodies = r3_bodies(w);
    for (int i = 0; i < w->manifold_count; i++) {
        Rigid3Manifold *m = &ms[r3_slots(w)[i]];
        const Rigid3Body *a = &bodies[m->a], *b = &bodies[m->b];
        if (!active(a) && !active(b)) continue;
        const float margin = RIGID3_SPECULATIVE + SDL_min(reach(a, dt) + reach(b, dt), 2.0f);
        Rigid3Contact c;
        if (!r3_collide(w, a, b, margin, &c)) {
            m->count = 0;
            continue;
        }
        update_manifold(m, a, b, &c);
    }
}

/* ---- Islands and sleep ------------------------------------------------------------ */

/* The island's root of body i (union-find with the path halved). */
static int find_root(Rigid3Body *bodies, int i)
{
    while (bodies[i].island != i) {
        bodies[i].island = bodies[bodies[i].island].island;
        i = bodies[i].island;
    }
    return i;
}

/* Joins the islands of bodies a and b (the lower root stays the root). */
static void join(Rigid3Body *bodies, int a, int b)
{
    const int ra = find_root(bodies, a), rb = find_root(bodies, b);
    if (ra < rb) bodies[rb].island = ra;
    else if (rb < ra) bodies[ra].island = rb;
}

/* Builds the islands; wakes a whole island when one of its bodies is awake
 * or touched by a moving kinematic body. */
static void build_islands(Rigid3World *w)
{
    Rigid3Body *bodies = r3_bodies(w);
    for (int i = 0; i < w->body_count; i++) bodies[i].island = bodies[i].used && bodies[i].motion == RIGID3_DYNAMIC ? i : -1;
    for (int i = 0; i < w->manifold_count; i++) {
        const Rigid3Manifold *m = &r3_manifolds(w)[r3_slots(w)[i]];
        if (m->count == 0) continue;
        Rigid3Body *a = &bodies[m->a], *b = &bodies[m->b];
        if (a->island >= 0 && b->island >= 0) {
            join(bodies, m->a, m->b);
        } else if (a->island >= 0 && active(b)) {   /* touched by a moving kinematic body */
            a->asleep = 0;
            a->sleep_time = 0.0f;
        } else if (b->island >= 0 && active(a)) {
            b->asleep = 0;
            b->sleep_time = 0.0f;
        }
    }
    for (int j = 0; j < w->joint_count; j++) {
        const Rigid3Joint *jt = &r3_joints(w)[j];
        if (jt->used && jt->b >= 0 && bodies[jt->a].island >= 0 && bodies[jt->b].island >= 0) join(bodies, jt->a, jt->b);
    }
    /* The root's 'asleep' says the island's: awake if any of it is. */
    for (int i = 0; i < w->body_count; i++) {
        if (bodies[i].island < 0) continue;
        const int r = find_root(bodies, i);
        if (!bodies[i].asleep && bodies[r].asleep) {
            bodies[r].asleep = 0;
            bodies[r].sleep_time = 0.0f;
        }
    }
    w->islands = 0;
    for (int i = 0; i < w->body_count; i++) {
        if (bodies[i].island < 0) continue;
        const int r = find_root(bodies, i);
        if (r == i && !bodies[i].asleep) w->islands++;   /* an awake island, counted at its root */
        if (bodies[r].asleep || !bodies[i].asleep) continue;
        bodies[i].asleep = 0;   /* woken with its island */
        bodies[i].sleep_time = 0.0f;
    }
}

/* After the solve: each awake body's stillness, and islands that have all
 * been still long enough go to sleep. */
static void update_sleep(Rigid3World *w, float dt)
{
    Rigid3Body *bodies = r3_bodies(w);
    const float s2 = RIGID3_SLEEP_SPEED * RIGID3_SLEEP_SPEED;
    for (int i = 0; i < w->body_count; i++) {
        Rigid3Body *b = &bodies[i];
        if (!r3_moving(b)) continue;
        const bool still = vec3_dot(b->vel, b->vel) < s2 && b->extent * b->extent * vec3_dot(b->spin, b->spin) < s2;
        b->sleep_time = still ? b->sleep_time + dt : 0.0f;
    }
    /* An island sleeps when its least still body has been still long
     * enough: its root keeps the least time (island_rest). */
    for (int i = 0; i < w->body_count; i++) {
        if (bodies[i].island >= 0 && r3_moving(&bodies[i])) bodies[find_root(bodies, i)].island_rest = 1.0e30f;
    }
    for (int i = 0; i < w->body_count; i++) {
        if (bodies[i].island < 0 || !r3_moving(&bodies[i])) continue;
        Rigid3Body *r = &bodies[find_root(bodies, i)];
        r->island_rest = SDL_min(r->island_rest, bodies[i].sleep_time);
    }
    for (int i = 0; i < w->body_count; i++) {
        Rigid3Body *b = &bodies[i];
        if (b->island < 0 || !r3_moving(b)) continue;
        if (bodies[find_root(bodies, i)].island_rest < RIGID3_SLEEP_TIME) continue;
        b->asleep = 1;
        b->vel = b->spin = vec3(0, 0, 0);
    }
    for (int i = 0; i < w->body_count; i++) {
        if (bodies[i].used) bodies[i].turned = quat_identity();
    }
}

/* ---- Moving ---------------------------------------------------------------------- */

/* Gravity and damping into every moving body's velocity, for 'h' seconds. */
static void integrate_velocities(Rigid3World *w, float h)
{
    Rigid3Body *bodies = r3_bodies(w);
    const float max_v2 = w->max_speed * w->max_speed, max_w2 = w->max_spin * w->max_spin;
    for (int i = 0; i < w->body_count; i++) {
        Rigid3Body *b = &bodies[i];
        if (!r3_moving(b)) continue;
        b->vel = vec3_scale(vec3_add(b->vel, vec3_scale(w->gravity, h)), 1.0f / (1.0f + h * b->linear_damping));
        b->spin = vec3_scale(b->spin, 1.0f / (1.0f + h * b->angular_damping));
        const float v2 = vec3_dot(b->vel, b->vel), w2 = vec3_dot(b->spin, b->spin);
        if (v2 > max_v2) b->vel = vec3_scale(b->vel, w->max_speed / SDL_sqrtf(v2));
        if (w2 > max_w2) b->spin = vec3_scale(b->spin, w->max_spin / SDL_sqrtf(w2));
    }
}

/* Every moving body (and moving kinematic one) along its velocity and spin
 * for 'h' seconds: q grows by half h (spin, 0) q, made length 1 again. */
static void integrate_positions(Rigid3World *w, float h)
{
    Rigid3Body *bodies = r3_bodies(w);
    for (int i = 0; i < w->body_count; i++) {
        Rigid3Body *b = &bodies[i];
        if (!r3_moving(b) && !(b->used && b->motion == RIGID3_KINEMATIC)) continue;
        b->pos = vec3_add(b->pos, vec3_scale(b->vel, h));
        const Quat dq = quat_mul((Quat){ b->spin.x, b->spin.y, b->spin.z, 0.0f }, b->rot);
        const float k = 0.5f * h;
        b->rot = quat_normalise((Quat){ b->rot.x + dq.x * k, b->rot.y + dq.y * k, b->rot.z + dq.z * k, b->rot.w + dq.w * k });
        b->turned = quat_mul(b->rot, quat_conjugate(b->prev_rot));
        if (b->motion == RIGID3_DYNAMIC) b->inv_inertia = sym_rotate(b->inv_inertia_local, b->rot);
    }
}

/* Counts awake bodies and contact points for the readout. */
static void count_stats(Rigid3World *w)
{
    w->awake = 0;
    w->points = 0;
    for (int i = 0; i < w->body_count; i++) w->awake += r3_moving(&r3_bodies(w)[i]) ? 1 : 0;
    for (int i = 0; i < w->manifold_count; i++) w->points += r3_manifolds(w)[r3_slots(w)[i]].count;
}

void rigid3_step(Rigid3World *w, float dt)
{
    if (!(dt > 0.0f)) return;
    const int substeps = SDL_max(1, w->substeps);
    const float h = dt / (float)substeps;
    w->steps++;
    w->pairs_dropped = 0;
    update_boxes(w, dt);
    merge_pairs(w, sweep(w));
    narrow_phase(w, dt);
    build_islands(w);
    r3_prepare_contacts(w);
    r3_prepare_joints(w, h);
    for (int s = 0; s < substeps; s++) {
        integrate_velocities(w, h);
        r3_warm_joints(w);
        r3_warm_contacts(w);
        r3_solve_joints(w, h, true);
        r3_solve_contacts(w, h, true);
        integrate_positions(w, h);
        r3_solve_joints(w, h, false);
        r3_solve_contacts(w, h, false);
    }
    r3_restitution(w);
    update_sleep(w, dt);
    count_stats(w);
}
