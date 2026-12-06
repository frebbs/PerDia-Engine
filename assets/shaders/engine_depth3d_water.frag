// assets/shaders/engine_depth3d_water.frag: the water's look (render3d/depth3d_water.h)
// Runs once per pixel of the water. Its NORMAL is worked out here from the
// same waves the vertex shader moved it by (engine_water3d.glsl), each faded
// by the pixel's own size (a wave fewer than four pixels long would only
// shimmer); what the faded waves took away widens the sun's glitter
// instead, so far water turns into a smooth, softly bright mirror. Ripples
// (splashes, wakes) add rings of small waves and foam. Then:
//   - a FRESNEL mix: seen from above, the water's own colour (shallow to
//     deep by the depth over the shore's ground), seen edge-on, the sky
//     mirrored (the zenith and the fog's horizon colour, the sun's glow);
//   - the sun's glitter (its shadow taken off) and the lamps' reflections;
//   - foam on pinched crests (the waves' steepness) and where it is
//     shallow over the shore, broken up by drifting noise;
//   - the water's alpha: how much of the ground under it is hidden (with
//     a shore: by the depth over it; without one: all of it);
//   - fog, as engine_depth3d.frag fogs everything (fog_tint and fog_clear are
//     copies of its own: change them together).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_rest;
layout(location = 2) in vec3 v_shadow;
layout(location = 3) in vec3 v_shadow_far;

// SDL_GPU's rule for SPIR-V: fragment-shader samplers live in set 2.
layout(set = 2, binding = 0) uniform sampler2DShadow shadow_map;   // the pass's (engine_depth3d.frag's)
layout(set = 2, binding = 1) uniform sampler2D shore_map;          // the shore's height field (level 0, read texel by texel)
// The lit pass's many lights (render3d/depth3d_lights.c), as engine_depth3d.frag reads them.
layout(std430, set = 2, binding = 2) readonly buffer Lamps { vec4 lamp[]; };
layout(std430, set = 2, binding = 3) readonly buffer Clusters { uint cluster[]; };

layout(location = 0) out vec4 out_color;

#include "engine_water3d.glsl"

const float RIPPLE_LIFE = 4.0;      // DEPTH3_WATER_RIPPLE_LIFE
const float RIPPLE_LENGTH = 0.8;    // metres between a ripple's rings
const float PI = 3.14159265;
const int CLUSTER_X = 16;         // DEPTH3_CLUSTER_X, _Y, _SLICES (render3d/depth3d_lights.h)
const int CLUSTER_Y = 9;
const int CLUSTER_SLICES = 24;

float hash2(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

float noise2(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash2(i), hash2(i + vec2(1, 0)), u.x), mix(hash2(i + vec2(0, 1)), hash2(i + vec2(1, 1)), u.x), u.y);
}

// engine_depth3d.frag's fog colour looking along 'dir' (warmer towards the sun).
vec3 fog_tint(vec3 dir)
{
    float toward = max(dot(dir, sun_dir.xyz), 0.0);
    float glow = pow(toward, 6.0) * 0.35 + pow(toward, 32.0) * 0.4;
    return fog.rgb + sun_color.rgb * air.y * glow * sun_dir.w;
}

// engine_depth3d.frag's clear share of the air between the eye and a point.
float fog_clear(float dist, float y0, float y1)
{
    float k = air.x;
    float base = fog.a * exp(-k * clamp(y0, -50.0, 500.0));
    if (base <= 0.0) return 1.0;   // no fog at all (and no 0 x infinity below)
    // A point far below the eye (a planet's ground, kilometres down): exp(-x)
    // would overflow to infinity. Past 60 the fog is wholly thick anyway.
    float x = max(k * (y1 - y0), -60.0);
    float along = abs(x) > 1e-3 ? (1.0 - exp(-x)) / x : 1.0;
    return exp(-base * dist * along);
}

// engine_depth3d.frag's shadow lookups (nine filtered samples in one cascade).
float shadow_lookup(vec3 s, float cascade)
{
    vec2 texel = vec2(0.5, 1.0) * sky_up.a;
    vec2 uv = vec2((s.x * 0.5 + 0.5 + cascade) * 0.5, 0.5 - s.y * 0.5);
    float lo = cascade * 0.5 + texel.x * 2.0, hi = cascade * 0.5 + 0.5 - texel.x * 2.0;
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            vec2 p = uv + vec2(x, y) * texel * 1.2;
            p.x = clamp(p.x, lo, hi);
            lit += textureLod(shadow_map, vec3(p, s.z), 0.0);
        }
    }
    return lit / 9.0;
}

