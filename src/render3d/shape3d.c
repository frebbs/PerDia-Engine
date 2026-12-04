/* =============================================================================
 * render3d/shape3d.c: boxes, prisms and pyramids for the 3D pass (see shape3d.h)
 *
 * All of it is arithmetic on a few corners on the stack, then depth3_polygon
 * for each face: no allocation, no state kept between calls. A VEIL (a soft
 * puff) is built vertex by vertex instead (depth3_triangle), because its
 * see-through changes from its middle to its rim.
 * ============================================================================= */
#include "render3d/shape3d.h"
#include "render3d/depth3d_blend.h"
#include "render3d/depth3d_space.h"    /* shape_wear: a surface's pictures laid in a frame */
#include "render3d/depth3d_surface.h"   /* a veil or a streak as a blended quad (depth3_set_blend) */

#include <SDL3/SDL.h>

Frame3 frame3_yaw(Vec3 o, float yaw)
{
    const float s = SDL_sinf(yaw), c = SDL_cosf(yaw);
    /* The same right and ahead as basis3_from_yaw_pitch_roll(yaw, 0, 0). */
    return (Frame3){ o, vec3(c, 0.0f, -s), vec3(0.0f, 1.0f, 0.0f), vec3(s, 0.0f, c), 1.0f };
}

Frame3 frame3_axes(Vec3 o, Vec3 x, Vec3 y, Vec3 z)
{
    return (Frame3){ o, x, y, z, 1.0f };
}

Frame3 frame3_scaled(Frame3 f, float k)
{
    f.s *= k;
    return f;
}

Vec3 frame3_dir(const Frame3 *f, Vec3 local)
{
    return vec3_add(vec3_add(vec3_scale(f->x, local.x), vec3_scale(f->y, local.y)), vec3_scale(f->z, local.z));
}

Vec3 frame3_point(const Frame3 *f, Vec3 local)
{
    return vec3_add(f->o, vec3_scale(frame3_dir(f, local), f->s));
}

Depth3Instance frame3_instance(const Frame3 *f)
{
    return (Depth3Instance){ .pos = f->o, .x = vec3_scale(f->x, f->s), .y = vec3_scale(f->y, f->s), .z = vec3_scale(f->z, f->s),
                             .tint = { 1.0f, 1.0f, 1.0f, 1.0f }, .glow = 1.0f };
}

Frame3 frame3_move(Frame3 f, Vec3 local)
{
    f.o = frame3_point(&f, local);
    return f;
}

/* Turns axes a and b by 'angle' in the plane they span: a goes towards b. */
static void turn_pair(Vec3 *a, Vec3 *b, float angle)
{
    if (angle == 0.0f) return;
    const float s = SDL_sinf(angle), c = SDL_cosf(angle);
    const Vec3 na = vec3_add(vec3_scale(*a, c), vec3_scale(*b, s));
    const Vec3 nb = vec3_sub(vec3_scale(*b, c), vec3_scale(*a, s));
    *a = na;
    *b = nb;
}

Frame3 frame3_turn(Frame3 f, float pitch, float yaw, float roll)
{
    turn_pair(&f.y, &f.z, pitch);   /* about x: up tips towards ahead */
    turn_pair(&f.z, &f.x, yaw);     /* about y: ahead turns towards the right */
    turn_pair(&f.y, &f.x, roll);    /* about z: up tips towards the right */
    return f;
}

