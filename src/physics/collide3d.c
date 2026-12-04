/* =============================================================================
 * physics/collide3d.c: does this touch that, in 3D? (see collide3d.h)
 *
 * How the answers are found, in short:
 *   - Overlap is nearly always "how far is the nearest point?": a ball
 *     overlaps a box if the box's point nearest the ball's middle is within
 *     one radius. Distances are compared SQUARED, which saves a square root.
 *   - A ray against a ball is a quadratic equation in the time t; against a
 *     box it is three pairs of times (the slab method).
 *   - A moving ball against an obstacle is a RAY from the ball's middle
 *     against the obstacle grown by the ball's radius: the ball touches the
 *     wall exactly when its middle is one radius away from it. A grown ball
 *     is a bigger ball, a grown segment a capsule, a grown box a box with
 *     rounded edges (flat faces plus a capsule along each of its 12 edges).
 *
 * Every function is pure: it reads its arguments (copies, passed by value)
 * and writes only through the result pointer the caller handed in. Nothing
 * is allocated and nothing is kept between calls.
 * ============================================================================= */
#include "physics/collide3d.h"

#include <float.h>   /* FLT_MAX: the largest finite float */
#include <stddef.h>  /* NULL */

/* A squared length below this is "no length": the same limit as
 * vec3_normalise (a length of a millionth). Also the smallest part of a
 * direction that still counts as moving along an axis. */
static const float TINY = 0.000000000001f;

static const Vec3 UP = { 0.0f, 1.0f, 0.0f };

static float radius_of(float r)
{
    return r > 0.0f ? r : 0.0f;
}

static bool finite1(float v)
{
    return !SDL_isnanf(v) && !SDL_isinff(v);
}

static bool finite3(Vec3 v)
{
    return finite1(v.x) && finite1(v.y) && finite1(v.z);
}

/* The one place a hit is written. If the sums overflowed on the way (input
 * too large for a float's range) the answer is "no" rather than a Hit3 with
 * NaN in it. 'hit' may be NULL: the caller only wanted yes or no. */
static bool hit_make(Hit3 *hit, float t, Vec3 point, Vec3 normal)
{
    if (!finite1(t) || !finite3(point) || !finite3(normal)) return false;
    if (hit != NULL) *hit = (Hit3){ .t = t, .point = point, .normal = normal };
    return true;
}

/* The same for a push: 'sunk' is the answer if the push is a usable number. */
static bool push_make(Vec3 *push, Vec3 v, bool sunk)
{
    if (!sunk || !finite3(v)) {
        if (push != NULL) *push = vec3(0.0f, 0.0f, 0.0f);
        return false;
    }
    if (push != NULL) *push = v;
    return true;
}

/* A Vec3 as an array of three, so a loop can go over the axes. 'out' is the
 * caller's array: an array argument is really a pointer to its first float. */
static void to_array(Vec3 v, float out[3])
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

static Vec3 from_array(const float v[3])
{
    return vec3(v[0], v[1], v[2]);
}

/* For a point inside a box: the normal of the face it is nearest to, and
 * through '*depth' (if not NULL) how far inside that face it is. Equally
 * near to several: the top wins, then the first found. */
static Vec3 aabb_nearest_face(Aabb3 b, Vec3 p, float *depth)
{
    float lo[3], hi[3], v[3], n[3] = { 0.0f, 1.0f, 0.0f };
    to_array(b.min, lo);
    to_array(b.max, hi);
    to_array(p, v);
    float best = hi[1] - v[1];
    for (int i = 0; i < 3; i++) {
        if (hi[i] - v[i] < best) {
            best = hi[i] - v[i];
            n[0] = n[1] = n[2] = 0.0f;
            n[i] = 1.0f;
        }
        if (v[i] - lo[i] < best) {
            best = v[i] - lo[i];
            n[0] = n[1] = n[2] = 0.0f;
            n[i] = -1.0f;
        }
    }
    if (depth != NULL) *depth = best > 0.0f ? best : 0.0f;
    return from_array(n);
}

Aabb3 aabb3_from_corners(Vec3 a, Vec3 b)
{
    return (Aabb3){
        .min = vec3(SDL_min(a.x, b.x), SDL_min(a.y, b.y), SDL_min(a.z, b.z)),
        .max = vec3(SDL_max(a.x, b.x), SDL_max(a.y, b.y), SDL_max(a.z, b.z)),
    };
}

