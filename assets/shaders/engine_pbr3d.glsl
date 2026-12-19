// =============================================================================
// assets/shaders/engine_pbr3d.glsl: the sums of the textured models' material,
// on the GPU and in C (render3d/depth3d_model.h)
//
// Included by engine_depth3d_model_shade.glsl (the models' look) and
// engine_shadow3d_model_cut.frag (their cut-out shadows), AND compiled as C by
// the test (tests/test_pbr3d.c), so the very sums the GPU does are held to
// known answers headless: the light a surface sends back never more than the
// light that fell on it, a rough dielectric close to a plain matt (Lambert)
// one, a mirror-smooth metal seen head on giving back its own colour. It is
// therefore written in the part of GLSL that is also C, as engine_lens3d.glsl
// is: floats with an 'f', no swizzles, no vectors, functions of plain
// arguments that return one number, conversions through the PBR3_ macros
// below. The test gives GLSL's built-ins (max, min, sqrt, pow, exp2) their C
// meanings before it includes this.
//
// THE MODEL is glTF's METALLIC-ROUGHNESS one (the glTF 2.0 specification,
// appendix B), worked one colour channel at a time:
//   - a surface has a BASE colour, a METALNESS (0: a dielectric such as
//     paint, wood, skin or stone; 1: a bare metal) and a ROUGHNESS (0: a
//     mirror; 1: chalk);
//   - a DIELECTRIC is a coloured matt layer under a clear coat: the coat
//     mirrors about 4 % of the light head on (F0 = 0.04, the reflectance of
//     a surface of refractive index 1.5), more towards a grazing angle, and
//     what it does not mirror reaches the matt layer, which sends it back in
//     every direction tinted by the base colour (LAMBERT's law);
//   - a METAL has no matt layer: it mirrors all it sends back, tinted by
//     its base colour (F0 = the base colour: gold mirrors yellow).
// THE MIRROR of a rough surface is spread round the mirror direction: the
// surface is made of tiny facets ("microfacets"), each a perfect mirror,
// leaning every way about the surface's normal; only the facets that lean
// exactly half way between the light and the eye (the HALF vector h) send
// the light to the eye. Three pieces give how much:
//   D  how many facets lean along h: GGX's (Trowbridge-Reitz) spread, with
//      alpha = roughness^2 (as glTF and Disney do, so roughness reads evenly
//      by eye): a long-tailed spot, a soft glow round a highlight;
//   V  how many of them are seen by both the light and the eye (the rest
//      hide behind their neighbours): Smith's height-correlated term, with
//      the 1 / (4 n.l n.v) of the mirror's geometry folded in;
//   F  how much each facet mirrors at the angle it is seen: SCHLICK's
//      approximation of Fresnel's equations, F0 head on rising to 1 at a
//      grazing angle.
//
// UNITS. The lit pass gives a light as the light that falls on a surface
// square to it, and a plain matt face shows albedo * light * n.l (no 1/pi:
// every face of the pass is lit so). The BRDF is therefore written here
// TIMES PI: a white Lambert face gives exactly n.l, and the mirror's
// D * V * F is multiplied by pi to match. The test integrates with the same
// convention (its hemisphere's integral divided by pi).
//
// HOW APPROXIMATE (said plainly): the shape of each term is the standard
// one, but light that bounces between facets before it leaves is not added
// back (one bounce only, as glTF's own model): a rough metal is darker than
// a real one: a white metal seen head on sends back 97 % of its light at
// roughness 0.4, 92 % at 0.5, 70 % at 0.7 and 1 - ln 2 = 31 % at 1 (the
// test's hand answer); a dielectric stays above 97 %. The light from all around (the ENVIRONMENT, pbr3_env_scale
// and _bias) is Lazarov's fitted curve (2013, as Karis gives it) of the
// mirror's average over the hemisphere, not a table: good to a few per
// cent for a smooth surface, rougher (it was fitted to another hiding term)
// for a rough one.
// =============================================================================

