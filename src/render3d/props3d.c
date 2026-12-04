/* =============================================================================
 * render3d/props3d.c: the props' shared pieces, and the plants and rocks
 * (see render3d/props3d.h)
 *
 * Each plant is rebuilt from its seed every frame: tapering SEGMENTS of
 * trunk and branch, GEMS (two pyramids base to base: clumps of leaves,
 * buds, caps, pebbles) and FROND strips, every corner then moved by the
 * wind (props3d_parts.h). The wind is a sum of two slow waves in the view's
 * time, each prop a little out of step with the next (its phase from its
 * seed and its place), so a stand of trees moves like a field.
 *
 * What a game chooses (the species, colours and glows) is a Props3Tree's
 * kind and Paints. Drawing only.
 * ============================================================================= */
#include "render3d/props3d_parts.h"

#include <SDL3/SDL.h>

static const Vec3 UP = { 0.0f, 1.0f, 0.0f };

/* ---- Common ------------------------------------------------------------------ */

float props3_hash01(Uint32 seed, Uint32 k)
{
    /* Mixes the two numbers so that a small change to either changes every
     * bit of the result (multiplying by large odd numbers and folding the
     * high bits down), then keeps 16 bits as a fraction. */
    Uint32 x = seed * 2654435761u ^ (k + 0x9E3779B9u) * 2246822519u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    x *= 3266489917u;
    x ^= x >> 16;
    return (float)(x & 0xffffu) / 65535.0f;
}

Props3View props3_view_default(void)
{
    return (Props3View){ .time = 0.0f, .wind = vec3(0.025f, 0.0f, 0.025f), .flutter = 0.0012f, .low = false,
                         .detail = 0, .detail_strength = 1.0f };
}

Paint props3_paint(Color c, float glow)
{
    return (Paint){ c, glow };
}

Paint props3_hurt_paint(float flash, Color c, float glow)
{
    static const Color RED = { 1.0f, 0.12f, 0.08f, 1.0f }, WHITE = { 1.0f, 0.95f, 0.9f, 1.0f };
    const float WHITE_FROM = 0.75f;   /* the first quarter of the flash burns white */
    flash = SDL_clamp(flash, 0.0f, 1.0f);
    const float white = SDL_max(0.0f, flash - WHITE_FROM) / (1.0f - WHITE_FROM);
    const Color k = color_mix(color_mix(c, RED, flash * 0.75f), WHITE, white * 0.8f);
    return (Paint){ k, glow + flash * 0.6f + white * 1.5f };
}

Paint props3i_paint_mix(Paint a, Paint b, float k)
{
    return (Paint){ color_mix(a.color, b.color, k), a.glow + (b.glow - a.glow) * k };
}

Props3Ctx props3i_ctx(Depth3 *d, const Props3View *v, Vec3 base, float height, Uint32 seed, float share, float rate)
{
    const float phase = props3_hash01(seed, 9) * 6.2832f + base.x * 0.07f + base.z * 0.05f;
    const float t = v->time * rate;
    /* Two slow waves out of step by the prop's phase: a gust, never quite still. */
    const float gust = 0.6f * SDL_sinf(t * 0.8f + phase) + 0.4f * SDL_sinf(t * 1.9f + phase * 1.7f);
    const Vec3 wind = vec3_scale(v->wind, height * share * (0.35f + 0.65f * gust));
    return (Props3Ctx){ .d = d, .base = base, .height = SDL_max(height, 0.01f), .wind = wind,
                        .flutter = v->flutter * share / 0.035f, .phase = phase, .time = v->time,
                        .sides = v->low ? 4 : 6, .low = v->low, .detail = v->detail,
                        .detail_strength = v->detail_strength };
}

Vec3 props3i_bend(const Props3Ctx *p, Vec3 v)
{
    /* Sideways by the square of its height share (the foot stays put), and
     * bobbing by how far out from the trunk it is (a leaf's tip most). */
    const float up = SDL_clamp((v.y - p->base.y) / p->height, 0.0f, 1.5f);
    Vec3 out = vec3_add(v, vec3_scale(p->wind, up * up));
    const float dx = v.x - p->base.x, dz = v.z - p->base.z;
    const float reach = SDL_sqrtf(dx * dx + dz * dz);
    out.y += p->flutter * reach * SDL_sinf(p->time * 2.7f + p->phase + reach * 1.3f);
    return out;
}