Aabb3 aabb3_from_center(Vec3 center, Vec3 half)
{
    const Vec3 h = vec3(radius_of(half.x), radius_of(half.y), radius_of(half.z));
    return (Aabb3){ .min = vec3_sub(center, h), .max = vec3_add(center, h) };
}

/* --- Overlap ---------------------------------------------------------------- */

bool point3_in_sphere(Vec3 p, Sphere3 s)
{
    const Vec3  d = vec3_sub(p, s.center);
    const float r = radius_of(s.radius);
    return vec3_dot(d, d) <= r * r;
}

bool point3_in_aabb(Vec3 p, Aabb3 b)
{
    return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}

bool sphere3_overlap_sphere(Sphere3 a, Sphere3 b)
{
    const Vec3  d = vec3_sub(a.center, b.center);
    const float r = radius_of(a.radius) + radius_of(b.radius);
    return vec3_dot(d, d) <= r * r;
}

/* True for a box that holds at least one point (min <= max on each axis). */
static bool aabb_real(Aabb3 b)
{
    return b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z;
}

bool sphere3_overlap_aabb(Sphere3 s, Aabb3 b)
{
    if (!aabb_real(b)) return false;
    const Vec3  d = vec3_sub(s.center, aabb3_closest_point(b, s.center));
    const float r = radius_of(s.radius);
    return vec3_dot(d, d) <= r * r;
}

bool aabb3_overlap_aabb(Aabb3 a, Aabb3 b)
{
    if (!aabb_real(a) || !aabb_real(b)) return false;
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y && a.min.z <= b.max.z && b.min.z <= a.max.z;
}

bool sphere3_overlap_capsule(Sphere3 s, Capsule3 c)
{
    const Vec3  d = vec3_sub(s.center, segment3_closest_point(c.a, c.b, s.center));
    const float r = radius_of(s.radius) + radius_of(c.radius);
    return vec3_dot(d, d) <= r * r;
}

/* --- Closest points ---------------------------------------------------------- */

/* p is "dropped" onto the line through a and b: t says how far along it
 * lands (0 at a, 1 at b), and is held to 0 .. 1 so the answer stays on the
 * segment. The ends are returned as they are, not computed, so they are
 * exact. '!(t > 0.0f)' rather than 't <= 0.0f': it is also true for a NaN
 * (every comparison with NaN is false), which sends overflowed sums to a. */
Vec3 segment3_closest_point(Vec3 a, Vec3 b, Vec3 p)
{
    const Vec3  ab = vec3_sub(b, a);
    const float len2 = vec3_dot(ab, ab);
    if (!(len2 >= TINY) || !finite1(len2)) return a;
    const float t = vec3_dot(vec3_sub(p, a), ab) / len2;
    if (!(t > 0.0f)) return a;
    if (t >= 1.0f) return b;
    return vec3_add(a, vec3_scale(ab, t));
}

float segment3_point_distance(Vec3 a, Vec3 b, Vec3 p)
{
    return vec3_length(vec3_sub(p, segment3_closest_point(a, b, p)));
}

Vec3 aabb3_closest_point(Aabb3 b, Vec3 p)
{
    return vec3(clampf(p.x, b.min.x, b.max.x), clampf(p.y, b.min.y, b.max.y), clampf(p.z, b.min.z, b.max.z));
}

/* --- Rays ------------------------------------------------------------------- */

static Vec3 ray_at(Ray3 ray, float t)
{
    return vec3_add(ray.origin, vec3_scale(ray.dir, t));
}

/* A point of the ray is origin + dir * t; it is on the ball when its
 * distance from the middle is the radius. With m = origin - center that is
 *     (dir.dir) t*t + 2 (m.dir) t + (m.m - r*r) = 0,
 * a quadratic a t*t + 2 b t + c = 0, whose smaller solution is the way in.
 * c <= 0: the origin is inside. b >= 0: the ray points away. A negative
 * number under the root: the ray passes beside the ball. */
