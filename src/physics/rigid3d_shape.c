/* =============================================================================
 * physics/rigid3d_shape.c: the shapes of rigid bodies (physics/rigid3d.h)
 *
 * What a shape needs before it can move: its MASS and how that mass is
 * spread (the INERTIA: how hard it is to set turning about each axis), the
 * box round it, and for a box or a hull its corners, faces and edges, which
 * the collision code walks.
 *
 * A HULL is made from a brush (physics/brush3d.h): its planes give its faces
 * (brush3_face cuts each plane down to its polygon), the corners of the faces
 * are WELDED (corners that differ only by rounding become one), and each edge
 * is found as the place where two faces' corner lists run the opposite ways
 * between the same two corners. A closed solid has every edge on exactly two
 * faces; anything else is refused.
 *
 * Mass and inertia of a hull: it is cut into TETRAHEDRA (four-cornered
 * solids), one from a point inside to each triangle of each face, and their
 * volumes, centres and "covariances" (sums of x x, x y ... over the solid)
 * added (the method of J. Blow and A. Binstock, "How to find the inertia
 * tensor (or other mass properties) of a 3D solid body represented by a
 * triangle mesh", 2004). The inertia is the covariance's trace on the
 * diagonal, minus the covariance.
 * ============================================================================= */

#include "physics/rigid3d_internal.h"

#include <SDL3/SDL.h>

/* Corners nearer than this are one corner (brush3_face makes each face's
 * corners on its own, so the same corner differs by rounding between faces). */
static const float WELD = 0.001f;

/* ---- Matrices --------------------------------------------------------------------- */

Rigid3Sym sym_rotate(Rigid3Sym m, Quat q)
{
    /* R m R^T, one column of R (a body axis in the world) at a time:
     * (R m R^T)_ij = sum over k, l of R_ik m_kl R_jl. */
    const Basis3 b = quat_to_basis(q);
    const Vec3 c[3] = { b.right, b.up, b.forward };   /* the columns of R */
    /* m R^T's columns are m times R's rows: build R m R^T as sum_k sum_l c_k m_kl c_l^T. */
    const float mm[3][3] = { { m.xx, m.xy, m.xz }, { m.xy, m.yy, m.yz }, { m.xz, m.yz, m.zz } };
    Rigid3Sym out = { 0 };
    for (int k = 0; k < 3; k++) {
        for (int l = 0; l < 3; l++) {
            const float s = mm[k][l];
            out.xx += s * c[k].x * c[l].x;
            out.yy += s * c[k].y * c[l].y;
            out.zz += s * c[k].z * c[l].z;
            out.xy += s * c[k].x * c[l].y;
            out.xz += s * c[k].x * c[l].z;
            out.yz += s * c[k].y * c[l].z;
        }
    }
    return out;
}

Rigid3Sym sym_inverse(Rigid3Sym m)
{
    /* The inverse is the ADJUGATE (each entry's cofactor) over the
     * determinant; for a symmetric matrix the adjugate is symmetric too. */
    const float a = m.yy * m.zz - m.yz * m.yz;
    const float b = m.xz * m.yz - m.xy * m.zz;
    const float c = m.xy * m.yz - m.xz * m.yy;
    const float det = m.xx * a + m.xy * b + m.xz * c;
    if (!(SDL_fabsf(det) > 1.0e-30f)) return (Rigid3Sym){ 0 };
    const float k = 1.0f / det;
    return (Rigid3Sym){
        .xx = a * k,
        .yy = (m.xx * m.zz - m.xz * m.xz) * k,
        .zz = (m.xx * m.yy - m.xy * m.xy) * k,
        .xy = b * k,
        .xz = c * k,
        .yz = (m.xy * m.xz - m.xx * m.yz) * k,
    };
}

/* ---- Hulls ------------------------------------------------------------------------ */

