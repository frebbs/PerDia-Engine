/* =============================================================================
 * render3d/building3d_emit.c: writing a building's triangles: local points
 * (u, y, w) turned into the world, boxes, boxes on a wall, round prisms; a
 * mass's sides as planes, window columns, which windows are lit
 *
 * Every shape here ends in b3_tri, which counts what was asked ('wanted')
 * and writes only while there is room ('cap'), whole triangles only: so
 * building3_mesh_size is building3_mesh with no array. A triangle's normal
 * comes from its corners and is turned to the side of the HINT it is given
 * (any direction on its lit side), so a shape never has to care which way
 * round its corners were listed. Round shapes use a table of 12 directions
 * written as numbers, not sinf and cosf: the same on every machine.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_air.h"   /* depth3_material_night */

B3Materials b3_materials(void)
{
    const float plain = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    B3Materials m;
    m.plain = plain;
    m.glass = depth3_material_night(depth3_material_shine(plain, 0.55f, 0.85f));
    m.metal = depth3_material_shine(plain, 0.25f, 0.45f);
    m.panels = depth3_material_shine(depth3_material_code(DEPTH3_PATTERN_PANELS, 0, 0.0f), 0.15f, 0.35f);
    m.slate = plain;   /* a roof's sheen glared in the low sun: matte */
    m.night = depth3_material_night(plain);
    m.leaf = depth3_material_code(DEPTH3_PATTERN_ROCK, 0, 0.0f);
    return m;
}

/* The local point p in the world. */
static Vec3 to_world(const Building3Spec *s, Vec3 p)
{
    return vec3(s->origin_x + s->ux * p.x + s->wx * p.z, s->ground + p.y, s->origin_z + s->uz * p.x + s->wz * p.z);
}

/* One vertex: the point (world), the normal (world, length 1), the surface. */
static Depth3Vertex vertex(Vec3 p, Vec3 n, Color c, float code, float glow, float see_through)
{
    Depth3Vertex v;
    SDL_memset(&v, 0, sizeof v);
    v.see_through = see_through;
    v.x = p.x; v.y = p.y; v.z = p.z;
    v.nx = n.x; v.ny = n.y; v.nz = n.z;
    v.r = c.r; v.g = c.g; v.b = c.b;
    v.emissive = glow;
    v.pattern = code;
    return v;
}

void b3_tri(B3Out *o, Vec3 a, Vec3 b, Vec3 c, Vec3 hint, Color col, float code, float glow)
{
    Vec3 n = vec3_cross(vec3_sub(b, a), vec3_sub(c, a));
    const float len = vec3_length(n);
    if (!(len > 1e-7f)) return;   /* no area: nothing to see */
    n = vec3_scale(n, 1.0f / len);
    if (vec3_dot(n, hint) < 0.0f) {   /* listed the other way round: swap two corners */
        const Vec3 t = b;
        b = c;
        c = t;
        n = vec3_scale(n, -1.0f);
    }
    o->wanted += 3;
    if (o->v == NULL || o->count + 3 > o->cap) return;
    const Building3Spec *s = o->spec;
    const Vec3 nw = vec3(s->ux * n.x + s->wx * n.z, n.y, s->uz * n.x + s->wz * n.z);   /* turned as the points are */
    o->v[o->count++] = vertex(to_world(s, a), nw, col, code, glow, o->see_through);
    o->v[o->count++] = vertex(to_world(s, b), nw, col, code, glow, o->see_through);
    o->v[o->count++] = vertex(to_world(s, c), nw, col, code, glow, o->see_through);
}

void b3_quad(B3Out *o, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 hint, Color col, float code, float glow)
{
    b3_tri(o, a, b, c, hint, col, code, glow);
    b3_tri(o, a, c, d, hint, col, code, glow);
}

void b3_box(B3Out *o, Vec3 lo, Vec3 hi, Color col, float code, Uint8 skip)
{
    const float x0 = lo.x, x1 = hi.x, y0 = lo.y, y1 = hi.y, z0 = lo.z, z1 = hi.z;
    if (!(skip & B3_SKIP_TOP)) {
        b3_quad(o, vec3(x0, y1, z0), vec3(x1, y1, z0), vec3(x1, y1, z1), vec3(x0, y1, z1), vec3(0, 1, 0), col, code, 0.0f);
    }
    if (!(skip & B3_SKIP_BOTTOM)) {
        b3_quad(o, vec3(x0, y0, z0), vec3(x1, y0, z0), vec3(x1, y0, z1), vec3(x0, y0, z1), vec3(0, -1, 0), col, code, 0.0f);
    }
    if (!(skip & B3_SKIP_WMIN)) {
        b3_quad(o, vec3(x0, y0, z0), vec3(x1, y0, z0), vec3(x1, y1, z0), vec3(x0, y1, z0), vec3(0, 0, -1), col, code, 0.0f);
    }
    if (!(skip & B3_SKIP_WMAX)) {
        b3_quad(o, vec3(x0, y0, z1), vec3(x1, y0, z1), vec3(x1, y1, z1), vec3(x0, y1, z1), vec3(0, 0, 1), col, code, 0.0f);
    }
    if (!(skip & B3_SKIP_UMIN)) {
        b3_quad(o, vec3(x0, y0, z0), vec3(x0, y0, z1), vec3(x0, y1, z1), vec3(x0, y1, z0), vec3(-1, 0, 0), col, code, 0.0f);
    }
    if (!(skip & B3_SKIP_UMAX)) {
        b3_quad(o, vec3(x1, y0, z0), vec3(x1, y0, z1), vec3(x1, y1, z1), vec3(x1, y1, z0), vec3(1, 0, 0), col, code, 0.0f);
    }
}

