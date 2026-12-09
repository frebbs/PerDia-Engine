// assets/shaders/engine_volume3d.frag: a volume, ray-marched (render3d/depth3d_volume.h)
// Runs once per pixel the box covers (only its faces turned away from the
// eye are kept, so exactly once, outside the box or inside it). It works out:
//   - the RAY from the eye through this pixel, in the box's own units (the
//     cube -1..1), and where it enters and leaves the cube (the slab test,
//     as depth3_volume_hit in render3d/depth3d_volume.c); an eye inside
//     starts where it is;
//   - where a SOLID stops it: the scene's depth behind this pixel is the
//     opaque picture's alpha (near / distance ahead, 0: nothing there).
//     This face's own depth and its distance along the ray are both known,
//     and along one ray a distance is proportional to the depth's inverse,
//     so the solid's distance along the ray is this face's times the ratio;
//   - the MARCH: even steps from the entry to the end, each pixel starting
//     a different fraction of a step in (a fixed dither: no rings), each
//     step reading the texture: rgb light given off per unit of length, a
//     the extinction per unit of length. Front to back: the light of each
//     step dimmed by all that lies in front of it (the TRANSMITTANCE), a
//     step's own light worked out exactly for a stretch of even stuff. It
//     stops once less than 0.4 % of what is behind could still show;
//   - the FOG between the eye and the volume (the lit pass's own sums).
// Output: PREMULTIPLIED, for result = src + dst x (1 - src.a): the light,
// and as alpha how much of what is behind it hides.
#version 450

layout(location = 0) in vec3 v_world;
layout(location = 1) flat in vec3 v_outward;

// Sampler 0: the opaque picture, one sample a pixel (its alpha is the depth).
// Sampler 1: the volume (rgb light, a extinction), blended between texels.
layout(set = 2, binding = 0) uniform sampler2D scene_map;
layout(set = 2, binding = 1) uniform sampler3D volume_map;

layout(location = 0) out vec4 out_color;

// The first rows of the block Scene (Depth3FragmentUniforms in
// render3d/depth3d_internal.h; engine_lit3d.glsl declares all of it): what
// the fog needs. The rest is pushed and not read.
layout(set = 3, binding = 0) uniform Scene {
    vec4 eye_time;      // xyz: the camera
    vec4 fog;           // rgb: fog colour, a: density per metre
    vec4 sun_dir;       // xyz: towards the sun
    vec4 sun_color;     // rgb
    vec4 ambient;
    vec4 sky_up;
    vec4 planet;
    vec4 planet_color;
    vec4 sky_kind;      // a: which sky
    vec4 shadow;
    vec4 atmos;         // z: fog falloff per metre up, w: sun scatter
};

// Depth3VolumeUniforms in render3d/depth3d_volume_internal.h: the fragment shader's second block.
layout(set = 3, binding = 1) uniform Volume {
    vec4 centre;   // xyz: the box's middle
    vec4 axis_x;   // xyz: its first axis (length 1), w: half its size along it
    vec4 axis_y;
    vec4 axis_z;
    vec4 march;    // x: brightness, y: density, z: one step (world units), w: the most steps
    vec4 surface;  // x: a SURFACE's level (0: a haze), y: its shine 0..1, z: its gloss 0..1
    vec4 surface_light;   // x: the scene's studio strength, y: its highlight ceiling (0: none)
};

// engine_lit3d.glsl's fog_tint and fog_clear, the same sums (that file
// cannot be included: it declares the lit pass's samplers and buffers).
vec3 fog_tint(vec3 dir)
{
    float toward = max(dot(dir, sun_dir.xyz), 0.0);
    float glow = pow(toward, 6.0) * 0.35 + pow(toward, 32.0) * 0.4;
    return fog.rgb + sun_color.rgb * atmos.w * glow * sky_kind.a;
}

float fog_clear(float dist, float y0, float y1)
{
    float k = atmos.z;
    float base = fog.a * exp(-k * clamp(y0, -50.0, 500.0));
    if (base <= 0.0) return 1.0;
    float x = max(k * (y1 - y0), -60.0);
    float along = abs(x) > 1e-3 ? (1.0 - exp(-x)) / x : 1.0;
    return exp(-base * dist * along);
}

// ---- A SURFACE (render3d/depth3d_volume.h, "A SURFACE") ------------------------------

// The field at a point of the cube -1..1: the texel's a times the density.
float field(vec3 at) { return max(textureLod(volume_map, at * 0.5 + 0.5, 0.0).a, 0.0) * march.y; }

