/* =============================================================================
 * render3d/flora3d_species.c: the flora's own trees, near and mid (see
 * render3d/flora3d.h and flora3d_mesh.c)
 *
 * Three temperate trees drawn as flat-shaded faces into a pass (a
 * collecting one: each becomes a retained mesh once, at flora3_init):
 *   BROADLEAF  a trunk with a flared foot splitting into limbs and branches,
 *              each ending in a clump of leaves, more clumps filling the
 *              crown: an irregular round silhouette with gaps;
 *   CONIFER    a straight tapering trunk and whorls of drooping branches,
 *              each a strip narrowing to its tip, over a dark core cone,
 *              shorter towards the top: a spruce's spiky layered spire;
 *   BIRCH      a slender white trunk banded with dark bark, thin rising
 *              branches and small light clumps in a narrow crown.
 * The MID level of each is the SAME tree from the same seed with fewer
 * pieces (fewer clumps, whorls as cones), so the two match where one
 * dissolves into the other. Every clump's place, size and shade comes from
 * props3_hash01(seed, k): the same seed, the same tree.
 *
 * Drawing only: faces go through depth3_polygon, a few corners on the
 * stack; nothing is kept. The trunks reach a metre into the ground, so a
 * tree on a slope never shows a gap under its foot.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"   /* props3_hash01 */

enum { MAX_SIDES = 8 };
static const float ROOTS = 1.0f;   /* metres the trunk goes on under the foot */
static const Vec3 UP = { 0.0f, 1.0f, 0.0f };

/* The flat face 'p' (n corners, in order) with its normal pointing away from 'inside'. */
static void face(Depth3 *d, const Vec3 *p, int n, Vec3 inside, Color c, Depth3Pattern pat)
{
    Vec3 nrm = vec3_cross(vec3_sub(p[1], p[0]), vec3_sub(p[n - 1], p[0]));
    if (vec3_length(nrm) < 1e-9f) return;   /* no area */
    nrm = vec3_normalise(nrm, UP);
    if (vec3_dot(nrm, vec3_sub(p[0], inside)) < 0.0f) nrm = vec3_scale(nrm, -1.0f);
    depth3_polygon(d, p, n, nrm, c, 0.0f, pat);
}

/* Two directions at right angles to 'axis' and each other. */
static void across(Vec3 axis, Vec3 *u, Vec3 *w)
{
    const Vec3 pole = SDL_fabsf(axis.y) < 0.9f ? UP : vec3(1.0f, 0.0f, 0.0f);
    *u = vec3_normalise(vec3_cross(axis, pole), vec3(1.0f, 0.0f, 0.0f));
    *w = vec3_cross(axis, *u);
}

/* A tapering prism of 'sides' faces from radius ra round a to rb round b. */
static void segment(Depth3 *d, Vec3 a, Vec3 b, float ra, float rb, int sides, Color c)
{
    Vec3 u, w;
    across(vec3_normalise(vec3_sub(b, a), UP), &u, &w);
    const Vec3 mid = vec3_lerp(a, b, 0.5f);
    for (int s = 0; s < sides; s++) {
        const float a0 = 2.0f * SDL_PI_F * (float)s / (float)sides, a1 = 2.0f * SDL_PI_F * (float)(s + 1) / (float)sides;
        const Vec3 o0 = vec3_add(vec3_scale(u, SDL_cosf(a0)), vec3_scale(w, SDL_sinf(a0)));
        const Vec3 o1 = vec3_add(vec3_scale(u, SDL_cosf(a1)), vec3_scale(w, SDL_sinf(a1)));
        const Vec3 q[4] = { vec3_add(a, vec3_scale(o0, ra)), vec3_add(a, vec3_scale(o1, ra)), vec3_add(b, vec3_scale(o1, rb)),
                            vec3_add(b, vec3_scale(o0, rb)) };
        face(d, q, 4, mid, color_scale(c, 0.9f + 0.2f * (float)(s & 1)), DEPTH3_PATTERN_ROCK);
    }
}