bool ray3_sphere(Ray3 ray, Sphere3 s, Hit3 *hit)
{
    const float r = radius_of(s.radius);
    const Vec3  m = vec3_sub(ray.origin, s.center);
    const float c = vec3_dot(m, m) - r * r;
    if (c <= 0.0f) return hit_make(hit, 0.0f, ray.origin, vec3_normalise(m, UP));
    const float a = vec3_dot(ray.dir, ray.dir);
    const float b = vec3_dot(m, ray.dir);
    if (!(a >= TINY) || b >= 0.0f) return false;
    const float under = b * b - a * c;
    if (!(under >= 0.0f)) return false;
    const float t = (-b - SDL_sqrtf(under)) / a;
    if (!(t >= 0.0f)) return false;
    const Vec3 point = ray_at(ray, t);
    return hit_make(hit, t, point, vec3_normalise(vec3_sub(point, s.center), UP));
}

/* For each axis the ray is between the box's two faces from time t1 to t2.
 * It is in the box from the LATEST of the three entries to the EARLIEST of
 * the three exits: if that entry comes after that exit, it misses. The axis
 * of the latest entry is the face that was hit. */
bool ray3_aabb(Ray3 ray, Aabb3 b, Hit3 *hit)
{
    if (point3_in_aabb(ray.origin, b)) return hit_make(hit, 0.0f, ray.origin, aabb_nearest_face(b, ray.origin, NULL));
    float o[3], d[3], lo[3], hi[3], n[3] = { 0.0f, 0.0f, 0.0f };
    to_array(ray.origin, o);
    to_array(ray.dir, d);
    to_array(b.min, lo);
    to_array(b.max, hi);
    float t_in = -1.0f, t_out = FLT_MAX;
    for (int i = 0; i < 3; i++) {
        if (SDL_fabsf(d[i]) < TINY) {                       /* parallel to this slab: in it all the way, or never */
            if (o[i] < lo[i] || o[i] > hi[i]) return false;
            continue;
        }
        float t1 = (lo[i] - o[i]) / d[i], t2 = (hi[i] - o[i]) / d[i];
        float side = -1.0f;                                 /* in through the low face: its normal points down the axis */
        if (t1 > t2) {
            const float swap = t1;
            t1 = t2;
            t2 = swap;
            side = 1.0f;
        }
        if (t1 > t_in) {
            t_in = t1;
            n[0] = n[1] = n[2] = 0.0f;
            n[i] = side;
        }
        if (t2 < t_out) t_out = t2;
        if (t_in > t_out) return false;
    }
    if (!(t_in >= 0.0f)) return false;                      /* the box is behind the ray (or the ray is a point outside it) */
    return hit_make(hit, t_in, ray_at(ray, t_in), from_array(n));
}

/* The round side of a capsule between its two ends: the same quadratic as
 * for a ball, but with everything flattened along the capsule's axis first
 * (what is left of m and dir after taking away their part along a-b), which
 * turns "distance from the axis" into a plain length. The hit only counts
 * if it lies between a and b; beyond them the end balls are in the way. */
static bool ray_capsule_side(Ray3 ray, Capsule3 c, float r, Hit3 *hit)
{
    const Vec3  axis = vec3_sub(c.b, c.a);
    const float len2 = vec3_dot(axis, axis);
    if (!(len2 >= TINY)) return false;                      /* no length: only the end ball */
    const Vec3  m = vec3_sub(ray.origin, c.a);
    const float m_along = vec3_dot(m, axis) / len2, d_along = vec3_dot(ray.dir, axis) / len2;
    const Vec3  m_flat = vec3_sub(m, vec3_scale(axis, m_along));
    const Vec3  d_flat = vec3_sub(ray.dir, vec3_scale(axis, d_along));
    const float a = vec3_dot(d_flat, d_flat);
    const float b = vec3_dot(m_flat, d_flat);
    const float k = vec3_dot(m_flat, m_flat) - r * r;
    if (!(a >= TINY) || b >= 0.0f) return false;            /* along the axis, or leading away from it */
    const float under = b * b - a * k;
    if (!(under >= 0.0f)) return false;
    const float t = (-b - SDL_sqrtf(under)) / a;
    const float along = m_along + d_along * t;              /* 0 at a, 1 at b */
    if (!(t >= 0.0f) || !(along >= 0.0f && along <= 1.0f)) return false;
    const Vec3 out = vec3_add(m_flat, vec3_scale(d_flat, t));
    return hit_make(hit, t, ray_at(ray, t), vec3_normalise(out, UP));
}

