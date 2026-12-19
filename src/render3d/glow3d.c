/* =============================================================================
 * render3d/glow3d.c: the shared meshes: a ball and a rod, drawn by instancing
 * (glow3d.h)
 *
 * THE BALL is an icosphere: an icosahedron (20 triangles) whose triangles are
 * each split into four, twice, with every new corner pushed out onto the
 * sphere: 320 triangles, smooth normals (on a unit sphere the normal is the
 * point itself). THE ROD is a 12-sided tube of length 1 along +y from the
 * origin, its axes scaled per instance.
 * ============================================================================= */
#include <SDL3/SDL.h>
#include "render3d/glow3d.h"
#include "render3d/depth3d_mesh.h"

enum { BALL_SUBDIV = 2, BALL_TRIS = 20 * 16, ROD_SIDES = 12, ROD_TRIS = ROD_SIDES * 2 };

static const float BIG_POINT = 0.08f;   /* glow3_point: from this radius up, the smooth ball */
static Depth3Mesh g_ball, g_rod, g_dot;   /* g_dot: a plain icosahedron, for thousands of points */
static bool g_made, g_failed;

static Depth3Vertex vertex(Vec3 p, Vec3 n)
{
    Depth3Vertex v;
    SDL_memset(&v, 0, sizeof v);
    v.x = p.x; v.y = p.y; v.z = p.z;
    v.nx = n.x; v.ny = n.y; v.nz = n.z;
    v.r = v.g = v.b = 1.0f;   /* white: the instance's tint gives the colour */
    v.emissive = 1.0f;        /* times the instance's glow (0: none) */
    return v;
}

/* Splits triangle (a, b, c) on the unit sphere 'depth' more times into 'out'. */
static int sphere_tri(Depth3Vertex *out, Vec3 a, Vec3 b, Vec3 c, int depth)
{
    if (depth == 0) {
        out[0] = vertex(a, a);
        out[1] = vertex(b, b);
        out[2] = vertex(c, c);
        return 3;
    }
    const Vec3 up = vec3(0, 1, 0);
    const Vec3 ab = vec3_normalise(vec3_add(a, b), up);
    const Vec3 bc = vec3_normalise(vec3_add(b, c), up);
    const Vec3 ca = vec3_normalise(vec3_add(c, a), up);
    int n = 0;
    n += sphere_tri(out + n, a, ab, ca, depth - 1);
    n += sphere_tri(out + n, ab, b, bc, depth - 1);
    n += sphere_tri(out + n, ca, bc, c, depth - 1);
    n += sphere_tri(out + n, ab, bc, ca, depth - 1);
    return n;
}

static int make_ball(Depth3Vertex *out, int subdiv)
{
    const float t = (1.0f + SDL_sqrtf(5.0f)) * 0.5f;   /* the golden ratio: an icosahedron's corners */
    Vec3 p[12] = {
        { -1, t, 0 }, { 1, t, 0 }, { -1, -t, 0 }, { 1, -t, 0 }, { 0, -1, t }, { 0, 1, t },
        { 0, -1, -t }, { 0, 1, -t }, { t, 0, -1 }, { t, 0, 1 }, { -t, 0, -1 }, { -t, 0, 1 },
    };
    for (int i = 0; i < 12; i++) p[i] = vec3_normalise(p[i], vec3(0, 1, 0));
    static const int F[20][3] = {
        { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 },
        { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 },
        { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 },
    };
    int n = 0;
    for (int f = 0; f < 20; f++) n += sphere_tri(out + n, p[F[f][0]], p[F[f][1]], p[F[f][2]], subdiv);
    return n;
}

static int make_rod(Depth3Vertex *out)
{
    int n = 0;
    for (int i = 0; i < ROD_SIDES; i++) {
        const float sides = (float)ROD_SIDES;
        const float a0 = (float)i / sides * 2.0f * SDL_PI_F, a1 = (float)(i + 1) / sides * 2.0f * SDL_PI_F;
        const Vec3 n0 = vec3(SDL_cosf(a0), 0, SDL_sinf(a0)), n1 = vec3(SDL_cosf(a1), 0, SDL_sinf(a1));
        const Vec3 b0 = n0, b1 = n1, t0 = vec3(n0.x, 1, n0.z), t1 = vec3(n1.x, 1, n1.z);
        /* Wound so the outside faces out (the same order as the ball's). */
        out[n++] = vertex(b0, n0); out[n++] = vertex(t1, n1); out[n++] = vertex(b1, n1);
        out[n++] = vertex(b0, n0); out[n++] = vertex(t0, n0); out[n++] = vertex(t1, n1);
    }
    return n;
}

