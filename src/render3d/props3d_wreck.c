/* =============================================================================
 * render3d/props3d_wreck.c: the ceiling light, the railing, the girder, the
 * rubble and the hull fragment (see render3d/props3d_fittings.h; the other
 * five fittings are in render3d/props3d_fittings.c)
 *
 * The first three are regular: posts, rails and members at even steps
 * along the frame's x. The last two are WRECKAGE, shaped by a seed through
 * props3_hash01 (the same seed, the same heap): every piece's place, size
 * and tilt is a hash of the seed and a counter, so nothing is stored.
 * Skins as in props3d_fittings.c. Drawing only; no allocation.
 * ============================================================================= */
#include "render3d/props3d_fittings.h"
#include "render3d/props3d_parts.h"

#include <SDL3/SDL.h>

static Paint shade(Paint p, float k)
{
    return (Paint){ { p.color.r * k, p.color.g * k, p.color.b * k, p.color.a }, p.glow };
}

/* ---- The ceiling light ------------------------------------------------------------- */

Props3CeilingLight props3_ceiling_light_default(void)
{
    Props3CeilingLight l = { .length = 1.2f, .width = 0.3f, .drop = 0.25f, .cage = true, .lamp = props3_lamp_default() };
    l.lamp.pole = (Paint){ { 0.20f, 0.21f, 0.24f, 1 }, 0 };
    l.lamp.light = (Color){ 0.80f, 0.92f, 1.00f, 1 };
    l.lamp.glow = 3.0f;
    l.lamp.light_radius = 8.0f;
    l.lamp.light_strength = 1.3f;
    return l;
}

Depth3Light props3_ceiling_light(Depth3 *d, const Frame3 *f, const Props3CeilingLight *l)
{
    const float hx = l->length * 0.5f, hz = l->width * 0.5f, y = -l->drop;
    const Props3Skinned k = props3i_skin_begin(d, f, &l->skin);
    const Paint housing = props3i_skin_paint(&k, l->skin.body, l->lamp.pole);
    for (int s = -1; s <= 1; s += 2) {   /* two stems, each from a plate on the ceiling */
        shape_box_in(d, f, vec3((float)s * hx * 0.7f, -0.01f, 0), vec3(0.06f, 0.01f, 0.06f), housing);
        shape_tube_in(d, f, vec3((float)s * hx * 0.7f, 0, 0), vec3((float)s * hx * 0.7f, y, 0), 0.018f, 0.018f, 6, housing);
    }
    shape_taper_in(d, f, vec3(0, y - 0.04f, 0), 0.04f, hx * 0.9f, hz * 0.6f, hx, hz, housing);
    for (int s = -1; s <= 1; s += 2) {   /* the tube's two end caps */
        shape_box_in(d, f, vec3((float)s * hx * 0.94f, y - 0.105f, 0), vec3(hx * 0.06f, 0.035f, hz * 0.7f), housing);
    }
    (void)props3i_skin_paint(&k, 0, l->lamp.pole);
    shape_box_in(d, f, vec3(0, y - 0.105f, 0), vec3(hx * 0.88f, 0.025f, hz * 0.55f), (Paint){ l->lamp.light, l->lamp.glow });
    if (l->cage) {
        const Paint wire = shade(l->lamp.pole, 0.7f);
        for (int i = 0; i < 4; i++) {
            const float x = hx * 0.8f * ((float)i / 1.5f - 1.0f);
            shape_box_in(d, f, vec3(x, y - 0.125f, 0), vec3(0.007f, 0.048f, hz * 0.72f), wire);
        }
        for (int s = -1; s <= 1; s += 2) {
            shape_box_in(d, f, vec3(0, y - 0.168f, (float)s * hz * 0.6f), vec3(hx * 0.9f, 0.006f, 0.006f), wire);
        }
    }
    props3i_skin_end(&k);
    return (Depth3Light){ frame3_point(f, vec3(0, y - 0.35f, 0)), l->lamp.light_radius, color_scale(l->lamp.light, l->lamp.light_strength) };
}

Props3Solid props3_ceiling_light_solid(const Props3CeilingLight *l)
{
    const float down = l->drop + 0.175f;   /* to the cage's underside */
    return (Props3Solid){ vec3(0, -down * 0.5f, 0), vec3(l->length * 0.5f, down * 0.5f, l->width * 0.5f) };
}