// engine_lit3d.glsl's studio_light, the same sums (that file cannot be
// included here): what a shiny face mirrors under a black sky.
vec3 studio_light(vec3 r, float gloss)
{
    float soft = mix(0.55, 0.06, gloss);
    vec3 c = mix(vec3(0.03, 0.033, 0.04), vec3(0.20, 0.22, 0.27), smoothstep(-soft, soft, r.y));
    c += vec3(0.16, 0.18, 0.22) * smoothstep(-0.1 - soft, 0.9, r.y);
    float lamp = smoothstep(0.80 - soft, 0.80 + 0.5 * soft, r.y);
    c += vec3(1.0, 0.98, 0.94) * lamp;
    float side = normalize(vec2(0.8, 0.6)).x * r.x + normalize(vec2(0.8, 0.6)).y * r.z;
    float strip = smoothstep(0.72 - soft, 0.72 + 0.5 * soft, side) * smoothstep(soft + 0.45, 0.25 - soft, abs(r.y - 0.25));
    c += vec3(0.50, 0.56, 0.66) * strip;
    return c;
}

// The surface's colour at the cube's point 'at', seen along 'dir' (world):
// lit by the sun (less where the field itself stands between the point and
// the sun), the ambient light, a highlight and the studio.
vec3 surface_color(vec3 at, vec3 dir, mat3 frame, vec3 half_size)
{
    // THE NORMAL: the field falls off fastest straight out of the surface.
    // Six texels round the point give its slope along each of the cube's
    // axes (a "central difference"); one texel apart, so the slope is the
    // field's own and not the blur between two texels.
    vec3 e = 2.0 / vec3(textureSize(volume_map, 0));   // one texel, in the cube's units
    vec3 slope = vec3(field(at + vec3(e.x, 0.0, 0.0)) - field(at - vec3(e.x, 0.0, 0.0)),
                      field(at + vec3(0.0, e.y, 0.0)) - field(at - vec3(0.0, e.y, 0.0)),
                      field(at + vec3(0.0, 0.0, e.z)) - field(at - vec3(0.0, 0.0, e.z))) / (2.0 * e);
    // From the cube to the world: a slope per cube unit is a slope per
    // half_size metres along that axis, then the axes turn it.
    vec3 n = frame * (-slope / half_size);
    float len = length(n);
    n = len > 1e-9 ? n / len : -dir;
    if (dot(n, dir) > 0.0) n = -n;   // seen from inside (the eye in the stuff): the side that faces the eye

    vec3 albedo = max(textureLod(volume_map, at * 0.5 + 0.5, 0.0).rgb, vec3(0.0)) * march.x;

    // ITS OWN SHADOW: twelve steps towards the sun through the field, a
    // step growing as it goes; each step inside the stuff (the field over
    // the level) takes some of the sun away. Started a little out of the
    // surface, or the surface would shade itself everywhere.
    vec3 sun_cube = (sun_dir.xyz * frame) / half_size;   // towards the sun, in the cube's units
    float sun_in = 1.0;
    float t = 2.5 * march.z;
    for (int i = 0; i < 12; i++) {
        vec3 q = at + sun_cube * t;
        if (any(greaterThan(abs(q), vec3(1.0)))) break;   // out of the box: nothing more in the way
        sun_in *= 1.0 - 0.45 * smoothstep(surface.x * 0.8, surface.x * 1.6, field(q));
        t += march.z * (1.5 + 0.35 * float(i));
    }

    float facing = max(dot(n, sun_dir.xyz), 0.0);
    vec3 light = sun_color.rgb * (facing * sun_in) + ambient.rgb + sky_up.rgb * max(n.y, 0.0);
    vec3 color = albedo * light;

    float shine = surface.y, gloss = surface.z;
    if (shine > 0.0) {
        // As engine_depth3d.frag's shiny: Blinn-Phong's highlight with its
        // ceiling, the studio mirrored, more of a mirror at a grazing angle.
        vec3 view = -dir;
        float power = mix(16.0, 512.0, gloss * gloss);
        vec3 h = normalize(sun_dir.xyz + view);
        float peak = pow(max(dot(n, h), 0.0), power) * (power + 8.0) * 0.125;
        if (surface_light.y > 0.0) peak = min(peak, surface_light.y);
        vec3 spec = sun_color.rgb * (peak * sun_in * step(0.0, dot(n, sun_dir.xyz)));
        vec3 env = studio_light(reflect(dir, n), gloss) * surface_light.x;
        float fres = pow(1.0 - max(dot(n, view), 0.0), 5.0);
        float mirror = shine + (1.0 - shine) * fres * shine * (0.25 + 0.75 * gloss);
        vec3 hue = albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 0.05);
        vec3 tint = mix(hue, vec3(1.0), fres);
        color = albedo * light * (1.0 - 0.8 * mirror) + (env + spec) * tint * mirror;
    }
    return color;
}

