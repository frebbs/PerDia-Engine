/* =============================================================================
 * render3d/props3d_skin.c: the props' SKINS and SOLIDS (see render3d/props3d.h)
 *
 * A SKIN is drawn with two things the lit pass already has: a textured
 * surface per part (depth3_set_surface) and a PATTERN SPACE for the whole
 * thing (render3d/depth3d_space.h), which is the thing's own frame, so the
 * pictures are laid in the thing's coordinates and move with it. The three
 * props3i_skin_ functions keep that in one place for every builder: begin
 * (the space), paint (the surface and the colour of one part), end (both
 * put back).
 *
 * A SOLID is arithmetic on the same params struct a shape is drawn from.
 * Nothing here allocates or keeps state.
 * ============================================================================= */
#include "render3d/props3d_parts.h"
#include "render3d/depth3d_surface.h"

#include <SDL3/SDL.h>

Props3Skin props3_skin(int body, int trim, float size)
{
    return (Props3Skin){ .body = body, .trim = trim, .size = size, .shift = vec3(0, 0, 0), .tint = { 1.0f, 1.0f, 1.0f, 1.0f } };
}

Props3Skinned props3i_skin_begin(Depth3 *d, const Frame3 *f, const Props3Skin *s)
{
    /* Skinned only while one of its surfaces can be worn: without the pictures the parts keep their own paints. */
    Props3Skinned k = { .d = d, .on = d != NULL && (depth3_surface_usable(d, s->body) || depth3_surface_usable(d, s->trim)) };
    if (!k.on) return k;
    k.white = (Paint){ s->tint.a > 0.0f ? s->tint : (Color){ 1.0f, 1.0f, 1.0f, 1.0f }, 0.0f };
    k.had = depth3_space_now(d, &k.prev);
    const float size = (s->size > 0.0f ? s->size : 1.0f) * (f->s > 0.0f ? f->s : 1.0f);
    const Depth3Space space = depth3_space_shifted(depth3_space(f->o, f->x, f->y, f->z, size), s->shift);
    depth3_set_space(d, &space);
    return k;
}

Paint props3i_skin_paint(const Props3Skinned *k, int surface, Paint own)
{
    if (!k->on) return own;
    const bool worn = depth3_surface_usable(k->d, surface);   /* not loaded: the part's own paint, not white */
    depth3_set_surface(k->d, worn ? surface : 0);
    return worn ? (Paint){ k->white.color, own.glow } : own;
}

Paint props3i_skin_hurt(const Props3Skinned *k, int surface, Paint own, float hurt)
{
    const Paint p = props3i_skin_paint(k, surface, own);
    return props3_hurt_paint(hurt, p.color, p.glow);
}

void props3i_skin_end(const Props3Skinned *k)
{
    if (!k->on) return;
    depth3_set_surface(k->d, 0);
    depth3_set_space(k->d, k->had ? &k->prev : NULL);
}

/* ---- Solids ---------------------------------------------------------------------- */

void props3_solid_box(const Frame3 *f, const Props3Solid *s, Vec3 *mins, Vec3 *maxs)
{
    /* The box round a turned box: its centre, and along each world axis the
     * sum of what each of its three half edges reaches that way. */
    const Vec3 c = frame3_point(f, s->centre);
    const float k = f->s > 0.0f ? f->s : 1.0f;
    const Vec3 ex = vec3_scale(f->x, s->half.x * k), ey = vec3_scale(f->y, s->half.y * k), ez = vec3_scale(f->z, s->half.z * k);
    const Vec3 r = vec3(SDL_fabsf(ex.x) + SDL_fabsf(ey.x) + SDL_fabsf(ez.x), SDL_fabsf(ex.y) + SDL_fabsf(ey.y) + SDL_fabsf(ez.y),
                        SDL_fabsf(ex.z) + SDL_fabsf(ey.z) + SDL_fabsf(ez.z));
    *mins = vec3_sub(c, r);
    *maxs = vec3_add(c, r);
}

void props3_solid_box_at(Vec3 base, const Props3Solid *s, Vec3 *mins, Vec3 *maxs)
{
    const Frame3 f = frame3_yaw(base, 0.0f);
    props3_solid_box(&f, s, mins, maxs);
}

/* A solid standing on the frame's origin: 'hx' and 'hz' its half sizes, 'height' its top. */
static Props3Solid standing(float hx, float height, float hz)
{
    return (Props3Solid){ vec3(0.0f, height * 0.5f, 0.0f), vec3(hx, height * 0.5f, hz) };
}

Props3Solid props3_rock_solid(const Props3Rock *r)
{
    /* The widest ring is at 0.5 x size; the facets cut inside it, and the top ring sits at 0.85 of the height. */
    return standing(r->size * 0.44f, r->size * r->height_share * 0.9f, r->size * 0.44f);
}

Props3Solid props3_crate_solid(const Props3Crate *c)
{
    return standing(c->half.x, c->half.y * 2.0f, c->half.z);
}

Props3Solid props3_barrel_solid(const Props3Barrel *b)
{
    return standing(b->radius, b->height, b->radius);
}

Props3Solid props3_panel_solid(const Props3Panel *p)
{
    return standing(p->half.x, p->half.y * 2.0f, p->half.z);
}

Props3Solid props3_pillar_solid(const Props3Pillar *p)
{
    const float wide = p->radius * (1.0f + p->flare);
    return standing(wide, p->height, wide);
}

Props3Solid props3_arch_post_solid(const Props3Arch *a, int side)
{
    const float x = (side < 0 ? -1.0f : 1.0f) * (a->width * 0.5f + a->post);
    return (Props3Solid){ vec3(x, a->height * 0.5f, 0.0f), vec3(a->post, a->height * 0.5f, a->depth) };
}

Props3Solid props3_door_solid(Vec3 half)
{
    return standing(half.x, half.y * 2.0f, half.z);
}

Props3Solid props3_lamp_solid(const Props3Lamp *l)
{
    const float foot = l->pole_radius * 2.6f;   /* the foot's radius, as props3_lamp_post draws it */
    return standing(foot, l->height, foot);
}