/* ---- The railing --------------------------------------------------------------------- */

Props3Railing props3_railing_default(void)
{
    return (Props3Railing){ .length = 3.0f, .height = 1.05f, .post_gap = 1.5f, .rails = 1, .kick = 0.12f, .radius = 0.025f,
                            .post = { { 0.30f, 0.32f, 0.35f, 1 }, 0 }, .rail = { { 0.72f, 0.60f, 0.16f, 1 }, 0 },
                            .kick_paint = { { 0.22f, 0.23f, 0.26f, 1 }, 0 } };
}

void props3_railing(Depth3 *d, const Frame3 *f, const Props3Railing *r)
{
    const float half = r->length * 0.5f, rr = r->radius;
    const Props3Skinned k = props3i_skin_begin(d, f, &r->skin);
    const Paint post = props3i_skin_paint(&k, r->skin.body, r->post);
    const int posts = SDL_clamp((int)SDL_ceilf(r->length / SDL_max(r->post_gap, 0.3f)) + 1, 2, 32);
    for (int i = 0; i < posts; i++) {
        const float x = -half + 0.07f + (r->length - 0.14f) * (float)i / (float)(posts - 1);   /* the foot plates end with the rails */
        shape_box_in(d, f, vec3(x, 0.012f, 0), vec3(0.07f, 0.012f, 0.07f), post);   /* its foot plate */
        shape_tube_in(d, f, vec3(x, 0, 0), vec3(x, r->height, 0), rr * 1.4f, rr * 1.4f, 6, post);
    }
    const Paint rail = props3i_skin_paint(&k, r->skin.body, r->rail);
    shape_tube_in(d, f, vec3(-half, r->height, 0), vec3(half, r->height, 0), rr * 1.25f, rr * 1.25f, 8, rail);
    const int rails = SDL_clamp(r->rails, 0, 3);
    for (int i = 0; i < rails; i++) {
        const float y = r->kick + (r->height - r->kick) * (float)(i + 1) / (float)(rails + 1);
        shape_tube_in(d, f, vec3(-half, y, 0), vec3(half, y, 0), rr, rr, 6, rail);
    }
    if (r->kick > 0.0f) {
        shape_box_in(d, f, vec3(0, r->kick * 0.5f + 0.02f, 0), vec3(half, r->kick * 0.5f, 0.008f), props3i_skin_paint(&k, r->skin.trim, r->kick_paint));
    }
    props3i_skin_end(&k);
}

Props3Solid props3_railing_solid(const Props3Railing *r)
{
    return (Props3Solid){ vec3(0, r->height * 0.5f, 0), vec3(r->length * 0.5f, r->height * 0.5f + r->radius, 0.07f) };
}

/* ---- The girder ---------------------------------------------------------------------- */

Props3Girder props3_girder_default(bool truss)
{
    return (Props3Girder){ .length = 4.0f, .height = truss ? 0.9f : 0.4f, .width = truss ? 0.3f : 0.26f, .truss = truss,
                           .bay = 1.0f, .thick = truss ? 0.045f : 0.03f, .steel = { { 0.36f, 0.20f, 0.14f, 1 }, 0 },
                           .plate = { { 0.24f, 0.25f, 0.28f, 1 }, 0 } };
}