// A fixed dither 0..1 for this pixel ("interleaved gradient noise"):
// neighbours differ a lot, so the steps' rings break up into a fine grain.
float dither()
{
    return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
}

void main()
{
    vec3 eye = eye_time.xyz;
    vec3 to_face = v_world - eye;
    if (dot(v_outward, to_face) <= 0.0) discard;   // a face turned towards the eye: its far face draws this pixel
    float face_dist = length(to_face);
    vec3 dir = to_face / max(face_dist, 1e-6);

    // The ray in the box's own units: the cube -1..1.
    vec3 half_size = vec3(axis_x.w, axis_y.w, axis_z.w);
    mat3 frame = mat3(axis_x.xyz, axis_y.xyz, axis_z.xyz);
    vec3 o = ((eye - centre.xyz) * frame) / half_size;   // v * M: the dot of v with each column
    vec3 s = (dir * frame) / half_size;
    // The slab test (a direction along no axis at all is given a tiny one: no division by 0).
    vec3 inv = 1.0 / mix(s, vec3(1e-12), lessThan(abs(s), vec3(1e-12)));
    vec3 ta = (-1.0 - o) * inv, tb = (1.0 - o) * inv;
    vec3 tmin = min(ta, tb), tmax = max(ta, tb);
    float t0 = max(max(max(tmin.x, tmin.y), tmin.z), 0.0);
    float t1 = min(min(tmax.x, tmax.y), tmax.z);

    // The first solid along the ray: this face's distance times its depth over the scene's.
    float scene_depth = texelFetch(scene_map, ivec2(gl_FragCoord.xy), 0).a;
    if (scene_depth > 0.0) t1 = min(t1, face_dist * gl_FragCoord.z / scene_depth);
    if (t1 <= t0) discard;

    float step_len = march.z;
    int most = int(march.w);
    float jitter = dither();

    if (surface.x > 0.0) {
        // A SURFACE: walk until the field first reaches the level, then
        // halve the last step five times to find where (1/32 of a step).
        float before = t0, found = -1.0;
        for (int i = 0; i < most; i++) {
            float a = min(t0 + (float(i) + jitter) * step_len, t1);
            if (field(o + s * a) >= surface.x) { found = a; break; }
            before = a;
            if (a >= t1) break;
        }
        if (found < 0.0) discard;   // the ray leaves the box, or meets a solid, before any surface
        float lo = before, hi = found;
        for (int k = 0; k < 5; k++) {
            float mid = 0.5 * (lo + hi);
            if (field(o + s * mid) >= surface.x) hi = mid; else lo = mid;
        }
        vec3 lit = surface_color(o + s * hi, dir, frame, half_size);
        float clear_s = fog_clear(hi, eye.y, eye.y + dir.y * hi);
        out_color = vec4(lit * clear_s + fog_tint(dir) * (1.0 - clear_s), 1.0);   // solid: it hides what is behind
        return;
    }

    vec3 light = vec3(0.0);
    float through = 1.0;   // the transmittance: how much of what lies behind still shows
    for (int i = 0; i < most; i++) {
        float a = t0 + float(i) * step_len;
        if (a >= t1) break;
        float len = min(step_len, t1 - a);                // the last step may be a part one
        vec3 at = o + s * (a + jitter * len);             // a point of this step, in the cube
        vec4 texel = textureLod(volume_map, at * 0.5 + 0.5, 0.0);
        vec3 glow = max(texel.rgb, vec3(0.0)) * march.x;
        float sigma = max(texel.a, 0.0) * march.y;
        // A stretch of even stuff: it lets e^(-sigma len) through, and the
        // light it gives off, dimmed on its way out of itself, adds up to
        // glow (1 - e^(-sigma len)) / sigma (glow x len when sigma is ~0).
        float pass_through = exp(-sigma * len);
        light += through * (sigma > 1e-5 ? glow * ((1.0 - pass_through) / sigma) : glow * len);
        through *= pass_through;
        if (through < 0.004) {
            through = 0.0;
            break;
        }
    }
    float cover = 1.0 - through;
    // The fog in front of it: its light dimmed, and where it hides what is
    // behind, the fog's own colour put back in front.
    float clear = fog_clear(t0, eye.y, eye.y + dir.y * t0);
    vec3 color = light * clear + fog_tint(dir) * ((1.0 - clear) * cover);
    out_color = vec4(color, cover);
}
