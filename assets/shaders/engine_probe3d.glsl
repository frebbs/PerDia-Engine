// =============================================================================
// assets/shaders/engine_probe3d.glsl: the irradiance probes' sums, on the GPU
// and in C (render3d/probe3d.h)
//
// Included by the bake's compute shaders (engine_probe3d_trace.comp,
// engine_probe3d_direct.comp, engine_probe3d_pass.comp) and by the lit
// pass's pixel shaders, through engine_probe3d_read.glsl (pr3_lit, below);
// AND compiled as C by the engine (src/render3d/probe3d_sums.c), so the CPU
// bake, the CPU readers (probe3_light_at, probe3_lit_at) and the headless
// tests run the very sums a shader runs.
// It is therefore written in the part of GLSL that is also C: floats with
// an 'f', no swizzles, no vector arithmetic, no 'inout', functions of plain
// arguments that return a value, conversions through the PR3_ macros below.
// The macros are GLSL's own types here; the C side defines its own first.
//
// WHAT A PROBE HOLDS. Per colour channel four numbers (a, bx, by, bz), kept
// as one vec4 (bx, by, bz, a): the light arriving at a surface facing the
// direction n is a + b.n (never below 0), in the lit pass's unit (the
// light a white surface shows: an albedo times it is the colour seen). This
// is first-order spherical harmonics with the cosine already folded in: a
// is the average light from every direction, b says which way more of it
// comes from. It is exact for light that changes linearly with direction
// (the sky's "ambient + sky_up * (0.5 + 0.5 n.y)" comes back exactly).
//
// FROM RAYS TO (a, b). A probe sends N rays d_i that see light L_i. With
// directions whose average is 0 and whose average d d^T is I / 3 (the set
// below has both exactly, up to rounding):
//     a = mean(L_i)        b = 2 mean(L_i d_i)
// because a light L(d) = l0 + l1.d arriving from every direction lights a
// surface facing n with (1/pi) * integral of L(d) max(n.d, 0) = l0 + (2/3) l1.n,
// and mean(L d) = l1 / 3.
//
// THE RAYS. Each probe draws a few BASE directions from a hash (PCG, below:
// whole-number sums, the same bits everywhere), a point in the cube [-1, 1]^3
// kept only if it is inside the unit ball, then made length 1. Each base
// direction is turned into 48 by swapping its three parts (6 orders) and
// flipping their signs (8): exact operations, and the 48 average to 0 with
// an average d d^T of exactly I / 3. Only + - * / and sqrt are used, which
// IEEE 754 rounds the same on every CPU (the GPU's division and sqrt are a
// few units in the last place coarser: the GPU bake is held to the CPU's
// within a tolerance, never bit for bit).
//
// LEAKS. Each probe also keeps how far it can see along the six axes (its
// FREE distances, capped at 1.5 probe spacings) and whether it is valid
// (not inside a solid). A probe at a corner of the point's cell counts only
// if it is valid, lies in front of the surface (not well behind its plane), and
// no wall stands between: along each axis, the point's offset from it must
// lie within its free distance that way (a ramp of PR3_FREE_RAMP metres
// softens the edge). Exact for a wall square to an axis; it can leak round
// a corner the axis rays pass beside (a door's edge).
// =============================================================================

#ifndef PR3_VEC3
#define PR3_VEC3 vec3
#define PR3_VEC4 vec4
#define PR3_UINT uint
#define PR3_MAKE3(x, y, z) vec3(x, y, z)
#define PR3_MAKE4(x, y, z, w) vec4(x, y, z, w)
#define PR3_FLOAT(u) float(u)
#define PR3_TOUINT(f) uint(f)
#define PR3_TOINT(f) int(f)
#define PR3_CTX_PARAM
#define PR3_CTX
#endif

#define PR3_SYMMETRIES 48u          // the turns of one base direction (PROBE3_SYMMETRIES)
#define PR3_FREE_RAMP 0.1f          // metres over which a corner's weight falls beyond its free distance
#define PR3_NO_HIT -1.0f            // a ray's plane number when it met nothing (it sees the sky)
#define PR3_BIG 1e30f

// ---- Numbers from a hash -----------------------------------------------------