void props3i_face(const Props3Ctx *p, const Vec3 *rest, int n, const Vec3 *inside, Paint paint, Depth3Pattern pattern)
{
    Vec3 v[4];   /* the corners, moved by the wind: a small array on the stack */
    Vec3 mid = vec3(0, 0, 0);
    n = SDL_clamp(n, 3, 4);
    for (int i = 0; i < n; i++) {
        v[i] = props3i_bend(p, rest[i]);
        mid = vec3_add(mid, vec3_scale(v[i], 1.0f / (float)n));
    }
    /* The normal: across the diagonals of a quad (fair to all four corners
     * of a slightly bent one), across two edges of a triangle. */
    Vec3 nrm = n == 4 ? vec3_cross(vec3_sub(v[2], v[0]), vec3_sub(v[3], v[1]))
                      : vec3_cross(vec3_sub(v[1], v[0]), vec3_sub(v[2], v[0]));
    const float len = vec3_length(nrm);
    if (len < 1e-9f) return;   /* a face with no area: nothing to draw */
    nrm = vec3_scale(nrm, 1.0f / len);
    const bool flip = inside != NULL ? vec3_dot(nrm, vec3_sub(mid, props3i_bend(p, *inside))) < 0.0f : nrm.y < 0.0f;
    if (flip) nrm = vec3_scale(nrm, -1.0f);
    /* Bark, caps and stones (the rock pattern) wear the detail picture; leaves and glows stay clean. */
    depth3_set_detail(p->d, pattern == DEPTH3_PATTERN_ROCK ? p->detail : 0, p->detail_strength);
    depth3_polygon(p->d, v, n, nrm, paint.color, paint.glow, pattern);
}

void props3i_across(Vec3 axis, Vec3 *u, Vec3 *w)
{
    const Vec3 a = vec3_normalise(axis, UP);
    const Vec3 helper = SDL_fabsf(a.y) < 0.9f ? UP : vec3(1, 0, 0);
    *u = vec3_normalise(vec3_cross(a, helper), vec3(1, 0, 0));
    *w = vec3_cross(a, *u);
}

Vec3 props3i_ring_point(Vec3 c, Vec3 u, Vec3 w, float r, float angle)
{
    return vec3_add(c, vec3_add(vec3_scale(u, r * SDL_cosf(angle)), vec3_scale(w, r * SDL_sinf(angle))));
}

void props3i_segment(const Props3Ctx *p, Vec3 a, Vec3 b, float ra, float rb, float turn, Paint paint,
                     Depth3Pattern pat)
{
    Vec3 u, w;
    props3i_across(vec3_sub(b, a), &u, &w);
    const Vec3 mid = vec3_lerp(a, b, 0.5f);
    const float step = 2.0f * SDL_PI_F / (float)p->sides;
    for (int i = 0; i < p->sides; i++) {
        const float a0 = turn + step * (float)i, a1 = a0 + step;
        const Vec3 q[4] = { props3i_ring_point(a, u, w, ra, a0), props3i_ring_point(a, u, w, ra, a1),
                            props3i_ring_point(b, u, w, rb, a1), props3i_ring_point(b, u, w, rb, a0) };
        props3i_face(p, q, 4, &mid, paint, pat);
    }
}

void props3i_gem(const Props3Ctx *p, Vec3 c, Vec3 up, float r, float top, float bottom, int sides, Paint paint,
                 Depth3Pattern pat)
{
    Vec3 u, w;
    props3i_across(up, &u, &w);
    const Vec3 dir = vec3_normalise(up, UP);
    const Vec3 hi = vec3_add(c, vec3_scale(dir, top)), lo = vec3_sub(c, vec3_scale(dir, bottom));
    sides = SDL_clamp(sides, 3, 12);
    const float step = 2.0f * SDL_PI_F / (float)sides;
    for (int i = 0; i < sides; i++) {
        const Vec3 k0 = props3i_ring_point(c, u, w, r, step * (float)i);
        const Vec3 k1 = props3i_ring_point(c, u, w, r, step * (float)(i + 1));
        const Vec3 t0[3] = { k0, k1, hi }, t1[3] = { k1, k0, lo };
        props3i_face(p, t0, 3, &c, paint, pat);
        props3i_face(p, t1, 3, &c, paint, pat);
    }
}