/* The index of corner 'p' in the hull, added when new; -1 when full. */
static int weld_corner(Rigid3Hull *h, Vec3 p)
{
    for (int i = 0; i < h->corner_count; i++) {
        const Vec3 d = vec3_sub(h->corners[i], p);
        if (vec3_dot(d, d) <= WELD * WELD) return i;
    }
    if (h->corner_count == RIGID3_HULL_CORNERS) return -1;
    h->corners[h->corner_count] = p;
    return h->corner_count++;
}

/* Finds the edges from the faces' corner lists: the edge a -> b of one face
 * is b -> a of its neighbour. False when an edge is on one face only or on
 * more than two (not a closed solid), or there are too many. */
static bool find_edges(Rigid3Hull *h)
{
    h->edge_count = 0;
    for (int f = 0; f < h->face_count; f++) {
        const int first = h->face_first[f], n = h->face_size[f];
        for (int k = 0; k < n; k++) {
            const Uint8 a = h->face_corners[first + k], b = h->face_corners[first + (k + 1) % n];
            int e = 0;
            while (e < h->edge_count && !(h->edges[e][0] == b && h->edges[e][1] == a && h->edges[e][3] == 0xFF)) e++;
            if (e < h->edge_count) {
                h->edges[e][3] = (Uint8)f;   /* the neighbour found */
                continue;
            }
            if (h->edge_count == RIGID3_HULL_EDGES) return false;
            h->edges[h->edge_count][0] = a;
            h->edges[h->edge_count][1] = b;
            h->edges[h->edge_count][2] = (Uint8)f;
            h->edges[h->edge_count][3] = 0xFF;   /* not yet */
            h->edge_count++;
        }
    }
    for (int e = 0; e < h->edge_count; e++) {
        if (h->edges[e][3] == 0xFF) return false;
    }
    return 2 * h->edge_count == h->face_first[h->face_count - 1] + h->face_size[h->face_count - 1];
}

/* Adds one face (its corners from brush3_face, anticlockwise from outside)
 * with plane 'plane'. Corners that weld into the one before are dropped.
 * False when the hull is full. */
static bool add_face(Rigid3Hull *h, const Vec3 *pts, int n, Plane3 plane, int *used)
{
    Uint8 loop[BRUSH3_MAX_FACE_POINTS];
    int count = 0;
    for (int k = 0; k < n; k++) {
        const int c = weld_corner(h, pts[k]);
        if (c < 0) return false;
        if (count > 0 && loop[count - 1] == (Uint8)c) continue;
        loop[count++] = (Uint8)c;
    }
    while (count > 1 && loop[count - 1] == loop[0]) count--;
    if (count < 3) return true;   /* a sliver: no face */
    if (h->face_count == RIGID3_HULL_FACES || *used + count > RIGID3_HULL_FACE_CORNERS) return false;
    h->planes[h->face_count] = plane;
    h->face_first[h->face_count] = *used;
    h->face_size[h->face_count] = count;
    SDL_memcpy(&h->face_corners[*used], loop, (size_t)count);
    *used += count;
    h->face_count++;
    return true;
}

/* Volume, centre (from 'ref') and covariance (about 'ref') of the hull's
 * solid at 1 kg per cubic metre: the tetrahedra from 'ref' to each face's
 * fan of triangles. */
