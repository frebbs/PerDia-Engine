// assets/shaders/engine_depth3d_blend.frag: the lit pass's blended quads (render3d/depth3d_blend.h)
// Runs once per pixel of every blended quad, after everything opaque is
// drawn. It works out:
//   - WHERE the pixel is in its quad (u, v from -1 to 1), from the world
//     point and the quad's two half extents;
//   - the quad's PROFILE there, a density 0..1 made from arithmetic alone
//     (no picture): an even pane, a round glow, a ragged puff, a flame, a
//     beam, a spiked flash, a ring;
//   - two FADES: towards the eye (a puff the camera walks through thins
//     away before it fills the view), and in front of a solid: the scene's
//     depth behind this pixel is read from the opaque picture's alpha
//     (scene_map), and the quad fades out over its 'soft' metres in front
//     of it, so no line shows where it cuts a floor or a wall;
//   - its LIGHT. An ALPHA quad (smoke, dust, glass) is lit as the scene is,
//     more simply: the ambient and sky light (or the irradiance probes'
//     light, read per pixel by the puff's ball normal, where a block is
//     bound: render3d/depth3d_probes.h), the sun through one filtered
//     reading of its shadow map (a puff is shaded as a ball, so its sunny
//     side is brighter), the lamps if the quad asks; then fogged as
//     everything else. A pane also mirrors the sky and the sun, more at a
//     grazing angle. An ADDED quad (fire, beams, flashes) is its own light:
//     unlit, only dimmed by the fog in front of it.
// Output: PREMULTIPLIED, for a pipeline that blends result = src + dst x
// (1 - src.a): an alpha quad writes (colour x opacity, opacity), an added
// one (light, 0). So both kinds go through one pipeline in one sorted run.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_shadow;
layout(location = 2) in vec3 v_shadow_far;
layout(location = 3) flat in vec4 v_centre;   // xyz: the quad's middle, w: metres of fade in front of a solid
layout(location = 4) flat in vec4 v_u;        // xyz: half extent along u, w: the taper
layout(location = 5) flat in vec4 v_v;        // xyz: half extent along v, w: the seed
layout(location = 6) flat in vec4 v_color;
layout(location = 7) flat in vec4 v_kind;     // x: profile, y: flags, z: the profile's number, w: glow

// The opaque picture, one sample a pixel: its alpha is the scene's depth
// (near / distance ahead; 0: nothing there). Sampler 1, after the shadow map.
layout(set = 2, binding = 1) uniform sampler2D scene_map;

layout(location = 0) out vec4 out_color;

// The shadow map, the lights, the block Scene, the fog (engine_lit3d.glsl).
// The three storage buffers come after this shader's two samplers: the
// lights, their clusters, and the irradiance probes (engine_probe3d_read.glsl).
#define LIT3D_LAMPS 2
#define LIT3D_CLUSTERS 3
#define LIT3D_PROBES 4
#include "engine_lit3d.glsl"
#include "engine_probe3d_read.glsl"

// BlendUniforms in render3d/depth3d_blend_gpu.c: the fragment shader's second block.
layout(set = 3, binding = 1) uniform Blend {
    vec4 blend_fade;   // x: the near plane, y: metres from the eye a quad is gone, z: where it starts thinning
};

const float PROFILE_FLAT  = 0.0;   // Depth3BlendProfile in render3d/depth3d_blend.h
const float PROFILE_GLOW  = 1.0;
const float PROFILE_PUFF  = 2.0;
const float PROFILE_FLAME = 3.0;
const float PROFILE_BEAM  = 4.0;
const float PROFILE_FLASH = 5.0;
const float PROFILE_RING  = 6.0;

// How much of the sun reaches this point: ONE filtered reading of the
// shadow map (the scene's faces take nine: a puff is soft already, and many
// puffs lie over each other). The near map where it reaches, else the far.
float sun_reaches()
{
    if (shadow.y <= 0.0) return 1.0;
    float near_edge = max(abs(v_shadow.x), abs(v_shadow.y));
    float far_edge = max(abs(v_shadow_far.x), abs(v_shadow_far.y));
    vec3 s;
    float cascade;
    if (near_edge < 0.95 && v_shadow.z < 1.0) {
        s = v_shadow;
        cascade = 0.0;
    } else if (far_edge < 0.95 && v_shadow_far.z < 1.0) {
        s = v_shadow_far;
        cascade = 1.0;
    } else {
        return 1.0;
    }
    vec2 uv = vec2((s.x * 0.5 + 0.5 + cascade) * 0.5, 0.5 - s.y * 0.5);
    return mix(1.0, textureLod(shadow_map, vec3(uv, s.z), 0.0), shadow.y);
}