void props3i_frond(const Props3Ctx *p, Vec3 from, float angle, float rise, float droop, float len, float width,
                   int steps, Paint root, Paint tip)
{
    const Vec3 out = vec3(SDL_sinf(angle), 0.0f, SDL_cosf(angle));
    const Vec3 side = vec3(SDL_cosf(angle), 0.0f, -SDL_sinf(angle));
    Vec3 at = from;
    float pitch = rise, w0 = width * 0.12f;
    steps = SDL_max(steps, 1);
    for (int k = 0; k < steps; k++) {
        const Vec3 dir = vec3_add(vec3_scale(out, SDL_cosf(pitch)), vec3_scale(UP, SDL_sinf(pitch)));
        const Vec3 next = vec3_add(at, vec3_scale(dir, len / (float)steps));
        const float t = (float)(k + 1) / (float)steps;
        const float w1 = width * SDL_sinf(SDL_PI_F * (0.12f + 0.88f * t)) + 0.01f;
        const float t_mid = ((float)k + 0.5f) / (float)steps;
        const Paint paint = { color_mix(root.color, tip.color, t_mid * t_mid), root.glow + (tip.glow - root.glow) * t_mid * t_mid * t_mid };
        /* Folded along the midrib: its edges hang a little lower, so the halves catch the light apart. */
        for (int s = -1; s <= 1; s += 2) {
            const Vec3 e0 = vec3_add(at, vec3_add(vec3_scale(side, w0 * (float)s), vec3(0, -0.3f * w0, 0)));
            const Vec3 e1 = vec3_add(next, vec3_add(vec3_scale(side, w1 * (float)s), vec3(0, -0.3f * w1, 0)));
            const Vec3 q[4] = { at, next, e1, e0 };
            props3i_face(p, q, 4, NULL, paint, DEPTH3_PATTERN_PLAIN);
        }
        at = next;
        pitch -= droop;
        w0 = w1;
    }
}

/* ---- Trees --------------------------------------------------------------------- */

Props3Tree props3_tree_default(Props3TreeKind kind)
{
    /* Plain temperate colours; a game gives its own. */
    static const Props3Tree KINDS[PROPS3_TREE_KINDS] = {
        [PROPS3_TREE_BROADLEAF] = { PROPS3_TREE_BROADLEAF, 8.0f, 0.045f, 0.15f, 0.30f, 0,
                                    { { 0.30f, 0.21f, 0.14f, 1 }, 0 }, { { 0.13f, 0.36f, 0.12f, 1 }, 0 },
                                    { { 0.36f, 0.60f, 0.20f, 1 }, 0 } },
        [PROPS3_TREE_PINE] = { PROPS3_TREE_PINE, 10.0f, 0.03f, 0.05f, 0.22f, 0, { { 0.27f, 0.18f, 0.12f, 1 }, 0 },
                               { { 0.06f, 0.24f, 0.13f, 1 }, 0 }, { { 0.16f, 0.40f, 0.20f, 1 }, 0 } },
        [PROPS3_TREE_PALM] = { PROPS3_TREE_PALM, 9.0f, 0.03f, 0.35f, 0.0f, 0, { { 0.46f, 0.37f, 0.25f, 1 }, 0 },
                               { { 0.12f, 0.42f, 0.15f, 1 }, 0 }, { { 0.42f, 0.70f, 0.22f, 1 }, 0 } },
        [PROPS3_TREE_DEAD] = { PROPS3_TREE_DEAD, 6.0f, 0.04f, 0.20f, 0.0f, 0, { { 0.36f, 0.33f, 0.31f, 1 }, 0 },
                               { { 0.36f, 0.33f, 0.31f, 1 }, 0 }, { { 0.42f, 0.40f, 0.38f, 1 }, 0 } },
    };
    return KINDS[(kind >= 0 && kind < PROPS3_TREE_KINDS) ? kind : PROPS3_TREE_BROADLEAF];
}

float props3_tree_trunk_radius(const Props3Tree *t)
{
    return t->height * t->trunk_share;
}

/* The way up a leaning trunk 'k' of 'segs' segments along: tipped 'lean * t' towards 'dir', spiralling by 'twist'. */
static Vec3 trunk_dir(float lean_dir, float lean, float twist, int k, int segs)
{
    const float t = (float)(k + 1) / (float)segs, a = lean_dir + twist * (float)k, tilt = lean * t;
    return vec3_add(vec3_scale(UP, SDL_cosf(tilt)), vec3(SDL_sinf(a) * SDL_sinf(tilt), 0, SDL_cosf(a) * SDL_sinf(tilt)));
}