static void hull_moments(const Rigid3Hull *h, Vec3 ref, float *volume, Vec3 *centre, Rigid3Sym *cov)
{
    float v6 = 0.0f;               /* six times the volume */
    Vec3 m24 = vec3(0, 0, 0);      /* 24 times the first moment */
    Rigid3Sym c120 = { 0 };        /* 120 times the covariance */
    for (int f = 0; f < h->face_count; f++) {
        const int first = h->face_first[f];
        const Vec3 a = vec3_sub(h->corners[h->face_corners[first]], ref);
        for (int k = 1; k + 1 < h->face_size[f]; k++) {
            const Vec3 b = vec3_sub(h->corners[h->face_corners[first + k]], ref);
            const Vec3 c = vec3_sub(h->corners[h->face_corners[first + k + 1]], ref);
            const float det = vec3_dot(a, vec3_cross(b, c));   /* six times this tetrahedron's volume */
            const Vec3 s = vec3_add(vec3_add(a, b), c);
            v6 += det;
            m24 = vec3_add(m24, vec3_scale(s, det));
            /* C_ij = det / 120 (sum over the corners of v_i v_j, plus s_i s_j) */
            c120.xx += det * (a.x * a.x + b.x * b.x + c.x * c.x + s.x * s.x);
            c120.yy += det * (a.y * a.y + b.y * b.y + c.y * c.y + s.y * s.y);
            c120.zz += det * (a.z * a.z + b.z * b.z + c.z * c.z + s.z * s.z);
            c120.xy += det * (a.x * a.y + b.x * b.y + c.x * c.y + s.x * s.y);
            c120.xz += det * (a.x * a.z + b.x * b.z + c.x * c.z + s.x * s.z);
            c120.yz += det * (a.y * a.z + b.y * b.z + c.y * c.z + s.y * s.z);
        }
    }
    *volume = v6 / 6.0f;
    *centre = v6 != 0.0f ? vec3_scale(m24, 1.0f / (4.0f * v6)) : vec3(0, 0, 0);   /* (m24 / 24) / (v6 / 6) */
    const float k = 1.0f / 120.0f;
    *cov = (Rigid3Sym){ c120.xx * k, c120.yy * k, c120.zz * k, c120.xy * k, c120.xz * k, c120.yz * k };
}

/* Moves the hull so 'shift' becomes (0, 0, 0), fills its mass numbers. */
static void hull_finish(Rigid3Hull *h, Vec3 ref)
{
    float volume;
    Vec3 centre;
    Rigid3Sym cov;
    hull_moments(h, ref, &volume, &centre, &cov);
    /* The covariance about the centre of mass: less the volume times c c^T. */
    cov.xx -= volume * centre.x * centre.x;
    cov.yy -= volume * centre.y * centre.y;
    cov.zz -= volume * centre.z * centre.z;
    cov.xy -= volume * centre.x * centre.y;
    cov.xz -= volume * centre.x * centre.z;
    cov.yz -= volume * centre.y * centre.z;
    h->volume = volume;
    h->inertia = (Rigid3Sym){ cov.yy + cov.zz, cov.xx + cov.zz, cov.xx + cov.yy, -cov.xy, -cov.xz, -cov.yz };
    const Vec3 shift = vec3_add(ref, centre);
    for (int i = 0; i < h->corner_count; i++) h->corners[i] = vec3_sub(h->corners[i], shift);
    for (int f = 0; f < h->face_count; f++) h->planes[f].dist -= vec3_dot(h->planes[f].normal, shift);
    h->bounds = (Rigid3Box){ h->corners[0], h->corners[0] };
    for (int i = 1; i < h->corner_count; i++) {
        const Vec3 p = h->corners[i];
        h->bounds.lo = vec3(SDL_min(h->bounds.lo.x, p.x), SDL_min(h->bounds.lo.y, p.y), SDL_min(h->bounds.lo.z, p.z));
        h->bounds.hi = vec3(SDL_max(h->bounds.hi.x, p.x), SDL_max(h->bounds.hi.y, p.y), SDL_max(h->bounds.hi.z, p.z));
    }
}

/* Fills '*h' from brush 'b' (see rigid3_add_hull); '*centre' gets where its
 * centre of mass was. False when it does not fit or is not closed. */
static bool hull_from_brush(Rigid3Hull *h, const Brush3 *b, Vec3 *centre)
{
    SDL_zerop(h);
    int used = 0;
    Vec3 pts[BRUSH3_MAX_FACE_POINTS];
    for (int p = 0; p < b->plane_count; p++) {
        const int n = brush3_face(b, p, pts);
        if (n >= 3 && !add_face(h, pts, n, b->planes[p], &used)) return false;
    }
    if (h->face_count < 4 || h->corner_count < 4 || !find_edges(h)) return false;
    Vec3 ref = vec3(0, 0, 0);   /* the corners' average: inside, so the tetrahedra are not thin slivers */
    for (int i = 0; i < h->corner_count; i++) ref = vec3_add(ref, h->corners[i]);
    ref = vec3_scale(ref, 1.0f / (float)h->corner_count);
    float volume;
    Vec3 c;
    Rigid3Sym cov;
    hull_moments(h, ref, &volume, &c, &cov);
    if (!(volume > 1.0e-9f)) return false;
    *centre = vec3_add(ref, c);
    hull_finish(h, ref);
    return true;
}