/* A truss's web: a post at every bay's end, a diagonal across every bay (leaning one way, then the other), a plate at each joint. */
static void girder_web(Depth3 *d, const Props3Skinned *k, const Frame3 *f, const Props3Girder *g)
{
    const float half = g->length * 0.5f, t = g->thick, lo = t * 2.0f, hi = g->height - t * 2.0f;
    const int bays = SDL_clamp((int)(g->length / SDL_max(g->bay, 0.2f) + 0.5f), 1, 32);
    const Paint steel = props3i_skin_paint(k, g->skin.body, g->steel);
    for (int i = 0; i <= bays; i++) {
        const float x = -half + t + (g->length - 2.0f * t) * (float)i / (float)bays;
        shape_box_in(d, f, vec3(x, g->height * 0.5f, 0), vec3(t * 0.8f, g->height * 0.5f - lo, t * 0.8f), steel);
        if (i == bays) break;
        const float next = -half + t + (g->length - 2.0f * t) * (float)(i + 1) / (float)bays;
        const bool up = i % 2 == 0;
        shape_tube_in(d, f, vec3(x, up ? lo : hi, 0), vec3(next, up ? hi : lo, 0), t * 0.9f, t * 0.9f, 4, steel);
    }
    const Paint plate = props3i_skin_paint(k, g->skin.trim, g->plate);
    for (int i = 0; i <= bays; i++) {
        /* A gusset at each joint: the two at the ends are moved in, so nothing stands past the chords. */
        const float x = SDL_clamp(-half + t + (g->length - 2.0f * t) * (float)i / (float)bays, -half + 0.12f, half - 0.12f);
        shape_box_in(d, f, vec3(x, lo + 0.07f, 0), vec3(0.12f, 0.07f, t * 0.8f + 0.006f), plate);
        shape_box_in(d, f, vec3(x, hi - 0.07f, 0), vec3(0.12f, 0.07f, t * 0.8f + 0.006f), plate);
    }
}

void props3_girder(Depth3 *d, const Frame3 *f, const Props3Girder *g)
{
    const float half = g->length * 0.5f, t = g->thick, hw = g->width * 0.5f;
    const Props3Skinned k = props3i_skin_begin(d, f, &g->skin);
    const Paint steel = props3i_skin_paint(&k, g->skin.body, g->steel);
    if (g->truss) {
        shape_box_in(d, f, vec3(0, t, 0), vec3(half, t, hw), steel);                 /* the two chords */
        shape_box_in(d, f, vec3(0, g->height - t, 0), vec3(half, t, hw), steel);
        girder_web(d, &k, f, g);
    } else {
        shape_box_in(d, f, vec3(0, t * 0.5f, 0), vec3(half, t * 0.5f, hw), steel);   /* two flanges and the web between */
        shape_box_in(d, f, vec3(0, g->height - t * 0.5f, 0), vec3(half, t * 0.5f, hw), steel);
        shape_box_in(d, f, vec3(0, g->height * 0.5f, 0), vec3(half, g->height * 0.5f - t, t * 0.5f), steel);
        const Paint plate = props3i_skin_paint(&k, g->skin.trim, g->plate);
        const int stiffeners = SDL_clamp((int)(g->length / SDL_max(g->bay, 0.2f) + 0.5f), 1, 32);
        for (int i = 0; i <= stiffeners; i++) {   /* stiffening plates across the web */
            const float x = -half + t + (g->length - 2.0f * t) * (float)i / (float)stiffeners;
            shape_box_in(d, f, vec3(x, g->height * 0.5f, 0), vec3(t * 0.4f, g->height * 0.5f - t, hw * 0.92f), plate);
        }
    }
    props3i_skin_end(&k);
}

Props3Solid props3_girder_solid(const Props3Girder *g)
{
    return (Props3Solid){ vec3(0, g->height * 0.5f, 0), vec3(g->length * 0.5f, g->height * 0.5f, g->width * 0.5f) };
}

/* ---- Rubble -------------------------------------------------------------------------- */

Props3Rubble props3_rubble_default(void)
{
    return (Props3Rubble){ .radius = 1.2f, .height = 0.7f, .chunks = 12, .bars = 3,
                           .slab = { { 0.46f, 0.46f, 0.44f, 1 }, 0 }, .block = { { 0.36f, 0.35f, 0.34f, 1 }, 0 },
                           .bar = { { 0.30f, 0.16f, 0.10f, 1 }, 0 }, .ember = { { 1.00f, 0.45f, 0.10f, 1 }, 0.0f } };
}

