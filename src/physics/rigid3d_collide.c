/* =============================================================================
 * physics/rigid3d_collide.c: where two rigid bodies touch (the narrow phase)
 *
 * For a pair of bodies the broad phase found near each other, this finds the
 * CONTACT: a normal (the way to push b away from a) and up to four points,
 * each with its SEPARATION (how far apart the two surfaces are there; below
 * zero they overlap). Points up to 'margin' apart are kept too: the solver
 * uses them to stop the bodies closing the gap too fast (speculative
 * contacts, physics/rigid3d.h).
 *
 * Each shape pair has its own answer, all exact:
 *   - BALL and PILL among themselves: a ball is a point grown by its radius,
 *     a pill a segment grown by its radius, so the question is the closest
 *     points of two points or segments. Two pills lying side by side get two
 *     points (so one lying on another does not roll off a single point).
 *   - BALL against a box or hull: the closest point of the solid to the
 *     ball's centre: on the face it is nearest to, or on one of that face's
 *     edges. A centre inside goes out through the face it is least deep under.
 *   - PILL against a box or hull: the closest points of the segment and the
 *     solid (from its two ends, or from the solid's edges). Lying flat on a
 *     face, the segment is cut to the face's outline and gives two points.
 *     A segment that goes INTO the solid is pushed out along the axis that
 *     needs least: a face's normal, or a cross of the segment and an edge.
 *   - BOX or HULL against box or hull: rigid3d_sat.c.
 * The shapes are ordered (ball, pill, box, hull): the lower one is worked as
 * 'a' and the normal turned round if the bodies came the other way.
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* segment3_closest_point */

static const Vec3 UP = { 0.0f, 1.0f, 0.0f };   /* the normal when two centres coincide */

/* A pill's segment: its two end points in the world. */
static void capsule_ends(const Rigid3Body *b, Vec3 *p0, Vec3 *p1)
{
    const Vec3 up = quat_rotate(b->rot, vec3(0.0f, b->size.y, 0.0f));
    *p0 = vec3_sub(b->pos, up);
    *p1 = vec3_add(b->pos, up);
}

/* Adds a point to the contact (when there is room). */
static void add_point(Rigid3Contact *c, Vec3 p, float separation)
{
    if (c->count >= RIGID3_POINTS) return;
    c->point[c->count] = p;
    c->separation[c->count] = separation;
    c->count++;
}

