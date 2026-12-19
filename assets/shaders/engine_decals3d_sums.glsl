// =============================================================================
// assets/shaders/engine_decals3d_sums.glsl: a decal's sums, on the GPU and in
// C (render3d/depth3d_decals.h)
//
// Included by engine_decals3d.glsl (the lit pass's pixels), AND compiled as C
// by the engine (src/render3d/depth3d_decals_sums.c) and its test, so where a
// point falls in a decal's box, how a decal fades with the surface's angle,
// its depth and its life, and the SHAPE of each profile are the very same sums
// on both sides. It is therefore written in the part of GLSL that is also C:
// floats with an 'f', no swizzles, no vector arithmetic, no 'inout', functions
// of plain arguments that return a value, conversions through the DC3_ macros
// below (GLSL's float(u) is not C). The C side defines its own macros and
// GLSL's built-ins first.
//
// THE BOX. A decal is a box in the world: a centre, three axes at right
// angles (u and v across the picture, n out of the surface it lies on) and a
// half size along each. A world point p is taken into the box's own units by
// three rows (dc3_project): (axis / half size, -axis . centre / half size),
// so the box is -1..1 on each of u, v and w; outside that, the decal leaves
// the point alone. (u, v) is the place in the picture; w how far in front
// of or behind the surface the point lies.
//
// THE FADES (each 0..1, multiplied):
//   - ANGLE (dc3_angle_fade): the surface's normal against the decal's n. A
//     face turned away by more than the decal's angle (its cosine 'gone') takes
//     none of it, so a mark on a floor does not smear down the side of a step
//     it only grazes, and a thin wall's far side is never marked;
//   - DEPTH (dc3_depth_fade): gone softly over the box's last 40 % in w, so a
//     surface just inside the box's reach is not cut with a hard line;
//   - LIFE (dc3_life): full until its last 'fade' seconds, then gone smoothly
//     at 'life' (0: it lasts until it is replaced);
//   - GROW (dc3_grow): a spreading mark (a pool) starts at 30 % of its size
//     and reaches the whole over 'grow' seconds, quickly at first.
//
// THE PROFILES: a shape worked out per pixel from (u, v), the profile's own
// number 'param' and a SEED (two splats with two seeds differ), with no
// picture file. Each returns its COVER (dc3_cover: 0..1, the edge smoothed
// over 'aa', a pixel's width in the picture's units) and its TONE (dc3_tone:
// the decal's colour is multiplied by it: a bullet hole's black core, a
// splat's mottling). The random numbers are HASHES of the seed (PCG's output
// function, as engine_particles3d.glsl: exact 32-bit integer sums, the same
// on every GPU and in C).
// =============================================================================

#ifndef DC3_UINT
#define DC3_UINT uint
#define DC3_INT int
#define DC3_FLOAT(x) float(x)
#define DC3_TO_INT(x) int(x)
#define DC3_TO_UINT(x) uint(x)
#endif

// The profiles (Depth3DecalProfile in render3d/depth3d_decals.h), as floats.
#define DC3_SPLAT  0.0f
#define DC3_POOL   1.0f
#define DC3_SCORCH 2.0f
#define DC3_HOLE   3.0f
#define DC3_CRACKS 4.0f
#define DC3_RING   5.0f
#define DC3_GLYPH  6.0f
#define DC3_SQUARE 7.0f

#define DC3_TWO_PI 6.28318531f
#define DC3_ANGLE_BAND 0.25f   // the angle fade's width, in cosine, above its 'gone'

// ---- Numbers from a seed ------------------------------------------------------