float sun_visible()
{
    if (sun_color.a <= 0.0) return 1.0;
    float near_edge = max(abs(v_shadow.x), abs(v_shadow.y));
    float far_edge = max(abs(v_shadow_far.x), abs(v_shadow_far.y));
    float lit;
    if (near_edge < 0.9 && v_shadow.z < 1.0) {
        lit = shadow_lookup(v_shadow, 0.0);
    } else if (far_edge < 1.0 && v_shadow_far.z < 1.0) {
        lit = mix(shadow_lookup(v_shadow_far, 1.0), 1.0, smoothstep(0.85, 1.0, far_edge));
    } else {
        return 1.0;
    }
    return mix(1.0, lit, sun_color.a);
}

// The shore's ground under the world point 'xz' (metres): the height field's
// four texels round it, blended (texel (x, z) is at x, z times metres a texel; it wraps).
float shore_height(vec2 xz)
{
    vec2 t = xz / shore.z;
    vec2 i = floor(t), f = t - i;
    ivec2 a = ivec2(i), mask = ivec2(int(shore.y) - 1);
    float h00 = texelFetch(shore_map, a & mask, 0).r, h10 = texelFetch(shore_map, (a + ivec2(1, 0)) & mask, 0).r;
    float h01 = texelFetch(shore_map, (a + ivec2(0, 1)) & mask, 0).r, h11 = texelFetch(shore_map, (a + ivec2(1, 1)) & mask, 0).r;
    return mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
}

// The sky mirrored along 'dir' (length 1, looking up): the fog's colour at
// the horizon rising to the zenith's, with the sun's glow (as engine_depth3d.frag's
// atmosphere, less its clouds and planet); in space, the fog's colour.
vec3 sky_colour(vec3 dir)
{
    vec3 horizon = fog_tint(dir);
    if (sun_dir.w < 0.5) return horizon;
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 color = mix(horizon, zenith.rgb, pow(up, 0.55));
    float to_sun = max(dot(dir, sun_dir.xyz), 0.0);
    color += sun_color.rgb * (pow(to_sun, 6.0) * 0.18 + pow(to_sun, 40.0) * 0.25) * (1.0 - 0.5 * up);
    return color;
}

// engine_lit3d.glsl's LAMP_MAX and lamp_list (a copy: change the two together).
// HARD CAPS on the lights' lists (read from a buffer, so never trusted to
// bound a loop): a list is at most LAMP_MAX long and never runs past the
// end of the buffer, a light's number is below LAMP_MAX, and the box is
// worked out in floats clamped before they become integers (a NaN or an
// infinity turned into an int is undefined: it could pick a box anywhere).
// A wrong list then shades wrongly for a frame; it can never keep the GPU
// looping or reading outside its buffers (a lost device).
const uint LAMP_MAX = 1024u;   // DEPTH3_MAX_SHADED_LIGHTS (render3d/depth3d_lights.h)

// This pixel's box of the view (its tile on the screen, its slice of
// distance: the same arithmetic as depth3_light_slice): where its list of
// lights starts in 'cluster' ('first') and how many it holds, capped.
uint lamp_list(out uint first)
{
    first = 0u;
    float ahead = light_depth.x / max(gl_FragCoord.z, 1e-9);   // reversed depth: depth = near / distance
    float s = ahead < light_depth.y ? 0.0 : 1.0 + floor(log(ahead / light_depth.y) * light_grid.z);
    if (!(s >= 0.0)) s = 0.0;   // also a NaN
    int slice = int(min(s, float(CLUSTER_SLICES - 1)));
    vec2 t = gl_FragCoord.xy / max(light_grid.xy, vec2(1.0));
    t = clamp(t, vec2(0.0), vec2(float(CLUSTER_X - 1), float(CLUSTER_Y - 1)));
    if (!(t.x >= 0.0) || !(t.y >= 0.0)) t = vec2(0.0);
    ivec2 tile = ivec2(t);
    uint box = uint((slice * CLUSTER_Y + tile.y) * CLUSTER_X + tile.x);
    uint total = uint(cluster.length());
    if (box * 2u + 1u >= total) return 0u;
    first = cluster[box * 2u];
    if (first >= total) return 0u;
    return min(min(cluster[box * 2u + 1u], LAMP_MAX), total - first);
}

