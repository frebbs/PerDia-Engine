/* =============================================================================
 * physics/rigid3d_sat.c: where two convex solids touch (box or hull, each)
 *
 * THE SEPARATING AXIS TEST. Two convex solids are apart exactly when some
 * direction (an AXIS) has the whole of one on one side and the whole of the
 * other on the other. For solids with flat faces only a few axes need
 * trying: the normal of each face of either, and the cross of every edge of
 * one with every edge of the other. Along each axis the SEPARATION is the gap
 * between the two (negative: how deep they overlap); the largest separation
 * over all axes is how far apart they are (or, below zero, the least push
 * that parts them), and that axis is the contact's normal.
 *
 * Edge pairs are many (a box has 12 edges: 144 pairs); most cannot be the
 * answer. Only pairs whose edges "build a face of the Minkowski difference"
 * are tried: seen on the sphere of directions, each edge is an arc between
 * its two faces' normals, and the pair matters only when the two arcs cross
 * (D. Gregorius, "The Separating Axis Test between Convex Polyhedra", GDC
 * 2013). That test is a few dot products and skips most pairs.
 *
 * THE POINTS. When a face's normal wins, that face is the REFERENCE and the
 * other solid's face most turned against it the INCIDENT face; the incident
 * face is cut by the reference face's sides (Sutherland-Hodgman clipping) and
 * each corner left that is within the margin is a point. More than four are
 * cut down to the four that span the most area (the deepest, the farthest
 * from it, then the two that add most area): a box on a box keeps its four
 * corners. When an edge pair wins (two boxes edge to edge) there is one
 * point, half way between the two edges' closest points.
 *
 * A small bias prefers a face to an edge and the first solid's face to the
 * second's, so that two answers almost equal do not swap from step to step
 * (which would make a stack shiver). All in the frame the two Rigid3Polys are
 * given in (the world).
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>

enum { CLIP_MAX = 2 * RIGID3_HULL_CORNERS + 8 };   /* a clipped polygon's corners, at most */

static const float FACE_BIAS = 0.001f;   /* m: b's face must be this much better than a's to be the reference */
static const float EDGE_BIAS = 0.005f;   /* m: an edge pair must be this much better than the faces */

/* The best face of 'p' as an axis against 'q': its separation and number. */
static float face_query(const Rigid3Poly *p, const Rigid3Poly *q, int *face)
{
    float best = -1.0e30f;
    *face = 0;
    for (int f = 0; f < p->face_count; f++) {
        const Plane3 pl = p->planes[f];
        float lowest = 1.0e30f;   /* q's support along -normal: its corner deepest into the plane */
        for (int i = 0; i < q->corner_count; i++) lowest = SDL_min(lowest, vec3_dot(pl.normal, q->corners[i]));
        const float s = lowest - pl.dist;
        if (s > best) {
            best = s;
            *face = f;
        }
    }
    return best;
}

/* True when the arcs a-b and c-d on the sphere of directions cross (a, b:
 * the face normals either side of one edge; c, d: the other edge's, turned
 * round). */
static bool minkowski_face(Vec3 a, Vec3 b, Vec3 c, Vec3 d)
{
    const Vec3 bxa = vec3_cross(b, a), dxc = vec3_cross(d, c);
    const float cba = vec3_dot(c, bxa), dba = vec3_dot(d, bxa);
    const float adc = vec3_dot(a, dxc), bdc = vec3_dot(b, dxc);
    return cba * dba < 0.0f && adc * bdc < 0.0f && cba * bdc > 0.0f;
}

/* The separation along the cross of edges p1 + e1 and p2 + e2, the axis
 * turned to point away from 'centre' (the first solid's): -1e30 when the
 * edges are (nearly) parallel. */
static float edge_separation(Vec3 p1, Vec3 e1, Vec3 p2, Vec3 e2, Vec3 centre, Vec3 *axis)
{
    const Vec3 c = vec3_cross(e1, e2);
    const float len = vec3_length(c);
    if (len < 0.005f * SDL_sqrtf(vec3_dot(e1, e1) * vec3_dot(e2, e2))) return -1.0e30f;
    Vec3 n = vec3_scale(c, 1.0f / len);
    if (vec3_dot(n, vec3_sub(p1, centre)) < 0.0f) n = vec3_scale(n, -1.0f);
    *axis = n;
    return vec3_dot(n, vec3_sub(p2, p1));
}