/* A broadleaf: a trunk to about half its height, boughs reaching out and up, round clumps over them. */
static void broadleaf(const Props3Ctx *p, const Props3Tree *t, Uint32 seed)
{
    const float h = p->height, r0 = props3_tree_trunk_radius(t), R = h * t->crown_share;
    const float lean_dir = props3_hash01(seed, 20) * 2.0f * SDL_PI_F, lean = t->lean * props3_hash01(seed, 21);
    Vec3 at = p->base;
    float r = r0;
    for (int k = 0; k < 3; k++) {
        const Vec3 next = vec3_add(at, vec3_scale(trunk_dir(lean_dir, lean, 0.3f, k, 3), h * 0.18f));
        const float rn = r0 * (1.0f - 0.18f * (float)(k + 1));
        props3i_segment(p, at, next, r, rn, 0.4f * (float)k, t->bark, DEPTH3_PATTERN_ROCK);
        r = rn;
        at = next;
    }
    const Vec3 crown = vec3_add(at, vec3(0, R * 0.55f, 0));
    const int clumps = t->crown > 0 ? t->crown : (p->low ? 4 : 6 + (int)(props3_hash01(seed, 22) * 2.0f));
    for (int i = 0; i < clumps; i++) {
        const float a = 2.0f * SDL_PI_F * ((float)i / (float)clumps + 0.25f * props3_hash01(seed, 30 + (Uint32)i));
        const float out = R * (0.35f + 0.4f * props3_hash01(seed, 40 + (Uint32)i));
        const float up = R * (0.5f * props3_hash01(seed, 50 + (Uint32)i) - 0.15f);
        const Vec3 c = vec3_add(crown, vec3(SDL_sinf(a) * out, up, SDL_cosf(a) * out));
        if (!p->low && i < 4) props3i_segment(p, at, c, r * 0.7f, r * 0.25f, 0.0f, t->bark, DEPTH3_PATTERN_ROCK);   /* a bough */
        const float size = R * (0.42f + 0.22f * props3_hash01(seed, 60 + (Uint32)i));
        const Paint paint = props3i_paint_mix(t->leaf, t->leaf_tip, SDL_clamp(0.3f + up / R, 0.0f, 1.0f));
        props3i_gem(p, c, vec3(0.15f * SDL_sinf(a), 1, 0.15f * SDL_cosf(a)), size, size * 0.8f, size * 0.6f,
                    p->low ? 5 : 7, paint, DEPTH3_PATTERN_PLAIN);
    }
    /* A top clump, so the crown is round from every side. */
    props3i_gem(p, vec3_add(crown, vec3(0, R * 0.35f, 0)), UP, R * 0.5f, R * 0.45f, R * 0.35f, p->low ? 5 : 7,
                t->leaf_tip, DEPTH3_PATTERN_PLAIN);
}

/* A pine: a straight trunk, tiers of needles narrowing up to a point. */
static void pine(const Props3Ctx *p, const Props3Tree *t, Uint32 seed)
{
    const float h = p->height, r0 = props3_tree_trunk_radius(t), R = h * t->crown_share;
    const Vec3 top = vec3_add(p->base, vec3(t->lean * (props3_hash01(seed, 20) - 0.5f) * h, h * 0.97f,
                                            t->lean * (props3_hash01(seed, 21) - 0.5f) * h));
    props3i_segment(p, p->base, vec3_lerp(p->base, top, 0.5f), r0, r0 * 0.7f, 0.0f, t->bark, DEPTH3_PATTERN_ROCK);
    props3i_segment(p, vec3_lerp(p->base, top, 0.5f), top, r0 * 0.7f, r0 * 0.2f, 0.3f, t->bark, DEPTH3_PATTERN_ROCK);
    const int tiers = t->crown > 0 ? t->crown : (p->low ? 3 : 5);
    const float first = 0.22f, step = (1.0f - first) / (float)tiers;
    for (int i = 0; i < tiers; i++) {
        const float s = first + step * (float)i, k = (float)i / (float)tiers;
        const Vec3 c = vec3_lerp(p->base, top, s);
        const float radius = R * (1.0f - 0.75f * k) * (0.9f + 0.2f * props3_hash01(seed, 30 + (Uint32)i));
        const Paint paint = props3i_paint_mix(t->leaf, t->leaf_tip, k);
        /* A cone: a high tip, a shallow underside (seen from below as the tier's shade). */
        props3i_gem(p, c, UP, radius, h * step * 1.5f, h * step * 0.25f, p->low ? 5 : 8, paint, DEPTH3_PATTERN_PLAIN);
    }
}

