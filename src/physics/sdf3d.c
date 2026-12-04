/* =============================================================================
 * physics/sdf3d.c: signed distances to simple solids (see sdf3d.h)
 *
 * Every shape is reduced to the same small sum: the point is put in the
 * shape's own coordinates (a box's three axes; a capsule's nearest point
 * on its segment; a section's distance from the axis and along it), the
 * distance is worked out there, and the way out is turned back into the
 * world. A box of half sizes h at a local point p, with q = |p| - h on
 * each axis:
 *   outside (some q > 0): the distance is the length of max(q, 0), the
 *     vector from the nearest face, edge or corner to the point;
 *   inside (every q <= 0): it is the largest q (the nearest face, a
 *     negative number), and the way out is that face's normal.
 * A section is the same sum in two dimensions (radius, along the axis).
 * ============================================================================= */

#include "physics/sdf3d.h"

#include <SDL3/SDL.h>

/* Lengths below this count as zero (no direction can be made from them). */
static const float TINY = 1e-6f;

/* +1 or -1: the side of zero 'x' is on (0 counts as +). */
static float side(float x)
{
    return x < 0.0f ? -1.0f : 1.0f;
}

/* Some direction square to 'axis' (length 1): the way out from a point
 * that lies exactly on a capsule's segment or a section's axis, where
 * every direction is as near as any other. */
static Vec3 square_to(Vec3 axis)
{
    const Vec3 other = SDL_fabsf(axis.x) < 0.9f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 1.0f, 0.0f);
    return vec3_normalise(vec3_cross(axis, other), vec3(0.0f, 1.0f, 0.0f));
}

/* A still shape of 'kind': every field zeroed first (the union's unused
 * bytes too, so two equal shapes compare equal byte for byte). */
static Sdf3Shape blank(Sdf3Kind kind)
{
    Sdf3Shape s;
    SDL_memset(&s, 0, sizeof s);
    s.kind = kind;
    return s;
}

Sdf3Shape sdf3_box(Vec3 centre, Vec3 axis_x, Vec3 axis_y, Vec3 half)
{
    Sdf3Shape s = blank(SDF3_BOX);
    const Vec3 x = vec3_normalise(axis_x, vec3(1.0f, 0.0f, 0.0f));
    /* y made square to x (Gram-Schmidt: take away its part along x). */
    const Vec3 y = vec3_normalise(vec3_sub(axis_y, vec3_scale(x, vec3_dot(axis_y, x))), square_to(x));
    s.as.box = (Sdf3Box){ centre, x, y, half };
    return s;
}

Sdf3Shape sdf3_capsule(Vec3 a, Vec3 b, float radius)
{
    Sdf3Shape s = blank(SDF3_CAPSULE);
    s.as.capsule = (Sdf3Capsule){ a, b, SDL_max(radius, 0.0f) };
    return s;
}

Sdf3Shape sdf3_section(Vec3 centre, Vec3 axis, float r0, float r1, float z0, float z1)
{
    Sdf3Shape s = blank(SDF3_SECTION);
    s.as.section = (Sdf3Section){ centre, vec3_normalise(axis, vec3(0.0f, 0.0f, 1.0f)), r0, r1, z0, z1 };
    return s;
}

Sdf3Shape sdf3_spinning(Sdf3Shape shape, Vec3 centre, Vec3 spin)
{
    shape.spin_centre = centre;   /* 'shape' is a copy (passed by value): changing it changes nothing of the caller's */
    shape.spin = spin;
    return shape;
}

Sdf3Shape sdf3_moving(Sdf3Shape shape, Vec3 vel)
{
    shape.vel = vel;
    return shape;
}

Vec3 sdf3_velocity(const Sdf3Shape *shape, Vec3 p)
{
    return vec3_add(shape->vel, vec3_cross(shape->spin, vec3_sub(p, shape->spin_centre)));
}

/* ---- The shapes ------------------------------------------------------------ */

static Sdf3Hit box_hit(const Sdf3Box *b, Vec3 p)
{
    const Vec3 axis_z = vec3_cross(b->axis_x, b->axis_y);
    const Vec3 d = vec3_sub(p, b->centre);
    const float l[3] = { vec3_dot(d, b->axis_x), vec3_dot(d, b->axis_y), vec3_dot(d, axis_z) };
    const float h[3] = { b->half.x, b->half.y, b->half.z };
    const Vec3 axes[3] = { b->axis_x, b->axis_y, axis_z };
    float q[3];
    for (int i = 0; i < 3; i++) q[i] = SDL_fabsf(l[i]) - SDL_max(h[i], 0.0f);
    Sdf3Hit hit = { 0.0f, axes[1], vec3(0.0f, 0.0f, 0.0f) };
    if (q[0] > 0.0f || q[1] > 0.0f || q[2] > 0.0f) {   /* outside: from the nearest face, edge or corner */
        Vec3 e = vec3(0.0f, 0.0f, 0.0f);
        for (int i = 0; i < 3; i++) e = vec3_add(e, vec3_scale(axes[i], SDL_max(q[i], 0.0f) * side(l[i])));
        hit.dist = vec3_length(e);
        hit.out = vec3_normalise(e, axes[1]);
        return hit;
    }
    int k = 0;   /* inside: out through the nearest face, the largest q */
    for (int i = 1; i < 3; i++) {
        if (q[i] > q[k]) k = i;
    }
    hit.dist = q[k];
    hit.out = vec3_scale(axes[k], side(l[k]));
    return hit;
}

