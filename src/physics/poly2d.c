/* =============================================================================
 * physics/poly2d.c: turned convex polygons and their collisions (see poly2d.h)
 *
 * Everything here is built from three pieces of core/math.h: the dot
 * product (how far a point reaches along a direction: a "shadow"), the 2D
 * cross product (which side of an edge a point is on) and the perpendicular
 * (the direction out of an edge).
 *
 * The winding: corners may go round either way. The signed area (the
 * "shoelace" sum of cross products) is positive for one way and negative
 * for the other, and edge_out() below uses its sign to turn each edge's
 * perpendicular OUTWARDS, so every question works with either.
 * ============================================================================= */

#include "physics/poly2d.h"

#include <SDL3/SDL_stdinc.h>

/* An edge shorter than this has no direction to speak of (two corners in
 * one place): the axis and edge questions skip it. */
static const float EDGE_MIN = 0.000001f;

/* Twice the signed area: positive when the corners turn from +x towards +y
 * (clockwise on a screen whose +y is down), negative the other way, 0 for
 * a flat or empty shape. */
static float twice_area(const Poly2 *p)
{
    float sum = 0.0f;
    for (int i = 0; i < p->count; i++) {
        sum += vec2_cross(p->points[i], p->points[(i + 1) % p->count]);
    }
    return sum;
}

/* The unit direction straight OUT of edge i (from corner i to corner i + 1),
 * given the winding's sign. For a positive area the perpendicular
 * (vec2_perp) points inwards, so it is turned round. A zero vector for an
 * edge with no length. */
static Vec2 edge_out(const Poly2 *p, int i, float winding)
{
    const Vec2 e = vec2_sub(p->points[(i + 1) % p->count], p->points[i]);
    const Vec2 n = vec2_normalise(vec2_perp(e), vec2(0.0f, 0.0f));
    return winding > 0.0f ? vec2_scale(n, -1.0f) : n;
}

void poly2_turned(Poly2 *out, Vec2 pos, float angle, const Vec2 *local, int count)
{
    /* 'local' points at the caller's first corner: local[i] reads the
     * caller's array, which only has to live until this returns. */
    out->count = SDL_clamp(count, 0, POLY2_POINTS_MAX);
    for (int i = 0; i < out->count; i++) out->points[i] = vec2_add(pos, vec2_rotate(local[i], angle));
}

void poly2_rect(Poly2 *out, Vec2 pos, float angle, Vec2 half)
{
    const Vec2 corners[4] = { { -half.x, -half.y }, { half.x, -half.y }, { half.x, half.y }, { -half.x, half.y } };
    poly2_turned(out, pos, angle, corners, 4);
}

void poly2_triangle(Poly2 *out, Vec2 pos, float angle, float front, float back, float half_width)
{
    const Vec2 corners[3] = { { front, 0.0f }, { -back, -half_width }, { -back, half_width } };
    poly2_turned(out, pos, angle, corners, 3);
}

void poly2_regular(Poly2 *out, Vec2 pos, float radius, int sides, float angle)
{
    out->count = SDL_clamp(sides, 3, POLY2_POINTS_MAX);
    const float step = 2.0f * SDL_PI_F / (float)out->count;
    for (int i = 0; i < out->count; i++) {
        const float a = angle + step * (float)i;
        out->points[i] = vec2(pos.x + SDL_cosf(a) * radius, pos.y + SDL_sinf(a) * radius);
    }
}

void poly2_translate(Poly2 *p, Vec2 by)
{
    for (int i = 0; i < p->count; i++) p->points[i] = vec2_add(p->points[i], by);
}

Vec2 poly2_centre(const Poly2 *p)
{
    Vec2 sum = vec2(0.0f, 0.0f);
    if (p->count <= 0) return sum;
    for (int i = 0; i < p->count; i++) sum = vec2_add(sum, p->points[i]);
    return vec2_scale(sum, 1.0f / (float)p->count);
}

bool poly2_contains(const Poly2 *p, Vec2 point)
{
    if (p->count < 3) return false;
    const float winding = twice_area(p);
    if (winding == 0.0f) return false;   /* a flat shape has no inside */
    /* Inside a convex shape = on the inner side of every edge (or on it).
     * The cross product of the edge with the way to the point says which
     * side; the winding's sign says which side is "inner". */
    for (int i = 0; i < p->count; i++) {
        const Vec2 a = p->points[i];
        const Vec2 e = vec2_sub(p->points[(i + 1) % p->count], a);
        if (vec2_cross(e, vec2_sub(point, a)) * winding < 0.0f) return false;
    }
    return true;
}

int poly2_points_inside(const Poly2 *a, const Poly2 *b, Vec2 *out, int max)
{
    int n = 0;
    for (int i = 0; i < a->count; i++) {
        if (!poly2_contains(b, a->points[i])) continue;
        if (n < max && out) out[n] = a->points[i];
        n++;
    }
    return n;
}

/* The shadow of 'p' on the direction 'axis': the lowest and highest dot
 * product of its corners with it. */
static void shadow(const Poly2 *p, Vec2 axis, float *lo, float *hi)
{
    *lo = *hi = vec2_dot(p->points[0], axis);
    for (int i = 1; i < p->count; i++) {
        const float d = vec2_dot(p->points[i], axis);
        *lo = SDL_min(*lo, d);
        *hi = SDL_max(*hi, d);
    }
}

