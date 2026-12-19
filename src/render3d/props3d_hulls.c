/* =============================================================================
 * render3d/props3d_hulls.c: the hulls of the built things (see render3d/
 * props3d_hulls.h): crate, barrel, wall panel, pillar, arch, lamp post, and
 * the writer every hull builder uses (render3d/props3d_hulls_parts.h)
 *
 * A HULL is a convex solid (physics/brush3d.h's Brush3) that hugs what a
 * prop draws. Each builder reads the same params struct the prop is drawn
 * from, and the same proportions as the drawing code (props3d_build.c); the
 * engine's test (tests/test_props3d_hulls.c) draws every prop into a
 * collecting pass and checks that every corner drawn lies in one of its
 * hulls, so a drawing that changes without its hulls fails there.
 *
 * Each builder shapes its brushes in the prop's own frame as if the prop
 * stood unturned at its foot, then turns them about the foot by the yaw.
 * Pure; no allocation (the caller gives the array).
 * ============================================================================= */
#include "render3d/props3d_hulls.h"
#include "render3d/props3d_hulls_parts.h"

#include <SDL3/SDL.h>

/* ---- The writer ------------------------------------------------------------------- */

Props3HullOut props3i_hull_begin(Vec3 at, Brush3 *list, int max)
{
    Props3HullOut o = { .list = list, .max = list ? SDL_max(max, 0) : 0, .count = 0, .at = at };
    return o;
}

Brush3 *props3i_hull_next(Props3HullOut *o)
{
    Brush3 *b = o->count < o->max ? &o->list[o->count] : &o->spare;
    o->count++;
    return b;
}

int props3i_hull_end(Props3HullOut *o, float yaw)
{
    const int written = SDL_min(o->count, o->max);
    for (int i = 0; i < written; i++) brush3_turn(&o->list[i], o->at, yaw);
    return o->count;
}

Brush3 *props3i_hull_box(Props3HullOut *o, Vec3 lo, Vec3 hi)
{
    Brush3 *b = props3i_hull_next(o);
    brush3_box(b, vec3_add(o->at, lo), vec3_add(o->at, hi), 0);
    return b;
}

Brush3 *props3i_hull_solid(Props3HullOut *o, Props3Solid s)
{
    return props3i_hull_box(o, vec3_sub(s.centre, s.half), vec3_add(s.centre, s.half));
}

void props3i_hull_cut(const Props3HullOut *o, Brush3 *b, Vec3 point, Vec3 normal)
{
    (void)brush3_cut(b, vec3_add(o->at, point), normal);   /* false only past BRUSH3_MAX_PLANES: no builder gets near */
}

Brush3 *props3i_hull_oriented(Props3HullOut *o, Vec3 c, Vec3 ax, Vec3 ay, Vec3 az, Vec3 h)
{
    /* The box round the turned box, then its six faces cut back to it. */
    const Vec3 reach = vec3(SDL_fabsf(ax.x) * h.x + SDL_fabsf(ay.x) * h.y + SDL_fabsf(az.x) * h.z,
                            SDL_fabsf(ax.y) * h.x + SDL_fabsf(ay.y) * h.y + SDL_fabsf(az.y) * h.z,
                            SDL_fabsf(ax.z) * h.x + SDL_fabsf(ay.z) * h.y + SDL_fabsf(az.z) * h.z);
    Brush3 *b = props3i_hull_box(o, vec3_sub(c, reach), vec3_add(c, reach));
    const Vec3 axes[3] = { ax, ay, az };
    const float half[3] = { h.x, h.y, h.z };
    for (int i = 0; i < 3; i++) {
        props3i_hull_cut(o, b, vec3_add(c, vec3_scale(axes[i], half[i])), axes[i]);
        props3i_hull_cut(o, b, vec3_sub(c, vec3_scale(axes[i], half[i])), vec3_scale(axes[i], -1.0f));
    }
    return b;
}

Brush3 *props3i_hull_prism(Props3HullOut *o, Vec3 centre, float y0, float y1, float radius, int sides)
{
    /* brush3_prism takes the radius of the circle INSIDE it and puts a side's middle on north (+z); shape_prism_in
     * puts a CORNER on the frame's x. So the radius is cut to the sides' distance and the prism turned until a
     * corner stands on east: its corners lie at (turn - half a side + a whole number of sides) from north. */
    const float side = 2.0f * SDL_PI_F / (float)sides;
    Brush3 *b = props3i_hull_next(o);
    const Vec3 foot = vec3_add(o->at, vec3(centre.x, y0, centre.z));
    brush3_prism(b, foot, radius * SDL_cosf(side * 0.5f), y1 - y0, sides, 0);
    brush3_turn(b, foot, SDL_fmodf(SDL_PI_F * 0.5f + side * 0.5f, side));
    return b;
}