/* The best edge pair: its separation, the two edges and the axis. */
static float edge_query(const Rigid3Poly *a, const Rigid3Poly *b, int *ea, int *eb, Vec3 *axis)
{
    float best = -1.0e30f;
    *ea = *eb = -1;
    for (int i = 0; i < a->edge_count; i++) {
        const Uint8 *e = a->hull->edges[i];
        const Vec3 na = a->planes[e[2]].normal, nb = a->planes[e[3]].normal;
        const Vec3 p1 = a->corners[e[0]], e1 = vec3_sub(a->corners[e[1]], p1);
        for (int j = 0; j < b->edge_count; j++) {
            const Uint8 *g = b->hull->edges[j];
            const Vec3 nc = b->planes[g[2]].normal, nd = b->planes[g[3]].normal;
            if (!minkowski_face(na, nb, vec3_scale(nc, -1.0f), vec3_scale(nd, -1.0f))) continue;
            const Vec3 p2 = b->corners[g[0]], e2 = vec3_sub(b->corners[g[1]], p2);
            Vec3 n;
            const float s = edge_separation(p1, e1, p2, e2, a->centre, &n);
            if (s > best) {
                best = s;
                *ea = i;
                *eb = j;
                *axis = n;
            }
        }
    }
    return best;
}

/* Keeps the part of polygon in[0 .. n - 1] where dot(side, p) <= offset;
 * writes it to 'out' and returns its size. */
static int clip_polygon(const Vec3 *in, int n, Vec3 side, float offset, Vec3 *out)
{
    int count = 0;
    for (int k = 0; k < n; k++) {
        const Vec3 p = in[k], q = in[(k + 1) % n];
        const float dp = vec3_dot(side, p) - offset, dq = vec3_dot(side, q) - offset;
        if (dp <= 0.0f && count < CLIP_MAX) out[count++] = p;
        if ((dp < 0.0f && dq > 0.0f) || (dp > 0.0f && dq < 0.0f)) {
            const float t = dp / (dp - dq);
            if (count < CLIP_MAX) out[count++] = vec3_add(p, vec3_scale(vec3_sub(q, p), t));
        }
    }
    return count;
}

/* Twice the area of triangle p, q, r seen along 'n' (signed). */
static float area_along(Vec3 p, Vec3 q, Vec3 r, Vec3 n)
{
    return vec3_dot(vec3_cross(vec3_sub(q, p), vec3_sub(r, p)), n);
}

/* The index of the best of pts[0 .. n - 1] by score(i), skipping 'taken'. */
static int pick_far(const Vec3 *pts, int n, Vec3 from, const bool *taken)
{
    int best = -1;
    float best_d = -1.0f;
    for (int i = 0; i < n; i++) {
        const Vec3 d = vec3_sub(pts[i], from);
        if (!taken[i] && vec3_dot(d, d) > best_d) {
            best_d = vec3_dot(d, d);
            best = i;
        }
    }
    return best;
}

/* Cuts n > 4 points down to four that span the most area (see the top). */
static void reduce_points(const Vec3 *pts, const float *sep, int n, Vec3 normal, Rigid3Contact *out)
{
    bool taken[CLIP_MAX] = { false };
    int keep[4];
    keep[0] = 0;
    for (int i = 1; i < n; i++) {
        if (sep[i] < sep[keep[0]]) keep[0] = i;
    }
    taken[keep[0]] = true;
    keep[1] = pick_far(pts, n, pts[keep[0]], taken);
    taken[keep[1]] = true;
    keep[2] = -1;
    float best = -1.0f, side = 1.0f;
    for (int i = 0; i < n; i++) {
        const float a = area_along(pts[keep[0]], pts[keep[1]], pts[i], normal);
        if (!taken[i] && SDL_fabsf(a) > best) {
            best = SDL_fabsf(a);
            keep[2] = i;
            side = a < 0.0f ? -1.0f : 1.0f;
        }
    }
    int kept = 2;
    if (keep[2] >= 0) {
        taken[keep[2]] = true;
        kept = 3;
        /* The fourth: the point outside the triangle that adds most area. */
        int fourth = -1;
        float gain = 0.0f;
        for (int i = 0; i < n; i++) {
            if (taken[i]) continue;
            const float a0 = side * area_along(pts[keep[0]], pts[keep[1]], pts[i], normal);
            const float a1 = side * area_along(pts[keep[1]], pts[keep[2]], pts[i], normal);
            const float a2 = side * area_along(pts[keep[2]], pts[keep[0]], pts[i], normal);
            const float g = -SDL_min(a0, SDL_min(a1, a2));
            if (g > gain) {
                gain = g;
                fourth = i;
            }
        }
        if (fourth >= 0) keep[kept++] = fourth;
    }
    out->count = 0;
    for (int k = 0; k < kept; k++) {
        out->point[out->count] = pts[keep[k]];
        out->separation[out->count] = sep[keep[k]];
        out->count++;
    }
}