// The lamps' light on smoke: engine_lit3d.glsl's lamps_light without a
// facing (smoke scatters light from every side), at half strength.
vec3 lamps_around()
{
    vec3 sum = vec3(0.0);
    if (light_grid.w < 0.5) return sum;
    uint first;
    uint count = lamp_list(first);   // engine_lit3d.glsl's, capped (LAMP_MAX)
    for (uint k = 0u; k < count; k++) {
        uint i = min(cluster[first + k], LAMP_MAX - 1u) * 3u;
        vec4 place = lamp[i], color = lamp[i + 1u], cone = lamp[i + 2u];
        vec3 d = place.xyz - v_world;
        float len = length(d);
        float fall = clamp(1.0 - len / place.w, 0.0, 1.0);
        float spot = smoothstep(cone.w, color.a, dot(-d / max(len, 1e-4), cone.xyz));
        sum += color.rgb * (fall * fall * spot);
    }
    return sum * 0.5;
}

// A bell from 1 at x = 0 to exactly 0 at |x| = 1 ('sharp': how narrow).
float bell(float x, float sharp)
{
    float edge = exp(-sharp);
    return max((exp(-x * x * sharp) - edge) / (1.0 - edge), 0.0);
}

// The profile's density at (u, v), 0..1 (a flash's core goes above 1), and
// its 'heat' 0..1: where an added quad whitens (a flame's foot, a flash's core).
float profile_density(float profile, vec2 uv, float seed, float param, out float heat)
{
    float t = eye_time.w;
    float r = length(uv);
    heat = 0.0;
    if (profile == PROFILE_GLOW) {
        heat = bell(r, 12.0);
        return bell(r, 4.0);
    }
    if (profile == PROFILE_PUFF) {
        // Drifting noise eats into the rim and mottles the body.
        vec2 q = uv * 1.6 + vec2(seed * 7.31, seed * 3.17 - t * 0.05);
        float n = noise2(q) * 0.65 + noise2(q * 2.7 + 5.2) * 0.35;
        float ragged = clamp(param, 0.0, 1.0);
        float edge = clamp(1.0 - r, 0.0, 1.0);   // 1 in the middle .. 0 at the rim
        float body = smoothstep(0.0, 0.7, edge + (n - 0.55) * 0.6 * ragged) * smoothstep(0.0, 0.2, edge);
        return clamp(body * mix(1.0, 0.7 + 0.6 * n, ragged), 0.0, 1.0);
    }
    if (profile == PROFILE_FLAME) {
        // u runs up the flame: h 0 at its foot, 1 at its tip. The tongue is
        // widest a fifth of the way up and sways more the higher it is.
        float h = uv.x * 0.5 + 0.5;
        float sway = (noise2(vec2(h * 2.5 - t * 2.2, seed * 9.1)) - 0.5) * 0.5 * h;
        float width = 0.85 * smoothstep(-0.05, 0.22, h) * pow(max(1.0 - h, 0.0), 0.8);
        float x = (uv.y - sway) / max(width, 1e-3);
        float body = clamp(1.0 - x * x, 0.0, 1.0);
        float lick = noise2(vec2(uv.y * 2.5 + seed * 3.3, h * 3.0 - t * 3.0)) * 0.6
                   + noise2(vec2(uv.y * 6.0 + seed, h * 7.0 - t * 5.5)) * 0.4;
        float d = body * body * mix(1.0, lick, 0.3 + 0.6 * h) * smoothstep(0.0, 0.06, h) * (1.0 - smoothstep(0.75, 1.0, h));
        heat = d * (1.0 - h) * 0.5;
        return d;
    }
    if (profile == PROFILE_BEAM) {
        float h = uv.x * 0.5 + 0.5;
        float ends = smoothstep(0.0, 0.03, h) * smoothstep(0.0, 0.03, 1.0 - h);
        float left = 1.0 - h;
        heat = bell(uv.y, 14.0) * ends;
        return bell(uv.y, 3.5) * ends * mix(1.0, left * left, clamp(param, 0.0, 1.0));
    }
    if (profile == PROFILE_FLASH) {
        // Spikes round the middle, each its own length, over a hot core.
        float spikes = param > 0.5 ? floor(param + 0.5) : 5.0;
        float k = atan(uv.y, uv.x) / 6.2831853 * spikes + seed * 0.37;
        float id = floor(k + 0.5);
        float reach = 0.55 + 0.45 * hash2(vec2(mod(id, spikes), seed));
        float off = abs(k - id) * 2.0;   // 0 on the spike's line .. 1 half way to the next
        float ray = pow(max(1.0 - off, 0.0), 3.0) * clamp(1.0 - r / reach, 0.0, 1.0);
        float core = exp(-r * r * 14.0);
        heat = core;
        return (core * 1.5 + ray * 0.9) * (1.0 - smoothstep(0.8, 1.0, r));
    }
    if (profile == PROFILE_RING) {
        float half_band = (param > 0.0 ? clamp(param, 0.02, 1.0) : 0.2) * 0.5;
        float x = (r - (1.0 - half_band)) / half_band;   // -1 at the band's inner edge, 1 at r = 1
        float k = clamp(1.0 - x * x, 0.0, 1.0);
        return k * k;
    }
    return 1.0;   // PROFILE_FLAT
}