/* ---- Crates, barrels and panels -------------------------------------------------------- */

int props3_crate_hulls(const Props3Crate *c, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    (void)props3i_hull_solid(&o, props3_crate_solid(c));
    return props3i_hull_end(&o, yaw);
}

int props3_panel_hulls(const Props3Panel *p, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    (void)props3i_hull_solid(&o, props3_panel_solid(p));
    return props3i_hull_end(&o, yaw);
}

int props3_barrel_hulls(const Props3Barrel *b, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const int sides = SDL_clamp(b->sides, 6, 12);
    /* The drum and, a hair wider, its two rims (the widest part: 1.04 of the radius). */
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), 0.0f, b->height, b->radius * 1.04f, sides);
    /* The bung, six-sided, off the middle of the lid. */
    (void)props3i_hull_prism(&o, vec3(b->radius * 0.45f, 0, 0), b->height - 0.005f, b->height + 0.045f, b->radius * 0.14f, 6);
    return props3i_hull_end(&o, yaw);
}

/* ---- The pillar -------------------------------------------------------------------------- */

int props3_pillar_hulls(const Props3Pillar *p, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float wide = p->radius * (1.0f + p->flare);
    const float shaft = SDL_max(p->height - p->base_height - p->cap_height, 0.05f);   /* as props3_pillar draws it */
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), 0.0f, p->base_height, wide, p->sides);
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), p->base_height, p->base_height + shaft, p->radius, p->sides);
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), p->height - p->cap_height, p->height, wide, p->sides);
    return props3i_hull_end(&o, yaw);
}

/* ---- The arch ----------------------------------------------------------------------------- */

int props3_arch_hulls(const Props3Arch *a, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float rc = a->width * 0.5f + a->post;
    for (int side = -1; side <= 1; side += 2) (void)props3i_hull_solid(&o, props3_arch_post_solid(a, side));
    /* The blocks round the half circle, each a box turned along the curve, the middle one (the keystone) a little bigger. */
    const int n = SDL_clamp(a->segments, 3, 24);
    const float step = SDL_PI_F / (float)n;
    for (int i = 0; i < n; i++) {
        const float m = SDL_PI_F - step * ((float)i + 0.5f);
        const Vec3 radial = vec3(SDL_cosf(m), SDL_sinf(m), 0.0f), tangent = vec3(-SDL_sinf(m), SDL_cosf(m), 0.0f);
        const bool key = i == n / 2;
        const Vec3 half = vec3(rc * SDL_sinf(step * 0.5f) * 1.04f, a->post * (key ? 1.15f : 1.0f), a->depth * (key ? 1.08f : 1.0f));
        (void)props3i_hull_oriented(&o, vec3(radial.x * rc, a->height + radial.y * rc, 0.0f), tangent, radial, vec3(0, 0, 1), half);
    }
    return props3i_hull_end(&o, yaw);
}

/* ---- The lamp post -------------------------------------------------------------------------- */

int props3_lamp_hulls(const Props3Lamp *l, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float r = l->pole_radius, h = l->height;
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), 0.0f, 0.24f, r * 2.6f, 8);   /* the foot */
    (void)props3i_hull_prism(&o, vec3(0, 0, 0), 0.0f, h, r, 8);               /* the pole */
    Vec3 at = vec3(0, h, 0);
    if (l->arm > 0.0f) {
        (void)props3i_hull_box(&o, vec3(-r * 0.7f, h - r * 1.7f, -r), vec3(r * 0.7f, h - r * 0.3f, l->arm + r));
        at = vec3(0, h - r, l->arm);
    }
    /* The housing (a taper from 0.16 half width to 0.06) and the lamp under it: one box round both. */
    (void)props3i_hull_box(&o, vec3(at.x - 0.16f, at.y - 0.195f, at.z - 0.16f), vec3(at.x + 0.16f, at.y + 0.01f, at.z + 0.16f));
    return props3i_hull_end(&o, yaw);
}