bool glow3_ready(Depth3 *d)
{
    if (g_made) return true;
    if (g_failed) return false;
    static Depth3Vertex buf[BALL_TRIS * 3];
    const int balls = make_ball(buf, BALL_SUBDIV);
    if (!depth3_mesh_init(&g_ball, d, buf, (Uint32)balls)) {
        g_failed = true;
        return false;
    }
    const int dots = make_ball(buf, 0);
    const int rods = make_rod(buf + dots);
    if (!depth3_mesh_init(&g_dot, d, buf, (Uint32)dots) || !depth3_mesh_init(&g_rod, d, buf + dots, (Uint32)rods)) {
        depth3_mesh_release(&g_ball);
        depth3_mesh_release(&g_dot);   /* (a zeroed mesh is safe to release) */
        g_failed = true;
        return false;
    }
    g_made = true;
    return true;
}

void glow3_release(void)
{
    if (g_made) {
        depth3_mesh_release(&g_ball);
        depth3_mesh_release(&g_dot);
        depth3_mesh_release(&g_rod);
    }
    g_made = false;
    g_failed = false;
}

static Depth3Instance scaled(Vec3 pos, float r)
{
    return (Depth3Instance){ .pos = pos, .x = vec3(r, 0, 0), .y = vec3(0, r, 0), .z = vec3(0, 0, r),
                             .tint = { 1, 1, 1, 1 }, .glow = 0.0f };
}

void glow3_point(Depth3 *d, Vec3 pos, float radius, Color color)
{
    if (!glow3_ready(d)) return;
    Depth3Instance in = scaled(pos, radius);
    in.tint = (Color){ 0, 0, 0, 1 };   /* no lit surface: only the light it gives */
    in.glow = 1.0f;
    const Depth3InstanceLook look = { .glow_color = color };
    /* A point is 20 flat faces: fine for a dot a few pixels across, a
     * hexagon for anything larger (a sun). A big one takes the smooth ball. */
    depth3_mesh_draw_look(d, radius >= BIG_POINT ? &g_ball : &g_dot, &in, &look);
}

void glow3_ball(Depth3 *d, Vec3 pos, float radius, Color color, float glow)
{
    if (!glow3_ready(d)) return;
    Depth3Instance in = scaled(pos, radius);
    in.tint = color;
    in.glow = glow;
    depth3_mesh_draw(d, &g_ball, &in);
}

/* Two axes at right angles to 'y' (any pair: the rod is round). */
static void across(Vec3 y, Vec3 *x, Vec3 *z)
{
    const Vec3 pick = SDL_fabsf(y.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
    *x = vec3_normalise(vec3_cross(pick, y), vec3(1, 0, 0));
    *z = vec3_cross(*x, y);
}

static Depth3Instance rod_instance(Vec3 a, Vec3 b, float radius)
{
    const Vec3 along = vec3_sub(b, a);
    const float len = vec3_length(along);
    const Vec3 y = len > 1e-6f ? vec3_scale(along, 1.0f / len) : vec3(0, 1, 0);
    Vec3 x, z;
    across(y, &x, &z);
    return (Depth3Instance){ .pos = a, .x = vec3_scale(x, radius), .y = vec3_scale(y, len), .z = vec3_scale(z, radius),
                             .tint = { 1, 1, 1, 1 }, .glow = 0.0f };
}

void glow3_rod(Depth3 *d, Vec3 a, Vec3 b, float radius, Color color, float glow)
{
    if (!glow3_ready(d)) return;
    Depth3Instance in = rod_instance(a, b, radius);
    in.tint = color;
    in.glow = glow;
    depth3_mesh_draw(d, &g_rod, &in);
}

void glow3_line(Depth3 *d, Vec3 a, Vec3 b, float width, Color color)
{
    if (!glow3_ready(d)) return;
    Depth3Instance in = rod_instance(a, b, width);
    in.tint = (Color){ 0, 0, 0, 1 };
    in.glow = 1.0f;
    const Depth3InstanceLook look = { .glow_color = color };
    depth3_mesh_draw_look(d, &g_rod, &in, &look);
}