/* A palm: a tall trunk curving as it leans, drooping fronds, a cluster of nuts. */
static void palm(const Props3Ctx *p, const Props3Tree *t, Uint32 seed)
{
    const float h = p->height, r0 = props3_tree_trunk_radius(t);
    const int segs = p->low ? 3 : 6;
    const float lean_dir = props3_hash01(seed, 20) * 2.0f * SDL_PI_F, lean = t->lean * (0.4f + 0.6f * props3_hash01(seed, 21));
    Vec3 at = p->base;
    float r = r0;
    for (int k = 0; k < segs; k++) {
        const Vec3 next = vec3_add(at, vec3_scale(trunk_dir(lean_dir, lean, 0.0f, k, segs), h * 0.86f / (float)segs));
        const float rn = r0 * (1.0f - 0.35f * (float)(k + 1) / (float)segs);
        props3i_segment(p, at, next, r, rn, 0.5f * (float)k, t->bark, DEPTH3_PATTERN_ROCK);
        at = next;
        r = rn;
    }
    const int fronds = t->crown > 0 ? t->crown : (p->low ? 5 : 8);
    for (int i = 0; i < fronds; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / (float)fronds + 0.5f * props3_hash01(seed, 30 + (Uint32)i);
        const float len = h * (0.32f + 0.12f * props3_hash01(seed, 40 + (Uint32)i));
        props3i_frond(p, at, a, 0.45f + 0.35f * props3_hash01(seed, 50 + (Uint32)i), p->low ? 0.5f : 0.3f, len,
                      h * 0.055f, p->low ? 3 : 5, t->leaf, t->leaf_tip);
    }
    for (int i = 0; i < 3; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / 3.0f + lean_dir;
        props3i_gem(p, vec3_add(at, vec3(SDL_sinf(a) * r * 1.6f, -r * 1.2f, SDL_cosf(a) * r * 1.6f)), UP, r * 1.1f,
                    r * 1.0f, r * 1.0f, 5, t->bark, DEPTH3_PATTERN_PLAIN);
    }
}

/* One bare branch from 'from' along 'dir', and (unless it is a twig, depth 0) its two or three branches. */
static void bare_branch(const Props3Ctx *p, const Props3Tree *t, Vec3 from, Vec3 dir, float len, float r, int depth,
                        Uint32 seed)
{
    const Vec3 to = vec3_add(from, vec3_scale(dir, len));
    const Paint paint = props3i_paint_mix(t->bark, t->leaf_tip, depth == 0 ? 1.0f : 0.0f);
    props3i_segment(p, from, to, r, r * 0.6f, 0.0f, paint, DEPTH3_PATTERN_ROCK);
    if (depth == 0) return;
    Vec3 u, w;
    props3i_across(dir, &u, &w);
    const int kids = depth >= 2 ? 3 : 2;
    for (int i = 0; i < kids; i++) {
        const Uint32 s = seed * 31u + (Uint32)i + 1u;
        const float az = 2.0f * SDL_PI_F * ((float)i / (float)kids + 0.3f * props3_hash01(s, 1));
        const float spread = 0.45f + 0.4f * props3_hash01(s, 2);
        Vec3 nd = vec3_add(vec3_scale(dir, SDL_cosf(spread)), vec3_scale(props3i_ring_point(vec3(0, 0, 0), u, w, 1.0f, az), SDL_sinf(spread)));
        nd = vec3_normalise(vec3_add(nd, vec3(0, 0.15f, 0)), UP);
        bare_branch(p, t, to, nd, len * 0.66f, r * 0.6f, depth - 1, s);
    }
}

static void dead_tree(const Props3Ctx *p, const Props3Tree *t, Uint32 seed)
{
    const float a = props3_hash01(seed, 20) * 2.0f * SDL_PI_F, lean = t->lean * props3_hash01(seed, 21);
    const Vec3 dir = vec3_normalise(vec3(SDL_sinf(a) * lean, 1.0f, SDL_cosf(a) * lean), UP);
    const int depth = t->crown > 0 ? SDL_min(t->crown, 4) : (p->low ? 2 : 3);
    bare_branch(p, t, p->base, dir, p->height * 0.42f, props3_tree_trunk_radius(t), depth, seed);
}

void props3_tree(Depth3 *d, const Props3View *v, Vec3 base, const Props3Tree *t, Uint32 seed)
{
    Props3Ctx p = props3i_ctx(d, v, base, t->height, seed, 1.0f, 1.0f);
    switch (t->kind) {
    case PROPS3_TREE_PINE: pine(&p, t, seed); break;
    case PROPS3_TREE_PALM: palm(&p, t, seed); break;
    case PROPS3_TREE_DEAD: dead_tree(&p, t, seed); break;
    case PROPS3_TREE_BROADLEAF:
    case PROPS3_TREE_KINDS:
    default: broadleaf(&p, t, seed); break;
    }
    depth3_set_detail(d, 0, 0.0f);   /* what is drawn next has no detail unless it asks */
}

/* ---- Small plants ---------------------------------------------------------------- */

Props3Bush props3_bush_default(void)
{
    return (Props3Bush){ .size = 1.2f, .clumps = 0, .leaf = { { 0.12f, 0.32f, 0.12f, 1 }, 0 },
                         .leaf_tip = { { 0.30f, 0.52f, 0.18f, 1 }, 0 }, .berry = { { 0.85f, 0.15f, 0.20f, 1 }, 0.6f },
                         .berry_share = 0.4f };
}

