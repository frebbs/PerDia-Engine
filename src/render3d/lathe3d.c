/* =============================================================================
 * render3d/lathe3d.c: solids of revolution, swept beams and window rows
 * (see lathe3d.h)
 *
 * Each shape is made of quads, each quad two triangles handed to the pass
 * with depth3_triangle (it copies them: nothing here is kept). Angles go
 * round the y axis from +z (north) towards +x (east), as the engine's yaw.
 * Every vertex is a small struct built on the stack and passed by address
 * for the length of one call: no allocation anywhere.
 * ============================================================================= */

#include "render3d/lathe3d.h"

#include <SDL3/SDL.h>
#include "core/hash.h"   /* hash_mix_u32: which windows are lit */

/* A vertex at 'at' with normal 'n' (length 1) in paint 'p'. A small struct
 * built and returned by value: the caller's copy. */
static Depth3Vertex vertex(Vec3 at, Vec3 n, Paint p, float pattern)
{
    Depth3Vertex v;
    SDL_memset(&v, 0, sizeof v);   /* see_through 0: solid */
    v.x = at.x; v.y = at.y; v.z = at.z;
    v.nx = n.x; v.ny = n.y; v.nz = n.z;
    v.r = p.color.r; v.g = p.color.g; v.b = p.color.b;
    v.emissive = p.glow;
    v.pattern = pattern;
    return v;
}

/* A point of the profile at angle (sin s, cos c) round the axis. */
static Vec3 round_axis(Lathe3Point q, float s, float c)
{
    return vec3(q.r * s, q.y, q.r * c);
}

/* One profile edge a -> b turned once round: 'segments' quads. Its normal
 * in the profile's plane is (-dy, dr): the solid is on the walker's right. */
static int lathe_edge(Depth3 *d, Lathe3Point a, Lathe3Point b, int segments, Paint p, float pattern)
{
    const float dr = b.r - a.r, dy = b.y - a.y;
    const float len = SDL_sqrtf(dr * dr + dy * dy);
    if (len < 1e-6f) return 0;
    const float nr = -dy / len, ny = dr / len;
    int tris = 0;
    for (int i = 0; i < segments; i++) {
        const float t0 = 2.0f * SDL_PI_F * (float)i / (float)segments;
        const float t1 = 2.0f * SDL_PI_F * (float)(i + 1) / (float)segments;
        const float s0 = SDL_sinf(t0), c0 = SDL_cosf(t0), s1 = SDL_sinf(t1), c1 = SDL_cosf(t1);
        const Vec3 n0 = vec3(nr * s0, ny, nr * c0), n1 = vec3(nr * s1, ny, nr * c1);
        const Depth3Vertex a0 = vertex(round_axis(a, s0, c0), n0, p, pattern);
        const Depth3Vertex a1 = vertex(round_axis(a, s1, c1), n1, p, pattern);
        const Depth3Vertex b0 = vertex(round_axis(b, s0, c0), n0, p, pattern);
        const Depth3Vertex b1 = vertex(round_axis(b, s1, c1), n1, p, pattern);
        /* An end on the axis makes the quad a triangle: draw only the one
         * with area. */
        if (a.r > 1e-6f) { depth3_triangle(d, &a0, &a1, &b1); tris++; }
        if (b.r > 1e-6f) { depth3_triangle(d, &a0, &b1, &b0); tris++; }
    }
    return tris;
}

int lathe3_draw(Depth3 *d, const Lathe3Point *pts, int count, bool closed, int segments, Paint p, float pattern)
{
    if (pts == NULL || count < 2 || segments < 3) return 0;
    int tris = 0;
    for (int i = 0; i + 1 < count; i++) tris += lathe_edge(d, pts[i], pts[i + 1], segments, p, pattern);
    if (closed) tris += lathe_edge(d, pts[count - 1], pts[0], segments, p, pattern);
    return tris;
}

/* ---- Sweep ------------------------------------------------------------------- */

/* The beam's frame at point i: along the path, its height's way and its
 * width's way, each length 1 and at right angles. */
static void sweep_frame(const Vec3 *path, int count, int i, Vec3 up, Vec3 *along, Vec3 *h, Vec3 *w)
{
    const Vec3 from = path[i > 0 ? i - 1 : 0], to = path[i + 1 < count ? i + 1 : count - 1];
    *along = vec3_normalise(vec3_sub(to, from), vec3(0.0f, 0.0f, 1.0f));
    /* 'up' less its part along the path: square to it. */
    *h = vec3_normalise(vec3_sub(up, vec3_scale(*along, vec3_dot(up, *along))), vec3(0.0f, 1.0f, 0.0f));
    *w = vec3_cross(*h, *along);
}

