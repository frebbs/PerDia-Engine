// =============================================================================
// assets/shaders/engine_decals3d.glsl: DECALS read by the lit pass's pixels
// (render3d/depth3d_decals.h)
//
// Included by engine_depth3d.frag (faces, mesh copies, skinned copies, the
// ground) and engine_depth3d_model.frag (textured models), after
// engine_lit3d.glsl, whose buffers and box of the view it reads. Each pixel
// asks the same question the lamps' lists answer: which decals could reach
// my box of the view? The CPU has listed them per box (render3d/depth3d_decals_bin.c,
// beside the lamps' lists and with the same boxes), so a pixel looks only at
// its box's few. Each listed decal's box is a place in the world; the pixel's
// world point is taken into it (dc3_project), and inside it the decal
// CHANGES THE SURFACE'S NUMBERS BEFORE IT IS LIT: its colour (laid over it,
// or multiplying it), its shine and gloss, and a glow of its own. The light,
// the shadows, the lamps and the fog then fall on the changed surface as on
// any other: a mark in a shadow is in the shadow.
//
// WHERE THE NUMBERS ARE. In a frame with decals, the lamps' two buffers
// carry them after the lamps' own (no binding of their own, so no shader's
// list of buffers changes):
//   - 'lamp' (vec4s), from row sky_up.a: DC3_ROWS rows a decal (the records:
//     depth3_decals_record in render3d/depth3d_decals_bin.c):
//       0, 1, 2  the box's rows for u, v and w (dc3_project)
//       3        rgb its colour, a its strength now (its opacity times its life's fade)
//       4        x the profile, y its number, z 1 to MULTIPLY (else laid OVER), w its seed (24 bits)
//       5        x its shine (0: the surface's; above 0: this; below 0: matte), y its gloss,
//                z its glow (its colour times this, added as light), w a picture's layer (-1: none)
//       6        xyz its n (length 1), w the cosine of the angle at which it is gone
//   - 'cluster' (uints), from word sun_dir.w: for each box of the view where
//     its list starts (in 'cluster' itself) and how long it is, then the
//     lists: each a run of decal numbers, OLDEST FIRST.
// ambient.a holds how many decals are shown (0: none, nothing is read).
//
// THE ORDER where decals overlap is their age: each box's list runs from the
// oldest to the youngest, and each is laid over what the ones before it left,
// so a younger mark covers an older one, the same in every frame.
//
// THE COST a pixel pays: nothing in a frame with no decal (one uniform
// read); else its box's list, at most DC3_CELL_MAX (the CPU keeps the
// youngest when more reach one box): three dot products each, and a
// profile's sums only inside a decal's box.
//
// SAFETY: every number read from a buffer is bounded before it is used
// (as the lamps' lists are): a wrong list shades wrongly for a frame, it
// never loops on or reads outside a buffer.
// Not compiled alone (no #version).
// =============================================================================

#include "engine_decals3d_sums.glsl"

const uint DC3_SHOWN_MAX = 1024u;   // DEPTH3_DECALS_SHOWN (render3d/depth3d_decals.h)
const uint DC3_CELL_MAX = 32u;      // DEPTH3_DECALS_CELL_MAX
const uint DC3_ROWS = 7u;           // vec4 rows a decal (DEPTH3_DECAL_ROWS)

// THE DECALS OVER THIS PIXEL, laid on the surface: 'n' the surface's own
// normal (the geometry's, before any relief: an angle fade read through a
// relief would speckle), 'dwx' and 'dwy' the world point's steps to the next
// pixel across and down (taken by the caller where every pixel runs: a
// derivative inside this loop would be undefined), the surface's 'albedo',
// 'shine' and 'gloss' changed in place. Returns the glow the decals add (HDR
// light, to be added after the lighting). With no decal in the frame it
// returns at once and changes nothing.
vec3 decals_apply(vec3 n, vec3 dwx, vec3 dwy, inout vec3 albedo, inout float shine, inout float gloss)
{
    vec3 glow = vec3(0.0);
    if (ambient.a < 0.5) return glow;   // no decal this frame
    uint total = uint(cluster.length());
    uint rows = uint(lamp.length());
    if (!(sun_dir.w >= 0.0) || !(sky_up.a >= 0.0)) return glow;   // also a NaN
    uint table = uint(min(sun_dir.w, float(total)));
    uint base = uint(min(sky_up.a, float(rows)));
    uint box = cluster_box();   // engine_lit3d.glsl: the same box as the lamps'
    if (table + box * 2u + 1u >= total) return glow;
    uint first = cluster[table + box * 2u];
    if (first >= total) return glow;
    uint count = min(min(cluster[table + box * 2u + 1u], DC3_CELL_MAX), total - first);
    vec4 p = vec4(v_world, 1.0);
    for (uint k = 0u; k < count; k++) {
        uint at = base + min(cluster[first + k], DC3_SHOWN_MAX - 1u) * DC3_ROWS;
        if (at + DC3_ROWS > rows) break;
        vec4 ru = lamp[at], rv = lamp[at + 1u], rw = lamp[at + 2u];
        float u = dot(ru, p), v = dot(rv, p), w = dot(rw, p);
        if (abs(u) >= 1.0 || abs(v) >= 1.0 || abs(w) >= 1.0) continue;   // outside its box
        vec4 side = lamp[at + 6u];
        float fade = dc3_angle_fade(dot(n, side.xyz), side.w) * dc3_depth_fade(w);
        if (fade <= 0.0) continue;
        vec4 colour = lamp[at + 3u], look = lamp[at + 4u], surf = lamp[at + 5u];
        // A pixel's width in the picture's units: the box's rows times the world point's steps.
        vec2 gx = vec2(dot(ru.xyz, dwx), dot(rv.xyz, dwx)), gy = vec2(dot(ru.xyz, dwy), dot(rv.xyz, dwy));
        float aa = max(abs(gx.x) + abs(gy.x), abs(gx.y) + abs(gy.y));
        uint seed = uint(max(look.w, 0.0));
        float cover = dc3_cover(look.x, u, v, look.y, seed, aa) * fade * clamp(colour.a, 0.0, 1.0);
        if (cover <= 0.0) continue;
        vec3 tint = colour.rgb * dc3_tone(look.x, u, v, seed);
#ifdef DECALS_PICTURES
        // A picture laid across the box (a surface's colour picture: its layer
        // in surface_colour, render3d/depth3d_surface.h), tinting the colour.
        if (surf.w >= 0.0) {
            tint *= textureGrad(surface_colour, vec3(u * 0.5 + 0.5, 0.5 - v * 0.5, surf.w), gx * vec2(0.5, -0.5),
                                gy * vec2(0.5, -0.5)).rgb;
        }
#endif
        if (look.z > 0.5) albedo *= mix(vec3(1.0), tint, cover);   // MULTIPLY: a scorch darkens what is there
        else albedo = mix(albedo, tint, cover);                    // OVER: blood or paint covers it
        if (surf.x != 0.0) {
            shine = mix(shine, max(surf.x, 0.0), cover);
            gloss = mix(gloss, surf.y, cover);
        }
        glow += tint * (surf.z * cover);
    }
    return glow;
}

// The same for a surface whose gloss is not 0..1 (a textured model's is a
// power): only its colour and its shine are changed.
vec3 decals_apply(vec3 n, vec3 dwx, vec3 dwy, inout vec3 albedo, inout float shine)
{
    float gloss = 0.0;
    return decals_apply(n, dwx, dwy, albedo, shine, gloss);
}