/* The face contact: reference face 'rf' of 'ref', the incident face of
 * 'inc' cut to it. Normal: the reference face's, turned when 'flip'. */
static bool face_contact(const Rigid3Poly *ref, int rf, const Rigid3Poly *inc, float margin, bool flip, Rigid3Contact *out)
{
    const Plane3 pl = ref->planes[rf];
    int incf = 0;
    float most = 1.0e30f;
    for (int f = 0; f < inc->face_count; f++) {
        const float d = vec3_dot(inc->planes[f].normal, pl.normal);
        if (d < most) {
            most = d;
            incf = f;
        }
    }
    Vec3 buf_a[CLIP_MAX], buf_b[CLIP_MAX];
    int n = inc->hull->face_size[incf];
    for (int k = 0; k < n; k++) buf_a[k] = inc->corners[inc->hull->face_corners[inc->hull->face_first[incf] + k]];
    const int first = ref->hull->face_first[rf], size = ref->hull->face_size[rf];
    Vec3 *in = buf_a, *outp = buf_b;
    for (int k = 0; k < size && n > 0; k++) {
        const Vec3 v0 = ref->corners[ref->hull->face_corners[first + k]];
        const Vec3 v1 = ref->corners[ref->hull->face_corners[first + (k + 1) % size]];
        const Vec3 side = vec3_cross(vec3_sub(v1, v0), pl.normal);
        n = clip_polygon(in, n, side, vec3_dot(side, v0), outp);
        Vec3 *t = in;
        in = outp;
        outp = t;
    }
    Vec3 pts[CLIP_MAX];
    float sep[CLIP_MAX];
    int count = 0;
    for (int k = 0; k < n; k++) {
        const float s = vec3_dot(pl.normal, in[k]) - pl.dist;
        if (s > margin) continue;
        pts[count] = vec3_sub(in[k], vec3_scale(pl.normal, 0.5f * s));   /* half way to the reference face */
        sep[count] = s;
        count++;
    }
    if (count == 0) return false;
    out->normal = flip ? vec3_scale(pl.normal, -1.0f) : pl.normal;
    if (count <= RIGID3_POINTS) {
        out->count = count;
        for (int k = 0; k < count; k++) {
            out->point[k] = pts[k];
            out->separation[k] = sep[k];
        }
    } else {
        reduce_points(pts, sep, count, pl.normal, out);
    }
    return true;
}

bool r3_collide_polys(const Rigid3Poly *pa, const Rigid3Poly *pb, float margin, Rigid3Contact *out)
{
    out->count = 0;
    int fa, fb, ea, eb;
    const float sa = face_query(pa, pb, &fa);
    if (sa > margin) return false;
    const float sb = face_query(pb, pa, &fb);
    if (sb > margin) return false;
    Vec3 axis = vec3(0.0f, 1.0f, 0.0f);
    const float se = edge_query(pa, pb, &ea, &eb, &axis);
    if (se > margin) return false;
    if (ea >= 0 && se > SDL_max(sa, sb) + EDGE_BIAS) {
        const Uint8 *e = pa->hull->edges[ea], *g = pb->hull->edges[eb];
        Vec3 s, t;
        r3_segments_closest(pa->corners[e[0]], pa->corners[e[1]], pb->corners[g[0]], pb->corners[g[1]], &s, &t);
        out->normal = axis;
        out->point[0] = vec3_scale(vec3_add(s, t), 0.5f);
        out->separation[0] = se;
        out->count = 1;
        return true;
    }
    if (sb > sa + FACE_BIAS) return face_contact(pb, fb, pa, margin, true, out);
    return face_contact(pa, fa, pb, margin, false, out);
}