// The point and spot lights reaching this pixel (engine_depth3d.frag's
// lamps_light: the same boxes, the same fall-off): the light they shed on
// the water's body into 'diffuse', their glints along the reflected ray
// 'r' into 'spec' (seen over a wider reach than they light: a lamp on a
// quay draws a long streak on the water).
void lamps_light(vec3 n, vec3 r, out vec3 diffuse, out vec3 spec)
{
    diffuse = vec3(0.0);
    spec = vec3(0.0);
    if (light_grid.w < 0.5) return;   // no lights this frame: nothing to read
    uint first;
    uint count = lamp_list(first);   // capped: see LAMP_MAX
    for (uint k = 0u; k < count; k++) {
        uint i = min(cluster[first + k], LAMP_MAX - 1u) * 3u;
        vec4 place = lamp[i], color = lamp[i + 1u], cone = lamp[i + 2u];
        vec3 d = place.xyz - v_world;
        float len = length(d);
        vec3 to_light = d / max(len, 1e-4);
        float fall = clamp(1.0 - len / place.w, 0.0, 1.0);
        float spot = smoothstep(cone.w, color.a, dot(-to_light, cone.xyz));
        diffuse += color.rgb * (fall * fall * spot * max(dot(n, to_light), 0.0));
        float wide = clamp(1.0 - len / (place.w * 1.5), 0.0, 1.0);
        spec += color.rgb * (pow(max(dot(r, to_light), 0.0), 60.0) * wide * spot);
    }
}

// SURFACE ONLY (Depth3Water.surface_only: a planet's sea, render3d/depth3d_sea.h):
// what lies under the water is the lit pass's, already shaded as seen through
// it (the seabed, the water's own colour by its depth), so the water adds its
// surface alone. Blended as out = colour x alpha + under x (1 - alpha), so
// alpha is the Fresnel share (more foam: more of it) and the colour is the
// reflection, the glitter and the foam divided by it. It fades out between
// air.z and air.w metres from the eye, where the lit pass's sea takes over
// with the same waves; the fog tints its colour, not its share (what is under
// it is fogged by the lit pass already).
vec4 surface_only(float fresnel, vec3 sky, vec3 spec, vec3 foam_lit, float foam_amount, float dist, vec3 v)
{
    float share = mix(fresnel, 1.0, foam_amount);
    vec3 own = mix(sky * fresnel + spec, foam_lit, foam_amount) / max(share, 1e-3);
    float keep = air.w > 0.0 ? 1.0 - smoothstep(air.z, air.w, dist) : 1.0;
    float clear = fog_clear(dist, eye.y, v_world.y);
    return vec4(mix(fog_tint(-v), own, clear), share * keep);
}

