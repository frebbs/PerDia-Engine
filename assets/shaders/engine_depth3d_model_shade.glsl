// =============================================================================
// assets/shaders/engine_depth3d_model_shade.glsl: the look of textured models
// (render3d/depth3d_model.h), glTF's metallic-roughness material
//
// The body of engine_depth3d_model.frag (opaque copies) and of
// engine_depth3d_model_cut.frag (copies whose material masks or blends: it
// defines MODEL3D_CUT first, and only then may a pixel be left out, so the
// opaque copies keep the GPU's early depth test). Runs once per pixel of a
// model. Not compiled alone (no #version).
//
// THE PICTURES, read at the pixel's v_uv (so the detail is as fine as their
// texels, however few triangles the model has), each times its number in
// the block Material:
//   - colour_map: r, g, b the BASE colour (times the copy's tint and the
//     vertex's colour), a the COVERAGE;
//   - finish_map: r, g the NORMAL's lean along the tangent and the
//     bitangent (128 of 255: none), b the ROUGHNESS, a the METALNESS;
//   - light_map: r, g, b the GLOW, a the OCCLUSION.
//
// THE NORMAL MAP. The finish picture stores the normal relative to the
// surface: its x along the TANGENT (the way u grows over the surface), its
// y along the BITANGENT (the way v grows), its z along the vertex normal.
// The three are rebuilt here per pixel (the tangent made square to the
// normal, the bitangent their cross product on the side v_tangent.w says),
// and the stored normal, its x and y times the relief (glTF's normal
// scale), tilts the normal the light is worked out with: a pore, a seam, a
// brick's edge catches the light with no triangles of its own.
//
// THE LIGHT a pixel sends to the eye (engine_pbr3d.glsl's sums, per colour
// channel), all of it in the scene's light units:
//   - from the SUN and each LAMP of the pixel's box of the view (the same
//     clusters, falloff, cones and shadows as every face of the pass:
//     engine_lit3d.glsl's lamp_list and lamp_lit): the matt layer's share
//     times n.l, and the HIGHLIGHT, GGX's spread of tiny mirrors (rough:
//     wide and faint; smooth: small and bright; a metal's tinted by its
//     colour), held under the scene's ceiling (highlight_max) and widened
//     where the normal changes within the pixel (specular_aa);
//   - from ALL ROUND (the ENVIRONMENT, what stands in for the light that
//     reaches the surface from every direction): the matt layer lit by the
//     pass's ambient and sky light (more on faces that look up, as every
//     face of the pass), and the MIRROR's share (engine_pbr3d.glsl's
//     fitted curve) of what lies along the reflected ray: the SKY'S CUBE
//     MAP where the scene asked for one (render3d/depth3d_reflect.c: a
//     blurrier mipmap the rougher the surface), and the studio's light
//     where it is on; with neither, the sky's own two colours (the fog's at
//     the horizon, the zenith's above) along the reflected ray and the
//     ambient and sky light below the horizon, so a metal under a sky with
//     no cube map still mirrors a sky, not black (in space: that light
//     alone). Both times the OCCLUSION.
//   - the GLOW, added on top (the lens's exposure applies to it as to all
//     light: render3d/depth3d_lens.h).
// DECALS (render3d/depth3d_decals.h, engine_decals3d.glsl) are laid on the
// surface before any of this, in every variant (opaque and cut out; still,
// bending, morphing): a mark's colour becomes the base colour, its shine and
// gloss the roughness (main below says how), its glow joins the glow.
// HOW APPROXIMATE THE ENVIRONMENT IS, plainly. With no IRRADIANCE PROBES
// bound it is the sky, not the world: a metal mirrors the sky's colours and
// the studio's, never a wall or the ground beside it, a rough one is lit by
// a blurred sky, not by a proper sum over its lobe, and the matt layer's
// ambient light is the pass's two colours. Where a block of probes is bound
// and holds the pixel (render3d/depth3d_probes.h, engine_probe3d_read.glsl),
// the matt layer takes the probes' light by the lit normal (the light round
// the model: the room's bounce, the sky as it reaches there), and the
// mirror takes the probes' light read ALONG the reflected ray in place of
// the sky's (its cube or its colours): a metal in a closed room shows the
// room's light, never the open sky. That mirror is diffuse (first-order
// harmonics hold no sharper picture): a polished metal shows a soft room,
// not its walls; the studio's light stays added as it was. REFLECTION
// PROBES (a picture of the world round a point) would sharpen it, a change
// of this file's environment lines alone.
//
// Light, shadows, lamps and fog are engine_lit3d.glsl's: the same lines as
// every other face of the pass. Output: HDR, alpha the pass's opaque_alpha.
// =============================================================================

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_tint;        // rgb: the copy's tint times the vertex's colour, a: the vertex's coverage
layout(location = 3) in vec2 v_uv;
layout(location = 4) in vec3 v_shadow;      // the point on the sun's NEAR shadow map
layout(location = 5) in vec3 v_shadow_far;  // ... and on the FAR one
layout(location = 6) in vec4 v_tangent;     // xyz: the way u grows (world), w: the bitangent's side
layout(location = 7) in vec3 v_air_in;      // a planet's air between the eye and here (engine_air3d_walk.glsl) ...
layout(location = 8) in vec3 v_air_through; // ... and the share of the surface seen through it