void props3_bush(Depth3 *d, const Props3View *v, Vec3 base, const Props3Bush *b, Uint32 seed)
{
    const Props3Ctx p = props3i_ctx(d, v, base, b->size, seed, 2.5f, 1.6f);
    const float s = b->size;
    const int clumps = b->clumps > 0 ? b->clumps : (v->low ? 3 : 4 + (int)(props3_hash01(seed, 21) * 3.99f));
    const bool berries = b->berry.glow > 0.0f || b->berry.color.r + b->berry.color.g + b->berry.color.b > 0.0f;
    for (int i = 0; i < clumps; i++) {
        const float a = 2.0f * SDL_PI_F * ((float)i / (float)clumps + 0.2f * props3_hash01(seed, 30 + (Uint32)i));
        const float out = s * (0.12f + 0.2f * props3_hash01(seed, 40 + (Uint32)i));
        const float r = s * (0.28f + 0.12f * props3_hash01(seed, 50 + (Uint32)i));
        const Vec3 c = vec3_add(base, vec3(SDL_sinf(a) * out, r * 0.9f + s * 0.12f * props3_hash01(seed, 60 + (Uint32)i), SDL_cosf(a) * out));
        props3i_gem(&p, c, UP, r, r * 0.85f, r * 0.7f, v->low ? 5 : 6, props3i_paint_mix(b->leaf, b->leaf_tip, (float)i / (float)clumps), DEPTH3_PATTERN_PLAIN);
        if (!berries || v->low || props3_hash01(seed, 70 + (Uint32)i) > b->berry_share) continue;
        for (int k = 0; k < 3; k++) {
            const float ba = a + 1.3f * (float)k;
            const Vec3 at = vec3_add(c, vec3(SDL_sinf(ba) * r * 0.85f, r * 0.35f, SDL_cosf(ba) * r * 0.85f));
            props3i_gem(&p, at, UP, s * 0.03f, s * 0.03f, s * 0.03f, 4, b->berry, DEPTH3_PATTERN_PLAIN);
        }
    }
}

Props3Grass props3_grass_default(void)
{
    return (Props3Grass){ .height = 0.7f, .blades = 0, .width = 0.025f, .blade = { { 0.16f, 0.36f, 0.14f, 1 }, 0 },
                          .tip = { { 0.45f, 0.62f, 0.25f, 1 }, 0 } };
}

void props3_grass(Depth3 *d, const Props3View *v, Vec3 base, const Props3Grass *g, Uint32 seed)
{
    const Props3Ctx p = props3i_ctx(d, v, base, g->height, seed, 4.0f, 1.6f);
    const float s = g->height;
    const int n = g->blades > 0 ? g->blades : (v->low ? 5 : 10);
    for (int i = 0; i < n; i++) {
        const float a = 2.0f * SDL_PI_F * props3_hash01(seed, 30 + (Uint32)i);
        const float tall = s * (0.55f + 0.45f * props3_hash01(seed, 40 + (Uint32)i)), lean = 0.25f + 0.3f * props3_hash01(seed, 50 + (Uint32)i);
        const Vec3 out = vec3(SDL_sinf(a), 0, SDL_cosf(a)), side = vec3(SDL_cosf(a) * g->width, 0, -SDL_sinf(a) * g->width);
        const Vec3 foot = vec3_add(base, vec3_scale(out, s * 0.1f));
        const Vec3 mid = vec3_add(foot, vec3_add(vec3_scale(out, tall * lean * 0.35f), vec3(0, tall * 0.55f, 0)));
        const Vec3 tip = vec3_add(foot, vec3_add(vec3_scale(out, tall * lean * 1.2f), vec3(0, tall, 0)));
        const Vec3 low[4] = { vec3_sub(foot, side), vec3_add(foot, side), vec3_add(mid, vec3_scale(side, 0.6f)),
                              vec3_sub(mid, vec3_scale(side, 0.6f)) };
        const Vec3 high[3] = { vec3_sub(mid, vec3_scale(side, 0.6f)), vec3_add(mid, vec3_scale(side, 0.6f)), tip };
        props3i_face(&p, low, 4, NULL, g->blade, DEPTH3_PATTERN_PLAIN);
        props3i_face(&p, high, 3, NULL, props3i_paint_mix(g->blade, g->tip, 0.6f), DEPTH3_PATTERN_PLAIN);
    }
}

