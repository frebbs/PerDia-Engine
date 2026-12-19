/* =============================================================================
 * render3d/props3d_build.c: the built things (see render3d/props3d.h):
 * crates, barrels, wall panels, pillars, arches, door slabs, keycards,
 * pickup boxes and lamp posts
 *
 * Each is a few boxes and prisms placed in the caller's frame (render3d/
 * shape3d.h), standing on its origin with its y up, facing its z. Where a
 * face wears one of the shader's patterns (a barrel's hazard stripes, a wall
 * panel's seams), it is built here face by face (pbox, band), since the
 * shape3d solids are plain. The door slab, the keycard and the health box
 * take their colours and glows from the caller. A thing with a SKIN
 * (Props3Skin) is drawn between props3i_skin_begin and props3i_skin_end,
 * each part's paint asked from props3i_skin_paint (render3d/props3d_skin.c):
 * with no skin those do nothing. Drawing only; no allocation.
 * ============================================================================= */
#include "render3d/props3d_parts.h"   /* the public header, and the skins' helpers */

#include <SDL3/SDL.h>

/* The frame turned so its z points up (its y ahead): what shape_prism_in
 * stands a column along. The scale stays. */
static Frame3 upright(const Frame3 *f)
{
    Frame3 u = *f;
    u.y = f->z;
    u.z = f->y;
    return u;
}