void shape_box(Depth3 *d, Vec3 c, Vec3 ax, Vec3 ay, Vec3 az, Vec3 h, Paint p)
{
    const Vec3 x = vec3_scale(ax, h.x), y = vec3_scale(ay, h.y), z = vec3_scale(az, h.z);
    /* The eight corners: bit 0 the side along x, bit 1 along y, bit 2 along z. */
    Vec3 k[8];
    for (int i = 0; i < 8; i++) {
        Vec3 v = c;
        v = vec3_add(v, (i & 1) ? x : vec3_scale(x, -1.0f));
        v = vec3_add(v, (i & 2) ? y : vec3_scale(y, -1.0f));
        v = vec3_add(v, (i & 4) ? z : vec3_scale(z, -1.0f));
        k[i] = v;
    }
    /* Each face: its four corners in order round it, and its normal. */
    static const int FACE[6][4] = {
        { 1, 3, 7, 5 }, { 0, 4, 6, 2 },   /* +x, -x */
        { 2, 6, 7, 3 }, { 0, 1, 5, 4 },   /* +y, -y */
        { 4, 5, 7, 6 }, { 0, 2, 3, 1 },   /* +z, -z */
    };
    const Vec3 normal[6] = { ax, vec3_scale(ax, -1.0f), ay, vec3_scale(ay, -1.0f), az, vec3_scale(az, -1.0f) };
    for (int f = 0; f < 6; f++) {
        const Vec3 pts[4] = { k[FACE[f][0]], k[FACE[f][1]], k[FACE[f][2]], k[FACE[f][3]] };
        depth3_polygon(d, pts, 4, normal[f], p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_box_in(Depth3 *d, const Frame3 *f, Vec3 c, Vec3 h, Paint p)
{
    shape_box(d, frame3_point(f, c), f->x, f->y, f->z, vec3_scale(h, f->s), p);
}

/* The normal of the flat face through a, b, c, turned to point away from 'inside'. */
static Vec3 face_normal(Vec3 a, Vec3 b, Vec3 c, Vec3 inside)
{
    Vec3 n = vec3_normalise(vec3_cross(vec3_sub(b, a), vec3_sub(c, a)), vec3(0, 1, 0));
    if (vec3_dot(n, vec3_sub(a, inside)) < 0.0f) n = vec3_scale(n, -1.0f);
    return n;
}

void shape_taper_in(Depth3 *d, const Frame3 *f, Vec3 c, float half_y, float top_x, float top_z, float bottom_x,
                    float bottom_z, Paint p)
{
    /* Four corners on top, four below, each going round the same way. */
    static const float SX[4] = { -1, 1, 1, -1 }, SZ[4] = { -1, -1, 1, 1 };
    Vec3 top[4], bot[4];
    for (int i = 0; i < 4; i++) {
        top[i] = frame3_point(f, vec3(c.x + SX[i] * top_x, c.y + half_y, c.z + SZ[i] * top_z));
        bot[i] = frame3_point(f, vec3(c.x + SX[i] * bottom_x, c.y - half_y, c.z + SZ[i] * bottom_z));
    }
    const Vec3 mid = frame3_point(f, c);
    depth3_polygon(d, top, 4, f->y, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, bot, 4, vec3_scale(f->y, -1.0f), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    for (int i = 0; i < 4; i++) {
        const int j = (i + 1) % 4;
        const Vec3 side[4] = { bot[i], bot[j], top[j], top[i] };
        depth3_polygon(d, side, 4, face_normal(side[0], side[1], side[2], mid), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_prism_in(Depth3 *d, const Frame3 *f, Vec3 c, float radius, float half_len, int sides, Paint p)
{
    enum { MAX_SIDES = 12 };
    if (sides < 3) sides = 3;
    if (sides > MAX_SIDES) sides = MAX_SIDES;
    Vec3 near_ring[MAX_SIDES], far_ring[MAX_SIDES];
    for (int i = 0; i < sides; i++) {
        const float a = (float)i * 2.0f * SDL_PI_F / (float)sides;
        const float x = c.x + SDL_cosf(a) * radius, y = c.y + SDL_sinf(a) * radius;
        near_ring[i] = frame3_point(f, vec3(x, y, c.z - half_len));
        far_ring[i] = frame3_point(f, vec3(x, y, c.z + half_len));
    }
    depth3_polygon(d, far_ring, sides, f->z, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, near_ring, sides, vec3_scale(f->z, -1.0f), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    for (int i = 0; i < sides; i++) {
        const int j = (i + 1) % sides;
        const float a = ((float)i + 0.5f) * 2.0f * SDL_PI_F / (float)sides;   /* the side's middle */
        const Vec3 n = frame3_dir(f, vec3(SDL_cosf(a), SDL_sinf(a), 0.0f));
        const Vec3 side[4] = { near_ring[i], near_ring[j], far_ring[j], far_ring[i] };
        depth3_polygon(d, side, 4, n, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

/* A point of a chamfered box: on the face across 'axis', which is at its
 * full half size there and pulled in by the bevel along the other two. */
static Vec3 chamfer_point(Vec3 c, Vec3 h, float bevel, int axis, const float sign[3])
{
    const float half[3] = { h.x, h.y, h.z };
    float v[3];
    for (int i = 0; i < 3; i++) v[i] = (i == axis ? half[i] : half[i] - bevel) * sign[i];
    return vec3(c.x + v[0], c.y + v[1], c.z + v[2]);
}

void shape_chamfer_box_in(Depth3 *d, const Frame3 *f, Vec3 c, Vec3 h, float bevel, Paint p)
{
    const float b = SDL_clamp(bevel, 0.0f, 0.45f * SDL_min(h.x, SDL_min(h.y, h.z)));
    const Vec3 axes[3] = { f->x, f->y, f->z };
    static const float RING[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int a = 0; a < 3; a++) {
        const int u = (a + 1) % 3, w = (a + 2) % 3;
        for (int side = -1; side <= 1; side += 2) {
            /* The face across axis a, and the edge strips between it and the faces across u. */
            Vec3 face[4];
            for (int k = 0; k < 4; k++) {
                float sign[3];
                sign[a] = (float)side; sign[u] = RING[k][0]; sign[w] = RING[k][1];
                face[k] = frame3_point(f, chamfer_point(c, h, b, a, sign));
            }
            depth3_polygon(d, face, 4, vec3_scale(axes[a], (float)side), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
            for (int su = -1; b > 0.0f && su <= 1; su += 2) {
                float lo[3], hi[3];
                lo[a] = hi[a] = (float)side; lo[u] = hi[u] = (float)su; lo[w] = -1.0f; hi[w] = 1.0f;
                const Vec3 strip[4] = { frame3_point(f, chamfer_point(c, h, b, a, lo)), frame3_point(f, chamfer_point(c, h, b, a, hi)),
                                        frame3_point(f, chamfer_point(c, h, b, u, hi)), frame3_point(f, chamfer_point(c, h, b, u, lo)) };
                const Vec3 n = vec3_normalise(vec3_add(vec3_scale(axes[a], (float)side), vec3_scale(axes[u], (float)su)), axes[a]);
                depth3_polygon(d, strip, 4, n, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
            }
        }
    }
    for (int i = 0; b > 0.0f && i < 8; i++) {   /* the eight corners, each a triangle between three faces */
        const float sign[3] = { (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f };
        const Vec3 tri[3] = { frame3_point(f, chamfer_point(c, h, b, 0, sign)), frame3_point(f, chamfer_point(c, h, b, 1, sign)),
                              frame3_point(f, chamfer_point(c, h, b, 2, sign)) };
        const Vec3 n = vec3_normalise(frame3_dir(f, vec3(sign[0], sign[1], sign[2])), f->y);
        depth3_polygon(d, tri, 3, n, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_block_in(Depth3 *d, const Frame3 *f, const Vec3 corners[8], Paint p)
{
    Vec3 k[8], mid = vec3(0, 0, 0);
    for (int i = 0; i < 8; i++) {
        k[i] = frame3_point(f, corners[i]);
        mid = vec3_add(mid, vec3_scale(k[i], 0.125f));
    }
    static const int FACE[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
    for (int s = 0; s < 6; s++) {
        const Vec3 pts[4] = { k[FACE[s][0]], k[FACE[s][1]], k[FACE[s][2]], k[FACE[s][3]] };
        /* Across the diagonals: fair to all four corners of a face that is not quite flat. */
        Vec3 n = vec3_cross(vec3_sub(pts[2], pts[0]), vec3_sub(pts[3], pts[1]));
        if (vec3_length(n) < 1e-10f) continue;   /* a face squeezed to a line: nothing to draw */
        n = vec3_normalise(n, f->y);
        const Vec3 centre = vec3_scale(vec3_add(vec3_add(pts[0], pts[1]), vec3_add(pts[2], pts[3])), 0.25f);
        if (vec3_dot(n, vec3_sub(centre, mid)) < 0.0f) n = vec3_scale(n, -1.0f);
        depth3_polygon(d, pts, 4, n, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_tube_in(Depth3 *d, const Frame3 *f, Vec3 a, Vec3 b, float ra, float rb, int sides, Paint p)
{
    enum { MAX_SIDES = 12 };
    const Vec3 along = vec3_sub(b, a);
    const float len = vec3_length(along);
    if (len < 1e-6f) return;
    sides = SDL_clamp(sides, 3, MAX_SIDES);
    /* Two directions across the tube, in the frame's coordinates. */
    const Vec3 dir = vec3_scale(along, 1.0f / len);
    const Vec3 helper = SDL_fabsf(dir.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
    const Vec3 u = vec3_normalise(vec3_cross(dir, helper), vec3(1, 0, 0)), w = vec3_cross(dir, u);
    Vec3 ring_a[MAX_SIDES], ring_b[MAX_SIDES];
    for (int i = 0; i < sides; i++) {
        const float t = (float)i * 2.0f * SDL_PI_F / (float)sides;
        const Vec3 out = vec3_add(vec3_scale(u, SDL_cosf(t)), vec3_scale(w, SDL_sinf(t)));
        ring_a[i] = frame3_point(f, vec3_add(a, vec3_scale(out, ra)));
        ring_b[i] = frame3_point(f, vec3_add(b, vec3_scale(out, rb)));
    }
    const Vec3 world_dir = frame3_dir(f, dir), mid = frame3_point(f, vec3_lerp(a, b, 0.5f));
    if (rb > 1e-5f) depth3_polygon(d, ring_b, sides, world_dir, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    if (ra > 1e-5f) depth3_polygon(d, ring_a, sides, vec3_scale(world_dir, -1.0f), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    for (int i = 0; i < sides; i++) {
        const int j = (i + 1) % sides;
        const Vec3 side[4] = { ring_a[i], ring_a[j], ring_b[j], ring_b[i] };
        /* A cone's point makes one corner pair coincide: take the normal from three that do not. */
        const Vec3 n = ra > rb ? face_normal(side[0], side[1], side[2], mid) : face_normal(side[2], side[3], side[0], mid);
        depth3_polygon(d, side, 4, n, p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_spike_in(Depth3 *d, const Frame3 *f, Vec3 base, float half, float len, Paint p)
{
    Vec3 b[4];
    static const float SX[4] = { -1, 1, 1, -1 }, SY[4] = { -1, -1, 1, 1 };
    for (int i = 0; i < 4; i++) b[i] = frame3_point(f, vec3(base.x + SX[i] * half, base.y + SY[i] * half, base.z));
    const Vec3 tip = frame3_point(f, vec3(base.x, base.y, base.z + len));
    const Vec3 mid = frame3_point(f, vec3(base.x, base.y, base.z + len * 0.25f));
    depth3_polygon(d, b, 4, vec3_scale(f->z, -1.0f), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    for (int i = 0; i < 4; i++) {
        const Vec3 tri[3] = { b[i], b[(i + 1) % 4], tip };
        depth3_polygon(d, tri, 3, face_normal(tri[0], tri[1], tri[2], mid), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
    }
}

void shape_quad_facing(Depth3 *d, Vec3 c, Vec3 right, Vec3 up, float half, Paint p)
{
    const Vec3 r = vec3_scale(right, half), u = vec3_scale(up, half);
    const Vec3 pts[4] = { vec3_sub(vec3_sub(c, r), u), vec3_sub(vec3_add(c, r), u), vec3_add(vec3_add(c, r), u),
                          vec3_add(vec3_sub(c, r), u) };
    /* right x up points away from the eye (x east, y up, z north): the normal is its opposite. */
    depth3_polygon(d, pts, 4, vec3_normalise(vec3_cross(up, right), vec3(0, 0, -1)), p.color, p.glow,
                   DEPTH3_PATTERN_PLAIN);
}

/* A paint's colour as an ADDED quad's light: times its glow, or as it is with none. */
static Color paint_light(Paint p, float strength)
{
    return (Color){ p.color.r, p.color.g, p.color.b, strength * (p.glow > 0.0f ? p.glow : 1.0f) };
}

void shape_streak(Depth3 *d, Vec3 a, Vec3 b, float half_a, float half_b, Vec3 eye, Paint p)
{
    if (d->blend_mode != DEPTH3_BLEND_NONE) {
        /* Blended (depth3_set_blend): a BEAM turned to the eye when the frame ends ('eye' is not needed). */
        const float wa = SDL_max(half_a, 1e-4f), wb = SDL_max(half_b, 1e-4f), opacity = 1.0f - d->see_through;
        const bool add = d->blend_mode == DEPTH3_BLEND_ADD;
        const Depth3BlendQuad q = {
            .centre = vec3_lerp(a, b, 0.5f), .u = vec3_scale(vec3_sub(b, a), 0.5f), .v = vec3(wa, 0.0f, 0.0f),
            .color = add ? paint_light(p, opacity) : (Color){ p.color.r, p.color.g, p.color.b, opacity },
            .glow = add ? 0.0f : p.glow, .mode = d->blend_mode, .profile = DEPTH3_BLEND_BEAM,
            .facing = DEPTH3_BLEND_ROUND_U, .taper = wb / wa, .soft = d->blend_soft, .lamps = d->blend_lamps,
        };
        (void)depth3_blend_quad(d, &q);
        return;
    }
    const Vec3 along = vec3_sub(b, a);
    const Vec3 to_eye = vec3_sub(eye, vec3_lerp(a, b, 0.5f));
    /* Across the streak and across the way to the eye: the strip shows its face. */
    const Vec3 side = vec3_normalise(vec3_cross(along, to_eye), vec3(1, 0, 0));
    const Vec3 sa = vec3_scale(side, half_a), sb = vec3_scale(side, half_b);
    const Vec3 pts[4] = { vec3_sub(a, sa), vec3_add(a, sa), vec3_add(b, sb), vec3_sub(b, sb) };
    depth3_polygon(d, pts, 4, vec3_normalise(to_eye, vec3(0, 1, 0)), p.color, p.glow, DEPTH3_PATTERN_PLAIN);
}

/* ---- Veils -------------------------------------------------------------------- */

/* 0 at or inside the look's veil_near, rising smoothly to 1 at its
 * veil_near_fade metres from the eye: how much of a veil's corner 'p' is
 * left so near it. */
static float veil_near_keep(const Depth3Look *look, Vec3 p, Vec3 eye)
{
    const float near = look->veil_near, reach = look->veil_near_fade;
    if (reach <= near) return 1.0f;   /* 0 (or less than the near plane): no fade */
    const float k = SDL_clamp((vec3_length(vec3_sub(p, eye)) - near) / (reach - near), 0.0f, 1.0f);
    return k * k * (3.0f - 2.0f * k);   /* smoothstep: no crease where the fade starts or ends */
}

/* A copy of 'base' at 'p' with 'opacity' (0..1) left of it, less the near
 * fade, stored as a veil's see-through (DEPTH3_VEIL + see-through). */
static Depth3Vertex veil_vertex(const Depth3Look *k, const Depth3Vertex *base, Vec3 p, Vec3 eye, float opacity)
{
    Depth3Vertex v = *base;   /* a copy: 'base' is only read */
    v.x = p.x;
    v.y = p.y;
    v.z = p.z;
    v.see_through = DEPTH3_VEIL + 1.0f - SDL_clamp(opacity, 0.0f, 1.0f) * veil_near_keep(k, p, eye);
    return v;
}

void shape_veil(Depth3 *d, Vec3 c, Vec3 eye, Vec3 right, Vec3 up, float radius, int sides, float turn, float see_through,
                Paint p)
{
    enum { MAX_SIDES = 12 };
    sides = SDL_clamp(sides, 3, MAX_SIDES);
    const float opacity = 1.0f - SDL_clamp(see_through, 0.0f, 1.0f);
    if (opacity <= 0.0f || radius <= 0.0f) return;
    if (d->blend_mode != DEPTH3_BLEND_NONE) {
        /* Blended (depth3_set_blend): one PUFF (alpha) or GLOW (added) facing the
         * eye, round whatever 'sides' says; its soft rim and its fade near the
         * eye are the shader's (the same look's veil_near_fade). */
        const bool add = d->blend_mode == DEPTH3_BLEND_ADD;
        const Depth3BlendQuad q = {
            .centre = c, .u = vec3(radius, 0.0f, 0.0f), .v = vec3(0.0f, radius, 0.0f),
            .color = add ? paint_light(p, opacity) : (Color){ p.color.r, p.color.g, p.color.b, opacity },
            .glow = add ? 0.0f : p.glow, .mode = d->blend_mode, .profile = add ? DEPTH3_BLEND_GLOW : DEPTH3_BLEND_PUFF,
            .facing = DEPTH3_BLEND_FACE_EYE, .turn = turn, .seed = turn, .param = 0.7f, .soft = d->blend_soft,
            .lamps = d->blend_lamps,
        };
        (void)depth3_blend_quad(d, &q);
        return;
    }
    const Depth3Look *k = &d->look;   /* the game's look: the veils' edge and near fade */
    const float soft = SDL_clamp(k->veil_soft_edge, 0.0f, 1.0f);
    const Vec3 n = vec3_normalise(vec3_sub(eye, c), vec3(0, 0, -1));   /* lit on the side the eye sees */
    const Depth3Vertex base = {
        .nx = n.x, .ny = n.y, .nz = n.z, .r = p.color.r, .g = p.color.g, .b = p.color.b, .emissive = p.glow,
        .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f),
    };
    /* Two rings of corners: the INNER one (as thick as the middle) and the
     * RIM (nothing left), so the see-through rises from one to the other. */
    Depth3Vertex inner[MAX_SIDES], rim[MAX_SIDES];   /* small arrays on the stack */
    for (int i = 0; i < sides; i++) {
        const float a = turn + 2.0f * SDL_PI_F * (float)i / (float)sides;
        const Vec3 dir = vec3_add(vec3_scale(right, SDL_cosf(a)), vec3_scale(up, SDL_sinf(a)));
        inner[i] = veil_vertex(k, &base, vec3_add(c, vec3_scale(dir, radius * (1.0f - soft))), eye, opacity);
        rim[i] = veil_vertex(k, &base, vec3_add(c, vec3_scale(dir, radius)), eye, 0.0f);
    }
    const Depth3Vertex mid = veil_vertex(k, &base, c, eye, opacity);
    for (int i = 0; i < sides; i++) {
        const int j = (i + 1) % sides;
        depth3_triangle(d, &mid, &inner[i], &inner[j]);
        if (soft <= 0.0f) continue;   /* a hard edge: the inner ring is the rim */
        depth3_triangle(d, &inner[i], &rim[i], &rim[j]);   /* the soft band: two triangles a side */
        depth3_triangle(d, &inner[i], &rim[j], &inner[j]);
    }
}

int shape_wear(Depth3 *d, const Frame3 *f, int surface, float size)
{
    if (!depth3_surface_usable(d, surface)) return 0;
    /* The frame's own scale counts: a shape drawn at half size has its pictures half as large. */
    const Depth3Space space = depth3_space(f->o, f->x, f->y, f->z, SDL_max(size, 0.01f) * (f->s > 0.0f ? f->s : 1.0f));
    depth3_set_space(d, &space);   /* copied */
    return surface;
}

void shape_bare(Depth3 *d)
{
    depth3_set_surface(d, 0);
    depth3_set_space(d, NULL);
}