void r3_segments_closest(Vec3 p0, Vec3 p1, Vec3 q0, Vec3 q1, Vec3 *s, Vec3 *t)
{
    /* C. Ericson, Real-Time Collision Detection (2005), 5.1.9: the points
     * p0 + d1 u and q0 + d2 v nearest each other, u and v in 0 .. 1. */
    const Vec3 d1 = vec3_sub(p1, p0), d2 = vec3_sub(q1, q0), r = vec3_sub(p0, q0);
    const float a = vec3_dot(d1, d1), e = vec3_dot(d2, d2), f = vec3_dot(d2, r);
    const float tiny = 1.0e-12f;
    float u, v;
    if (a <= tiny && e <= tiny) {
        u = v = 0.0f;
    } else if (a <= tiny) {
        u = 0.0f;
        v = SDL_clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = vec3_dot(d1, r);
        if (e <= tiny) {
            v = 0.0f;
            u = SDL_clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = vec3_dot(d1, d2), denom = a * e - b * b;
            u = denom > tiny * a * e ? SDL_clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;   /* parallel: any u, take 0 */
            v = (b * u + f) / e;
            if (v < 0.0f) {
                v = 0.0f;
                u = SDL_clamp(-c / a, 0.0f, 1.0f);
            } else if (v > 1.0f) {
                v = 1.0f;
                u = SDL_clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    *s = vec3_add(p0, vec3_scale(d1, u));
    *t = vec3_add(q0, vec3_scale(d2, v));
}

/* ---- Balls and pills ---------------------------------------------------------------- */

/* Two segments a0-a1 (radius ra) and b0-b1 (rb), either of which may be a
 * point: the contact, normal from a to b. */
static bool segments_contact(Vec3 a0, Vec3 a1, float ra, Vec3 b0, Vec3 b1, float rb, float margin, Rigid3Contact *out)
{
    Vec3 s, t;
    r3_segments_closest(a0, a1, b0, b1, &s, &t);
    const Vec3 d = vec3_sub(t, s);
    const float dist = vec3_length(d);
    const float sep = dist - ra - rb;
    if (sep > margin) return false;
    Vec3 n = dist > 1.0e-6f ? vec3_scale(d, 1.0f / dist) : UP;
    if (dist <= 1.0e-6f) {
        Vec3 t2;
        const Vec3 axis = vec3_sub(a1, a0);
        if (vec3_dot(axis, axis) > 1.0e-12f) rigid3_tangents(vec3_normalise(axis, UP), &n, &t2);   /* across the pill */
    }
    out->normal = n;
    out->count = 0;
    /* Side by side: two points where the segments overlap along a's length. */
    const Vec3 da = vec3_sub(a1, a0), db = vec3_sub(b1, b0);
    const float la = vec3_dot(da, da), lb = vec3_dot(db, db);
    const Vec3 cr = vec3_cross(da, db);
    if (la > 1.0e-8f && lb > 1.0e-8f && vec3_dot(cr, cr) < 0.0025f * la * lb) {   /* within about 3 degrees */
        const float u0 = vec3_dot(vec3_sub(b0, a0), da) / la, u1 = vec3_dot(vec3_sub(b1, a0), da) / la;
        const float lo = SDL_max(0.0f, SDL_min(u0, u1)), hi = SDL_min(1.0f, SDL_max(u0, u1));
        if (hi - lo > 0.01f) {
            const float us[2] = { lo, hi };
            for (int k = 0; k < 2; k++) {
                const Vec3 pa = vec3_add(a0, vec3_scale(da, us[k]));
                const Vec3 pb = segment3_closest_point(b0, b1, pa);
                const float sk = vec3_dot(vec3_sub(pb, pa), n) - ra - rb;
                if (sk <= margin) add_point(out, vec3_add(pa, vec3_scale(n, ra + 0.5f * sk)), sk);
            }
            if (out->count > 0) return true;
        }
    }
    add_point(out, vec3_add(s, vec3_scale(n, ra + 0.5f * sep)), sep);
    return true;
}

/* ---- A point or a segment against a box or hull ------------------------------------- */

/* The point of face f of 'p' nearest to 'x' (x is on the face's outer side). */
static Vec3 closest_on_face(const Rigid3Poly *p, int f, Vec3 x)
{
    const Plane3 pl = p->planes[f];
    const Vec3 proj = vec3_sub(x, vec3_scale(pl.normal, vec3_dot(pl.normal, x) - pl.dist));
    const int first = p->hull->face_first[f], n = p->hull->face_size[f];
    bool inside = true;
    for (int k = 0; k < n && inside; k++) {
        const Vec3 v0 = p->corners[p->hull->face_corners[first + k]];
        const Vec3 v1 = p->corners[p->hull->face_corners[first + (k + 1) % n]];
        if (vec3_dot(vec3_cross(vec3_sub(v1, v0), pl.normal), vec3_sub(proj, v0)) > 0.0f) inside = false;
    }
    if (inside) return proj;
    Vec3 best = proj;
    float best_d2 = 1.0e30f;
    for (int k = 0; k < n; k++) {
        const Vec3 v0 = p->corners[p->hull->face_corners[first + k]];
        const Vec3 v1 = p->corners[p->hull->face_corners[first + (k + 1) % n]];
        const Vec3 q = segment3_closest_point(v0, v1, x);
        const Vec3 d = vec3_sub(x, q);
        if (vec3_dot(d, d) < best_d2) {
            best_d2 = vec3_dot(d, d);
            best = q;
        }
    }
    return best;
}

/* The face of 'p' that 'x' is farthest out of (its separation in '*s'). */
static int deepest_face(const Rigid3Poly *p, Vec3 x, float *s)
{
    int best = 0;
    *s = -1.0e30f;
    for (int f = 0; f < p->face_count; f++) {
        const float d = vec3_dot(p->planes[f].normal, x) - p->planes[f].dist;
        if (d > *s) {
            *s = d;
            best = f;
        }
    }
    return best;
}

/* The point of 'p' nearest to 'x', for x outside it: on one of the faces x
 * is outside of. */
static Vec3 closest_outside(const Rigid3Poly *p, Vec3 x)
{
    Vec3 best = x;
    float best_d2 = 1.0e30f;
    for (int f = 0; f < p->face_count; f++) {
        if (vec3_dot(p->planes[f].normal, x) - p->planes[f].dist <= 0.0f) continue;
        const Vec3 q = closest_on_face(p, f, x);
        const Vec3 d = vec3_sub(x, q);
        if (vec3_dot(d, d) < best_d2) {
            best_d2 = vec3_dot(d, d);
            best = q;
        }
    }
    return best;
}

/* A ball (centre c, radius r) against 'p': normal from p to the ball. */
static bool point_poly(const Rigid3Poly *p, Vec3 c, float r, float margin, Rigid3Contact *out)
{
    float s;
    const int f = deepest_face(p, c, &s);
    if (s > r + margin) return false;   /* the distance is at least s */
    out->count = 0;
    if (s <= 0.0f) {   /* the centre is inside: out through face f */
        out->normal = p->planes[f].normal;
        const float sep = s - r;
        add_point(out, vec3_sub(c, vec3_scale(out->normal, s - 0.5f * sep)), sep);
        return true;
    }
    const Vec3 q = closest_outside(p, c);
    const Vec3 d = vec3_sub(c, q);
    const float dist = vec3_length(d);
    const float sep = dist - r;
    if (sep > margin) return false;
    out->normal = dist > 1.0e-6f ? vec3_scale(d, 1.0f / dist) : p->planes[f].normal;
    add_point(out, vec3_add(q, vec3_scale(out->normal, 0.5f * sep)), sep);
    return true;
}

/* Cuts segment p0-p1 to face f's outline and adds its ends that are within
 * the margin as points (normal: the face's). False when nothing is left. */
static bool clip_to_face(const Rigid3Poly *p, int f, Vec3 p0, Vec3 p1, float r, float margin, Rigid3Contact *out)
{
    const Plane3 pl = p->planes[f];
    const int first = p->hull->face_first[f], n = p->hull->face_size[f];
    const Vec3 d = vec3_sub(p1, p0);
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < n; k++) {
        const Vec3 v0 = p->corners[p->hull->face_corners[first + k]];
        const Vec3 v1 = p->corners[p->hull->face_corners[first + (k + 1) % n]];
        const Vec3 side = vec3_cross(vec3_sub(v1, v0), pl.normal);   /* out of the face, in its plane */
        const float a = vec3_dot(side, vec3_sub(p0, v0)), b = vec3_dot(side, d);   /* outside where a + b t > 0 */
        if (b == 0.0f) {
            if (a > 0.0f) return false;
            continue;
        }
        const float t = -a / b;
        if (b > 0.0f) t1 = SDL_min(t1, t);
        else t0 = SDL_max(t0, t);
    }
    if (t0 > t1) return false;
    out->count = 0;
    out->normal = pl.normal;
    const float ts[2] = { t0, t1 };
    for (int k = 0; k < (t1 - t0 > 1.0e-4f ? 2 : 1); k++) {
        const Vec3 e = vec3_add(p0, vec3_scale(d, ts[k]));
        const float sep = vec3_dot(pl.normal, e) - pl.dist - r;
        if (sep <= margin) add_point(out, vec3_sub(e, vec3_scale(pl.normal, r + 0.5f * sep)), sep);
    }
    return out->count > 0;
}

/* True if segment p0-p1 goes into the solid 'p' (clipped by every plane). */
static bool pierces(const Rigid3Poly *p, Vec3 p0, Vec3 p1)
{
    const Vec3 d = vec3_sub(p1, p0);
    float t0 = 0.0f, t1 = 1.0f;
    for (int f = 0; f < p->face_count; f++) {
        const float num = p->planes[f].dist - vec3_dot(p->planes[f].normal, p0);   /* inside while dot(n, d) t <= num */
        const float den = vec3_dot(p->planes[f].normal, d);
        if (den == 0.0f) {
            if (num < 0.0f) return false;
            continue;
        }
        const float t = num / den;
        if (den > 0.0f) t1 = SDL_min(t1, t);
        else t0 = SDL_max(t0, t);
        if (t0 > t1) return false;
    }
    return true;
}

/* The segment's way out of the solid that needs least (it goes into it):
 * a face's normal, or the cross of the segment and an edge. */
static bool segment_poly_deep(const Rigid3Poly *p, Vec3 p0, Vec3 p1, float r, float margin, Rigid3Contact *out)
{
    float best = -1.0e30f;
    int best_face = -1, best_edge = -1;
    Vec3 best_axis = UP;
    for (int f = 0; f < p->face_count; f++) {
        const Plane3 pl = p->planes[f];
        const float s = SDL_min(vec3_dot(pl.normal, p0), vec3_dot(pl.normal, p1)) - pl.dist;
        if (s > best) {
            best = s;
            best_face = f;
        }
    }
    const Vec3 dir = vec3_sub(p1, p0);
    for (int e = 0; e < p->edge_count; e++) {
        const Vec3 v0 = p->corners[p->hull->edges[e][0]], v1 = p->corners[p->hull->edges[e][1]];
        const Vec3 c = vec3_cross(dir, vec3_sub(v1, v0));
        const float len = vec3_length(c);
        if (len < 1.0e-6f) continue;
        Vec3 n = vec3_scale(c, 1.0f / len);
        if (vec3_dot(n, vec3_sub(v0, p->centre)) < 0.0f) n = vec3_scale(n, -1.0f);
        float support = -1.0e30f;
        for (int i = 0; i < p->corner_count; i++) support = SDL_max(support, vec3_dot(n, p->corners[i]));
        const float s = SDL_min(vec3_dot(n, p0), vec3_dot(n, p1)) - support;
        if (s > best + 0.001f) {   /* a face wins a tie: it gives two points */
            best = s;
            best_edge = e;
            best_axis = n;
        }
    }
    if (best - r > margin) return false;
    if (best_edge < 0) return clip_to_face(p, best_face, p0, p1, r, margin, out);
    Vec3 s, q;
    r3_segments_closest(p0, p1, p->corners[p->hull->edges[best_edge][0]], p->corners[p->hull->edges[best_edge][1]], &s, &q);
    out->count = 0;
    out->normal = best_axis;
    add_point(out, vec3_sub(s, vec3_scale(best_axis, r + 0.5f * (best - r))), best - r);
    return true;
}

/* A pill (segment p0-p1, radius r) against 'p': normal from p to the pill. */
static bool segment_poly(const Rigid3Poly *p, Vec3 p0, Vec3 p1, float r, float margin, Rigid3Contact *out)
{
    if (pierces(p, p0, p1)) return segment_poly_deep(p, p0, p1, r, margin, out);
    /* Apart: the nearest of the two ends and of every edge. */
    Vec3 s = p0, q = closest_outside(p, p0);
    float best = vec3_dot(vec3_sub(s, q), vec3_sub(s, q));
    const Vec3 q1 = closest_outside(p, p1);
    if (vec3_dot(vec3_sub(p1, q1), vec3_sub(p1, q1)) < best) {
        s = p1;
        q = q1;
        best = vec3_dot(vec3_sub(p1, q1), vec3_sub(p1, q1));
    }
    for (int e = 0; e < p->edge_count; e++) {
        Vec3 se, qe;
        r3_segments_closest(p0, p1, p->corners[p->hull->edges[e][0]], p->corners[p->hull->edges[e][1]], &se, &qe);
        const float d2 = vec3_dot(vec3_sub(se, qe), vec3_sub(se, qe));
        if (d2 < best) {
            best = d2;
            s = se;
            q = qe;
        }
    }
    const float dist = SDL_sqrtf(best);
    if (dist - r > margin) return false;
    if (dist < 1.0e-6f) return segment_poly_deep(p, p0, p1, r, margin, out);
    const Vec3 n = vec3_scale(vec3_sub(s, q), 1.0f / dist);
    /* Over a face (its normal is the way to the pill): cut to it for two points. */
    float sf;
    const int f = deepest_face(p, vec3_add(q, n), &sf);
    if (vec3_dot(p->planes[f].normal, n) > 0.999f && clip_to_face(p, f, p0, p1, r, margin, out)) return true;
    out->count = 0;
    out->normal = n;
    add_point(out, vec3_add(q, vec3_scale(n, 0.5f * (dist - r))), dist - r);
    return true;
}

/* ---- Every pair ------------------------------------------------------------------- */

/* The contact with a's shape lower in the order (ball, pill, box, hull). */
static bool collide_ordered(const Rigid3World *w, const Rigid3Body *a, const Rigid3Body *b, float margin, Rigid3Contact *out)
{
    Vec3 a0 = a->pos, a1 = a->pos;
    const float ra = a->size.x;
    if (a->shape == RIGID3_CAPSULE) capsule_ends(a, &a0, &a1);
    if (b->shape <= RIGID3_CAPSULE) {
        Vec3 b0 = b->pos, b1 = b->pos;
        if (b->shape == RIGID3_CAPSULE) capsule_ends(b, &b0, &b1);
        return segments_contact(a0, a1, ra, b0, b1, b->size.x, margin, out);
    }
    Rigid3Hull box_b;
    Rigid3Poly pb;
    r3_poly(&pb, w, b, b->pos, b->rot, &box_b);
    if (a->shape <= RIGID3_CAPSULE) {
        const bool hit = a->shape == RIGID3_SPHERE ? point_poly(&pb, a0, ra, margin, out) : segment_poly(&pb, a0, a1, ra, margin, out);
        out->normal = vec3_scale(out->normal, -1.0f);   /* worked from b to a */
        return hit;
    }
    Rigid3Hull box_a;
    Rigid3Poly pa;
    r3_poly(&pa, w, a, a->pos, a->rot, &box_a);
    return r3_collide_polys(&pa, &pb, margin, out);
}

bool r3_collide(const Rigid3World *w, const Rigid3Body *a, const Rigid3Body *b, float margin, Rigid3Contact *out)
{
    out->count = 0;
    if (a->shape <= b->shape) return collide_ordered(w, a, b, margin, out) && out->count > 0;
    if (!collide_ordered(w, b, a, margin, out) || out->count == 0) return false;
    out->normal = vec3_scale(out->normal, -1.0f);
    return true;
}