/* The bent bars standing out of the heap, and the glowing cracks (if the ember glows). */
static void rubble_bars(Depth3 *d, const Frame3 *f, const Props3Rubble *r, Uint32 seed)
{
    const int bars = SDL_clamp(r->bars, 0, 6);
    for (int i = 0; i < bars; i++) {
        const Uint32 s = seed * 131u + (Uint32)i;
        const float a = 2.0f * SDL_PI_F * props3_hash01(s, 1), out = r->radius * (0.15f + 0.4f * props3_hash01(s, 2));
        const Vec3 foot = vec3(SDL_cosf(a) * out, r->height * 0.25f, SDL_sinf(a) * out);
        const Vec3 knee = vec3_add(foot, vec3(SDL_cosf(a) * 0.12f, r->height * (0.5f + 0.5f * props3_hash01(s, 3)), SDL_sinf(a) * 0.12f));
        const float bend = 2.0f * SDL_PI_F * props3_hash01(s, 4);
        const Vec3 tip = vec3_add(knee, vec3(SDL_cosf(bend) * 0.3f, 0.12f * (props3_hash01(s, 5) - 0.3f), SDL_sinf(bend) * 0.3f));
        shape_tube_in(d, f, foot, knee, 0.014f, 0.014f, 5, r->bar);
        shape_tube_in(d, f, knee, tip, 0.014f, 0.014f, 5, r->bar);
    }
    for (int i = 0; r->ember.glow > 0.0f && i < 4; i++) {
        const Uint32 s = seed * 197u + (Uint32)i;
        const float a = 2.0f * SDL_PI_F * props3_hash01(s, 1), out = r->radius * (0.2f + 0.5f * props3_hash01(s, 2));
        const Frame3 crack = frame3_turn(frame3_move(*f, vec3(SDL_cosf(a) * out, r->height * 0.3f * (1.0f - out / r->radius) + 0.03f, SDL_sinf(a) * out)),
                                         0.0f, a + 1.0f, 0.4f * (props3_hash01(s, 3) - 0.5f));
        shape_box_in(d, &crack, vec3(0, 0, 0), vec3(r->radius * 0.16f, 0.012f, 0.02f), r->ember);
    }
}

void props3_rubble(Depth3 *d, const Frame3 *f, const Props3Rubble *r, Uint32 seed)
{
    const float R = r->radius, H = r->height;
    const Props3Skinned k = props3i_skin_begin(d, f, &r->skin);
    /* A low mound under it all, so nothing is seen through the gaps between pieces. */
    shape_taper_in(d, f, vec3(0, H * 0.2f, 0), H * 0.2f, R * 0.28f, R * 0.28f, R * 0.72f, R * 0.72f, props3i_skin_paint(&k, r->skin.body, shade(r->block, 0.8f)));
    const int chunks = SDL_clamp(r->chunks, 4, 24);
    for (int i = 0; i < chunks; i++) {
        const Uint32 s = seed * 31u + (Uint32)i;
        const float a = 2.0f * SDL_PI_F * ((float)i / (float)chunks + 0.6f * props3_hash01(s, 1));
        const float out = R * 0.85f * SDL_sqrtf(props3_hash01(s, 2)), size = R * (0.16f + 0.2f * props3_hash01(s, 3));
        const float y = H * 0.75f * (1.0f - out / R) * (0.5f + 0.5f * props3_hash01(s, 4)) + size * 0.12f;
        const Frame3 at = frame3_turn(frame3_move(*f, vec3(SDL_cosf(a) * out, y, SDL_sinf(a) * out)), 0.9f * (props3_hash01(s, 5) - 0.5f),
                                      6.2832f * props3_hash01(s, 6), 0.9f * (props3_hash01(s, 7) - 0.5f));
        const float light = 0.8f + 0.4f * props3_hash01(s, 8);
        if (i % 2 == 0) {   /* a slab: wide and thin */
            shape_box_in(d, &at, vec3(0, 0, 0), vec3(size, size * 0.16f, size * 0.7f), props3i_skin_paint(&k, r->skin.body, shade(r->slab, light)));
        } else {            /* a block, one corner broken off */
            shape_taper_in(d, &at, vec3(0, 0, 0), size * 0.38f, size * 0.3f, size * 0.42f, size * 0.52f, size * 0.46f,
                           props3i_skin_paint(&k, r->skin.body, shade(r->block, light)));
        }
    }
    for (int i = 0; i < 7; i++) {   /* small stones thrown out round its foot */
        const Uint32 s = seed * 71u + (Uint32)i;
        const float a = 2.0f * SDL_PI_F * props3_hash01(s, 1), out = R * (0.85f + 0.3f * props3_hash01(s, 2)), size = R * (0.03f + 0.04f * props3_hash01(s, 3));
        const Frame3 at = frame3_turn(frame3_move(*f, vec3(SDL_cosf(a) * out, size * 0.6f, SDL_sinf(a) * out)), 0.5f, 6.2832f * props3_hash01(s, 4), 0.3f);
        shape_box_in(d, &at, vec3(0, 0, 0), vec3(size, size * 0.7f, size * 0.8f), props3i_skin_paint(&k, r->skin.body, r->block));
    }
    (void)props3i_skin_paint(&k, 0, r->bar);
    rubble_bars(d, f, r, seed);
    props3i_skin_end(&k);
}