static Sdf3Hit capsule_hit(const Sdf3Capsule *c, Vec3 p)
{
    const Vec3 ab = vec3_sub(c->b, c->a);
    const float len2 = vec3_dot(ab, ab);
    /* The nearest point of the segment: 't' of the way from a to b, clamped to its ends. */
    const float t = len2 > TINY ? SDL_clamp(vec3_dot(vec3_sub(p, c->a), ab) / len2, 0.0f, 1.0f) : 0.0f;
    const Vec3 off = vec3_sub(p, vec3_add(c->a, vec3_scale(ab, t)));
    const Vec3 fallback = len2 > TINY ? square_to(vec3_scale(ab, 1.0f / SDL_sqrtf(len2))) : vec3(0.0f, 1.0f, 0.0f);
    return (Sdf3Hit){ vec3_length(off) - c->radius, vec3_normalise(off, fallback), vec3(0.0f, 0.0f, 0.0f) };
}

static Sdf3Hit section_hit(const Sdf3Section *s, Vec3 p)
{
    const Vec3 d = vec3_sub(p, s->centre);
    const float z = vec3_dot(d, s->axis);
    const Vec3 across = vec3_sub(d, vec3_scale(s->axis, z));
    const float rho = vec3_length(across);   /* the distance from the axis, never negative */
    const Vec3 radial = vec3_normalise(across, square_to(s->axis));
    /* A solid cylinder is the band -r1..r1: rho never goes below 0, so its
     * inner face is never the nearest. */
    const float r0 = s->r0 > 0.0f ? s->r0 : -s->r1;
    const float hr = (s->r1 - r0) * 0.5f, hz = (s->z1 - s->z0) * 0.5f;
    const float pr = rho - (r0 + s->r1) * 0.5f, pz = z - (s->z0 + s->z1) * 0.5f;
    const float qr = SDL_fabsf(pr) - hr, qz = SDL_fabsf(pz) - hz;
    Sdf3Hit hit = { 0.0f, radial, vec3(0.0f, 0.0f, 0.0f) };
    if (qr > 0.0f || qz > 0.0f) {   /* outside: from the nearest edge or corner of the section */
        const float er = SDL_max(qr, 0.0f) * side(pr), ez = SDL_max(qz, 0.0f) * side(pz);
        hit.dist = SDL_sqrtf(er * er + ez * ez);
        hit.out = vec3_normalise(vec3_add(vec3_scale(radial, er), vec3_scale(s->axis, ez)), radial);
    } else if (qr > qz) {           /* inside, nearest a face round the axis */
        hit.dist = qr;
        hit.out = vec3_scale(radial, side(pr));
    } else {                        /* inside, nearest an end */
        hit.dist = qz;
        hit.out = vec3_scale(s->axis, side(pz));
    }
    return hit;
}

Sdf3Hit sdf3_hit(const Sdf3Shape *shape, Vec3 p)
{
    Sdf3Hit hit;
    switch (shape->kind) {
    case SDF3_BOX:     hit = box_hit(&shape->as.box, p); break;
    case SDF3_CAPSULE: hit = capsule_hit(&shape->as.capsule, p); break;
    default:           hit = section_hit(&shape->as.section, p); break;
    }
    hit.vel = sdf3_velocity(shape, p);
    return hit;
}

Sdf3Hit sdf3_nearest(const Sdf3Shape *shapes, int count, Vec3 p, int *which)
{
    Sdf3Hit best = { SDF3_FAR, vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 0.0f, 0.0f) };
    int best_i = -1;
    for (int i = 0; i < count; i++) {
        const Sdf3Hit h = sdf3_hit(&shapes[i], p);
        if (best_i < 0 || h.dist < best.dist) {
            best = h;
            best_i = i;
        }
    }
    if (which != NULL) *which = best_i;
    return best;
}

int sdf3_push(Vec3 *pos, Vec3 *vel, float radius, const Sdf3Shape *shapes, int count, int passes)
{
    int pushes = 0;
    for (int pass = 0; pass < passes; pass++) {
        const Sdf3Hit h = sdf3_nearest(shapes, count, *pos, NULL);
        if (h.dist >= radius) break;
        *pos = vec3_add(*pos, vec3_scale(h.out, radius - h.dist));
        if (vel != NULL) {
            /* Only the speed into the surface, seen from the surface (which may be moving), goes. */
            const float into = vec3_dot(vec3_sub(*vel, h.vel), h.out);
            if (into < 0.0f) *vel = vec3_sub(*vel, vec3_scale(h.out, into));
        }
        pushes++;
    }
    return pushes;
}

float sdf3_list_distance(const void *list, Vec3 p, Vec3 *out)
{
    const Sdf3List *l = list;   /* the callback's 'user': an Sdf3List, by the contract in sdf3d.h */
    const Sdf3Hit h = sdf3_nearest(l->shapes, l->count, p, NULL);
    if (out != NULL) *out = h.out;
    return h.dist;
}