#ifndef PBR3_UINT
#define PBR3_UINT uint
#define PBR3_FLOAT(u) float(u)
#endif

#define PBR3_DIELECTRIC_F0 0.04f   // a dielectric's mirror head on: ((1.5 - 1) / (1.5 + 1))^2, glTF's
#define PBR3_MIN_ROUGHNESS 0.045f  // the smoothest a highlight is drawn: alpha >= 0.002 (a smaller one is a
                                   // spike thinner than any pixel, and its D overflows a half float)
#define PBR3_ALPHA_OPAQUE 0.0f     // render3d/depth3d_model.h's Depth3Alpha, as the Material block carries it
#define PBR3_ALPHA_MASK 1.0f
#define PBR3_ALPHA_BLEND 2.0f

// alpha^2 for a roughness (alpha = roughness^2, the roughness first held to PBR3_MIN_ROUGHNESS .. 1).
float pbr3_alpha2(float roughness)
{
    float r = min(max(roughness, PBR3_MIN_ROUGHNESS), 1.0f);
    float a = r * r;
    return a * a;
}

// Schlick's Fresnel term: how much is mirrored at the angle whose cosine
// (between the eye and the half vector) is 'vh', for 'f0' mirrored head on.
float pbr3_fresnel(float f0, float vh)
{
    float k = 1.0f - min(max(vh, 0.0f), 1.0f);
    float k2 = k * k;
    return f0 + (1.0f - f0) * (k2 * k2 * k);
}

// pi * D * V: the mirror's spread and its facets' hiding, for the cosines
// n.h, n.l and n.v and alpha^2 'a2'. Times F and n.l it is the highlight.
float pbr3_specular(float nh, float nl, float nv, float a2)
{
    float d = nh * nh * (a2 - 1.0f) + 1.0f;   // GGX's denominator / pi: D = a2 / (pi d^2)
    float gl = nv * sqrt(nl * nl * (1.0f - a2) + a2);   // Smith, height-correlated (Heitz 2014):
    float gv = nl * sqrt(nv * nv * (1.0f - a2) + a2);   // V = 0.5 / (gl + gv)
    return a2 / (d * d) * (0.5f / max(gl + gv, 1e-7f));
}

// The base colour's share that is mirrored head on (F0) for one channel.
float pbr3_f0(float base, float metallic)
{
    return PBR3_DIELECTRIC_F0 + (base - PBR3_DIELECTRIC_F0) * metallic;
}

// THE ENVIRONMENT'S MIRROR (the light from every direction at once, the
// sky, the ambient light): the mirror's average over the hemisphere is
// F0 * scale + bias, a function of the roughness and n.v alone, given here
// by Lazarov's fitted curve. A mirror-smooth surface seen head on gives
// scale 1, bias 0 (to a few thousandths); a rough one sees less of its
// mirror and more of its matt layer.
float pbr3_env_lift(float roughness, float nv)
{
    float r0 = roughness * -1.0f + 1.0f, r1 = roughness * -0.0275f + 0.0425f;
    return min(r0 * r0, exp2(-9.28f * max(nv, 0.0f))) * r0 + r1;
}

float pbr3_env_scale(float roughness, float nv)
{
    float r2 = roughness * -0.572f + 1.04f;
    return min(max(-1.04f * pbr3_env_lift(roughness, nv) + r2, 0.0f), 1.0f);
}

float pbr3_env_bias(float roughness, float nv)
{
    float r3 = roughness * 0.022f - 0.04f;
    return min(max(1.04f * pbr3_env_lift(roughness, nv) + r3, 0.0f), 1.0f);
}