void main()
{
    // The pixel's size on the water (metres): how fine a wave it can show.
    vec2 rest = v_rest.xz;
    vec2 foot = max(abs(dFdx(rest)), abs(dFdy(rest)));
    float pixel = max(max(foot.x, foot.y), 1e-4);
    float t_now = counts.w;

    // The waves' normal, each faded by the pixel; 'pinch': how squeezed the
    // surface is at a crest (foam); 'lost': the slope the faded waves had.
    vec3 n = vec3(0.0, 1.0, 0.0);
    float pinch = 0.0, lost = 0.0;
    int waves = int(counts.x);
    for (int i = 0; i < WATER_MAX_WAVES; i++) {
        if (i >= waves) break;
        float f = clamp((wave_b[i].z / pixel - 4.0) * 0.25, 0.0, 1.0);   // whole at 8 pixels a wave, gone at 4
        float k = wave_a[i].z;
        float t = k * dot(wave_a[i].xy, rest - origin.xy) + wave_a[i].w;
        float c = cos(t), s = sin(t);
        n.xz -= wave_a[i].xy * (k * wave_b[i].x * c * f);
        float squeeze = k * wave_b[i].y * s * f;
        n.y -= squeeze;
        pinch += squeeze;
        float slope = k * wave_b[i].x;
        lost += (1.0 - f) * slope * slope;
    }

    // Ripples: rings of small waves spreading and dying, foam where they began.
    float foam_amount = 0.0;
    int ripples_n = int(counts.y);
    float ripple_keep = clamp((RIPPLE_LENGTH / pixel - 4.0) * 0.25, 0.0, 1.0);
    for (int r = 0; r < WATER_MAX_RIPPLES; r++) {
        if (r >= ripples_n) break;
        vec2 d = v_world.xz - ripples[r].xy;
        float dist = length(d);
        float age = ripples[r].z, strength = ripples[r].w;
        float front = 0.4 + 2.2 * age, width = 0.5 + 0.35 * age;
        float x = (dist - front) / width;
        float life = 1.0 - age / RIPPLE_LIFE;
        float env = exp(-x * x) * strength * life * life;
        float slope = env * 0.35 * cos(2.0 * PI / RIPPLE_LENGTH * (dist - front));
        n.xz -= d / max(dist, 1e-3) * slope * ripple_keep;
        lost += (1.0 - ripple_keep) * env * 0.05;
        float splash = clamp(1.0 - age / 1.5, 0.0, 1.0) * smoothstep(0.3 + 1.6 * strength, 0.0, dist);
        foam_amount += splash * strength + env * 0.25;
    }
    n = normalize(n);

    vec3 to_eye = eye.xyz - v_world;
    float dist = length(to_eye);
    vec3 v = to_eye / max(dist, 1e-4);
    // A normal facing away from the eye (a far wave's back): tipped towards it.
    float facing = dot(n, v);
    if (facing < 0.02) n = normalize(n + v * (0.02 - facing));
    float cos_v = clamp(dot(n, v), 0.0, 1.0);
    float fresnel = 0.02 + 0.98 * pow(1.0 - cos_v, 5.0);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // How deep the water is here (with a shore): its colour and see-through follow.
    float depth = 1e4;
    if (shore.x > 0.5) depth = v_rest.y - shore_height(v_world.xz);
    float deepness = 1.0 - exp(-max(depth, 0.0) / max(deep.a, 0.01));
    vec3 body_colour = mix(shallow.rgb, deep.rgb, deepness);

    float sun_in = max(dot(sun_dir.xyz, vec3(0.0, 1.0, 0.0)), 0.0) > 0.0 ? sun_visible() : 0.0;
    float sun_up = max(sun_dir.y, 0.0);
    vec3 light = ambient.rgb + sky_up.rgb + sun_color.rgb * sun_up * (0.35 + 0.65 * sun_in);
    vec3 body = body_colour * light;
    // Light through a thin crest: the shallow colour, where crests pinch.
    body += shallow.rgb * sun_color.rgb * clamp(pinch, 0.0, 1.0) * 0.35 * (0.3 + 0.7 * sun_up);

    // The sun's glitter: a sharp highlight widened by the slope the faded waves lost.
    float gloss = foam.a / (1.0 + foam.a * lost * 3.0);
    float glint = pow(max(dot(r, sun_dir.xyz), 0.0), gloss) * (gloss + 8.0) / (8.0 * PI);
    vec3 spec = sun_color.rgb * glint * sun_in * fresnel * 4.0;
    // The lamps: a little light on the water, and their reflections drawn out along it.
    vec3 lamp_diffuse, lamp_spec;
    lamps_light(n, r, lamp_diffuse, lamp_spec);
    body += body_colour * lamp_diffuse;
    spec += lamp_spec * fresnel * 6.0;

    // Foam: on squeezed crests (more in a storm), and over the shallows of the shore.
    vec2 drift = v_world.xz * 0.9 + vec2(t_now * 0.21, t_now * 0.17);
    float breakup = noise2(drift) * 0.6 + noise2(drift * 3.1) * 0.4;
    float crest = smoothstep(0.35, 0.95, pinch) * (0.4 + 0.6 * counts.z);
    foam_amount += crest * smoothstep(0.3, 0.7, breakup);
    if (shore.x > 0.5 && shallow.a > 0.0) {
        float edge = 1.0 - smoothstep(0.0, shallow.a, depth);
        float surge = 0.5 + 0.5 * sin(depth / max(shallow.a, 0.01) * 6.0 - t_now * 1.6);
        foam_amount += edge * smoothstep(0.35, 0.75, breakup * 0.7 + surge * 0.5);
    }
    foam_amount = clamp(foam_amount, 0.0, 1.0);

    vec3 color = mix(body, sky_colour(r), fresnel) + spec;
    vec3 foam_lit = foam.rgb * (ambient.rgb + sky_up.rgb + sun_color.rgb * sun_up * (0.4 + 0.6 * sun_in));
    color = mix(color, foam_lit, foam_amount);

    // See-through over a shore: the ground shows where it is shallow.
    float alpha = 1.0;
    if (shore.x > 0.5) {
        alpha = 1.0 - exp(-max(depth, 0.0) / max(deep.a * 0.5, 0.01));
        alpha = max(max(alpha, fresnel), foam_amount);
    }

    if (zenith.a > 0.5) {
        out_color = surface_only(fresnel, sky_colour(r), spec, foam_lit, foam_amount, dist, v);
        return;
    }

    // Fog, as everything else: far water fades into the fog's colour.
    float clear = fog_clear(dist, eye.y, v_world.y);
    color = mix(fog_tint(-v), color, clear);
    alpha = mix(1.0, alpha, clear);
    out_color = vec4(color, alpha);
}