// Samplers 1 to 3, after the shadow map (engine_lit3d.glsl's sampler 0): the
// material's pictures; 4 the sky's cube map (a one-texel stand-in while
// there is none: reflect_info.x 0, never read).
layout(set = 2, binding = 1) uniform sampler2D colour_map;
layout(set = 2, binding = 2) uniform sampler2D finish_map;
layout(set = 2, binding = 3) uniform sampler2D light_map;
layout(set = 2, binding = 4) uniform samplerCube sky_cube;

layout(location = 0) out vec4 out_color;

// Sampler 5: the lamps' shadow atlas (engine_lit3d.glsl reads it); the four
// storage buffers come after this shader's six samplers, the last the
// irradiance probes' (engine_probe3d_read.glsl).
#define LIT3D_LAMP_SHADOWS 5
#define LIT3D_LAMPS 6
#define LIT3D_CLUSTERS 7
#define LIT3D_LAMP_FACES 8
#define LIT3D_PROBES 9
#include "engine_lit3d.glsl"
#include "engine_probe3d_read.glsl"   // the probes' light, where a block is bound (render3d/depth3d_probes.h)
#include "engine_pbr3d.glsl"
#include "engine_sky3d.glsl"      // sky_air: the sky's own colours, for a mirror with no cube map
#include "engine_decals3d.glsl"   // decals laid on the model (render3d/depth3d_decals.h)

// The material being drawn (Depth3ModelMaterialUniforms in render3d/depth3d_model_internal.h).
layout(set = 3, binding = 1) uniform Material {
    vec4 m_base;     // the base colour and coverage factor
    vec4 m_finish;   // x: metallic, y: roughness, z: relief (the normal's scale), w: the occlusion's strength
    vec4 m_glow;     // rgb: the glow (the material's times the copy's), a: the cutoff
    vec4 m_mode;     // x: the alpha mode (PBR3_ALPHA_), y: 1 double-sided
};

// A surface's numbers at this pixel, worked out once and used by every light.
struct Surface {
    vec3 n;         // the lit normal (the picture's lean in)
    vec3 view;      // towards the eye, length 1
    float nv;       // n . view, kept above 0
    vec3 matt;      // the matt layer's share (engine_pbr3d.glsl's pbr3_matt), per channel
    vec3 f0;        // the coat's mirror head on, per channel
    float a2;       // GGX's alpha^2, widened where the normal changes within the pixel
};

// The light of one source, of colour 'light', coming from 'l', sent to the eye.
vec3 reflect_light(Surface s, vec3 l, vec3 light)
{
    float nl = dot(s.n, l);
    if (nl <= 0.0) return vec3(0.0);
    vec3 h = normalize(l + s.view);
    float nh = max(dot(s.n, h), 0.0), vh = max(dot(s.view, h), 0.0);
    // engine_pbr3d.glsl's pbr3_shine, its spread and hiding (the same for every channel) worked out once:
    float spec = pbr3_specular(nh, nl, s.nv, s.a2) * nl;
    if (detail.w > 0.0) spec = min(spec, detail.w);   // the scene's ceiling on a highlight
    vec3 fresnel = vec3(pbr3_fresnel(s.f0.r, vh), pbr3_fresnel(s.f0.g, vh), pbr3_fresnel(s.f0.b, vh));
    return light * (s.matt * nl + fresnel * spec);
}