Props3Solid props3_rubble_solid(const Props3Rubble *r)
{
    return (Props3Solid){ vec3(0, r->height * 0.3f, 0), vec3(r->radius * 0.7f, r->height * 0.3f, r->radius * 0.7f) };
}

/* ---- The hull fragment ---------------------------------------------------------------- */

Props3Hull props3_hull_default(void)
{
    return (Props3Hull){ .length = 3.5f, .radius = 2.2f, .arc = 2.1f, .panels = 6, .ribs = 4, .thick = 0.06f,
                         .outer = { { 0.52f, 0.54f, 0.57f, 1 }, 0 }, .inner = { { 0.22f, 0.24f, 0.26f, 1 }, 0 },
                         .rib = { { 0.34f, 0.30f, 0.24f, 1 }, 0 }, .scorch = { { 0.07f, 0.06f, 0.06f, 1 }, 0.0f } };
}

/* The point of the shell at angle 't' from straight up, 'r' from its axis, 'x' along it: the
 * axis lies below the ground by 'sink', so the shell's two edges rest on the ground. */
static Vec3 hull_point(float x, float t, float r, float sink)
{
    return vec3(x, r * SDL_cosf(t) - sink, r * SDL_sinf(t));
}

/* One plate of the shell between angles t0 and t1, from x0 to x1: outside, inside, its four edges, and a torn tooth at each end. */
static void hull_plate(Depth3 *d, const Props3Skinned *k, const Frame3 *f, const Props3Hull *h, float sink, float t0, float t1,
                       float x0, float x1, float tooth)
{
    const float R = h->radius, in = R - h->thick, tm = 0.5f * (t0 + t1);
    const Vec3 n_out = frame3_dir(f, vec3(0, SDL_cosf(tm), SDL_sinf(tm)));
    const Vec3 o[4] = { frame3_point(f, hull_point(x0, t0, R, sink)), frame3_point(f, hull_point(x1, t0, R, sink)),
                        frame3_point(f, hull_point(x1, t1, R, sink)), frame3_point(f, hull_point(x0, t1, R, sink)) };
    const Vec3 i[4] = { frame3_point(f, hull_point(x0, t0, in, sink)), frame3_point(f, hull_point(x1, t0, in, sink)),
                        frame3_point(f, hull_point(x1, t1, in, sink)), frame3_point(f, hull_point(x0, t1, in, sink)) };
    const Paint outer = props3i_skin_paint(k, h->skin.body, h->outer);
    depth3_polygon(d, o, 4, n_out, outer.color, outer.glow, DEPTH3_PATTERN_PLAIN);
    /* A tooth of torn plate past each end, in the plate's own plane. */
    const Vec3 far_tip = frame3_point(f, hull_point(x1 + tooth, t0 + (t1 - t0) * 0.3f, R, sink));
    const Vec3 near_tip = frame3_point(f, hull_point(x0 - tooth * 0.7f, t0 + (t1 - t0) * 0.75f, R, sink));
    const Vec3 far_tri[3] = { o[1], o[2], far_tip }, near_tri[3] = { o[0], o[3], near_tip };
    depth3_polygon(d, far_tri, 3, n_out, outer.color, outer.glow, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, near_tri, 3, n_out, outer.color, outer.glow, DEPTH3_PATTERN_PLAIN);
    const Paint inner = props3i_skin_paint(k, h->skin.trim, h->inner);
    depth3_polygon(d, i, 4, vec3_scale(n_out, -1.0f), inner.color, inner.glow, DEPTH3_PATTERN_PLAIN);
    const Paint edge = props3i_skin_paint(k, 0, h->scorch);   /* the torn edges: the plate's thickness, scorched */
    const Vec3 ends[2][4] = { { o[0], o[3], i[3], i[0] }, { o[1], o[2], i[2], i[1] } };
    depth3_polygon(d, ends[0], 4, vec3_scale(f->x, -1.0f), edge.color, edge.glow, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, ends[1], 4, f->x, edge.color, edge.glow, DEPTH3_PATTERN_PLAIN);
    const Vec3 sides[2][4] = { { o[0], o[1], i[1], i[0] }, { o[3], o[2], i[2], i[3] } };
    depth3_polygon(d, sides[0], 4, frame3_dir(f, vec3(0, SDL_sinf(t0), -SDL_cosf(t0))), edge.color, edge.glow, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, sides[1], 4, frame3_dir(f, vec3(0, -SDL_sinf(t1), SDL_cosf(t1))), edge.color, edge.glow, DEPTH3_PATTERN_PLAIN);
}