/* A capsule is a round side and a ball at each end; the ray hits whichever
 * of the three it reaches first. */
bool ray3_capsule(Ray3 ray, Capsule3 c, Hit3 *hit)
{
    const float r = radius_of(c.radius);
    const Vec3  from = vec3_sub(ray.origin, segment3_closest_point(c.a, c.b, ray.origin));
    if (vec3_dot(from, from) <= r * r) return hit_make(hit, 0.0f, ray.origin, vec3_normalise(from, UP));
    Hit3 best, h;
    bool any = ray_capsule_side(ray, c, r, &best);
    const Vec3 ends[2] = { c.a, c.b };
    for (int i = 0; i < 2; i++) {
        if (ray3_sphere(ray, (Sphere3){ ends[i], r }, &h) && (!any || h.t < best.t)) {
            best = h;
            any = true;
        }
    }
    return any && hit_make(hit, best.t, best.point, best.normal);
}

/* Moller-Trumbore. Any point of the triangle is a + u (b - a) + v (c - a)
 * with u >= 0, v >= 0 and u + v <= 1. Setting that equal to origin + dir * t
 * gives three equations for t, u and v, solved here with cross products
 * (Cramer's rule). 'det' is the number they are all divided by: it is zero
 * when the ray is parallel to the triangle, and its SIGN says which side
 * the ray arrives at. "Zero" is measured against the sizes involved, so a
 * small triangle is not mistaken for a parallel one. */
bool ray3_triangle(Ray3 ray, Vec3 a, Vec3 b, Vec3 c, bool one_sided, Hit3 *hit)
{
    const Vec3  e1 = vec3_sub(b, a), e2 = vec3_sub(c, a);
    const Vec3  n = vec3_cross(e1, e2);                     /* faces the front; its length is twice the area */
    const float n2 = vec3_dot(n, n), d2 = vec3_dot(ray.dir, ray.dir);
    if (!(n2 >= TINY) || !(d2 >= TINY)) return false;       /* no area, or no direction */
    const float det = -vec3_dot(ray.dir, n);                /* above 0: the ray arrives at the front */
    if (!(det * det > 0.0000000001f * n2 * d2)) return false;
    if (one_sided && det < 0.0f) return false;
    const Vec3  s = vec3_sub(ray.origin, a);
    const Vec3  p = vec3_cross(ray.dir, e2), q = vec3_cross(s, e1);
    const float u = vec3_dot(s, p) / det;
    const float v = vec3_dot(ray.dir, q) / det;
    const float t = vec3_dot(e2, q) / det;
    if (!(u >= 0.0f && v >= 0.0f && u + v <= 1.0f && t >= 0.0f)) return false;
    const float facing = det > 0.0f ? 1.0f : -1.0f;
    return hit_make(hit, t, ray_at(ray, t), vec3_scale(n, facing / SDL_sqrtf(n2)));
}

bool ray3_ground(Ray3 ray, float h, Hit3 *hit)
{
    if (SDL_fabsf(ray.dir.y) < TINY) return false;
    const float t = (h - ray.origin.y) / ray.dir.y;
    if (!(t >= 0.0f)) return false;
    Vec3 point = ray_at(ray, t);
    point.y = h;                                            /* exactly on the ground, whatever the rounding */
    return hit_make(hit, t, point, vec3(0.0f, ray.dir.y < 0.0f ? 1.0f : -1.0f, 0.0f));
}

/* --- Sweeps ------------------------------------------------------------------ */

/* Turns what a ray from the ball's middle found against the GROWN obstacle
 * into the sweep's answer: not within this tick's movement is a miss, and
 * the touching point is one radius from the ball's middle, against the normal. */
static bool sweep_make(Sphere3 moving, Vec3 move, float t, Vec3 normal, Hit3 *hit)
{
    if (!(t <= 1.0f)) return false;
    const Vec3 center = vec3_add(moving.center, vec3_scale(move, t));
    return hit_make(hit, t, vec3_sub(center, vec3_scale(normal, radius_of(moving.radius))), normal);
}