// Every lamp of the pixel's box of the view (as engine_lit3d.glsl's
// lamps_shine: the same list, falloff, cone and shadow), through the BRDF.
vec3 lamps_reflect(Surface s)
{
    vec3 sum = vec3(0.0);
    if (light_grid.w < 0.5) return sum;   // no lights this frame: nothing to read
    uint first;
    uint count = lamp_list(first);   // capped: engine_lit3d.glsl's LAMP_MAX
    for (uint k = 0u; k < count; k++) {
        uint j = min(cluster[first + k], LAMP_MAX - 1u);
        uint i = j * 3u;
        vec4 place = lamp[i], color = lamp[i + 1u], cone = lamp[i + 2u];
        vec3 d = place.xyz - v_world;
        float len = length(d);
        vec3 to_light = d / max(len, 1e-4);
        float fall = clamp(1.0 - len / place.w, 0.0, 1.0);
        float spot = smoothstep(cone.w, color.a, dot(-to_light, cone.xyz));
        float strength = fall * fall * spot;
        if (strength <= 0.0 || dot(s.n, to_light) <= 0.0) continue;
        strength *= lamp_lit(j, place.xyz, len, s.n);
        sum += reflect_light(s, to_light, color.rgb * strength);
    }
    return sum;
}

// The sky along 'r' with no cube map of it: an atmosphere's own colours
// (the fog's at the horizon, warmer towards the sun, the zenith's above:
// the two the sky is drawn from), and below the horizon a dim ground, lit
// by the ambient and sky light alone (not the scene's own floor: it has no
// picture of it); in space (nothing worth mirroring) that light alone.
vec3 plain_sky(vec3 r)
{
    vec3 low = ambient.rgb + sky_up.rgb * clamp(r.y * 0.5 + 0.5, 0.0, 1.0);
    if (sky_kind.a < 0.5) return low;
    return mix(low, sky_air(r), smoothstep(-0.05, 0.1, r.y));   // engine_sky3d.glsl: the planet sky's air
}

// The light from all round along direction 'r' for a surface of
// 'roughness': the sky's cube and the studio where the scene has them,
// else the plain sky's colours, blurred towards the light round the
// surface ('around') as it roughens (see the header's notes).
vec3 environment(vec3 r, float roughness, vec3 around)
{
    vec3 env = vec3(0.0);
    bool mirrored = false;
    if (reflect_info.x > 0.5) {
        env = probe_mirror(v_world, r, textureLod(sky_cube, r, roughness * reflect_info.y).rgb * reflect_info.z);
        mirrored = true;
    }
    if (reflect_info.w > 0.0) {
        env += studio_light(r, 1.0 - roughness) * reflect_info.w;   // the studio (engine_lit3d.glsl)
        mirrored = true;
    }
    if (!mirrored) env = mix(probe_mirror(v_world, r, plain_sky(r)), around, roughness * roughness);
    return env;
}

// The lit normal: the vertex normal, turned to the eye on a double-sided
// material's back face, leaned by the finish picture.
vec3 lit_normal(vec4 finish, vec3 face)
{
    vec3 n = normalize(v_normal);
    vec3 t = v_tangent.xyz;
    // A back face: the side away from the eye is the one shown. The triangle's own normal ('face', from the
    // world point's steps across the screen, turned to the eye) says so whatever its winding or the copy's mirror.
    // A thin sheet's back is its front turned round: the whole frame is turned (normal, tangent and bitangent),
    // so a bump on the front is a dent seen from behind, as it is.
    float side = m_mode.y > 0.5 && dot(n, face) < 0.0 ? -1.0 : 1.0;
    n *= side;
    t *= side;
    t -= n * dot(n, t);
    float t_len = length(t);
    if (t_len > 1e-6) {
        t /= t_len;
        vec3 b = cross(n, t) * (v_tangent.w < 0.0 ? -1.0 : 1.0) * side;   // cross(-n, -t) is cross(n, t): turned here
        vec2 lean = (finish.rg * 255.0 - 128.0) / 127.0;   // a byte of 128 is "no lean": exactly 0
        float up = sqrt(max(1.0 - dot(lean, lean), 0.0));
        // glTF's scale: the stored normal's x and y times it, then made length 1 (at 1: the stored normal itself).
        n = normalize(t * (lean.x * m_finish.z) + b * (lean.y * m_finish.z) + n * max(up, 0.05));
    }
    return n;
}