/* A CLUMP of leaves round 'c', about r across: a jittered ring of 'sides'
 * corners at its widest, under it a tip, over it (when 'round') a second,
 * narrower ring and then a tip, so it is a rounded lump and not a plate;
 * lit ('top') above, dark ('under') beneath. */
static void clump(Depth3 *d, Vec3 c, float r, int sides, Color top, Color under, Uint32 seed, Uint32 k)
{
    Vec3 ring[MAX_SIDES], upper[MAX_SIDES];
    const bool round = sides >= 6;
    sides = SDL_clamp(sides, 3, MAX_SIDES);
    const float turn = props3_hash01(seed, k) * 6.283f, squash = 0.8f + 0.35f * props3_hash01(seed, k + 30u);
    for (int s = 0; s < sides; s++) {
        const float a = turn + 2.0f * SDL_PI_F * (float)s / (float)sides, a2 = a + SDL_PI_F / (float)sides;
        const float rr = r * (0.75f + 0.4f * props3_hash01(seed, k + 1u + (Uint32)s));
        const float y = r * 0.2f * (props3_hash01(seed, k + 11u + (Uint32)s) - 0.5f);
        ring[s] = vec3_add(c, vec3(SDL_cosf(a) * rr, y, SDL_sinf(a) * rr));
        upper[s] = vec3_add(c, vec3(SDL_cosf(a2) * rr * 0.68f, r * 0.5f * squash, SDL_sinf(a2) * rr * 0.68f));
    }
    const Vec3 tip = vec3_add(c, vec3(0.0f, r * (round ? 0.85f : 0.6f) * squash, 0.0f));
    const Vec3 foot = vec3_sub(c, vec3(0.0f, r * 0.5f, 0.0f));
    for (int s = 0; s < sides; s++) {
        const int n = (s + 1) % sides;
        const Vec3 down_tri[3] = { foot, ring[n], ring[s] };
        face(d, down_tri, 3, c, under, DEPTH3_PATTERN_PLAIN);
        const Color lit = color_scale(top, 0.9f + 0.2f * props3_hash01(seed, k + 40u + (Uint32)s));
        if (!round) {
            const Vec3 up_tri[3] = { tip, ring[s], ring[n] };
            face(d, up_tri, 3, c, lit, DEPTH3_PATTERN_PLAIN);
            continue;
        }
        const Vec3 band_a[3] = { ring[s], ring[n], upper[s] }, band_b[3] = { upper[s], ring[n], upper[n] };   /* the sides */
        const Vec3 cap[3] = { tip, upper[s], upper[n] };
        face(d, band_a, 3, c, color_scale(lit, 0.85f), DEPTH3_PATTERN_PLAIN);
        face(d, band_b, 3, c, color_scale(lit, 0.92f), DEPTH3_PATTERN_PLAIN);
        face(d, cap, 3, c, color_scale(lit, 1.08f), DEPTH3_PATTERN_PLAIN);
    }
}

/* A shade of 'c' for piece k of a tree: a little lighter or darker. */
static Color shade(Color c, Uint32 seed, Uint32 k)
{
    return color_scale(c, 0.85f + 0.3f * props3_hash01(seed, k));
}

/* The way at 'angle' round the up axis, rising 'rise' (a share of up). */
static Vec3 heading(float angle, float rise)
{
    return vec3_normalise(vec3(SDL_cosf(angle), rise, SDL_sinf(angle)), UP);
}

/* ---- Broadleaf ---------------------------------------------------------------------- */