/* The separating axis test over the edges of 'edges' (one of a or b). Keeps
 * the least overlap found so far in '*best' and the move that undoes it in
 * '*best_push'. False as soon as an axis shows a gap: then they are apart. */
static bool axes_overlap(const Poly2 *edges, const Poly2 *a, const Poly2 *b, float *best, Vec2 *best_push)
{
    for (int i = 0; i < edges->count; i++) {
        const Vec2 e = vec2_sub(edges->points[(i + 1) % edges->count], edges->points[i]);
        if (vec2_length(e) < EDGE_MIN) continue;
        const Vec2 axis = vec2_normalise(vec2_perp(e), vec2(1.0f, 0.0f));
        float a_lo = 0.0f, a_hi = 0.0f, b_lo = 0.0f, b_hi = 0.0f;
        shadow(a, axis, &a_lo, &a_hi);
        shadow(b, axis, &b_lo, &b_hi);
        /* Two ways out along this axis: a moves back by (a_hi - b_lo), or
         * forward by (b_hi - a_lo). The smaller is this axis's overlap. */
        const float back = a_hi - b_lo, forward = b_hi - a_lo;
        const float overlap = SDL_min(back, forward);
        if (overlap <= 0.0f) return false;   /* a gap (or only touching): a separating line */
        if (overlap < *best) {
            *best = overlap;
            *best_push = back < forward ? vec2_scale(axis, -back) : vec2_scale(axis, forward);
        }
    }
    return true;
}

bool poly2_overlap(const Poly2 *a, const Poly2 *b, Vec2 *push)
{
    if (a->count < 3 || b->count < 3) return false;
    float best = 1e30f;   /* larger than any real overlap: the first axis replaces it */
    Vec2 best_push = vec2(0.0f, 0.0f);
    /* Every edge of both shapes is a candidate axis; '&&' stops at the
     * first gap, so shapes far apart cost little. */
    if (!axes_overlap(a, a, b, &best, &best_push) || !axes_overlap(b, a, b, &best, &best_push)) return false;
    if (push) *push = best_push;
    return true;
}

/* The point of segment a-b nearest to 'p' (as segment_point_distance in
 * core/math.h, but the point itself). */
static Vec2 nearest_on_segment(Vec2 a, Vec2 b, Vec2 p)
{
    const Vec2 ab = vec2_sub(b, a);
    const float len2 = vec2_dot(ab, ab);
    const float t = len2 > 0.0f ? clampf(vec2_dot(vec2_sub(p, a), ab) / len2, 0.0f, 1.0f) : 0.0f;
    return vec2_add(a, vec2_scale(ab, t));
}

bool poly2_circle(const Poly2 *p, Vec2 centre, float radius, Vec2 *push)
{
    if (p->count < 3) return false;
    const float winding = twice_area(p);
    /* The nearest point of the edge to the centre, and which edge it is on. */
    float nearest = -1.0f;
    Vec2 near_point = centre;
    int near_edge = 0;
    for (int i = 0; i < p->count; i++) {
        const Vec2 q = nearest_on_segment(p->points[i], p->points[(i + 1) % p->count], centre);
        const float d = vec2_length(vec2_sub(centre, q));
        if (nearest < 0.0f || d < nearest) {
            nearest = d;
            near_point = q;
            near_edge = i;
        }
    }
    if (poly2_contains(p, centre)) {
        /* The centre is inside: out through the nearest edge, by the
         * distance to it plus the whole radius. */
        if (push) *push = vec2_scale(edge_out(p, near_edge, winding), nearest + radius);
        return true;
    }
    if (nearest >= radius) return false;
    if (push) *push = vec2_scale(vec2_normalise(vec2_sub(centre, near_point), vec2(1.0f, 0.0f)), radius - nearest);
    return true;
}

bool poly2_ray(const Poly2 *p, Vec2 from, Vec2 to, float *t, Vec2 *normal)
{
    if (p->count < 3) return false;
    const float winding = twice_area(p);
    if (winding == 0.0f) return false;
    /* Cyrus-Beck clipping: the segment is from + d * s for s in 0..1. Each
     * edge's outward line cuts it; where the segment crosses an edge going
     * IN, the latest such crossing is where it enters the shape; going OUT,
     * the earliest is where it leaves. It hits if it enters before it leaves. */
    const Vec2 d = vec2_sub(to, from);
    float enter = 0.0f, leave = 1.0f;
    Vec2 enter_normal = vec2(0.0f, 0.0f);
    for (int i = 0; i < p->count; i++) {
        const Vec2 n = edge_out(p, i, winding);
        if (n.x == 0.0f && n.y == 0.0f) continue;   /* an edge with no length */
        const float gap = vec2_dot(n, vec2_sub(p->points[i], from));   /* > 0: 'from' is on the inner side */
        const float rate = vec2_dot(n, d);                             /* < 0: moving in through this edge */
        if (rate == 0.0f) {
            if (gap < 0.0f) return false;   /* parallel to the edge, outside it: never in */
            continue;
        }
        const float s = gap / rate;
        if (rate < 0.0f) {
            if (s >= enter) {
                enter = s;
                enter_normal = n;
            }
        } else {
            leave = SDL_min(leave, s);
        }
        if (enter > leave) return false;
    }
    if (t) *t = enter;
    if (normal) *normal = enter_normal;
    return true;
}