void main()
{
    // The pixel's place in the quad: along u, then along v at the width the taper gives there.
    vec3 local = v_world - v_centre.xyz;
    float uu = dot(local, v_u.xyz) / max(dot(v_u.xyz, v_u.xyz), 1e-12);
    float width = mix(1.0, v_u.w, uu * 0.5 + 0.5);
    float vv = dot(local, v_v.xyz) / max(dot(v_v.xyz, v_v.xyz) * width, 1e-12);
    vec2 uv = vec2(uu, vv);
    float profile = v_kind.x, flags = v_kind.y;
    bool added = mod(flags, 2.0) >= 1.0;
    bool by_lamps = mod(floor(flags * 0.5), 2.0) >= 1.0;
    bool near_fade = flags >= 4.0;

    float heat;
    float density = profile_density(profile, uv, v_v.w, v_kind.z, heat);
    if (density <= 0.0) discard;

    vec3 to_eye = eye_time.xyz - v_world;
    float dist = length(to_eye);
    vec3 view = to_eye / max(dist, 1e-4);
    float fade = 1.0;
    // Towards the eye (the look's veil_near_fade; none if it is not past veil_near).
    if (near_fade && blend_fade.z > blend_fade.y) fade *= smoothstep(blend_fade.y, blend_fade.z, dist);
    // In front of a solid: depth3_blend_fade's arithmetic. A depth is near / distance ahead.
    if (v_centre.w > 0.0) {
        float scene_depth = texelFetch(scene_map, ivec2(gl_FragCoord.xy), 0).a;
        float scene_ahead = blend_fade.x / max(scene_depth, 1e-9);
        float ahead = blend_fade.x / max(gl_FragCoord.z, 1e-9);
        float k = clamp((scene_ahead - ahead) / v_centre.w, 0.0, 1.0);
        fade *= k * k * (3.0 - 2.0 * k);
    }
    if (fade <= 0.0) discard;

    float clear = fog_clear(dist, fog_height(eye_time.xyz), fog_height(v_world));   // heights over a planet with air (engine_air3d.glsl)
    if (added) {
        // Its own light. The hottest part whitens and brightens (it blooms).
        vec3 light = v_color.rgb;
        float top = max(light.r, max(light.g, light.b));
        light = mix(light, top * vec3(1.0, 0.92, 0.75), heat * 0.6) * (1.0 + heat);
        out_color = vec4(light * (v_color.a * density * fade * clear), 0.0);
        return;
    }

    // The quad's frame: T along u, B along v, N out of it towards the eye.
    vec3 T = normalize(v_u.xyz), B = normalize(v_v.xyz);
    vec3 N = normalize(cross(T, B));
    if (dot(N, to_eye) < 0.0) N = -N;
    vec3 n = N;
    if (profile == PROFILE_PUFF || profile == PROFILE_GLOW) {
        // Shaded as a ball: the normal leans outwards towards the rim.
        float r2 = min(dot(uv, uv), 1.0);
        n = normalize(T * uv.x + B * uv.y + N * (sqrt(1.0 - r2) + 0.25));
    }
    vec3 light = ambient.rgb + sky_up.rgb * clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    light = probe_ambient(v_world, n, light);   // per pixel, by the ball's normal: the probes' light where a block holds it
    float sun_in = sun_reaches();
    // "Wrapped": smoke and thin glass are lit a little from behind too.
    light += sun_color.rgb * (clamp(dot(n, sun_dir.xyz) * 0.6 + 0.4, 0.0, 1.0) * sun_in);
    if (by_lamps) light += lamps_around();
    vec3 color = v_color.rgb * (light + v_kind.w);
    float alpha = clamp(v_color.a * density, 0.0, 1.0);
    vec3 mirrored = vec3(0.0);
    if (profile == PROFILE_FLAT) {
        // A pane: it mirrors the sky and the sun, 4 % head on, all of it at a
        // grazing angle (Schlick's Fresnel term), where it also hides more.
        float fres = pow(1.0 - abs(dot(N, view)), 5.0);
        float mirror = 0.04 + 0.96 * fres;
        vec3 ray = reflect(-view, N);
        vec3 sky = fog_tint(ray);
        if (sky_kind.a > 0.5) sky = mix(sky, sky_kind.rgb, pow(clamp(ray.y, 0.0, 1.0), 0.55));
        sky = probe_mirror(v_world, ray, sky);   // a pane in a room mirrors the room's light, not the sky
        mirrored = (sky + sun_color.rgb * (sun_in * highlight(N, sun_dir.xyz, view, 400.0))) * mirror;
        alpha += (1.0 - alpha) * fres * 0.7;
    }
    color = mix(fog_tint(-view), color, clear);
    out_color = vec4((color * alpha + mirrored * clear) * fade, alpha * fade);
}