void main()
{
    // What changes from pixel to pixel, taken first, while every pixel of the triangle still runs (a pixel left
    // out below would leave its neighbours' steps undefined).
    vec3 dwx = dFdx(v_world), dwy = dFdy(v_world);   // also the decals' (engine_decals3d.glsl)
    vec3 face = cross(dwx, dwy);
    vec4 colour = texture(colour_map, v_uv);
    vec4 finish = texture(finish_map, v_uv);
    vec4 light_px = texture(light_map, v_uv);
    vec3 to_eye = eye_time.xyz - v_world;
    if (dot(face, to_eye) < 0.0) face = -face;
    Surface s;
    s.n = lit_normal(finish, face);
    vec3 dnx = dFdx(s.n), dny = dFdy(s.n);
#ifdef MODEL3D_CUT
    // Every step across the screen is taken: now a pixel the material leaves out may go.
    float coverage = colour.a * m_base.a * v_tint.a;
    if (pbr3_keeps(m_mode.x, coverage, m_glow.a, pbr3_dither(uint(gl_FragCoord.x), uint(gl_FragCoord.y))) < 0.5) discard;
#endif
    vec3 base = colour.rgb * m_base.rgb * v_tint.rgb;
    float metallic = clamp(finish.a * m_finish.x, 0.0, 1.0);
    float roughness = clamp(finish.b * m_finish.y, 0.0, 1.0);
    // DECALS change the surface before it is lit. Their numbers are the brush faces' (shine: how much of the
    // surface is a mirror, gloss: how sharp, both 0..1), so the model's roughness goes in as both (a smoothness,
    // 1 - roughness) and comes back as the rougher of the two: a wet pool (shine and gloss high) lowers it, a
    // matte mark (shine 0) makes it chalk, no decal leaves it as it was. The mark's colour is the new base
    // colour (laid over it or multiplying it); the metalness under a mark is kept (the decals' rule has no word
    // for it). Their glow is added as the model's own glow is, after the light.
    float decal_shine = 1.0 - roughness, decal_gloss = 1.0 - roughness;
    vec3 decal_glow = decals_apply(normalize(v_normal), dwx, dwy, base, decal_shine, decal_gloss);
    roughness = clamp(1.0 - min(decal_shine, decal_gloss), 0.0, 1.0);

    float dist = length(to_eye);
    s.view = to_eye / max(dist, 1e-4);
    s.nv = max(dot(s.n, s.view), 1e-4);
    s.matt = vec3(pbr3_matt(base.r, metallic, s.nv), pbr3_matt(base.g, metallic, s.nv), pbr3_matt(base.b, metallic, s.nv));
    s.f0 = vec3(pbr3_f0(base.r, metallic), pbr3_f0(base.g, metallic), pbr3_f0(base.b, metallic));
    // Specular anti-aliasing (engine_lit3d.glsl's antialiased_gloss, the same sum on alpha^2): the normal's spread
    // within the pixel widens the highlight, never by more than 0.18, so an edge between two faces stays sharp.
    float spread = detail.z > 0.0 ? min(0.5 * (dot(dnx, dnx) + dot(dny, dny)) * detail.z, 0.18) : 0.0;
    s.a2 = min(pbr3_alpha2(roughness) + spread, 1.0);

    // The sun: shadowed by its maps and a planet sky's clouds, through a planet's air (engine_air3d.glsl).
    vec3 color = vec3(0.0);
    if (dot(s.n, sun_dir.xyz) > 0.0) {
        float sun_in = sun_visible();
        if (sky_kind.a > 0.5 && atmos.y > 0.0) {
            vec2 above = v_world.xz + sun_dir.xz / max(sun_dir.y, 0.1) * (look_cloud.x - v_world.y);
            sun_in *= 1.0 - look_cloud2.x * cloud_density(above);
        }
        color += reflect_light(s, sun_dir.xyz, sun_color.rgb * air_sunlight(v_world) * sun_in);
    }
    color += lamps_reflect(s);

    // All round: the matt layer by the ambient and sky light, the mirror by the environment, both occluded.
    float occlusion = pbr3_occlusion(light_px.a, m_finish.w);
    vec3 around = ambient.rgb + sky_up.rgb * clamp(s.n.y * 0.5 + 0.5, 0.0, 1.0);
    around = probe_ambient(v_world, s.n, around);   // the probes' light where a block holds the pixel
    float rough = sqrt(s.a2 > 0.0 ? sqrt(s.a2) : 0.0);   // the roughness the widened alpha^2 stands for
    vec3 mirror = s.f0 * pbr3_env_scale(rough, s.nv) + vec3(pbr3_env_bias(rough, s.nv));
    color += (s.matt * around + mirror * environment(reflect(-s.view, s.n), rough, around)) * occlusion;

    color += light_px.rgb * m_glow.rgb + decal_glow;   // the glow (the material's and the decals'): light of its own, not lit
    color = air_fog(color, to_eye, dist, v_air_in, v_air_through);   // the fog, or a planet's air from high up (engine_air3d.glsl)
    out_color = vec4(color, opaque_alpha());
}