void b3_side_box(B3Out *o, const B3Side *s, float a0, float a1, float y0, float y1, float d0, float d1, Color col,
                 float code, float glow, bool back)
{
    const Vec3 p000 = b3_side_pt(s, a0, y0, d0), p100 = b3_side_pt(s, a1, y0, d0);
    const Vec3 p010 = b3_side_pt(s, a0, y1, d0), p110 = b3_side_pt(s, a1, y1, d0);
    const Vec3 p001 = b3_side_pt(s, a0, y0, d1), p101 = b3_side_pt(s, a1, y0, d1);
    const Vec3 p011 = b3_side_pt(s, a0, y1, d1), p111 = b3_side_pt(s, a1, y1, d1);
    const Vec3 neg_along = vec3_scale(s->along, -1.0f);
    b3_quad(o, p001, p101, p111, p011, s->out, col, code, glow);                       /* its face */
    b3_quad(o, p010, p110, p111, p011, vec3(0, 1, 0), col, code, 0.0f);               /* top */
    b3_quad(o, p000, p100, p101, p001, vec3(0, -1, 0), col, code, 0.0f);              /* under */
    b3_quad(o, p000, p001, p011, p010, neg_along, col, code, 0.0f);                    /* the a0 end */
    b3_quad(o, p100, p101, p111, p110, s->along, col, code, 0.0f);                     /* the a1 end */
    if (back) b3_quad(o, p000, p100, p110, p010, vec3_scale(s->out, -1.0f), col, code, 0.0f);
}

/* The 12 directions round a circle, 30 degrees apart, as numbers. */
static const float COS12[12] = { 1.0f, 0.8660254f, 0.5f, 0.0f, -0.5f, -0.8660254f, -1.0f, -0.8660254f, -0.5f, 0.0f, 0.5f, 0.8660254f };
static const float SIN12[12] = { 0.0f, 0.5f, 0.8660254f, 1.0f, 0.8660254f, 0.5f, 0.0f, -0.5f, -0.8660254f, -1.0f, -0.8660254f, -0.5f };

void b3_prism(B3Out *o, float cu, float cw, float y0, float y1, float r0, float r1, int every, Color col, float code,
              bool cap)
{
    const int step = SDL_clamp(every, 1, 3);
    const Vec3 top = vec3(cu, y1, cw);
    for (int i = 0; i < 12; i += step) {
        const int j = (i + step) % 12;
        const Vec3 a0 = vec3(cu + COS12[i] * r0, y0, cw + SIN12[i] * r0), b0 = vec3(cu + COS12[j] * r0, y0, cw + SIN12[j] * r0);
        const Vec3 a1 = vec3(cu + COS12[i] * r1, y1, cw + SIN12[i] * r1), b1 = vec3(cu + COS12[j] * r1, y1, cw + SIN12[j] * r1);
        const Vec3 out = vec3(COS12[i] + COS12[j], (r0 - r1) / SDL_max(0.01f, y1 - y0), SIN12[i] + SIN12[j]);
        b3_quad(o, a0, b0, b1, a1, out, col, code, 0.0f);
        if (cap && r1 > 0.0f) b3_tri(o, a1, b1, top, vec3(0, 1, 0), col, code, 0.0f);
    }
}

B3Side b3_side(const Building3Mass *m, int side)
{
    B3Side s;
    switch (side & 3) {
    case BUILDING3_FRONT:
        s = (B3Side){ vec3(0, 0, m->w0), vec3(1, 0, 0), vec3(0, 0, -1), m->u0, m->u1 };
        break;
    case BUILDING3_BACK:
        s = (B3Side){ vec3(0, 0, m->w1), vec3(1, 0, 0), vec3(0, 0, 1), m->u0, m->u1 };
        break;
    case BUILDING3_RIGHT:
        s = (B3Side){ vec3(m->u1, 0, 0), vec3(0, 0, 1), vec3(1, 0, 0), m->w0, m->w1 };
        break;
    default:
        s = (B3Side){ vec3(m->u0, 0, 0), vec3(0, 0, 1), vec3(-1, 0, 0), m->w0, m->w1 };
        break;
    }
    return s;
}

int b3_columns(float a0, float a1, int units, float bay, float margin, float *out, int max)
{
    const int n_units = SDL_max(1, units);
    const float uw = (a1 - a0) / (float)n_units;
    int n = 0;
    for (int k = 0; k < n_units; k++) {
        const float len = uw - 2.0f * margin;
        int cols = (int)(len / SDL_max(0.5f, bay) + 0.5f);
        if (cols < 1) cols = len > 0.7f ? 1 : 0;
        for (int i = 0; i < cols && n < max; i++) {
            out[n++] = a0 + (float)k * uw + margin + ((float)i + 0.5f) * len / (float)cols;
        }
    }
    return n;
}

bool b3_lit(const Building3Spec *spec, int mi, int side, int storey, int col)
{
    const float share = spec->masses[mi].lit;
    return b3_hash01(spec->seed, (Uint32)((mi * 4 + side) * 64 + storey), (Uint32)col) < share;
}