// PCG's output function (Jarzynski and Olano, "Hash Functions for GPU
// Rendering", JCGT 9(3), 2020): a well-mixed 32-bit number from 'v'.
PR3_UINT pr3_pcg(PR3_UINT v)
{
    PR3_UINT state = v * 747796405u + 2891336453u;
    PR3_UINT word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// A number in [-1, 1) from the top 24 bits of 'h' (exact in a float).
float pr3_signed(PR3_UINT h)
{
    return PR3_FLOAT(h >> 8u) * (2.0f / 16777216.0f) - 1.0f;
}

// Base direction 'set' of probe 'probe' for the bake's 'seed': a point of the
// cube kept when inside the unit ball (at most 32 tries), made length 1.
PR3_VEC3 pr3_base_dir(PR3_UINT seed, PR3_UINT probe, PR3_UINT set)
{
    PR3_UINT h = pr3_pcg(seed ^ pr3_pcg(probe * 16u + set));
    for (int t = 0; t < 32; t++) {
        PR3_UINT hx = pr3_pcg(h);
        PR3_UINT hy = pr3_pcg(hx);
        PR3_UINT hz = pr3_pcg(hy);
        h = hz;
        float x = pr3_signed(hx);
        float y = pr3_signed(hy);
        float z = pr3_signed(hz);
        float r2 = x * x + y * y + z * z;
        if (r2 > 0.0001f && r2 <= 1.0f) {
            float inv = 1.0f / sqrt(r2);
            return PR3_MAKE3(x * inv, y * inv, z * inv);
        }
    }
    return PR3_MAKE3(0.6f, 0.48f, 0.64f);   // (never reached in practice: a 1 in 2^34 chance)
}

// Turn 's' (0 .. 47) of 'd': its parts in one of six orders, then the signs
// of the three flipped by the three bits of s % 8.
PR3_VEC3 pr3_turn(PR3_VEC3 d, PR3_UINT s)
{
    PR3_UINT order = s / 8u;
    float a = d.x;
    float b = d.y;
    float c = d.z;
    if (order == 1u) { a = d.x; b = d.z; c = d.y; }
    if (order == 2u) { a = d.y; b = d.x; c = d.z; }
    if (order == 3u) { a = d.y; b = d.z; c = d.x; }
    if (order == 4u) { a = d.z; b = d.x; c = d.y; }
    if (order == 5u) { a = d.z; b = d.y; c = d.x; }
    if ((s & 1u) != 0u) a = -a;
    if ((s & 2u) != 0u) b = -b;
    if ((s & 4u) != 0u) c = -c;
    return PR3_MAKE3(a, b, c);
}

// Ray 'ray' of probe 'probe': base direction ray / 48, turned by ray % 48.
PR3_VEC3 pr3_ray_dir(PR3_UINT seed, PR3_UINT probe, PR3_UINT ray)
{
    return pr3_turn(pr3_base_dir(seed, probe, ray / PR3_SYMMETRIES), ray % PR3_SYMMETRIES);
}

// ---- Rays against brushes ----------------------------------------------------

// One plane of a convex solid cuts the ray o + t d. 'span': x the latest
// entry so far, y the earliest exit, z the number of the plane entered by
// (-1: none yet), w 1 once the ray cannot touch the solid. 'plane': xyz its
// outward normal, w its distance (inside: n.p <= w).
PR3_VEC4 pr3_clip(PR3_VEC4 span, PR3_VEC4 plane, float index, PR3_VEC3 o, PR3_VEC3 d)
{
    float denom = plane.x * d.x + plane.y * d.y + plane.z * d.z;
    float dist = plane.x * o.x + plane.y * o.y + plane.z * o.z - plane.w;
    if (denom == 0.0f) {
        if (dist > 0.0f) span.w = 1.0f;   // alongside the plane, outside it: never in
        return span;
    }
    float t = -dist / denom;
    if (denom < 0.0f) {
        if (t > span.x) { span.x = t; span.z = index; }
    } else {
        if (t < span.y) span.y = t;
    }
    if (span.x > span.y) span.w = 1.0f;
    return span;
}

// Does the ray o + t d, 0 <= t <= tmax, pass through the box lo..hi?
float pr3_box_touch(PR3_VEC3 lo, PR3_VEC3 hi, PR3_VEC3 o, PR3_VEC3 d, float tmax)
{
    PR3_VEC4 s = PR3_MAKE4(0.0f, tmax, -1.0f, 0.0f);
    s = pr3_clip(s, PR3_MAKE4(1.0f, 0.0f, 0.0f, hi.x), 0.0f, o, d);
    s = pr3_clip(s, PR3_MAKE4(-1.0f, 0.0f, 0.0f, -lo.x), 1.0f, o, d);
    s = pr3_clip(s, PR3_MAKE4(0.0f, 1.0f, 0.0f, hi.y), 2.0f, o, d);
    s = pr3_clip(s, PR3_MAKE4(0.0f, -1.0f, 0.0f, -lo.y), 3.0f, o, d);
    s = pr3_clip(s, PR3_MAKE4(0.0f, 0.0f, 1.0f, hi.z), 4.0f, o, d);
    s = pr3_clip(s, PR3_MAKE4(0.0f, 0.0f, -1.0f, -lo.z), 5.0f, o, d);
    return s.w > 0.5f ? 0.0f : 1.0f;
}

// ---- Light at a surface --------------------------------------------------------

// GLSL's smoothstep written out (the same rounding in C and on the GPU).
float pr3_smooth(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// How much of a lamp's colour reaches point 'x' on a surface facing 'n',
// shadows apart: the lit pass's own rule (engine_lit3d.glsl, lamps_light):
// (1 - distance / radius)^2, times the cone's edge for a spot, times the
// facing. 'place': xyz the lamp, w its radius; 'cone': xyz the way it
// shines, w the cosine of its outer half-angle; 'cos_inner' the inner one's
// (a point lamp: -2 and -1.5, so every direction is inside).
float pr3_lamp_amount(PR3_VEC4 place, PR3_VEC4 cone, float cos_inner, PR3_VEC3 x, PR3_VEC3 n)
{
    float dx = place.x - x.x;
    float dy = place.y - x.y;
    float dz = place.z - x.z;
    float len = sqrt(dx * dx + dy * dy + dz * dz);
    float inv = 1.0f / (len > 0.0001f ? len : 0.0001f);
    dx = dx * inv;
    dy = dy * inv;
    dz = dz * inv;
    float fall = 1.0f - len / place.w;
    fall = fall < 0.0f ? 0.0f : fall;
    float spot = pr3_smooth(cone.w, cos_inner, -(dx * cone.x + dy * cone.y + dz * cone.z));
    float facing = n.x * dx + n.y * dy + n.z * dz;
    facing = facing < 0.0f ? 0.0f : facing;
    return fall * fall * spot * facing;
}

// One channel of the sky's light arriving along a ray going up by 'dy'
// (-1 .. 1): ambient + sky_up * (0.5 + 0.75 dy), never below 0. A probe in
// the open then holds exactly the lit pass's own "ambient + sky_up *
// (0.5 + 0.5 n.y)" (the 0.75 is that 0.5 divided by the 2/3 above).
float pr3_sky(float ambient, float sky_up, float dy)
{
    float v = ambient + sky_up * (0.5f + 0.75f * dy);
    return v < 0.0f ? 0.0f : v;
}

// One channel of a probe's light for a surface facing 'n': a + b.n, at least 0.
float pr3_eval(PR3_VEC4 c, PR3_VEC3 n)
{
    float v = c.w + c.x * n.x + c.y * n.y + c.z * n.z;
    return v < 0.0f ? 0.0f : v;
}

// ---- The level's rows (PR3_SCENE) ------------------------------------------------
// Whoever includes this file with PR3_SCENE defined gives the fetches
//   pr3_plane_row(PR3_CTX row)   three rows a face plane: (normal, dist),
//                                (albedo rgb, brush), (glow rgb, 0)
//   pr3_box_row(PR3_CTX row)     two rows a brush: (lo, first plane), (hi, planes)
//   pr3_lamp_row(PR3_CTX row)    three rows a lamp: (place, radius),
//                                (colour rgb, cos_inner), (axis, cos_outer)
// (render3d/probe3d_internal.h, Probe3Scene: the same rows in C).
#ifdef PR3_SCENE

// The ray o + t d against brush 'k': the span after its box and all its
// planes (pr3_clip; w 1: it misses).
PR3_VEC4 pr3_brush_span(PR3_CTX_PARAM int k, PR3_VEC3 o, PR3_VEC3 d, float tmax)
{
    PR3_VEC4 lo = pr3_box_row(PR3_CTX PR3_TOUINT(k * 2));
    PR3_VEC4 hi = pr3_box_row(PR3_CTX PR3_TOUINT(k * 2 + 1));
    PR3_VEC4 span = PR3_MAKE4(-PR3_BIG, tmax, -1.0f, 1.0f);
    if (pr3_box_touch(PR3_MAKE3(lo.x, lo.y, lo.z), PR3_MAKE3(hi.x, hi.y, hi.z), o, d, tmax) < 0.5f) return span;
    span.w = 0.0f;
    int first = PR3_TOINT(lo.w);
    int count = PR3_TOINT(hi.w);
    for (int p = first; p < first + count; p++) {
        span = pr3_clip(span, pr3_plane_row(PR3_CTX PR3_TOUINT(p * 3)), PR3_FLOAT(p), o, d);
        if (span.w > 0.5f) break;
    }
    return span;
}

// The nearest face the ray o + t d (d length 1, 0 <= t <= tmax) enters among
// the first 'brushes' brushes: x its distance, y its plane's number (-1:
// nothing within tmax, the ray sees the sky; -2: the ray starts inside a
// brush, met at 0).
PR3_VEC4 pr3_trace(PR3_CTX_PARAM int brushes, PR3_VEC3 o, PR3_VEC3 d, float tmax)
{
    float best = tmax;
    float plane = -1.0f;
    for (int k = 0; k < brushes; k++) {
        PR3_VEC4 s = pr3_brush_span(PR3_CTX k, o, d, best);
        if (s.w > 0.5f) continue;
        if (s.x < 0.0f) return PR3_MAKE4(0.0f, -2.0f, 0.0f, 0.0f);
        if (s.z >= 0.0f && s.x <= best) {
            best = s.x;
            plane = s.z;
        }
    }
    return PR3_MAKE4(best, plane, 0.0f, 0.0f);
}

// 1 if anything blocks o + t d for 0 <= t < tmax (a shadow ray), else 0.
float pr3_blocked(PR3_CTX_PARAM int brushes, PR3_VEC3 o, PR3_VEC3 d, float tmax)
{
    for (int k = 0; k < brushes; k++) {
        PR3_VEC4 s = pr3_brush_span(PR3_CTX k, o, d, tmax);
        if (s.w < 0.5f && s.y > 0.0f && s.x < tmax) return 1.0f;
    }
    return 0.0f;
}

// The light of one layer's sources falling straight on the face of plane
// 'plane' at 'x', before its albedo: lamps first .. first + count - 1, and
// the sun when 'sun'.w is 1 (rgb its colour, towards 'sun_dir'), each
// shadow traced from 'x' lifted 'lift' metres off the face. w: the shadow
// rays traced.
PR3_VEC4 pr3_direct(PR3_CTX_PARAM int brushes, int first, int count, PR3_VEC4 sun, PR3_VEC3 sun_dir, int plane, PR3_VEC3 x,
                    float lift)
{
    PR3_VEC4 row = pr3_plane_row(PR3_CTX PR3_TOUINT(plane * 3));
    PR3_VEC3 n = PR3_MAKE3(row.x, row.y, row.z);
    PR3_VEC3 o = PR3_MAKE3(x.x + n.x * lift, x.y + n.y * lift, x.z + n.z * lift);
    PR3_VEC4 sum = PR3_MAKE4(0.0f, 0.0f, 0.0f, 0.0f);
    float facing = n.x * sun_dir.x + n.y * sun_dir.y + n.z * sun_dir.z;
    if (sun.w > 0.5f && facing > 0.0f) {
        sum.w += 1.0f;
        if (pr3_blocked(PR3_CTX brushes, o, sun_dir, PR3_BIG) < 0.5f) {
            sum.x = sun.x * facing;
            sum.y = sun.y * facing;
            sum.z = sun.z * facing;
        }
    }
    for (int i = first; i < first + count; i++) {
        PR3_VEC4 place = pr3_lamp_row(PR3_CTX PR3_TOUINT(i * 3));
        PR3_VEC4 color = pr3_lamp_row(PR3_CTX PR3_TOUINT(i * 3 + 1));
        PR3_VEC4 cone = pr3_lamp_row(PR3_CTX PR3_TOUINT(i * 3 + 2));
        float k = pr3_lamp_amount(place, cone, color.w, x, n);
        if (k <= 0.0f) continue;
        float tx = place.x - o.x;
        float ty = place.y - o.y;
        float tz = place.z - o.z;
        float len = sqrt(tx * tx + ty * ty + tz * tz);
        sum.w += 1.0f;
        if (len > 0.0f && pr3_blocked(PR3_CTX brushes, o, PR3_MAKE3(tx / len, ty / len, tz / len), len) > 0.5f) continue;
        sum.x += color.x * k;
        sum.y += color.y * k;
        sum.z += color.z * k;
    }
    return sum;
}
#endif

// ---- Reading the probes (PR3_READS) -------------------------------------------------
#ifdef PR3_READS

// The weight of one corner probe of the cell round the point (before the
// sum is divided by all the weights): its trilinear weight 'tri' if it
// counts, less or 0 if not. 'pos': xyz its free distances along +x, +y, +z,
// w 1 if valid; 'neg': along -x, -y, -z. 'off': the biased point minus the
// probe; 'n' the surface's normal and 'bias' how far the point was moved
// along it. A probe more than 'bias' behind the surface's own plane does not
// count (one a little behind it still does: a surface between a row of
// probes and a wall would have none in front of it at all).
float pr3_corner(float tri, PR3_VEC4 pos, PR3_VEC4 neg, PR3_VEC3 off, PR3_VEC3 n, float bias)
{
    if (pos.w < 0.5f || tri <= 0.0f) return 0.0f;
    if (off.x * n.x + off.y * n.y + off.z * n.z > 2.0f * bias) return 0.0f;   // more than 'bias' behind the surface
    float fx = off.x >= 0.0f ? pos.x : neg.x;
    float fy = off.y >= 0.0f ? pos.y : neg.y;
    float fz = off.z >= 0.0f ? pos.z : neg.z;
    float ax = off.x < 0.0f ? -off.x : off.x;
    float ay = off.y < 0.0f ? -off.y : off.y;
    float az = off.z < 0.0f ? -off.z : off.z;
    float wx = 1.0f - (ax - fx) / PR3_FREE_RAMP;
    float wy = 1.0f - (ay - fy) / PR3_FREE_RAMP;
    float wz = 1.0f - (az - fz) / PR3_FREE_RAMP;
    float w = wx < wy ? wx : wy;
    w = w < wz ? w : wz;
    w = w > 1.0f ? 1.0f : w;
    return w <= 0.0f ? 0.0f : tri * w;
}

// The probes' fetches, defined by whoever includes this file BEFORE it:
//   pr3_light_row(PR3_CTX row)   the light buffer's row (three a probe: R, G, B)
//   pr3_free_row(PR3_CTX row)    the free-distance rows (two a probe: + then -)
// In GLSL PR3_CTX and PR3_CTX_PARAM are empty (the buffers are global); C
// passes its arrays through them.

// The light at point 'x' on a surface facing 'n' from ONE grid: 'grid' xyz
// its first probe's place, w the spacing; 'count' xyz its probes along each
// axis, w the number of its first probe. Returns rgb the light, w the sum
// of the corners' weights (0: no corner counts, no answer here).
PR3_VEC4 pr3_read_grid(PR3_CTX_PARAM PR3_VEC4 grid, PR3_VEC4 count, PR3_VEC3 x, PR3_VEC3 n, float bias)
{
    float px = x.x + n.x * bias;
    float py = x.y + n.y * bias;
    float pz = x.z + n.z * bias;
    float gx = (px - grid.x) / grid.w;
    float gy = (py - grid.y) / grid.w;
    float gz = (pz - grid.z) / grid.w;
    gx = gx < 0.0f ? 0.0f : (gx > count.x - 1.0f ? count.x - 1.0f : gx);
    gy = gy < 0.0f ? 0.0f : (gy > count.y - 1.0f ? count.y - 1.0f : gy);
    gz = gz < 0.0f ? 0.0f : (gz > count.z - 1.0f ? count.z - 1.0f : gz);
    float bx = floor(gx);
    float by = floor(gy);
    float bz = floor(gz);
    bx = bx > count.x - 2.0f ? (count.x > 1.0f ? count.x - 2.0f : 0.0f) : bx;
    by = by > count.y - 2.0f ? (count.y > 1.0f ? count.y - 2.0f : 0.0f) : by;
    bz = bz > count.z - 2.0f ? (count.z > 1.0f ? count.z - 2.0f : 0.0f) : bz;
    float tx = gx - bx;
    float ty = gy - by;
    float tz = gz - bz;
    PR3_VEC4 sum = PR3_MAKE4(0.0f, 0.0f, 0.0f, 0.0f);
    for (int c = 0; c < 8; c++) {
        float cx = PR3_FLOAT(c & 1);
        float cy = PR3_FLOAT((c >> 1) & 1);
        float cz = PR3_FLOAT((c >> 2) & 1);
        float ix = bx + cx;
        float iy = by + cy;
        float iz = bz + cz;
        if (ix > count.x - 1.0f || iy > count.y - 1.0f || iz > count.z - 1.0f) continue;   // a grid one probe thick
        float tri = (cx > 0.5f ? tx : 1.0f - tx) * (cy > 0.5f ? ty : 1.0f - ty) * (cz > 0.5f ? tz : 1.0f - tz);
        PR3_UINT probe = PR3_TOUINT(count.w + ix + count.x * (iy + count.y * iz));
        PR3_VEC4 fpos = pr3_free_row(PR3_CTX probe * 2u);
        PR3_VEC4 fneg = pr3_free_row(PR3_CTX probe * 2u + 1u);
        PR3_VEC3 off = PR3_MAKE3(px - (grid.x + ix * grid.w), py - (grid.y + iy * grid.w), pz - (grid.z + iz * grid.w));
        float w = pr3_corner(tri, fpos, fneg, off, n, bias);
        if (w <= 0.0f) continue;
        sum.x += w * pr3_eval(pr3_light_row(PR3_CTX probe * 3u), n);
        sum.y += w * pr3_eval(pr3_light_row(PR3_CTX probe * 3u + 1u), n);
        sum.z += w * pr3_eval(pr3_light_row(PR3_CTX probe * 3u + 2u), n);
        sum.w += w;
    }
    if (sum.w > 0.0f) {
        sum.x = sum.x / sum.w;
        sum.y = sum.y / sum.w;
        sum.z = sum.z / sum.w;
    }
    return sum;
}

// Is 'x' inside the box a grid covers (half a spacing round its probes)?
float pr3_grid_holds(PR3_VEC4 grid, PR3_VEC4 count, PR3_VEC3 x)
{
    float h = grid.w * 0.5f;
    if (x.x < grid.x - h || x.y < grid.y - h || x.z < grid.z - h) return 0.0f;
    if (x.x > grid.x + (count.x - 1.0f) * grid.w + h) return 0.0f;
    if (x.y > grid.y + (count.y - 1.0f) * grid.w + h) return 0.0f;
    if (x.z > grid.z + (count.z - 1.0f) * grid.w + h) return 0.0f;
    return 1.0f;
}

// The light at 'x' on a surface facing 'n' from every grid of the bake:
// the finest that holds the point and has an answer, trying the grids from
// the last (the finest, by the bake's rule) to the first. A grid holds the
// point when it holds it or the point moved off its surface ('bias_share'
// of the grid's spacing along 'n', as the grid's own read moves it). Each
// grid is two rows, pr3_grid_row(PR3_CTX 2 v) and (2 v + 1), as
// pr3_read_grid takes them. Returns rgb the light and w above 0 when a grid answered; w 0 when
// no grid holds the point (outside the probes: the reader keeps what it had
// without them, the lit pass its ambient terms); w -1 when a grid holds it
// but none of its corners counts (walls all round: no light the probes know
// of reaches it, and the reader takes black, never the ambient, which would
// leak through the wall).
PR3_VEC4 pr3_read(PR3_CTX_PARAM int grids, PR3_VEC3 x, PR3_VEC3 n, float bias_share)
{
    float held = 0.0f;
    for (int v = grids - 1; v >= 0; v--) {
        PR3_VEC4 grid = pr3_grid_row(PR3_CTX PR3_TOUINT(v * 2));
        PR3_VEC4 count = pr3_grid_row(PR3_CTX PR3_TOUINT(v * 2 + 1));
        float bias = bias_share * grid.w;
        PR3_VEC3 moved = PR3_MAKE3(x.x + n.x * bias, x.y + n.y * bias, x.z + n.z * bias);
        // The point or the moved point (a hit a hair below the floor, a face near the grid's edge facing out).
        if (pr3_grid_holds(grid, count, x) < 0.5f && pr3_grid_holds(grid, count, moved) < 0.5f) continue;
        held = 1.0f;
        PR3_VEC4 r = pr3_read_grid(PR3_CTX grid, count, x, n, bias);
        if (r.w > 0.0f) return r;
    }
    return PR3_MAKE4(0.0f, 0.0f, 0.0f, -held);
}

// ---- What the lit pass lights a surface with (pr3_lit) -------------------------------
// The bake reads the probes by pr3_read (above: a grid holds a point or it
// does not). The LIT PASS reads them by pr3_lit, which is pr3_read with the
// grids' EDGES blended, so a face that runs out of a grid shows no line
// where the probes stop:
//   - INSIDE a grid's box (half a spacing round its probes) the grid counts
//     whole: where it has an answer, pr3_lit gives exactly what pr3_read
//     gives (times the strength). Where no corner counts (WALLED IN), it is
//     black as pr3_read's, except in a SHELL PR3_SHELL_SPACINGS of a spacing
//     deep inside the box's faces, where the black fades out towards the
//     faces. A grid made round a level's brushes has its outermost probes
//     on the brushes' outer faces, inside them (invalid): the shell is the
//     outside of the level's outer walls, open air no probe sees, and the
//     ground there would otherwise show a black strip along the walls. A
//     room's inside lies deeper than the shell (behind a wall's thickness
//     more), so it stays black when walled in.
//   - in a BAND of PR3_EDGE_SPACINGS of its spacings beyond the box the
//     grid counts less the farther out (1 at the box, 0 at the band's end,
//     a smooth step), and what it leaves goes to the next coarser grid, or,
//     beyond every grid, to the light the lit pass had without probes
//     ('fallback': its ambient terms). A grid with no answer in its band
//     gives its share away.
//   - beyond every band: 'fallback' itself, to the bit (no probe is read).
// The band's width is the reach a probe's free distances allow anyway (1.5
// spacings past the last probe, the box edge at 0.5): past it no corner
// could count. Both widths are chosen, not derived: wide enough that the
// change is a gradient over several pixels at arm's length.
// Returns rgb: the probes' light times 'strength' plus the fallback's share
// of 'fallback'; w: the share the probes had (0: none, the fallback alone;
// 1: the probes alone; walled in: 1 and black).
#define PR3_EDGE_SPACINGS 1.0f
#define PR3_SHELL_SPACINGS 0.5f

// How far 'x' lies INSIDE a grid's box (half a spacing round its probes):
// the distance to its nearest face, in metres; below 0 outside (then minus
// how far out it is along the axis it is farthest out on).
float pr3_box_depth(PR3_VEC4 grid, PR3_VEC4 count, PR3_VEC3 x)
{
    float h = grid.w * 0.5f;
    float lx = x.x - (grid.x - h);
    float ly = x.y - (grid.y - h);
    float lz = x.z - (grid.z - h);
    float hx = grid.x + (count.x - 1.0f) * grid.w + h - x.x;
    float hy = grid.y + (count.y - 1.0f) * grid.w + h - x.y;
    float hz = grid.z + (count.z - 1.0f) * grid.w + h - x.z;
    float d = lx < hx ? lx : hx;
    float dy = ly < hy ? ly : hy;
    float dz = lz < hz ? lz : hz;
    d = d < dy ? d : dy;
    return d < dz ? d : dz;
}

PR3_VEC4 pr3_lit(PR3_CTX_PARAM int grids, PR3_VEC3 x, PR3_VEC3 n, float bias_share, PR3_VEC3 fallback, float strength)
{
    float rest = 1.0f;     // the share not yet given to a grid
    float walled = 0.0f;   // how black the point is kept: 1 where a grid holding it deep enough had no answer
    float lr = 0.0f;
    float lg = 0.0f;
    float lb = 0.0f;
    for (int v = grids - 1; v >= 0; v--) {
        PR3_VEC4 grid = pr3_grid_row(PR3_CTX PR3_TOUINT(v * 2));
        PR3_VEC4 count = pr3_grid_row(PR3_CTX PR3_TOUINT(v * 2 + 1));
        float bias = bias_share * grid.w;
        PR3_VEC3 moved = PR3_MAKE3(x.x + n.x * bias, x.y + n.y * bias, x.z + n.z * bias);
        float depth_x = pr3_box_depth(grid, count, x);
        float depth_m = pr3_box_depth(grid, count, moved);
        float depth = depth_x > depth_m ? depth_x : depth_m;   // the deeper of the point and the moved point (as pr3_read's "holds")
        float band = PR3_EDGE_SPACINGS * grid.w;
        if (depth <= -band) continue;
        float share = depth < 0.0f ? 1.0f - pr3_smooth(0.0f, band, -depth) : 1.0f;
        PR3_VEC4 r = pr3_read_grid(PR3_CTX grid, count, x, n, bias);
        if (r.w > 0.0f) {
            float k = rest * share;
            lr += k * r.x;
            lg += k * r.y;
            lb += k * r.z;
            rest = rest * (1.0f - share);
            if (rest <= 0.0f) break;
        } else if (depth >= 0.0f) {
            float keep = pr3_smooth(0.0f, PR3_SHELL_SPACINGS * grid.w, depth);
            walled = walled > keep ? walled : keep;
        }
    }
    rest = rest * (1.0f - walled);
    return PR3_MAKE4(lr * strength + rest * fallback.x, lg * strength + rest * fallback.y, lb * strength + rest * fallback.z,
                     1.0f - rest);
}
#endif

// ---- What a probe's ray sees in one pass (PR3_SCENE and PR3_READS) -----------------
#if defined(PR3_SCENE) && defined(PR3_READS)

// The light ray d from o sees in one pass of one layer, rgb: the sky when
// it met nothing ('kind'.x 1: the sky's layer; the sky as 'sky_ambient' and
// 'sky_up'); a face's albedo x ('direct' + the probes of the pass before
// read there, when 'kind'.z is 1) + its glow (when 'kind'.y is 1: the
// static layer); nothing when the ray started in a solid. 'plane' and 't'
// are the ray's hit (pr3_trace); 'kind'.w is the reader's bias_share.
PR3_VEC4 pr3_ray_light(PR3_CTX_PARAM int grids, float plane, float t, PR3_VEC4 direct, PR3_VEC3 o, PR3_VEC3 d,
                       PR3_VEC4 kind, PR3_VEC4 sky_ambient, PR3_VEC4 sky_up)
{
    if (plane < -1.5f) return PR3_MAKE4(0.0f, 0.0f, 0.0f, 0.0f);
    if (plane < 0.0f) {
        if (kind.x < 0.5f) return PR3_MAKE4(0.0f, 0.0f, 0.0f, 0.0f);
        return PR3_MAKE4(pr3_sky(sky_ambient.x, sky_up.x, d.y), pr3_sky(sky_ambient.y, sky_up.y, d.y),
                         pr3_sky(sky_ambient.z, sky_up.z, d.y), 0.0f);
    }
    PR3_UINT row = PR3_TOUINT(plane) * 3u;
    PR3_VEC4 face = pr3_plane_row(PR3_CTX row);
    PR3_VEC4 albedo = pr3_plane_row(PR3_CTX row + 1u);
    PR3_VEC4 glow = pr3_plane_row(PR3_CTX row + 2u);
    PR3_VEC4 got = direct;
    if (kind.z > 0.5f) {
        PR3_VEC3 x = PR3_MAKE3(o.x + d.x * t, o.y + d.y * t, o.z + d.z * t);
        PR3_VEC4 r = pr3_read(PR3_CTX grids, x, PR3_MAKE3(face.x, face.y, face.z), kind.w);
        got.x += r.x;
        got.y += r.y;
        got.z += r.z;
    }
    float g = kind.y > 0.5f ? 1.0f : 0.0f;
    return PR3_MAKE4(albedo.x * got.x + g * glow.x, albedo.y * got.y + g * glow.y, albedo.z * got.z + g * glow.z, 0.0f);
}
#endif