int rigid3_add_hull(Rigid3World *w, const Brush3 *b, Vec3 *centre)
{
    if (b == NULL || w->hull_count >= w->max_hulls) return -1;
    Rigid3Hull *h = &r3_hulls(w)[w->hull_count];
    Vec3 c = vec3(0, 0, 0);
    if (!hull_from_brush(h, b, &c)) {
        SDL_zerop(h);
        return -1;
    }
    if (centre != NULL) *centre = c;
    return w->hull_count++;
}

void r3_box_hull(Vec3 half, Rigid3Hull *out)
{
    /* Corner i has x, y, z of the sign of bits 0, 1, 2 of i; the faces +x, -x,
     * +y, -y, +z, -z, each anticlockwise seen from outside. */
    static const Uint8 FACES[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    out->corner_count = 8;
    out->face_count = 6;
    for (int i = 0; i < 8; i++) {
        out->corners[i] = vec3((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z);
    }
    const float dist[6] = { half.x, half.x, half.y, half.y, half.z, half.z };
    for (int f = 0; f < 6; f++) {
        out->planes[f] = (Plane3){ NORMALS[f], dist[f] };
        out->face_first[f] = 4 * f;
        out->face_size[f] = 4;
        SDL_memcpy(&out->face_corners[4 * f], FACES[f], 4);
    }
    /* The 12 edges, as find_edges finds them from the faces above (fixed, so
     * written out: a box's hull is made for every box pair of every step). */
    static const Uint8 EDGES[12][4] = { { 1, 3, 0, 5 }, { 3, 7, 0, 2 }, { 7, 5, 0, 4 }, { 5, 1, 0, 3 }, { 0, 4, 1, 3 }, { 4, 6, 1, 4 },
                                        { 6, 2, 1, 2 }, { 2, 0, 1, 5 }, { 6, 7, 2, 4 }, { 3, 2, 2, 5 }, { 0, 1, 3, 5 }, { 5, 4, 3, 4 } };
    out->edge_count = 12;
    SDL_memcpy(out->edges, EDGES, sizeof EDGES);
    out->bounds = (Rigid3Box){ vec3_scale(half, -1.0f), half };
}

void r3_poly(Rigid3Poly *p, const Rigid3World *w, const Rigid3Body *b, Vec3 pos, Quat rot, Rigid3Hull *box_store)
{
    const Rigid3Hull *h;
    if (b->shape == RIGID3_BOX) {
        r3_box_hull(b->size, box_store);
        h = box_store;
    } else {
        h = &r3_chulls(w)[b->hull];
    }
    p->hull = h;
    p->corner_count = h->corner_count;
    p->face_count = h->face_count;
    p->edge_count = h->edge_count;
    p->centre = pos;
    for (int i = 0; i < h->corner_count; i++) p->corners[i] = vec3_add(pos, quat_rotate(rot, h->corners[i]));
    for (int f = 0; f < h->face_count; f++) {
        const Vec3 n = quat_rotate(rot, h->planes[f].normal);
        p->planes[f] = (Plane3){ n, h->planes[f].dist + vec3_dot(n, pos) };
    }
}

/* ---- Mass, size, bounds ------------------------------------------------------------ */

void r3_mass_props(const Rigid3World *w, Rigid3Shape shape, Vec3 size, int hull, float density, float *mass,
                   Rigid3Sym *inertia)
{
    const float pi = SDL_PI_F;
    *inertia = (Rigid3Sym){ 0 };
    if (shape == RIGID3_SPHERE) {
        const float r = size.x;
        *mass = density * 4.0f / 3.0f * pi * r * r * r;
        const float i = 0.4f * *mass * r * r;
        inertia->xx = inertia->yy = inertia->zz = i;
    } else if (shape == RIGID3_CAPSULE) {
        const float r = size.x, h = size.y;
        const float mc = density * pi * r * r * 2.0f * h;            /* the cylinder */
        const float ms = density * 4.0f / 3.0f * pi * r * r * r;     /* the two half balls */
        *mass = mc + ms;
        inertia->yy = mc * r * r * 0.5f + ms * 0.4f * r * r;
        inertia->xx = inertia->zz = mc * (r * r * 0.25f + h * h / 3.0f) + ms * (0.4f * r * r + h * h + 0.75f * h * r);
    } else if (shape == RIGID3_BOX) {
        const Vec3 e = size;
        *mass = density * 8.0f * e.x * e.y * e.z;
        inertia->xx = *mass / 3.0f * (e.y * e.y + e.z * e.z);
        inertia->yy = *mass / 3.0f * (e.x * e.x + e.z * e.z);
        inertia->zz = *mass / 3.0f * (e.x * e.x + e.y * e.y);
    } else {
        const Rigid3Hull *h = &r3_chulls(w)[hull];
        *mass = density * h->volume;
        const Rigid3Sym i = h->inertia;
        *inertia = (Rigid3Sym){ i.xx * density, i.yy * density, i.zz * density, i.xy * density, i.xz * density, i.yz * density };
    }
}

float r3_extent(const Rigid3World *w, Rigid3Shape shape, Vec3 size, int hull)
{
    if (shape == RIGID3_SPHERE) return size.x;
    if (shape == RIGID3_CAPSULE) return size.x + size.y;
    if (shape == RIGID3_BOX) return vec3_length(size);
    const Rigid3Hull *h = &r3_chulls(w)[hull];
    float best = 0.0f;
    for (int i = 0; i < h->corner_count; i++) best = SDL_max(best, vec3_dot(h->corners[i], h->corners[i]));
    return SDL_sqrtf(best);
}

/* The box round a box of half size 'half' about 'centre' (its own axes),
 * turned by 'rot' and moved to 'pos'. */
static Rigid3Box turned_box(Vec3 pos, Quat rot, Vec3 centre, Vec3 half)
{
    const Basis3 r = quat_to_basis(rot);
    const Vec3 c = vec3_add(pos, quat_rotate(rot, centre));
    const Vec3 e = vec3(SDL_fabsf(r.right.x) * half.x + SDL_fabsf(r.up.x) * half.y + SDL_fabsf(r.forward.x) * half.z,
                        SDL_fabsf(r.right.y) * half.x + SDL_fabsf(r.up.y) * half.y + SDL_fabsf(r.forward.y) * half.z,
                        SDL_fabsf(r.right.z) * half.x + SDL_fabsf(r.up.z) * half.y + SDL_fabsf(r.forward.z) * half.z);
    return (Rigid3Box){ vec3_sub(c, e), vec3_add(c, e) };
}

Rigid3Box r3_shape_bounds(const Rigid3World *w, const Rigid3Body *b)
{
    if (b->shape == RIGID3_SPHERE) {
        const Vec3 r = vec3(b->size.x, b->size.x, b->size.x);
        return (Rigid3Box){ vec3_sub(b->pos, r), vec3_add(b->pos, r) };
    }
    if (b->shape == RIGID3_CAPSULE) {
        const Vec3 up = quat_rotate(b->rot, vec3(0.0f, b->size.y, 0.0f));
        const Vec3 e = vec3(SDL_fabsf(up.x) + b->size.x, SDL_fabsf(up.y) + b->size.x, SDL_fabsf(up.z) + b->size.x);
        return (Rigid3Box){ vec3_sub(b->pos, e), vec3_add(b->pos, e) };
    }
    if (b->shape == RIGID3_BOX) return turned_box(b->pos, b->rot, vec3(0, 0, 0), b->size);
    const Rigid3Box hb = r3_chulls(w)[b->hull].bounds;
    return turned_box(b->pos, b->rot, vec3_scale(vec3_add(hb.lo, hb.hi), 0.5f), vec3_scale(vec3_sub(hb.hi, hb.lo), 0.5f));
}