/* A quad a, b, c, d (in order round it) with one normal. */
static void quad(Depth3 *d, Vec3 a, Vec3 b, Vec3 c, Vec3 e, Vec3 n, Paint p, float pattern)
{
    const Depth3Vertex va = vertex(a, n, p, pattern), vb = vertex(b, n, p, pattern);
    const Depth3Vertex vc = vertex(c, n, p, pattern), ve = vertex(e, n, p, pattern);
    depth3_triangle(d, &va, &vb, &vc);
    depth3_triangle(d, &va, &vc, &ve);
}

/* Corner k (0..3, round the rectangle) of the cross-section at point i, and
 * the outward normal of the side from corner k to corner k + 1. */
static Vec3 corner(Vec3 c, Vec3 w, Vec3 h, float hw, float hh, int k)
{
    const float sw = (k == 0 || k == 3) ? 1.0f : -1.0f, sh = k < 2 ? 1.0f : -1.0f;
    return vec3_add(c, vec3_add(vec3_scale(w, sw * hw), vec3_scale(h, sh * hh)));
}

static Vec3 side_normal(Vec3 w, Vec3 h, int k)
{
    const Vec3 sides[4] = { h, vec3_scale(w, -1.0f), vec3_scale(h, -1.0f), w };   /* top, left, bottom, right */
    return sides[k];
}

int sweep3_draw(Depth3 *d, const Vec3 *path, const float *half_w, const float *half_h, int count, Vec3 up, Paint p,
                float pattern)
{
    if (path == NULL || half_w == NULL || half_h == NULL || count < 2) return 0;
    int tris = 0;
    for (int i = 0; i + 1 < count; i++) {
        Vec3 a0, h0, w0, a1, h1, w1;
        sweep_frame(path, count, i, up, &a0, &h0, &w0);
        sweep_frame(path, count, i + 1, up, &a1, &h1, &w1);
        for (int k = 0; k < 4; k++) {
            const int k2 = (k + 1) % 4;
            const Vec3 n = vec3_normalise(vec3_add(side_normal(w0, h0, k), side_normal(w1, h1, k)), side_normal(w0, h0, k));
            quad(d, corner(path[i], w0, h0, half_w[i], half_h[i], k), corner(path[i], w0, h0, half_w[i], half_h[i], k2),
                 corner(path[i + 1], w1, h1, half_w[i + 1], half_h[i + 1], k2),
                 corner(path[i + 1], w1, h1, half_w[i + 1], half_h[i + 1], k), n, p, pattern);
            tris += 2;
        }
    }
    /* The two end caps, facing back along the path and on along it. */
    for (int end = 0; end < 2; end++) {
        const int i = end == 0 ? 0 : count - 1;
        Vec3 a, h, w;
        sweep_frame(path, count, i, up, &a, &h, &w);
        const Vec3 n = end == 0 ? vec3_scale(a, -1.0f) : a;
        quad(d, corner(path[i], w, h, half_w[i], half_h[i], 0), corner(path[i], w, h, half_w[i], half_h[i], 1),
             corner(path[i], w, h, half_w[i], half_h[i], 2), corner(path[i], w, h, half_w[i], half_h[i], 3), n, p, pattern);
        tris += 2;
    }
    return tris;
}

/* ---- Windows ------------------------------------------------------------------- */

int window3_row_draw(Depth3 *d, const Window3Row *w)
{
    if (w == NULL || w->count < 1) return 0;
    const float cl = SDL_cosf(w->lean), sl = SDL_sinf(w->lean);
    const float plain = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    int tris = 0;
    for (int k = 0; k < w->count; k++) {
        const float t = 2.0f * SDL_PI_F * ((float)k + 0.5f) / (float)w->count;
        const float s = SDL_sinf(t), c = SDL_cosf(t);
        const Vec3 out = vec3(s, 0.0f, c);                          /* away from the axis */
        const Vec3 n = vec3(s * cl, sl, c * cl);                     /* the surface's normal, leaning up by 'lean' */
        const Vec3 u = vec3(c, 0.0f, -s);                            /* along the row */
        const Vec3 v = vec3_cross(u, n);                             /* up the surface */
        const Vec3 at = vec3_add(vec3_add(vec3_scale(out, w->r), vec3(0.0f, w->y, 0.0f)), vec3_scale(n, w->stand_off));
        /* A cheap repeatable "random" number 0..1 for this window. */
        const float r01 = (float)(hash_mix_u32(w->seed * 2654435761u + (Uint32)k) >> 8) / 16777216.0f;
        const bool lit = r01 < w->lit_share;
        const Paint paint = { lit ? w->lit : w->dark, lit ? w->glow : 0.0f };
        quad(d, vec3_add(at, vec3_add(vec3_scale(u, -w->half_w), vec3_scale(v, -w->half_h))),
             vec3_add(at, vec3_add(vec3_scale(u, w->half_w), vec3_scale(v, -w->half_h))),
             vec3_add(at, vec3_add(vec3_scale(u, w->half_w), vec3_scale(v, w->half_h))),
             vec3_add(at, vec3_add(vec3_scale(u, -w->half_w), vec3_scale(v, w->half_h))), n, paint, plain);
        tris += 2;
    }
    return tris;
}