bool sweep3_sphere_sphere(Sphere3 moving, Vec3 move, Sphere3 still, Hit3 *hit)
{
    const Sphere3 grown = { still.center, radius_of(still.radius) + radius_of(moving.radius) };
    Hit3 h;
    if (!ray3_sphere((Ray3){ moving.center, move }, grown, &h)) return false;
    return sweep_make(moving, move, h.t, h.normal, hit);
}

bool sweep3_sphere_capsule(Sphere3 moving, Vec3 move, Capsule3 still, Hit3 *hit)
{
    const Capsule3 grown = { still.a, still.b, radius_of(still.radius) + radius_of(moving.radius) };
    Hit3 h;
    if (!ray3_capsule((Ray3){ moving.center, move }, grown, &h)) return false;
    return sweep_make(moving, move, h.t, h.normal, hit);
}

/* The earliest hit of 'ray' on the 12 edges of 'box', each made a capsule of
 * radius r: the rounded edges and corners of the box grown by r. An edge
 * runs along axis i between two corners that agree on the other two axes. */
static bool ray_rounded_edges(Ray3 ray, Aabb3 box, float r, Hit3 *best)
{
    float lo[3], hi[3], a[3], b[3];
    to_array(box.min, lo);
    to_array(box.max, hi);
    bool any = false;
    Hit3 h;
    for (int i = 0; i < 3; i++) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        for (int corner = 0; corner < 4; corner++) {
            a[i] = lo[i];
            b[i] = hi[i];
            a[j] = b[j] = (corner & 1) ? hi[j] : lo[j];
            a[k] = b[k] = (corner & 2) ? hi[k] : lo[k];
            if (ray3_capsule(ray, (Capsule3){ from_array(a), from_array(b), r }, &h) && (!any || h.t < best->t)) {
                *best = h;
                any = true;
            }
        }
    }
    return any;
}

/* The ball's middle against the box grown by the radius. First the box
 * simply made bigger on every side: missing that misses everything. Where
 * the ray meets the bigger box decides the rest: opposite a FACE of the
 * real box (outside it on one axis only) the bigger box's flat face is the
 * true surface. Opposite an edge or a corner the true surface is rounded
 * and lies further in, so the 12 edge capsules are asked instead. */
bool sweep3_sphere_aabb(Sphere3 moving, Vec3 move, Aabb3 box, Hit3 *hit)
{
    const float r = radius_of(moving.radius);
    const Vec3  c = moving.center;
    const Vec3  away = vec3_sub(c, aabb3_closest_point(box, c));
    const float away2 = vec3_dot(away, away);
    if (away2 <= r * r) {                                   /* touching or overlapping at the start */
        const Vec3 n = away2 >= TINY ? vec3_normalise(away, UP) : aabb_nearest_face(box, c, NULL);
        return sweep_make(moving, move, 0.0f, n, hit);
    }
    const Ray3  ray = { c, move };
    const Vec3  grow = vec3(r, r, r);
    const Aabb3 big = { vec3_sub(box.min, grow), vec3_add(box.max, grow) };
    Hit3 h;
    if (!ray3_aabb(ray, big, &h) || h.t > 1.0f) return false;
    const Vec3 p = h.point;
    const int  outside = (p.x < box.min.x || p.x > box.max.x) + (p.y < box.min.y || p.y > box.max.y) + (p.z < box.min.z || p.z > box.max.z);
    if (outside >= 2 && !ray_rounded_edges(ray, box, r, &h)) return false;
    return sweep_make(moving, move, h.t, h.normal, hit);
}

/* --- Getting out again, and sliding ------------------------------------------- */

bool sphere3_resolve_sphere(Sphere3 s, Sphere3 other, Vec3 *push)
{
    const Vec3  d = vec3_sub(s.center, other.center);
    const float dist = vec3_length(d);
    const float reach = radius_of(s.radius) + radius_of(other.radius);
    if (!(dist < reach)) return push_make(push, d, false);
    return push_make(push, vec3_scale(vec3_normalise(d, UP), reach - dist), true);
}