/* A box in the frame (centre 'c', half sizes 'h') whose faces all wear 'pattern'. */
static void pbox(Depth3 *d, const Frame3 *f, Vec3 c, Vec3 h, Paint p, Depth3Pattern pattern)
{
    Vec3 k[8];
    for (int i = 0; i < 8; i++) {
        k[i] = frame3_point(f, vec3(c.x + ((i & 1) ? h.x : -h.x), c.y + ((i & 2) ? h.y : -h.y), c.z + ((i & 4) ? h.z : -h.z)));
    }
    static const int FACE[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
    const Vec3 n[6] = { f->x, vec3_scale(f->x, -1.0f), f->y, vec3_scale(f->y, -1.0f), f->z, vec3_scale(f->z, -1.0f) };
    for (int s = 0; s < 6; s++) {
        const Vec3 pts[4] = { k[FACE[s][0]], k[FACE[s][1]], k[FACE[s][2]], k[FACE[s][3]] };
        depth3_polygon(d, pts, 4, n[s], p.color, p.glow, pattern);
    }
}

/* A band round an upright column: 'sides' faces of radius 'r' from height y0 to y1, wearing 'pattern'. */
static void band(Depth3 *d, const Frame3 *f, float r, float y0, float y1, int sides, Paint p, Depth3Pattern pattern)
{
    sides = SDL_clamp(sides, 3, 16);
    for (int i = 0; i < sides; i++) {
        const float a0 = 2.0f * SDL_PI_F * (float)i / (float)sides, a1 = 2.0f * SDL_PI_F * (float)(i + 1) / (float)sides;
        const float am = 0.5f * (a0 + a1);
        const Vec3 q[4] = { frame3_point(f, vec3(SDL_cosf(a0) * r, y0, SDL_sinf(a0) * r)),
                            frame3_point(f, vec3(SDL_cosf(a1) * r, y0, SDL_sinf(a1) * r)),
                            frame3_point(f, vec3(SDL_cosf(a1) * r, y1, SDL_sinf(a1) * r)),
                            frame3_point(f, vec3(SDL_cosf(a0) * r, y1, SDL_sinf(a0) * r)) };
        depth3_polygon(d, q, 4, frame3_dir(f, vec3(SDL_cosf(am), 0, SDL_sinf(am))), p.color, p.glow, pattern);
    }
}

/* ---- Crates and barrels ------------------------------------------------------------ */

Props3Crate props3_crate_default(void)
{
    return (Props3Crate){ .half = vec3(0.5f, 0.5f, 0.5f), .frame_width = 0.06f, .brace = true,
                          .body = { { 0.50f, 0.36f, 0.20f, 1 }, 0 }, .frame = { { 0.34f, 0.23f, 0.12f, 1 }, 0 } };
}

/* A diagonal board across the side whose normal is 'n' (in the frame), the side spanning 'a' and 'b'. */
static void brace(Depth3 *d, const Frame3 *f, Vec3 centre, Vec3 a, Vec3 b, Vec3 n, float w, Paint p)
{
    const Vec3 diag = vec3_add(a, b);
    const float len = vec3_length(diag);
    const Vec3 ax = frame3_dir(f, vec3_scale(diag, 1.0f / SDL_max(len, 1e-6f)));
    const Vec3 nz = frame3_dir(f, n);
    const Vec3 ay = vec3_cross(nz, ax);
    shape_box(d, frame3_point(f, centre), ax, ay, nz, vec3_scale(vec3(len - w * 2.0f, w, w * 0.4f), f->s), p);
}

void props3_crate(Depth3 *d, const Frame3 *f, const Props3Crate *c)
{
    const Vec3 h = c->half;
    const float w = c->frame_width, t = w * 0.5f;
    const Props3Skinned sk = props3i_skin_begin(d, f, &c->skin);
    shape_box_in(d, f, vec3(0, h.y, 0), h, props3i_skin_paint(&sk, c->skin.body, c->body));
    const Paint board = props3i_skin_paint(&sk, c->skin.trim, c->frame);
    /* The twelve edge boards, a little proud of the faces. */
    for (int s = -1; s <= 1; s += 2) {
        for (int k = -1; k <= 1; k += 2) {
            shape_box_in(d, f, vec3((float)s * (h.x - t), h.y, (float)k * (h.z - t)), vec3(t + 0.004f, h.y + 0.004f, t + 0.004f), board);
            shape_box_in(d, f, vec3(0, h.y + (float)s * (h.y - t), (float)k * (h.z - t)), vec3(h.x + 0.004f, t + 0.004f, t + 0.004f), board);
            shape_box_in(d, f, vec3((float)s * (h.x - t), h.y + (float)k * (h.y - t), 0), vec3(t + 0.004f, t + 0.004f, h.z + 0.004f), board);
        }
    }
    for (int s = -1; c->brace && s <= 1; s += 2) {
        brace(d, f, vec3(0, h.y, (float)s * (h.z + 0.004f)), vec3(h.x, 0, 0), vec3(0, (float)s * h.y, 0), vec3(0, 0, (float)s), w, board);
        brace(d, f, vec3((float)s * (h.x + 0.004f), h.y, 0), vec3(0, 0, h.z), vec3(0, (float)s * h.y, 0), vec3((float)s, 0, 0), w, board);
    }
    props3i_skin_end(&sk);
}

Props3Barrel props3_barrel_default(bool hazard)
{
    Props3Barrel b = { .radius = 0.34f, .height = 1.0f, .sides = 10, .hazard = hazard, .hurt = 0.0f,
                       .body = { { 0.25f, 0.36f, 0.48f, 1 }, 0 }, .rim = { { 0.20f, 0.22f, 0.24f, 1 }, 0 },
                       .band = { { 0.30f, 0.42f, 0.55f, 1 }, 0 }, .cap = { { 0.28f, 0.30f, 0.32f, 1 }, 0 } };
    if (hazard) {
        b.body = (Paint){ { 0.70f, 0.12f, 0.06f, 1 }, 0.05f };
        b.band = (Paint){ { 1.00f, 0.75f, 0.10f, 1 }, 0.35f };
        b.cap = (Paint){ { 1.00f, 0.55f, 0.10f, 1 }, 1.2f };
    }
    return b;
}

void props3_barrel(Depth3 *d, const Frame3 *f, const Props3Barrel *b)
{
    const Frame3 u = upright(f);
    const float r = b->radius, hh = b->height * 0.5f;
    const int sides = SDL_clamp(b->sides, 6, 12);
    const Props3Skinned k = props3i_skin_begin(d, f, &b->skin);
    shape_prism_in(d, &u, vec3(0, 0, hh), r, hh, sides, props3i_skin_hurt(&k, b->skin.body, b->body, b->hurt));
    /* Two rims round it, a hair proud, and a band in the middle. */
    const Paint rim = props3i_skin_paint(&k, b->skin.trim, b->rim);
    shape_prism_in(d, &u, vec3(0, 0, b->height * 0.12f), r * 1.04f, b->height * 0.025f, sides, rim);
    shape_prism_in(d, &u, vec3(0, 0, b->height * 0.88f), r * 1.04f, b->height * 0.025f, sides, rim);
    shape_prism_in(d, &u, vec3(r * 0.45f, 0, b->height + 0.02f), r * 0.14f, 0.025f, 6,
                   b->hazard ? props3i_skin_paint(&k, 0, b->cap) : props3i_skin_paint(&k, b->skin.trim, b->cap));   /* the bung */
    /* The band: a hazard's stripes are a signal and stay the shader's; a plain barrel's band wears the drum's skin. */
    band(d, f, r * 1.02f, b->height * 0.38f, b->height * 0.62f, sides, props3i_skin_hurt(&k, b->hazard ? 0 : b->skin.body, b->band, b->hurt),
         b->hazard ? DEPTH3_PATTERN_STRIPES : DEPTH3_PATTERN_PLAIN);
    /* On a hazard barrel a glowing lid. */
    if (b->hazard) shape_prism_in(d, &u, vec3(0, 0, b->height + 0.006f), r * 0.75f, 0.008f, sides, (Paint){ b->cap.color, b->cap.glow * 0.4f });
    props3i_skin_end(&k);
}

/* ---- Walls, pillars, arches ---------------------------------------------------------- */

Props3Panel props3_panel_default(void)
{
    return (Props3Panel){ .half = vec3(1.0f, 1.5f, 0.1f), .inset = 0.08f, .rows = 2, .light = true, .light_height = 0.78f,
                          .body = { { 0.42f, 0.44f, 0.48f, 1 }, 0 }, .frame = { { 0.30f, 0.32f, 0.36f, 1 }, 0 },
                          .seam = { { 0.08f, 0.08f, 0.10f, 1 }, 0 }, .strip = { { 0.30f, 0.85f, 1.00f, 1 }, 2.0f },
                          .pattern = DEPTH3_PATTERN_PLAIN };
}

void props3_wall_panel(Depth3 *d, const Frame3 *f, const Props3Panel *p)
{
    const Vec3 h = p->half;
    const float in = p->inset, t = 0.012f, z = h.z + t;
    const Props3Skinned k = props3i_skin_begin(d, f, &p->skin);
    pbox(d, f, vec3(0, h.y, 0), h, props3i_skin_paint(&k, p->skin.body, p->body), p->pattern);
    /* The frame round the front face, and the seams between its rows of panels. */
    const Paint frame = props3i_skin_paint(&k, p->skin.trim, p->frame);
    shape_box_in(d, f, vec3(0, h.y * 2.0f - in * 0.5f, z), vec3(h.x, in * 0.5f, t), frame);
    shape_box_in(d, f, vec3(0, in * 0.5f, z), vec3(h.x, in * 0.5f, t), frame);
    shape_box_in(d, f, vec3(-h.x + in * 0.5f, h.y, z), vec3(in * 0.5f, h.y - in, t), frame);
    shape_box_in(d, f, vec3(h.x - in * 0.5f, h.y, z), vec3(in * 0.5f, h.y - in, t), frame);
    (void)props3i_skin_paint(&k, 0, p->seam);   /* the seams and the strip: never skinned */
    const int rows = SDL_clamp(p->rows, 1, 8);
    for (int i = 1; i < rows; i++) {
        const float y = in + (h.y * 2.0f - in * 2.0f) * (float)i / (float)rows;
        shape_box_in(d, f, vec3(0, y, z), vec3(h.x - in, 0.012f, t), p->seam);
    }
    if (p->light) shape_box_in(d, f, vec3(0, h.y * 2.0f * p->light_height, z + t), vec3(h.x - in * 1.5f, 0.03f, t), p->strip);
    props3i_skin_end(&k);
}

Props3Pillar props3_pillar_default(void)
{
    return (Props3Pillar){ .radius = 0.35f, .height = 3.5f, .sides = 8, .base_height = 0.3f, .cap_height = 0.25f,
                           .flare = 0.35f, .body = { { 0.55f, 0.53f, 0.50f, 1 }, 0 }, .trim = { { 0.40f, 0.38f, 0.36f, 1 }, 0 },
                           .ring = { { 0.30f, 0.85f, 1.00f, 1 }, 1.6f } };
}

void props3_pillar(Depth3 *d, const Frame3 *f, const Props3Pillar *p)
{
    const Frame3 u = upright(f);
    const float r = p->radius, wide = r * (1.0f + p->flare);
    const float shaft = SDL_max(p->height - p->base_height - p->cap_height, 0.05f);
    const Props3Skinned k = props3i_skin_begin(d, f, &p->skin);
    const Paint trim = props3i_skin_paint(&k, p->skin.trim, p->trim);
    shape_prism_in(d, &u, vec3(0, 0, p->base_height * 0.5f), wide, p->base_height * 0.5f, p->sides, trim);
    shape_prism_in(d, &u, vec3(0, 0, p->height - p->cap_height * 0.5f), wide, p->cap_height * 0.5f, p->sides, trim);
    shape_prism_in(d, &u, vec3(0, 0, p->base_height + shaft * 0.5f), r, shaft * 0.5f, p->sides, props3i_skin_paint(&k, p->skin.body, p->body));
    if (p->ring.glow > 0.0f) {
        shape_prism_in(d, &u, vec3(0, 0, p->base_height + shaft * 0.62f), r * 1.05f, 0.03f, p->sides, props3i_skin_paint(&k, 0, p->ring));
    }
    props3i_skin_end(&k);
}

Props3Arch props3_arch_default(void)
{
    return (Props3Arch){ .width = 2.4f, .height = 2.6f, .post = 0.3f, .depth = 0.35f, .segments = 9,
                         .body = { { 0.52f, 0.48f, 0.44f, 1 }, 0 }, .keystone = { { 0.70f, 0.62f, 0.40f, 1 }, 0.15f } };
}

void props3_arch(Depth3 *d, const Frame3 *f, const Props3Arch *a)
{
    const float half_w = a->width * 0.5f, rc = half_w + a->post;
    const Props3Skinned k = props3i_skin_begin(d, f, &a->skin);
    const Paint body = props3i_skin_paint(&k, a->skin.body, a->body);
    for (int s = -1; s <= 1; s += 2) {
        shape_box_in(d, f, vec3((float)s * rc, a->height * 0.5f, 0), vec3(a->post, a->height * 0.5f, a->depth), body);
    }
    const int n = SDL_clamp(a->segments, 3, 24);
    const float step = SDL_PI_F / (float)n;
    for (int i = 0; i < n; i++) {
        const float m = SDL_PI_F - step * ((float)i + 0.5f);   /* from the left post round to the right */
        const Vec3 radial = vec3(SDL_cosf(m), SDL_sinf(m), 0.0f), tangent = vec3(-SDL_sinf(m), SDL_cosf(m), 0.0f);
        const Vec3 c = vec3(radial.x * rc, a->height + radial.y * rc, 0.0f);
        const bool key = i == n / 2;
        const Vec3 h = vec3(rc * SDL_sinf(step * 0.5f) * 1.04f, a->post * (key ? 1.15f : 1.0f), a->depth * (key ? 1.08f : 1.0f));
        shape_box(d, frame3_point(f, c), frame3_dir(f, tangent), frame3_dir(f, radial), f->z, vec3_scale(h, f->s),
                  key ? props3i_skin_paint(&k, a->skin.trim, a->keystone) : props3i_skin_paint(&k, a->skin.body, a->body));
    }
    props3i_skin_end(&k);
}

/* ---- Doors and keycards ---------------------------------------------------------------- */

Props3Door props3_door_default(Color key, bool locked)
{
    return (Props3Door){ .body = { { 0.46f, 0.48f, 0.52f, 1 }, 0.06f }, .key = key, .strip_glow = locked ? 0.7f : 1.4f,
                         .trim_glow = 0.6f, .locked = locked, .seam = { 0.06f, 0.06f, 0.08f, 1 } };
}

Frame3 props3_door_frame(Vec3 mins, Vec3 maxs, Vec3 offset, Vec3 *half)
{
    const Vec3 lo = vec3_add(mins, offset), hi = vec3_add(maxs, offset);
    const Vec3 size = vec3_sub(hi, lo);
    const Vec3 base = vec3((lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f);
    const bool thin_x = size.x < size.z;   /* the slab faces east and west */
    *half = thin_x ? vec3(size.z * 0.5f, size.y * 0.5f, size.x * 0.5f) : vec3(size.x * 0.5f, size.y * 0.5f, size.z * 0.5f);
    return thin_x ? frame3_axes(base, vec3(0, 0, 1), vec3(0, 1, 0), vec3(1, 0, 0))
                  : frame3_axes(base, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1));
}

float props3_door_strip_glow(bool locked, bool may_pass, float time)
{
    const float pulse = 0.5f + 0.5f * SDL_sinf(time * 4.0f);
    return !locked ? 1.4f : may_pass ? 1.8f : 0.7f + 1.3f * pulse;
}

/* One face's trim and seams ('z' the face's offset, 'inner' how far either side the seams reach). */
static void door_panels(Depth3 *d, const Frame3 *f, Vec3 h, float inner, float z, Paint trim, Paint seam)
{
    const float w = 0.016f, in = 0.04f, t = 0.012f;   /* the trim's half width, its inset, its half depth */
    shape_box_in(d, f, vec3(0, h.y * 2.0f - in, z), vec3(h.x - in, w, t), trim);
    shape_box_in(d, f, vec3(0, in, z), vec3(h.x - in, w, t), trim);
    shape_box_in(d, f, vec3(-h.x + in, h.y, z), vec3(w, h.y - in, t), trim);
    shape_box_in(d, f, vec3(h.x - in, h.y, z), vec3(w, h.y - in, t), trim);
    shape_box_in(d, f, vec3(0, h.y * 0.55f, z), vec3(0.012f, SDL_max(h.y * 0.55f - in * 2.0f, 0.01f), t), seam);
    shape_box_in(d, f, vec3(0, h.y * 1.7f, z), vec3(SDL_max(inner, 0.05f), 0.012f, t), seam);
}

void props3_door(Depth3 *d, const Frame3 *f, Vec3 h, const Props3Door *p)
{
    const Props3Skinned k = props3i_skin_begin(d, f, &p->skin);
    shape_box_in(d, f, vec3(0, h.y, 0), h, props3i_skin_paint(&k, p->skin.body, p->body));
    (void)props3i_skin_paint(&k, 0, p->body);   /* the strips, trim, seams and plate keep their colours and glows */
    const Paint strip = { p->key, p->strip_glow }, seam = { p->seam, 0.0f };
    const float edge = SDL_min(0.12f, h.x * 0.1f), t = 0.03f;   /* a strip's half width, how far it stands off the face */
    for (int side = -1; side <= 1; side += 2) {
        const float z = (float)side * (h.z + t * 0.5f);
        shape_box_in(d, f, vec3(0, h.y * 1.1f, z), vec3(h.x - edge, 0.05f, t * 0.5f), strip);            /* the band across */
        shape_box_in(d, f, vec3(-h.x + edge * 2.0f, h.y, z), vec3(0.04f, h.y - edge, t * 0.5f), strip);   /* up each side */
        shape_box_in(d, f, vec3(h.x - edge * 2.0f, h.y, z), vec3(0.04f, h.y - edge, t * 0.5f), strip);
        shape_box_in(d, f, vec3(0, h.y * 0.55f, z), vec3(h.x - edge * 3.0f, 0.015f, t * 0.4f), seam);
        door_panels(d, f, h, h.x - edge * 2.5f, z, (Paint){ p->key, p->trim_glow * (p->strip_glow / 1.4f) }, seam);
        if (p->locked) shape_box_in(d, f, vec3(0, h.y * 1.1f, z * 1.02f), vec3(0.16f, 0.16f, t * 0.6f), (Paint){ p->key, p->strip_glow * 1.4f });
    }
    props3i_skin_end(&k);
}

Props3Keycard props3_keycard_default(void)
{
    return (Props3Keycard){ .hover = 0.8f, .bob = 0.08f, .bob_rate = 2.0f, .spin_rate = 1.6f, .tilt = 0.25f, .glow = 1.6f,
                            .stripe = { { 0.06f, 0.06f, 0.08f, 1 }, 0 }, .chip = { { 0.95f, 0.80f, 0.45f, 1 }, 0.6f } };
}

void props3_keycard(Depth3 *d, Vec3 spot, Color key, float time, const Props3Keycard *k)
{
    const float bob = k->bob * SDL_sinf(time * k->bob_rate + spot.x);
    const Frame3 base = frame3_yaw(vec3_add(spot, vec3(0, k->hover + bob, 0)), time * k->spin_rate);
    const Frame3 f = frame3_turn(base, 0.0f, 0.0f, k->tilt);   /* tilted a little, so it catches the light */
    shape_box_in(d, &f, vec3(0, 0, 0), vec3(0.26f, 0.17f, 0.016f), (Paint){ key, k->glow });
    shape_box_in(d, &f, vec3(0, 0.1f, 0), vec3(0.261f, 0.03f, 0.018f), k->stripe);
    shape_box_in(d, &f, vec3(-0.14f, -0.045f, 0), vec3(0.045f, 0.036f, 0.02f), k->chip);
}

/* ---- Pickups and lamps ------------------------------------------------------------------- */

Props3Health props3_health_default(void)
{
    return (Props3Health){ .half = vec3(0.22f, 0.13f, 0.16f), .body = { { 0.86f, 0.88f, 0.90f, 1 }, 0.15f },
                           .cross = { { 0.95f, 0.10f, 0.08f, 1 }, 0.8f }, .handle = { { 0.10f, 0.11f, 0.12f, 1 }, 0 } };
}

Props3Ammo props3_ammo_default(void)
{
    return (Props3Ammo){ .half = vec3(0.22f, 0.12f, 0.14f), .rounds = 6, .body = { { 0.30f, 0.34f, 0.18f, 1 }, 0.05f },
                         .band = { { 0.95f, 0.72f, 0.12f, 1 }, 0.5f }, .rounds_paint = { { 0.85f, 0.60f, 0.22f, 1 }, 0.4f },
                         .lid = { { 0.24f, 0.28f, 0.14f, 1 }, 0 } };
}

Props3Armour props3_armour_default(void)
{
    return (Props3Armour){ .half = vec3(0.22f, 0.26f, 0.09f), .plate = { { 0.45f, 0.55f, 0.68f, 1 }, 0.1f },
                           .trim = { { 0.22f, 0.26f, 0.32f, 1 }, 0 }, .badge = { { 0.2f, 0.9f, 1.0f, 1 }, 1.2f } };
}

void props3_health(Depth3 *d, const Frame3 *f, const Props3Health *hb)
{
    const Vec3 h = hb->half;
    const Props3Skinned k = props3i_skin_begin(d, f, &hb->skin);
    shape_box_in(d, f, vec3(0, h.y, 0), h, props3i_skin_paint(&k, hb->skin.body, hb->body));
    (void)props3i_skin_paint(&k, 0, hb->cross);   /* the cross and the handle: never skinned */
    const float t = 0.003f;   /* the cross stands this proud of the case, so it never fights it for depth */
    const float a = h.x * 0.5f, b = h.x * 0.16f;
    shape_box_in(d, f, vec3(0, 2 * h.y + t, 0), vec3(a, t, b), hb->cross);
    shape_box_in(d, f, vec3(0, 2 * h.y + t, 0), vec3(b, t, a), hb->cross);
    for (int s = -1; s <= 1; s += 2) {
        const float z = (float)s * (h.z + t), x = (float)s * (h.x + t), c = h.y * 0.54f, e = h.y * 0.17f;
        shape_box_in(d, f, vec3(0, h.y, z), vec3(c, e, t), hb->cross);
        shape_box_in(d, f, vec3(0, h.y, z), vec3(e, c, t), hb->cross);
        shape_box_in(d, f, vec3(x, h.y, 0), vec3(t, e, c), hb->cross);
        shape_box_in(d, f, vec3(x, h.y, 0), vec3(t, c, e), hb->cross);
    }
    shape_box_in(d, f, vec3(0, 2 * h.y + 0.04f, 0), vec3(h.x * 0.36f, 0.012f, 0.015f), hb->handle);
    props3i_skin_end(&k);
}

void props3_ammo(Depth3 *d, const Frame3 *f, const Props3Ammo *a)
{
    const Vec3 h = a->half;
    const Props3Skinned k = props3i_skin_begin(d, f, &a->skin);
    shape_box_in(d, f, vec3(0, h.y, 0), h, props3i_skin_paint(&k, a->skin.body, a->body));
    /* The lid, open, leaning back on its hinge (its pictures laid in the box's frame, as the box's). */
    const Frame3 lid = frame3_turn(frame3_move(*f, vec3(0, 2 * h.y, -h.z)), -1.9f, 0, 0);
    shape_box_in(d, &lid, vec3(0, 0.012f, h.z), vec3(h.x, 0.012f, h.z), props3i_skin_paint(&k, a->skin.trim, a->lid));
    shape_box_in(d, f, vec3(0, h.y * 1.1f, 0), vec3(h.x + 0.004f, h.y * 0.18f, h.z + 0.004f), props3i_skin_paint(&k, 0, a->band));
    const Frame3 u = upright(f);
    const int n = SDL_clamp(a->rounds, 0, 12), cols = (n + 1) / 2;
    for (int i = 0; i < n; i++) {
        const float x = cols > 1 ? -h.x * 0.6f + h.x * 1.2f * (float)(i % cols) / (float)(cols - 1) : 0.0f;
        const float z = (i < cols ? -1.0f : 1.0f) * h.z * 0.4f;
        shape_prism_in(d, &u, vec3(x, z, 2 * h.y + 0.05f), 0.03f, 0.05f, 6, a->rounds_paint);
        shape_spike_in(d, &u, vec3(x, z, 2 * h.y + 0.1f), 0.02f, 0.04f, a->rounds_paint);
    }
    props3i_skin_end(&k);
}

void props3_armour(Depth3 *d, const Frame3 *f, const Props3Armour *a)
{
    const Vec3 h = a->half;
    const Props3Skinned k = props3i_skin_begin(d, f, &a->skin);
    /* The breastplate: wider at the shoulders than the waist, on a thin base plate to stand on. */
    shape_box_in(d, f, vec3(0, 0.015f, 0), vec3(h.x * 0.9f, 0.015f, h.z * 2.0f), props3i_skin_paint(&k, a->skin.trim, a->trim));
    shape_taper_in(d, f, vec3(0, 0.03f + h.y, 0), h.y, h.x, h.z, h.x * 0.72f, h.z * 0.9f, props3i_skin_paint(&k, a->skin.body, a->plate));
    /* The shoulder plates, tipped out a little, and a rim along the neck edge. */
    for (int s = -1; s <= 1; s += 2) {
        const Frame3 pad = frame3_turn(frame3_move(*f, vec3((float)s * (h.x + 0.01f), 0.03f + 2.0f * h.y - 0.02f, 0)), 0, 0, (float)s * -0.35f);
        shape_box_in(d, &pad, vec3((float)s * 0.05f, 0, 0), vec3(0.09f, 0.02f, h.z * 1.3f), props3i_skin_paint(&k, a->skin.trim, a->trim));
    }
    shape_box_in(d, f, vec3(0, 0.03f + 2.0f * h.y, 0), vec3(h.x * 0.3f, 0.012f, h.z), props3i_skin_paint(&k, a->skin.trim, a->trim));
    /* The badge: proud of the plate's face (+z) by a hair, so it never fights it for depth. */
    (void)props3i_skin_paint(&k, 0, a->badge);   /* never skinned */
    shape_box_in(d, f, vec3(0, 0.03f + h.y * 1.1f, h.z + 0.006f), vec3(h.x * 0.22f, h.y * 0.28f, 0.004f), a->badge);
    props3i_skin_end(&k);
}

Frame3 props3_pickup_frame(Vec3 spot, float lift, float yaw)
{
    return frame3_yaw(vec3_add(spot, vec3(0, lift, 0)), yaw);
}

Props3Lamp props3_lamp_default(void)
{
    return (Props3Lamp){ .height = 3.2f, .pole_radius = 0.06f, .arm = 0.6f, .pole = { { 0.18f, 0.19f, 0.21f, 1 }, 0 },
                         .light = { 1.0f, 0.82f, 0.55f, 1 }, .glow = 3.0f, .light_radius = 9.0f, .light_strength = 1.2f };
}

Depth3Light props3_lamp_post(Depth3 *d, Vec3 base, float yaw, const Props3Lamp *l)
{
    const Frame3 f = frame3_yaw(base, yaw), u = upright(&f);
    const float r = l->pole_radius, h = l->height;
    const Props3Skinned k = props3i_skin_begin(d, &f, &l->skin);
    const Paint pole = props3i_skin_paint(&k, l->skin.body, l->pole);
    shape_prism_in(d, &u, vec3(0, 0, 0.12f), r * 2.6f, 0.12f, 8, pole);           /* the foot */
    shape_prism_in(d, &u, vec3(0, 0, h * 0.5f), r, h * 0.5f, 8, pole);            /* the pole */
    Vec3 at = vec3(0, h, 0);
    if (l->arm > 0.0f) {
        shape_box_in(d, &f, vec3(0, h - r, l->arm * 0.5f), vec3(r * 0.7f, r * 0.7f, l->arm * 0.5f + r), pole);
        at = vec3(0, h - r, l->arm);
    }
    /* The housing over the lamp, and the lamp glowing under it. */
    shape_taper_in(d, &f, vec3_add(at, vec3(0, -0.06f, 0)), 0.07f, 0.06f, 0.06f, 0.16f, 0.16f, pole);
    shape_box_in(d, &f, vec3_add(at, vec3(0, -0.16f, 0)), vec3(0.11f, 0.035f, 0.11f), props3i_skin_paint(&k, 0, (Paint){ l->light, l->glow }));
    props3i_skin_end(&k);
    const Vec3 lamp = frame3_point(&f, vec3_add(at, vec3(0, -0.35f, 0)));
    return (Depth3Light){ lamp, l->light_radius, color_scale(l->light, l->light_strength) };
}