static void broadleaf(Depth3 *d, float h, Uint32 seed, bool low)
{
    static const Color BARK = { 0.30f, 0.25f, 0.20f, 1.0f }, LEAF = { 0.20f, 0.34f, 0.10f, 1.0f }, UNDER = { 0.08f, 0.15f, 0.05f, 1.0f };
    const int sides = low ? 4 : 7, limbs = low ? 3 : 4;
    const float r0 = h * 0.03f;
    const Vec3 fork = vec3(h * 0.03f * (props3_hash01(seed, 1) - 0.5f), h * 0.36f, h * 0.03f * (props3_hash01(seed, 2) - 0.5f));
    segment(d, vec3(0.0f, -ROOTS, 0.0f), vec3(0.0f, h * 0.04f, 0.0f), r0 * 1.5f, r0 * 1.15f, sides, BARK);   /* the flared foot */
    segment(d, vec3(0.0f, h * 0.04f, 0.0f), fork, r0 * 1.15f, r0 * 0.8f, sides, BARK);
    const Vec3 crown = vec3(fork.x, h * 0.64f, fork.z);
    const float spread = h * 0.34f;
    for (int i = 0; i < limbs; i++) {
        const float a = 2.0f * SDL_PI_F * ((float)i + 0.35f * props3_hash01(seed, 10u + (Uint32)i)) / (float)limbs;
        const Vec3 end = vec3_add(fork, vec3_scale(heading(a, 1.1f), h * 0.3f));
        segment(d, fork, end, r0 * 0.6f, r0 * 0.3f, low ? 3 : 5, BARK);
        clump(d, end, h * (low ? 0.19f : 0.15f), low ? 5 : 7, shade(LEAF, seed, 20u + (Uint32)i), UNDER, seed, 100u + (Uint32)i * 40u);
        for (int b = 0; b < (low ? 0 : 2); b++) {   /* two branches off each limb's end, each under a clump */
            const float ab = a + (b == 0 ? -0.7f : 0.7f) * (0.6f + 0.6f * props3_hash01(seed, 30u + (Uint32)(i * 2 + b)));
            const Vec3 tip = vec3_add(end, vec3_scale(heading(ab, 0.9f), h * 0.17f));
            segment(d, end, tip, r0 * 0.28f, r0 * 0.12f, 3, BARK);
            clump(d, tip, h * 0.12f, 6, shade(LEAF, seed, 40u + (Uint32)(i * 2 + b)), UNDER, seed, 300u + (Uint32)(i * 2 + b) * 40u);
        }
    }
    const int fill = low ? 5 : 10;   /* clumps filling the crown, inside an egg round its middle */
    for (int k = 0; k < fill; k++) {
        const float a = 6.283f * props3_hash01(seed, 60u + (Uint32)k), out = SDL_sqrtf(props3_hash01(seed, 70u + (Uint32)k));
        const float y = (props3_hash01(seed, 80u + (Uint32)k) - 0.35f) * h * 0.36f;
        const Vec3 c = vec3_add(crown, vec3(SDL_cosf(a) * spread * out * 0.75f, y, SDL_sinf(a) * spread * out * 0.75f));
        clump(d, c, h * (low ? 0.19f : 0.12f), low ? 5 : 6, shade(LEAF, seed, 90u + (Uint32)k), UNDER, seed, 600u + (Uint32)k * 40u);
    }
    clump(d, vec3_add(crown, vec3(0.0f, h * 0.2f, 0.0f)), h * 0.16f, low ? 5 : 7, color_scale(LEAF, 1.15f), UNDER, seed, 1200u);
}

/* ---- Conifer ------------------------------------------------------------------------- */

/* A BRANCH of needles: a strip from 'base' out along 'angle', drooping, 'len'
 * long and 'width' at its widest, raised a little along its middle (two
 * faces a step, so it catches the light as a ridge), its colour from
 * 'root' to 'tip'. */