bool sphere3_resolve_aabb(Sphere3 s, Aabb3 b, Vec3 *push)
{
    const float r = radius_of(s.radius);
    const Vec3  d = vec3_sub(s.center, aabb3_closest_point(b, s.center));
    const float dist2 = vec3_dot(d, d);
    if (!aabb_real(b)) return push_make(push, d, false);
    if (dist2 >= TINY) {                                    /* the middle is outside: straight away from the nearest point */
        const float dist = SDL_sqrtf(dist2);
        return push_make(push, vec3_scale(d, (r - dist) / dist), dist < r);
    }
    float depth = 0.0f;                                     /* the middle is inside: out through the nearest face, and a radius more */
    const Vec3 n = aabb_nearest_face(b, s.center, &depth);
    return push_make(push, vec3_scale(n, depth + r), depth + r > 0.0f);
}

/* For a ball's middle inside a cylinder: the shortest way out, through the
 * round side (level, straight away from the axis; east if on the axis), the
 * top or the bottom. Equally short: the side wins, then the top. */
static Vec3 cylinder_way_out(Cylinder3 c, Vec3 p, float *depth)
{
    const float dx = p.x - c.base.x, dz = p.z - c.base.z;
    const float from_axis = SDL_sqrtf(dx * dx + dz * dz);
    const float side = radius_of(c.radius) - from_axis;
    const float top = c.base.y + radius_of(c.height) - p.y, bottom = p.y - c.base.y;
    if (side <= top && side <= bottom) {
        *depth = side;
        return from_axis * from_axis >= TINY ? vec3(dx / from_axis, 0.0f, dz / from_axis) : vec3(1.0f, 0.0f, 0.0f);
    }
    *depth = top <= bottom ? top : bottom;
    return vec3(0.0f, top <= bottom ? 1.0f : -1.0f, 0.0f);
}

bool sphere3_resolve_cylinder(Sphere3 s, Cylinder3 c, Vec3 *push)
{
    const float r = radius_of(s.radius);
    const Vec3  d = vec3_sub(s.center, cylinder3_closest_point(c, s.center));
    const float dist2 = vec3_dot(d, d);
    if (dist2 >= TINY) {
        const float dist = SDL_sqrtf(dist2);
        return push_make(push, vec3_scale(d, (r - dist) / dist), dist < r);
    }
    float depth = 0.0f;
    const Vec3 n = cylinder_way_out(c, s.center, &depth);
    if (depth < 0.0f) depth = 0.0f;
    return push_make(push, vec3_scale(n, depth + r), depth + r > 0.0f);
}

/* move.normal is how much of the move goes ALONG the normal: below zero it
 * goes into the surface, and that much of the normal is taken out again. */
Vec3 collide3_slide(Vec3 move, Vec3 normal)
{
    const float into = vec3_dot(move, normal);
    if (!(into < 0.0f)) return move;
    return vec3_sub(move, vec3_scale(normal, into));
}

/* --- Upright cylinders -------------------------------------------------------- */

bool point3_in_cylinder(Vec3 p, Cylinder3 c)
{
    const float dx = p.x - c.base.x, dz = p.z - c.base.z;
    const float r = radius_of(c.radius);
    return p.y >= c.base.y && p.y <= c.base.y + radius_of(c.height) && dx * dx + dz * dz <= r * r;
}

/* Height and distance from the axis are held to the cylinder separately:
 * seen from above it is a disc, seen from the side a rectangle. */
Vec3 cylinder3_closest_point(Cylinder3 c, Vec3 p)
{
    const float r = radius_of(c.radius);
    float dx = p.x - c.base.x, dz = p.z - c.base.z;
    const float from_axis2 = dx * dx + dz * dz;
    if (from_axis2 > r * r) {                               /* so from_axis2 is above zero: safe to divide by its root */
        const float shrink = r / SDL_sqrtf(from_axis2);
        dx *= shrink;
        dz *= shrink;
    }
    return vec3(c.base.x + dx, clampf(p.y, c.base.y, c.base.y + radius_of(c.height)), c.base.z + dz);
}

bool sphere3_overlap_cylinder(Sphere3 s, Cylinder3 c)
{
    const Vec3  d = vec3_sub(s.center, cylinder3_closest_point(c, s.center));
    const float r = radius_of(s.radius);
    return vec3_dot(d, d) <= r * r;
}