// THE MATT LAYER's share for one channel, seen along v (cosine 'nv'): the
// base colour, none in a metal, times what the coat does not mirror towards
// that eye, 1 - F(n.v). The coat's mirror over the whole hemisphere is never
// more than F(n.v) (a rough coat's is less: some of its light is lost
// between its facets), so the two together never send back more than the
// light that fell (the test integrates it from head on to near grazing).
// Not glTF's own mix, (1 - F) at each light's half vector, which sends back
// up to 40 % more than fell at a grazing angle; the price: a rough
// dielectric seen at a grazing angle (n.v 0.15, 81 degrees) is up to 40 %
// darker than it should be, a thin rim at a silhouette. Worked out once a
// pixel; times n.l for each light.
float pbr3_matt(float base, float metallic, float nv)
{
    return base * (1.0f - metallic) * (1.0f - pbr3_fresnel(pbr3_f0(base, metallic), nv));
}

// THE HIGHLIGHT for one channel, times n.l (and times pi: see UNITS): F * pi
// D V n.l for a coat that mirrors 'f0' head on, alpha^2 'a2', lit along l
// and seen along v (the cosines n.l, n.v, n.h, v.h). 'ceiling' (> 0) caps it
// at that many times its light (Depth3Scene.highlight_max: a real light has
// a size, so its mirror image is no brighter than the light itself); 0: no cap.
float pbr3_shine(float f0, float a2, float nl, float nv, float nh, float vh, float ceiling)
{
    if (nl <= 0.0f) return 0.0f;
    float spec = pbr3_specular(max(nh, 0.0f), nl, max(nv, 1e-4f), a2) * nl;
    if (ceiling > 0.0f) spec = min(spec, ceiling);
    return pbr3_fresnel(f0, vh) * spec;
}

// THE WHOLE BRDF for one channel, times n.l: the share of a light, falling
// square to the surface, sent towards the eye, for a surface of 'base'
// colour, 'metallic' and 'roughness'. What the shader works out light by
// light (it keeps the matt share and alpha^2 from one light to the next).
float pbr3_reflect(float base, float metallic, float roughness, float nl, float nv, float nh, float vh, float ceiling)
{
    if (nl <= 0.0f) return 0.0f;
    return pbr3_matt(base, metallic, nv) * nl +
           pbr3_shine(pbr3_f0(base, metallic), pbr3_alpha2(roughness), nl, nv, nh, vh, ceiling);
}

// The occlusion picture's answer with its strength (glTF: 1 + strength * (texel - 1)).
float pbr3_occlusion(float texel, float strength)
{
    return 1.0f + strength * (texel - 1.0f);
}

// THE CUT-OUT RULE. A pixel of a MASK material is kept where its coverage
// (alpha) reaches the cutoff; one of a BLEND material is kept where its
// coverage is above its pixel's 4 x 4 ordered-dither threshold
// (pbr3_dither): a SCREEN DOOR, the lit pass's own see-through, so that
// share of the pixels is drawn and the rest left out. An OPAQUE one is
// always kept. 'mode' is a PBR3_ALPHA_ value; 1: kept, 0: left out.
float pbr3_keeps(float mode, float alpha, float cutoff, float threshold)
{
    if (mode > PBR3_ALPHA_BLEND - 0.5f) return alpha > threshold ? 1.0f : 0.0f;
    if (mode > PBR3_ALPHA_MASK - 0.5f) return alpha >= cutoff ? 1.0f : 0.0f;
    return 1.0f;
}

// The 4 x 4 ORDERED ("Bayer") threshold of pixel (x, y), 0..1: the same
// table as engine_lit3d.glsl's bayer4, worked out with bits instead of read
// from an array (arrays are not written alike in GLSL and C). The 2 x 2
// table [0 2; 3 1] is (2a) ^ (3b) of the low bits a, b of x and y; the 4 x 4
// one is four times the 2 x 2 of the low bits plus the 2 x 2 of the next ones.
float pbr3_dither(PBR3_UINT x, PBR3_UINT y)
{
    PBR3_UINT lo = ((x & 1u) * 2u) ^ ((y & 1u) * 3u);
    PBR3_UINT hi = (((x >> 1u) & 1u) * 2u) ^ (((y >> 1u) & 1u) * 3u);
    return (PBR3_FLOAT(lo * 4u + hi) + 0.5f) / 16.0f;
}