// PCG's output function: a well-mixed 32-bit number from 'v'.
DC3_UINT dc3_pcg(DC3_UINT v)
{
    DC3_UINT state = v * 747796405u + 2891336453u;
    DC3_UINT word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Number 'k' of seed 'seed'.
DC3_UINT dc3_hash(DC3_UINT seed, DC3_UINT k)
{
    return dc3_pcg(seed ^ dc3_pcg(k + 0x9E3779B9u));
}

// A number from 0 up to (not including) 1, from the top 24 bits of 'h' (a float holds 24 exactly).
float dc3_unit(DC3_UINT h)
{
    return DC3_FLOAT(h >> 8u) * (1.0f / 16777216.0f);
}

// 0..1 at the whole-number corner (x, y) of seed 'seed'.
float dc3_corner(DC3_INT x, DC3_INT y, DC3_UINT seed)
{
    return dc3_unit(dc3_hash(seed, (DC3_TO_UINT(x) * 73856093u) ^ (DC3_TO_UINT(y) * 19349663u)));
}

// x clamped to 0..1, then eased (3 x^2 - 2 x^3): smooth at both ends.
float dc3_ease(float x)
{
    float t = clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// SMOOTH VALUE NOISE: the corners' numbers blended across each square, 0..1.
float dc3_noise(float x, float y, DC3_UINT seed)
{
    float fx = floor(x);
    float fy = floor(y);
    DC3_INT ix = DC3_TO_INT(fx);
    DC3_INT iy = DC3_TO_INT(fy);
    float tx = dc3_ease(x - fx);
    float ty = dc3_ease(y - fy);
    float a = dc3_corner(ix, iy, seed);
    float b = dc3_corner(ix + 1, iy, seed);
    float c = dc3_corner(ix, iy + 1, seed);
    float d = dc3_corner(ix + 1, iy + 1, seed);
    float low = a + (b - a) * tx;
    float high = c + (d - c) * tx;
    return low + (high - low) * ty;
}

// The noise round a circle: read at the point's DIRECTION from the middle
// ('du', 'dv', length 1) times 'k', so it has no seam where the angle wraps.
// -1..1, mostly near 0.
float dc3_round_noise(float du, float dv, float k, DC3_UINT seed)
{
    return dc3_noise(du * k + 17.0f, dv * k + 5.0f, seed) * 2.0f - 1.0f;
}

// An edge: 1 inside ('sd' > 0, the signed distance in the picture's units),
// 0 outside, a straight ramp over one pixel ('aa' wide) where it crosses.
float dc3_edge(float sd, float aa)
{
    return clamp(sd / (2.0f * max(aa, 1e-4f)) + 0.5f, 0.0f, 1.0f);
}

// ---- The box and the fades ---------------------------------------------------

// One of the box's coordinates of the world point (px, py, pz): a row
// (rx, ry, rz, rw) = (axis / half size, -axis . centre / half size).
float dc3_project(float px, float py, float pz, float rx, float ry, float rz, float rw)
{
    return rx * px + ry * py + rz * pz + rw;
}

// How much of the decal a surface takes by its angle: 'facing' the cosine
// between its normal and the decal's n; none at or below 'gone', all of it
// DC3_ANGLE_BAND above.
float dc3_angle_fade(float facing, float gone)
{
    return dc3_ease((facing - gone) / DC3_ANGLE_BAND);
}

// How much at depth 'w' (-1..1 through the box): all of it within 0.6, none at the box's ends.
float dc3_depth_fade(float w)
{
    return 1.0f - dc3_ease((abs(w) - 0.6f) / 0.4f);
}

// How much is left at 'age' seconds of a decal that lasts 'life' seconds
// (0 or less: for ever), fading over its last 'fade' (0: gone at once).
float dc3_life(float age, float life, float fade)
{
    if (age < 0.0f) return 0.0f;
    if (life <= 0.0f) return 1.0f;
    if (age >= life) return 0.0f;
    if (fade <= 0.0f) return 1.0f;
    return dc3_ease((life - age) / fade);
}

// Its size at 'age' over its whole (0.3 .. 1), reached over 'grow' seconds (0: whole at once).
float dc3_grow(float age, float grow)
{
    if (grow <= 0.0f) return 1.0f;
    float t = clamp(age / grow, 0.0f, 1.0f);
    float left = 1.0f - t;
    return 0.3f + 0.7f * (1.0f - left * left);
}

// ---- The profiles -------------------------------------------------------------

// A crack: a line from (ox, oy) along (ca, sa) (length 1), 'len' long,
// 'width' wide at its root and thinning to its tip, wandering a little
// (seed 'seed'). Its cover at (u, v).
float dc3_crack(float u, float v, float ox, float oy, float ca, float sa, float len, float width, DC3_UINT seed, float aa)
{
    float px = u - ox;
    float py = v - oy;
    float along = px * ca + py * sa;
    if (along < 0.0f || along > len) return 0.0f;
    float across = py * ca - px * sa;
    across += 0.06f * (dc3_noise(along * 7.0f, 0.5f, seed) * 2.0f - 1.0f) * min(along * 4.0f, 1.0f);
    float w = width * (1.0f - along / len) + 0.003f;
    return dc3_edge(w - abs(across), aa);
}

// SPLAT: a blob with lobes and a ragged rim ('param' 0..1, 0: 0.6), and
// droplets thrown round it, smaller the farther out.
float dc3_splat(float u, float v, float param, DC3_UINT seed, float aa)
{
    float ragged = param > 0.0f ? min(param, 1.0f) : 0.6f;
    float r = sqrt(u * u + v * v);
    float du = u / max(r, 1e-5f);
    float dv = v / max(r, 1e-5f);
    float rim = 0.52f + ragged * (0.2f * dc3_round_noise(du, dv, 1.7f, seed) + 0.07f * dc3_round_noise(du, dv, 6.0f, seed + 7u));
    float cover = dc3_edge(rim - r, aa);
    for (int i = 0; i < 9; i++) {
        DC3_UINT h = dc3_hash(seed, DC3_TO_UINT(i) + 101u);
        float angle = dc3_unit(h) * DC3_TWO_PI;
        float dist = 0.45f + 0.5f * dc3_unit(dc3_pcg(h));
        float size = (0.02f + 0.07f * dc3_unit(dc3_pcg(h + 1u))) * (1.15f - dist);
        float x = u - cos(angle) * dist;
        float y = v - sin(angle) * dist;
        cover = max(cover, dc3_edge(size - sqrt(x * x + y * y), aa));
    }
    return cover;
}

// POOL: a smooth round pool with a few broad lobes ('param' 0..1, 0: 0.5).
float dc3_pool(float u, float v, float param, DC3_UINT seed, float aa)
{
    float lobes = param > 0.0f ? min(param, 1.0f) : 0.5f;
    float r = sqrt(u * u + v * v);
    float rim = 0.74f + 0.2f * lobes * dc3_round_noise(u / max(r, 1e-5f), v / max(r, 1e-5f), 1.2f, seed);
    return dc3_edge(rim - r, aa + 0.015f);
}

// SCORCH: a soft dark heart thinning out to a ragged rim ('param' 0..1, 0:
// 0.7), mottled with soot.
float dc3_scorch(float u, float v, float param, DC3_UINT seed)
{
    float ragged = param > 0.0f ? min(param, 1.0f) : 0.7f;
    float r = sqrt(u * u + v * v);
    float rim = 0.8f + 0.18f * ragged * dc3_round_noise(u / max(r, 1e-5f), v / max(r, 1e-5f), 2.2f, seed);
    float heart = clamp(1.0f - r / rim, 0.0f, 1.0f);
    float soot = 0.7f + 0.6f * dc3_noise(u * 4.0f + 5.0f, v * 4.0f + 1.0f, seed + 3u);
    return clamp(heart * 1.5f * soot, 0.0f, 1.0f);
}

// The cracks of a HOLE or of CRACKS: 'count' of them (at most 8) from the
// middle, 'reach' long at most; with 'branches' each splits once.
float dc3_cracks(float u, float v, float count, float reach, float width, bool branches, DC3_UINT seed, float aa)
{
    float cover = 0.0f;
    for (int i = 0; i < 8; i++) {
        if (DC3_FLOAT(i) >= count) break;
        DC3_UINT h = dc3_hash(seed, DC3_TO_UINT(i) + 201u);
        float angle = (DC3_FLOAT(i) + 0.7f * dc3_unit(h)) * DC3_TWO_PI / count;
        float len = reach * (0.55f + 0.45f * dc3_unit(dc3_pcg(h)));
        float ca = cos(angle);
        float sa = sin(angle);
        cover = max(cover, dc3_crack(u, v, 0.0f, 0.0f, ca, sa, len, width, h, aa));
        if (branches) {
            float at = len * (0.3f + 0.3f * dc3_unit(dc3_pcg(h + 2u)));
            float turn = dc3_unit(dc3_pcg(h + 3u)) < 0.5f ? 0.55f : -0.55f;
            cover = max(cover, dc3_crack(u, v, ca * at, sa * at, cos(angle + turn), sin(angle + turn), len * 0.45f,
                                         width * 0.6f, h + 9u, aa));
        }
    }
    return cover;
}

// HOLE: a bullet's mark: a dark round core, a chipped ring round it and short
// cracks ('param' their count, 0: 5).
float dc3_hole(float u, float v, float param, DC3_UINT seed, float aa)
{
    float r = sqrt(u * u + v * v);
    float du = u / max(r, 1e-5f);
    float dv = v / max(r, 1e-5f);
    float core = dc3_edge(0.17f + 0.03f * dc3_round_noise(du, dv, 5.0f, seed) - r, aa);
    float ring = 0.55f * dc3_edge(0.36f + 0.1f * dc3_round_noise(du, dv, 3.0f, seed + 1u) - r, aa);
    float cracks = dc3_cracks(u, v, param > 0.0f ? min(param, 8.0f) : 5.0f, 0.95f, 0.035f, false, seed + 2u, aa);
    return max(core, max(ring, 0.9f * cracks));
}

// The signed distance (in the picture's units, > 0 inside) of glyph 'which':
// 0 an ARROW pointing along +v, 1 a CROSS, 2 a WARNING triangle with its
// mark, 3 NO WAY (a ring with a bar).
float dc3_glyph_sd(float u, float v, float which)
{
    float au = abs(u);
    if (which < 0.5f) {   // an arrow: a shaft and a head
        float shaft = min(0.14f - au, min(v + 0.85f, 0.2f - v));
        float head = min(v - 0.15f, (au * -0.75f + (v - 0.9f) * -0.55f) / 0.9301f);
        return max(shaft, head);
    }
    if (which < 1.5f) {   // a cross: two bars at 45 degrees
        float a = (u + v) * 0.70710678f;
        float b = (v - u) * 0.70710678f;
        float one = min(0.13f - abs(b), 0.85f - abs(a));
        float two = min(0.13f - abs(a), 0.85f - abs(b));
        return max(one, two);
    }
    if (which < 2.5f) {   // a warning: a triangle's outline, and a bar and a dot inside it
        float outer = min(v + 0.7f, (au * -1.55f + (v - 0.85f) * -0.9f) / 1.7923f);
        float outline = min(outer, 0.14f - outer);
        float bar = min(0.07f - au, min(v + 0.12f, 0.4f - v));
        float dy = v + 0.36f;
        float spot = 0.08f - sqrt(u * u + dy * dy);
        return max(outline, max(bar, spot));
    }
    float r = sqrt(u * u + v * v);   // no way: a ring and a bar across it
    float ring = 0.1f - abs(r - 0.75f);
    float across = min(0.12f - abs(v), 0.55f - au);
    return max(ring, across);
}

// GLYPH: a stencilled sign ('param' picks it: dc3_glyph_sd), its edge a
// little rough, as sprayed paint is.
float dc3_glyph(float u, float v, float param, DC3_UINT seed, float aa)
{
    float which = floor(param + 0.5f);
    which = which - 4.0f * floor(which / 4.0f);
    float rough = 0.025f * (dc3_noise(u * 9.0f, v * 9.0f, seed) * 2.0f - 1.0f);
    return dc3_edge(dc3_glyph_sd(u, v, which) + rough, aa + 0.008f);
}

// How much of the decal covers (u, v) (each -1..1 across the box), 0..1.
float dc3_cover(float profile, float u, float v, float param, DC3_UINT seed, float aa)
{
    if (profile < DC3_SPLAT + 0.5f) return dc3_splat(u, v, param, seed, aa);
    if (profile < DC3_POOL + 0.5f) return dc3_pool(u, v, param, seed, aa);
    if (profile < DC3_SCORCH + 0.5f) return dc3_scorch(u, v, param, seed);
    if (profile < DC3_HOLE + 0.5f) return dc3_hole(u, v, param, seed, aa);
    if (profile < DC3_CRACKS + 0.5f) {   // cracks that branch, a small pit where they start
        float count = param > 0.0f ? min(param, 8.0f) : 6.0f;
        float pit = dc3_edge(0.06f - sqrt(u * u + v * v), aa);
        return max(pit, dc3_cracks(u, v, count, 1.0f, 0.03f, true, seed, aa));
    }
    if (profile < DC3_RING + 0.5f) {     // a ring 'param' of the box's half width thick (0: 0.15)
        float thick = param > 0.0f ? clamp(param, 0.02f, 0.5f) : 0.15f;
        float mid = 1.0f - thick * 0.5f - 2.0f * aa;
        return dc3_edge(thick * 0.5f - abs(sqrt(u * u + v * v) - mid), aa);
    }
    if (profile < DC3_GLYPH + 0.5f) return dc3_glyph(u, v, param, seed, aa);
    // SQUARE: the whole box, its edge softened over 'param' of it (0: a pixel)
    float sd = 1.0f - max(abs(u), abs(v));
    return clamp(sd / max(param, 2.0f * aa), 0.0f, 1.0f);
}

// What the decal's colour is multiplied by at (u, v): a splat's mottling, a
// pool darker where it is deep, a hole's black core; 1 for the rest.
float dc3_tone(float profile, float u, float v, DC3_UINT seed)
{
    float r = sqrt(u * u + v * v);
    if (profile < DC3_SPLAT + 0.5f) return 0.85f + 0.3f * (dc3_noise(u * 6.0f, v * 6.0f, seed + 5u) - 0.5f);
    if (profile < DC3_POOL + 0.5f) return 0.75f + 0.25f * clamp(r / 0.75f, 0.0f, 1.0f);
    if (profile > DC3_HOLE - 0.5f && profile < DC3_HOLE + 0.5f) return 0.15f + 0.85f * dc3_ease((r - 0.14f) / 0.08f);
    return 1.0f;
}