Props3Mushroom props3_mushroom_default(void)
{
    return (Props3Mushroom){ .height = 0.35f, .cap_share = 0.45f, .count = 0, .stalk = { { 0.82f, 0.78f, 0.68f, 1 }, 0 },
                             .cap = { { 0.70f, 0.14f, 0.10f, 1 }, 0 }, .gills = { { 0.85f, 0.75f, 0.62f, 1 }, 0 },
                             .spots = { { 0.95f, 0.93f, 0.88f, 1 }, 0.1f } };
}

/* One mushroom: a stalk swelling at its foot, a domed cap with gills under it and spots on it. */
static void one_mushroom(const Props3Ctx *p, const Props3Mushroom *m, Vec3 foot, float h, Uint32 seed)
{
    const float R = h * m->cap_share, rs = R * 0.25f;
    const Vec3 lean = vec3(0.15f * (props3_hash01(seed, 1) - 0.5f) * h, h * 0.82f, 0.15f * (props3_hash01(seed, 2) - 0.5f) * h);
    const Vec3 top = vec3_add(foot, lean);
    props3i_segment(p, foot, vec3_lerp(foot, top, 0.5f), rs * 1.3f, rs, 0.0f, m->stalk, DEPTH3_PATTERN_PLAIN);
    props3i_segment(p, vec3_lerp(foot, top, 0.5f), top, rs, rs * 0.9f, 0.3f, m->stalk, DEPTH3_PATTERN_PLAIN);
    const int n = p->low ? 6 : 10;
    const float step = 2.0f * SDL_PI_F / (float)n;
    const Vec3 X = vec3(1, 0, 0), Z = vec3(0, 0, 1);
    const Vec3 rim_c = vec3_add(top, vec3(0, -0.05f * h, 0)), mid_c = vec3_add(top, vec3(0, 0.08f * h, 0));
    const Vec3 hi_c = vec3_add(top, vec3(0, 0.15f * h, 0)), apex = vec3_add(top, vec3(0, 0.18f * h, 0)), under = top;
    for (int i = 0; i < n; i++) {
        const float a0 = step * (float)i, a1 = a0 + step;
        const Vec3 r0 = props3i_ring_point(rim_c, X, Z, R, a0), r1 = props3i_ring_point(rim_c, X, Z, R, a1);
        const Vec3 m0 = props3i_ring_point(mid_c, X, Z, R * 0.8f, a0), m1 = props3i_ring_point(mid_c, X, Z, R * 0.8f, a1);
        const Vec3 h0 = props3i_ring_point(hi_c, X, Z, R * 0.4f, a0), h1 = props3i_ring_point(hi_c, X, Z, R * 0.4f, a1);
        const Vec3 gill[3] = { under, r1, r0 }, dome0[4] = { r0, r1, m1, m0 }, dome1[4] = { m0, m1, h1, h0 }, cap[3] = { h0, h1, apex };
        const Vec3 inside = vec3_add(top, vec3(0, 0.06f * h, 0));
        props3i_face(p, gill, 3, &inside, m->gills, DEPTH3_PATTERN_PLAIN);
        props3i_face(p, dome0, 4, &top, m->cap, DEPTH3_PATTERN_PLAIN);
        props3i_face(p, dome1, 4, &top, m->cap, DEPTH3_PATTERN_PLAIN);
        props3i_face(p, cap, 3, &top, m->cap, DEPTH3_PATTERN_PLAIN);
    }
    if (p->low || (m->spots.glow <= 0.0f && m->spots.color.r + m->spots.color.g + m->spots.color.b <= 0.0f)) return;
    for (int i = 0; i < 5; i++) {
        const float a = 2.0f * SDL_PI_F * props3_hash01(seed, 10 + (Uint32)i), out = R * (0.2f + 0.45f * props3_hash01(seed, 20 + (Uint32)i));
        const Vec3 at = vec3_add(top, vec3(SDL_cosf(a) * out, 0.15f * h - out * 0.18f, SDL_sinf(a) * out));
        props3i_gem(p, at, UP, R * 0.09f, R * 0.04f, R * 0.02f, 4, m->spots, DEPTH3_PATTERN_PLAIN);
    }
}

void props3_mushroom(Depth3 *d, const Props3View *v, Vec3 base, const Props3Mushroom *m, Uint32 seed)
{
    const Props3Ctx p = props3i_ctx(d, v, base, m->height, seed, 0.5f, 1.0f);
    const int count = m->count > 0 ? m->count : 1 + (int)(props3_hash01(seed, 3) * 3.99f);
    for (int i = 0; i < count; i++) {
        const Uint32 s = seed * 17u + (Uint32)i;
        const float a = 2.0f * SDL_PI_F * props3_hash01(s, 4), out = i == 0 ? 0.0f : m->height * (0.4f + 0.4f * props3_hash01(s, 5));
        const float h = m->height * (i == 0 ? 1.0f : 0.45f + 0.4f * props3_hash01(s, 6));
        one_mushroom(&p, m, vec3_add(base, vec3(SDL_cosf(a) * out, 0, SDL_sinf(a) * out)), h, s);
    }
}