static void frond(Depth3 *d, Vec3 base, float angle, float len, float width, float droop, Color root, Color tip)
{
    enum { STEPS = 3 };
    const Vec3 out = vec3(SDL_cosf(angle), 0.0f, SDL_sinf(angle)), side = vec3(-SDL_sinf(angle), 0.0f, SDL_cosf(angle));
    Vec3 l[STEPS + 1], m[STEPS + 1], r[STEPS + 1];
    for (int k = 0; k <= STEPS; k++) {
        const float t = (float)k / (float)STEPS;
        const float w = width * (t < 0.3f ? 0.45f + 1.8f * t : (1.0f - t) / 0.7f);
        const Vec3 c = vec3_add(base, vec3_add(vec3_scale(out, len * t), vec3(0.0f, -droop * len * t * t, 0.0f)));
        m[k] = vec3_add(c, vec3(0.0f, w * 0.3f, 0.0f));
        l[k] = vec3_add(c, vec3_scale(side, w));
        r[k] = vec3_sub(c, vec3_scale(side, w));
    }
    for (int k = 0; k < STEPS; k++) {
        const float t = ((float)k + 0.5f) / (float)STEPS;
        const Color col = { root.r + (tip.r - root.r) * t, root.g + (tip.g - root.g) * t, root.b + (tip.b - root.b) * t, 1.0f };
        const Vec3 under = vec3_sub(m[k], vec3(0.0f, 1.0f, 0.0f));
        const Vec3 a[4] = { l[k], m[k], m[k + 1], l[k + 1] }, b[4] = { m[k], r[k], r[k + 1], m[k + 1] };
        face(d, a, k + 1 == STEPS ? 3 : 4, under, col, DEPTH3_PATTERN_PLAIN);
        face(d, b, k + 1 == STEPS ? 3 : 4, under, color_scale(col, 0.88f), DEPTH3_PATTERN_PLAIN);
    }
}

/* A TIER as one cone (the MID level's whorl): a ring of 'sides' at 'y' less
 * a drop, a tip above. */
static void tier(Depth3 *d, float y, float radius, float rise, int sides, Color top, Color under, float turn)
{
    Vec3 ring[MAX_SIDES];
    for (int s = 0; s < sides; s++) {
        const float a = turn + 2.0f * SDL_PI_F * (float)s / (float)sides;
        ring[s] = vec3(SDL_cosf(a) * radius, y - radius * 0.35f, SDL_sinf(a) * radius);
    }
    const Vec3 tip = vec3(0.0f, y + rise, 0.0f), foot = vec3(0.0f, y - radius * 0.2f, 0.0f), mid = vec3(0.0f, y, 0.0f);
    for (int s = 0; s < sides; s++) {
        const Vec3 u[3] = { tip, ring[s], ring[(s + 1) % sides] }, w[3] = { foot, ring[(s + 1) % sides], ring[s] };
        face(d, u, 3, mid, color_scale(top, 0.92f + 0.16f * (float)(s & 1)), DEPTH3_PATTERN_PLAIN);
        face(d, w, 3, mid, under, DEPTH3_PATTERN_PLAIN);
    }
}

static void conifer(Depth3 *d, float h, Uint32 seed, bool low)
{
    static const Color BARK = { 0.28f, 0.20f, 0.15f, 1.0f }, NEEDLE = { 0.05f, 0.15f, 0.08f, 1.0f }, TIP = { 0.13f, 0.29f, 0.14f, 1.0f };
    static const Color CORE = { 0.03f, 0.08f, 0.04f, 1.0f };
    const float r0 = h * 0.018f;
    segment(d, vec3(0.0f, -ROOTS, 0.0f), vec3(0.0f, h * 0.5f, 0.0f), r0 * 1.2f, r0 * 0.7f, low ? 4 : 6, BARK);
    segment(d, vec3(0.0f, h * 0.5f, 0.0f), vec3(0.0f, h, 0.0f), r0 * 0.7f, r0 * 0.1f, low ? 3 : 5, BARK);
    const int whorls = low ? 5 : 13;
    for (int i = 0; i < whorls; i++) {
        const float f = (float)i / (float)(whorls - 1), y = h * (0.14f + 0.78f * f);
        const float len = h * 0.27f * SDL_powf(1.0f - f * 0.92f, 0.9f) + 0.2f;
        if (low) {
            tier(d, y, len, len * 1.1f, 6, shade(TIP, seed, 10u + (Uint32)i), CORE, 0.5f * (float)i);
            continue;
        }
        const int n = 7 + (i & 1);
        for (int b = 0; b < n; b++) {
            const float a = 2.0f * SDL_PI_F * ((float)b + 0.4f * props3_hash01(seed, 20u + (Uint32)(i * 9 + b))) / (float)n + 0.45f * (float)i;
            const float l = len * (0.8f + 0.35f * props3_hash01(seed, 200u + (Uint32)(i * 9 + b)));
            frond(d, vec3(0.0f, y, 0.0f), a, l, l * 0.3f, 0.35f + 0.25f * props3_hash01(seed, 400u + (Uint32)(i * 9 + b)),
                  shade(NEEDLE, seed, 600u + (Uint32)i), shade(TIP, seed, 700u + (Uint32)(i * 9 + b)));
        }
    }
    if (!low) tier(d, h * 0.2f, h * 0.1f, h * 0.78f, 6, CORE, CORE, 0.0f);   /* a dark core: no sky through the middle */
}

