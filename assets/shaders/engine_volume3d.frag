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