void props3_hull(Depth3 *d, const Frame3 *f, const Props3Hull *h, Uint32 seed)
{
    enum { MAX_PANELS = 10 };
    const int panels = SDL_clamp(h->panels, 3, MAX_PANELS);
    const float arc = SDL_clamp(h->arc, 0.3f, SDL_PI_F), half = h->length * 0.5f, R = h->radius;
    const float sink = R * SDL_cosf(arc * 0.5f);
    float x0[MAX_PANELS], x1[MAX_PANELS];   /* where each plate was torn off, at either end */
    const Props3Skinned k = props3i_skin_begin(d, f, &h->skin);
    for (int i = 0; i < panels; i++) {
        const Uint32 s = seed * 53u + (Uint32)i;
        x0[i] = -half + h->length * 0.22f * props3_hash01(s, 1);
        x1[i] = half - h->length * 0.22f * props3_hash01(s, 2);
        const float t0 = -arc * 0.5f + arc * (float)i / (float)panels, t1 = -arc * 0.5f + arc * (float)(i + 1) / (float)panels;
        hull_plate(d, &k, f, h, sink, t0, t1, x0[i], x1[i], h->length * (0.05f + 0.1f * props3_hash01(s, 3)));
    }
    /* Inside: a stringer along every seam, and ribs across, each piece only where both its plates remain. */
    const Paint rib = props3i_skin_paint(&k, 0, h->rib);
    const float rr = R - h->thick - 0.035f;
    for (int i = 1; i < panels; i++) {
        const float t = -arc * 0.5f + arc * (float)i / (float)panels;
        const float a = SDL_max(x0[i - 1], x0[i]), b = SDL_min(x1[i - 1], x1[i]);
        if (b > a) shape_tube_in(d, f, hull_point(a, t, rr, sink), hull_point(b, t, rr, sink), 0.035f, 0.035f, 4, rib);
    }
    const int ribs = SDL_clamp(h->ribs, 0, 8);
    for (int j = 0; j < ribs; j++) {
        const float x = -half + h->length * ((float)j + 0.5f) / (float)ribs;
        for (int i = 0; i < panels; i++) {
            if (x < x0[i] || x > x1[i]) continue;
            const float t0 = -arc * 0.5f + arc * (float)i / (float)panels, t1 = -arc * 0.5f + arc * (float)(i + 1) / (float)panels;
            shape_tube_in(d, f, hull_point(x, t0, rr - 0.03f, sink), hull_point(x, t1, rr - 0.03f, sink), 0.06f, 0.06f, 4, rib);
        }
    }
    for (int i = 0; i < 2; i++) {   /* two cables hanging from the crown */
        const float x = half * (props3_hash01(seed, 20 + (Uint32)i) - 0.5f), t = 0.3f * (props3_hash01(seed, 30 + (Uint32)i) - 0.5f);
        const Vec3 top = hull_point(x, t, rr, sink);
        shape_tube_in(d, f, top, vec3(top.x + 0.1f, top.y * (0.35f + 0.3f * props3_hash01(seed, 40 + (Uint32)i)), top.z + 0.06f), 0.012f, 0.012f, 4, shade(h->rib, 0.5f));
    }
    props3i_skin_end(&k);
}

Props3Solid props3_hull_solid(const Props3Hull *h)
{
    const float arc = SDL_clamp(h->arc, 0.3f, SDL_PI_F), top = h->radius * (1.0f - SDL_cosf(arc * 0.5f));
    return (Props3Solid){ vec3(0, top * 0.5f, 0), vec3(h->length * 0.5f, top * 0.5f, h->radius * SDL_sinf(arc * 0.5f)) };
}
