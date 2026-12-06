/* =============================================================================
 * render3d/skin3d_build.c: the pieces figures are made of (see skin3d_figure.h)
 *
 * A Skin3Build writes vertices and triangles into the caller's arrays,
 * refusing (and marking itself full) rather than writing past them. A LOFT
 * is rings joined into a tube; a BLOB a squashed sphere; both give each
 * vertex its bones' shares and its paint. Normals come from the shapes
 * themselves (an ellipse's outward direction), so a figure is shaded
 * smoothly with no second pass over its triangles.
 * ============================================================================= */
#include "render3d/skin3d_figure.h"

static const Color WHITE = { 1.0f, 1.0f, 1.0f, 1.0f };

void skin3_build_begin(Skin3Build *b, Skin3Vertex *vertices, Uint32 vertex_room, Uint16 *indices, Uint32 index_room)
{
    SDL_memset(b, 0, sizeof *b);
    b->vertices = vertices;
    b->vertex_room = SDL_min(vertex_room, (Uint32)SKIN3_MAX_VERTICES);   /* 16-bit numbers reach no further */
    b->indices = indices;
    b->index_room = index_room;
}

Skin3Bind skin3_bind1(int bone)
{
    return (Skin3Bind){ { bone, bone }, { 1.0f, 0.0f } };
}

Skin3Bind skin3_bind2(int a, int b, float t)
{
    t = SDL_clamp(t, 0.0f, 1.0f);
    return (Skin3Bind){ { a, b }, { 1.0f - t, t } };
}

/* One vertex; its number, or -1 (and 'full') when there is no room. */
static int add_vertex(Skin3Build *b, Vec3 p, Vec3 n, Skin3Bind bind, int paint, Color colour)
{
    if (b->full || b->vertex_count >= b->vertex_room) {
        b->full = true;
        return -1;
    }
    Skin3Vertex *v = &b->vertices[b->vertex_count];
    SDL_memset(v, 0, sizeof *v);
    v->x = p.x; v->y = p.y; v->z = p.z;
    const Vec3 u = vec3_normalise(n, vec3(0.0f, 1.0f, 0.0f));
    v->nx = u.x; v->ny = u.y; v->nz = u.z;
    v->r = colour.r; v->g = colour.g; v->b = colour.b;
    v->paint = (Uint8)SDL_clamp(paint, 0, SKIN3_PAINTS - 1);
    skin3_vertex_weights(v, bind.bone, bind.share, 2);
    return (int)b->vertex_count++;
}

static void add_triangle(Skin3Build *b, int i0, int i1, int i2)
{
    if (i0 < 0 || i1 < 0 || i2 < 0) return;   /* a corner that did not fit: the build is full already */
    if (b->full || b->index_count + 3 > b->index_room) {
        b->full = true;
        return;
    }
    b->indices[b->index_count++] = (Uint16)i0;
    b->indices[b->index_count++] = (Uint16)i1;
    b->indices[b->index_count++] = (Uint16)i2;
}