/* ---- Birch --------------------------------------------------------------------------- */

static void birch(Depth3 *d, float h, Uint32 seed, bool low)
{
    static const Color WHITE = { 0.74f, 0.73f, 0.69f, 1.0f }, DARK = { 0.16f, 0.14f, 0.13f, 1.0f };
    static const Color LEAF = { 0.33f, 0.47f, 0.14f, 1.0f }, UNDER = { 0.12f, 0.20f, 0.06f, 1.0f };
    const int bands = low ? 3 : 9;
    const float r0 = h * 0.016f, lean = h * 0.05f * (props3_hash01(seed, 1) - 0.5f);
    Vec3 at = vec3(0.0f, -ROOTS, 0.0f);
    for (int k = 0; k < bands; k++) {   /* the trunk in lengths of white bark, most with a thin dark band */
        const float f = (float)(k + 1) / (float)bands, rk = r0 * (1.0f - 0.65f * ((float)k / (float)bands)), rf = r0 * (1.0f - 0.65f * f);
        const Vec3 next = vec3(lean * f * f, h * 0.9f * f, lean * 0.5f * f * f);
        const bool band = !low && k > 0 && props3_hash01(seed, 10u + (Uint32)k) < 0.6f;
        const Vec3 mark = vec3_lerp(at, next, 0.88f);
        segment(d, at, band ? mark : next, rk, band ? rf * 1.02f : rf, low ? 4 : 6, WHITE);
        if (band) segment(d, mark, next, rf * 1.05f, rf * 1.03f, 6, DARK);
        at = next;
    }
    const int branches = low ? 3 : 7;
    for (int i = 0; i < branches; i++) {
        const float f = 0.42f + 0.45f * (float)i / (float)branches, a = 2.4f * (float)i + props3_hash01(seed, 30u + (Uint32)i);
        const Vec3 from = vec3(lean * f * f, h * 0.9f * f, lean * 0.5f * f * f);
        const Vec3 tip = vec3_add(from, vec3_scale(heading(a, 1.7f), h * 0.2f));
        if (!low) segment(d, from, tip, r0 * 0.3f, r0 * 0.1f, 3, WHITE);
        clump(d, tip, h * (low ? 0.11f : 0.075f), low ? 5 : 6, shade(LEAF, seed, 40u + (Uint32)i), UNDER, seed, 100u + (Uint32)i * 40u);
    }
    const int fill = low ? 3 : 10;
    for (int k = 0; k < fill; k++) {
        const float a = 6.283f * props3_hash01(seed, 60u + (Uint32)k), out = SDL_sqrtf(props3_hash01(seed, 70u + (Uint32)k));
        const float y = h * (0.5f + 0.42f * props3_hash01(seed, 80u + (Uint32)k));
        const Vec3 c = vec3(lean * 0.6f + SDL_cosf(a) * h * 0.15f * out, y, SDL_sinf(a) * h * 0.15f * out);
        clump(d, c, h * (low ? 0.11f : 0.08f), low ? 5 : 6, shade(LEAF, seed, 90u + (Uint32)k), UNDER, seed, 600u + (Uint32)k * 40u);
    }
}

void flora3i_species(Depth3 *d, Flora3Kind kind, float height, Uint32 seed, bool low)
{
    switch (kind) {
    case FLORA3_CONIFER: conifer(d, height, seed, low); break;
    case FLORA3_BIRCH:   birch(d, height, seed, low); break;
    default:             broadleaf(d, height, seed, low); break;
    }
}