/* ---- Rocks ----------------------------------------------------------------------- */

Props3Rock props3_rock_default(void)
{
    return (Props3Rock){ .size = 1.4f, .height_share = 0.6f, .roughness = 0.5f, .pebbles = 3,
                         .rock = { { 0.42f, 0.40f, 0.38f, 1 }, 0 }, .pebble = { { 0.36f, 0.34f, 0.32f, 1 }, 0 },
                         .pattern = DEPTH3_PATTERN_ROCK };
}

void props3_rock(Depth3 *d, const Props3View *v, Vec3 base, const Props3Rock *r, Uint32 seed)
{
    enum { MAX_SIDES = 9, RINGS = 3 };
    Props3Ctx p = props3i_ctx(d, v, base, r->size, seed, 0.0f, 1.0f);   /* a stone never sways */
    p.flutter = 0.0f;
    const int sides = v->low ? 5 : 7 + (int)(seed & 1u);
    const float R = r->size * 0.5f, H = r->size * r->height_share;
    static const float RING_Y[RINGS] = { 0.0f, 0.45f, 0.85f }, RING_R[RINGS] = { 0.9f, 1.0f, 0.55f };
    Vec3 ring[RINGS][MAX_SIDES];   /* the corners: on the stack */
    const float turn = props3_hash01(seed, 2) * 6.2832f;
    for (int k = 0; k < RINGS; k++) {
        for (int i = 0; i < sides; i++) {
            const float jitter = 1.0f + r->roughness * 0.35f * (props3_hash01(seed, 10 + (Uint32)(k * MAX_SIDES + i)) - 0.5f);
            const float a = turn + 2.0f * SDL_PI_F * ((float)i + 0.3f * (float)k) / (float)sides;
            const float y = H * RING_Y[k] * (k == 0 ? 1.0f : jitter);
            ring[k][i] = vec3_add(base, vec3(SDL_cosf(a) * R * RING_R[k] * jitter, y, SDL_sinf(a) * R * RING_R[k] * jitter));
        }
    }
    const Vec3 inside = vec3_add(base, vec3(0, H * 0.4f, 0));
    /* A skinned rock: its pictures laid upright at its base (it has no frame of its own). */
    const Frame3 at_base = frame3_yaw(base, 0.0f);
    const Props3Skinned sk = props3i_skin_begin(d, &at_base, &r->skin);
    const Paint rock = props3i_skin_paint(&sk, r->skin.body, r->rock), pebble = props3i_skin_paint(&sk, r->skin.body, r->pebble);
    const Vec3 apex = vec3_add(base, vec3(R * 0.15f * (props3_hash01(seed, 3) - 0.5f), H, R * 0.15f * (props3_hash01(seed, 4) - 0.5f)));
    for (int k = 0; k + 1 < RINGS; k++) {
        for (int i = 0; i < sides; i++) {
            const int j = (i + 1) % sides;
            const Vec3 q[4] = { ring[k][i], ring[k][j], ring[k + 1][j], ring[k + 1][i] };
            props3i_face(&p, q, 4, &inside, rock, r->pattern);
        }
    }
    for (int i = 0; i < sides; i++) {
        const Vec3 tri[3] = { ring[RINGS - 1][i], ring[RINGS - 1][(i + 1) % sides], apex };
        props3i_face(&p, tri, 3, &inside, rock, r->pattern);
    }
    for (int i = 0; i < r->pebbles; i++) {
        const float a = 2.0f * SDL_PI_F * props3_hash01(seed, 30 + (Uint32)i), out = R * (1.1f + 0.3f * props3_hash01(seed, 40 + (Uint32)i));
        const float pr = r->size * (0.05f + 0.05f * props3_hash01(seed, 50 + (Uint32)i));
        const Vec3 at = vec3_add(base, vec3(SDL_cosf(a) * out, pr * 0.3f, SDL_sinf(a) * out));
        props3i_gem(&p, at, vec3(0.3f * props3_hash01(seed, 60 + (Uint32)i), 1, 0.2f), pr, pr * 0.8f, pr * 0.3f, 5, pebble, r->pattern);
    }
    props3i_skin_end(&sk);
    depth3_set_detail(d, 0, 0.0f);
}