Skin3Ring skin3_ring(Vec3 centre, Vec3 axis, Vec3 front_hint, float r_side, float r_front, Skin3Bind bind, int paint)
{
    const Vec3 a = vec3_normalise(axis, vec3(0.0f, 1.0f, 0.0f));
    /* side = hint x axis, front = axis x side: square to each other and to the axis. */
    const Vec3 side = vec3_normalise(vec3_cross(front_hint, a), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 front = vec3_cross(a, side);
    Skin3Ring r;
    SDL_memset(&r, 0, sizeof r);
    r.centre = centre;
    r.side = vec3_scale(side, r_side);
    r.front = vec3_scale(front, r_front);
    r.bind = bind;
    r.paint = paint;
    r.colour = WHITE;
    return r;
}

/* The outward normal of an ellipse's point at angle 'a': the gradient of
 * (u / |side|)^2 + (v / |front|)^2, i.e. side cos a / |side|^2 + front sin a / |front|^2. */
static Vec3 ring_normal(const Skin3Ring *r, float c, float s)
{
    const float ss = SDL_max(vec3_dot(r->side, r->side), 1e-12f), ff = SDL_max(vec3_dot(r->front, r->front), 1e-12f);
    return vec3_add(vec3_scale(r->side, c / ss), vec3_scale(r->front, s / ff));
}

/* A cap over ring 'r' (its first vertex 'first', 'sides' of them) facing 'out'. */
static void add_cap(Skin3Build *b, const Skin3Ring *r, int first, int sides, Vec3 out)
{
    const int mid = add_vertex(b, r->centre, out, r->bind, r->paint, r->colour);
    for (int k = 0; k < sides; k++) add_triangle(b, mid, first + k, first + (k + 1) % sides);
}

void skin3_build_loft(Skin3Build *b, const Skin3Ring *rings, int count, int sides, bool cap_first, bool cap_last)
{
    if (count < 2) return;
    sides = SDL_clamp(sides, 3, 32);
    int first[64];   /* each ring's first vertex (a loft has at most 64 rings) */
    count = SDL_min(count, 64);
    for (int i = 0; i < count; i++) {
        const Skin3Ring *r = &rings[i];
        first[i] = (int)b->vertex_count;
        for (int k = 0; k < sides; k++) {
            /* Start at -pi/2 + half a step, so a ring of four is a square seen face on, not a diamond. */
            const float a = 2.0f * SDL_PI_F * ((float)k + 0.5f) / (float)sides - 0.5f * SDL_PI_F;
            const float c = SDL_cosf(a), s = SDL_sinf(a);
            const Vec3 p = vec3_add(r->centre, vec3_add(vec3_scale(r->side, c), vec3_scale(r->front, s)));
            const int paint = (r->under_paint != 0 && s < -0.5f) ? r->under_paint : r->paint;
            (void)add_vertex(b, p, ring_normal(r, c, s), r->bind, paint, r->colour);
        }
    }
    if (b->full) return;
    for (int i = 0; i + 1 < count; i++) {
        for (int k = 0; k < sides; k++) {
            const int k1 = (k + 1) % sides;
            const int a = first[i] + k, bb = first[i] + k1, c = first[i + 1] + k, e = first[i + 1] + k1;
            add_triangle(b, a, c, bb);
            add_triangle(b, bb, c, e);
        }
    }
    if (cap_first) add_cap(b, &rings[0], first[0], sides, vec3_sub(rings[0].centre, rings[1].centre));
    if (cap_last) add_cap(b, &rings[count - 1], first[count - 1], sides, vec3_sub(rings[count - 1].centre, rings[count - 2].centre));
}

void skin3_build_blob(Skin3Build *b, Vec3 centre, Vec3 side, Vec3 up, Vec3 front, int rings, int sides, float from,
                      float to, Skin3Bind bind, int paint, Color colour)
{
    rings = SDL_clamp(rings, 2, 32);
    sides = SDL_clamp(sides, 3, 32);
    const float half_pi = 0.5f * SDL_PI_F;
    from = SDL_clamp(from, -half_pi, half_pi);
    to = SDL_clamp(to, from, half_pi);
    const float ss = SDL_max(vec3_dot(side, side), 1e-12f), uu = SDL_max(vec3_dot(up, up), 1e-12f),
                ff = SDL_max(vec3_dot(front, front), 1e-12f);
    const int start = (int)b->vertex_count;
    /* rings + 1 bands of latitude (the poles are rings of one point repeated: simple, and few vertices). */
    for (int j = 0; j <= rings; j++) {
        const float lat = from + (to - from) * (float)j / (float)rings;
        const float cl = SDL_cosf(lat), sl = SDL_sinf(lat);
        for (int k = 0; k < sides; k++) {
            const float a = 2.0f * SDL_PI_F * ((float)k + 0.5f) / (float)sides;
            const float x = cl * SDL_sinf(a), z = cl * SDL_cosf(a), y = sl;
            const Vec3 p = vec3_add(centre, vec3_add(vec3_add(vec3_scale(side, x), vec3_scale(up, y)), vec3_scale(front, z)));
            const Vec3 n = vec3_add(vec3_add(vec3_scale(side, x / ss), vec3_scale(up, y / uu)), vec3_scale(front, z / ff));
            (void)add_vertex(b, p, n, bind, paint, colour);
        }
    }
    if (b->full) return;
    for (int j = 0; j < rings; j++) {
        for (int k = 0; k < sides; k++) {
            const int k1 = (k + 1) % sides;
            const int a = start + j * sides + k, bb = start + j * sides + k1;
            const int c = a + sides, e = bb + sides;
            add_triangle(b, a, bb, c);
            add_triangle(b, bb, e, c);
        }
    }
}
