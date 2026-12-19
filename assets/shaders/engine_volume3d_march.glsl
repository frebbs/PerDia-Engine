// assets/shaders/engine_volume3d_march.glsl: the march through a volume
// (render3d/depth3d_volume.h), shared by the pixel shader that marches every
// pixel (engine_volume3d.frag) and the compute shader that marches one pixel
// in 2 x 2 or 4 x 4 (engine_volume3d_march.comp). Not compiled alone (no
// #version). The includer declares first: engine_volume3d_block.glsl's blocks,
// and the samplers volume_map (sampler3D: the volume), light_map (sampler3D:
// a medium's light texture) and shadow_map (sampler2DShadow: the sun's);
// with VOLUME_TEXEL_ONLY defined only the fog's and the texel's functions
// are taken, and only volume_map is needed (engine_volume3d_light.comp).
//
// THE SUMS are render3d/depth3d_volume_optics.c's (depth3_volume_reference),
// which the tests check against closed forms: change one, change the other.
// Each step is a stretch of even stuff: it lets T_step = e^(-sigma len)
// through, and its own light J adds J (1 - T_step) / sigma, dimmed by all
// that lies in front of it (Beer-Lambert). A GLOW's J is its texel's rgb; a
// MEDIUM's is sigma_s S: the albedo x sigma times the light arriving there
// (each light x Henyey-Greenstein's phase x what is left of it, and the
// ambient light), with a light's irradiance PI x its colour.

const float VOLUME_PI = 3.14159265;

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

// The colour ramp at 'value' (depth3_volume_ramp_at): blended between the
// two stops round it, the first stop's below them all, the last's above.
vec4 ramp_color_at(float value)
{
    int n = int(kind.y);
    int i = 0;
    while (i < n - 2 && value >= ramp_at[(i + 1) / 4][(i + 1) % 4]) i++;
    float lo = ramp_at[i / 4][i % 4], hi = ramp_at[(i + 1) / 4][(i + 1) % 4];
    float f = hi > lo ? clamp((value - lo) / (hi - lo), 0.0, 1.0) : (value >= hi ? 1.0 : 0.0);
    return mix(ramp_color[i], ramp_color[i + 1], f);
}

// The texel the kind reads at the cube point 'at' (-1..1): the volume's,
// blended between its eight nearest texels, through the ramp if there is one.
vec4 volume_texel(vec3 at)
{
    vec4 t = textureLod(volume_map, at * 0.5 + 0.5, 0.0);
    return kind.y >= 2.0 ? ramp_color_at(t.r) : t;
}

#ifndef VOLUME_TEXEL_ONLY   // the light texture's shader reads the texels only (no light_map, no shadow_map)

// Henyey-Greenstein's phase function per steradian (depth3_volume_phase).
float hg_phase(float cos_theta, float g)
{
    float denom = 1.0 + g * g - 2.0 * g * clamp(cos_theta, -1.0, 1.0);
    return (1.0 - g * g) / (4.0 * VOLUME_PI * denom * sqrt(denom));
}

// How much of the sun the pass's solids let through to the world point 'x'
// (0..1): one filtered tap of the near shadow map where it reaches, else the
// far one, else none (as engine_lit3d.glsl's, without the soft blur: the
// medium's own blur is the steps). On purpose the scene's shadow STRENGTH
// is not applied: on a face it stands for the sky's light filling a shadow,
// which a medium takes from its ambient term; a part-strength shadow would
// leak the sun into every shadow, and a forward-scattering mist would glow
// round the sun behind a wall.
float sun_seen(vec3 x)
{
    if (lighting.z < 0.5 || shadow.y <= 0.0) return 1.0;
    for (int c = 0; c < 2; c++) {
        vec3 s = (shadow_matrix[c] * vec4(x, 1.0)).xyz;
        if (max(abs(s.x), abs(s.y)) < 0.98 && s.z < 1.0 && s.z > 0.0) {
            vec2 uv = vec2((s.x * 0.5 + 0.5 + float(c)) * 0.5, 0.5 - s.y * 0.5);   // two maps side by side, v down
            return textureLod(shadow_map, vec3(uv, s.z), 0.0);
        }
    }
    return 1.0;
}

// A MEDIUM's S at the cube point 'at' (the world point 'x'), seen along
// 'dir': each light x the phase x what is left of it, plus the ambient.
vec3 in_scatter(vec3 at, vec3 x, vec3 dir)
{
    float g = kind.z;
    vec3 s = ambient.rgb * lighting.y;
    vec4 left = sun_way.w > 0.5 ? textureLod(light_map, at * 0.5 + 0.5, 0.0) : vec4(1.0);   // the medium's own shadow
    if (lighting.x > 0.0) {
        s += sun_color.rgb * (VOLUME_PI * lighting.x * hg_phase(dot(sun_way.xyz, dir), g) * left.r * sun_seen(x));
    }
    for (int i = 0; i < int(lighting.w); i++) {
        vec3 to = lamp_at[i].xyz - x;
        float r = max(length(to), 1e-6);
        float near = max(r, lamp_at[i].w);
        float k = VOLUME_PI / (near * near) * hg_phase(dot(to / r, dir), g) * left[i + 1];
        s += lamp_color[i].rgb * k;
    }
    return s;
}

// The march along the ray o + s t (the cube's units, t in world units: 'dir'
// is length 1) from t0 to t1, each step read 'jitter' of the way along it.
// Returns PREMULTIPLIED light (the fog in front of the box applied) and, as
// alpha, how much of what is behind it hides.
vec4 volume_march(vec3 o, vec3 s, vec3 eye, vec3 dir, float t0, float t1, float jitter)
{
    float step_len = march.z;
    int most = int(march.w);
    bool medium = kind.x > 0.5;
    vec3 light = vec3(0.0);
    float through = 1.0;   // the transmittance: how much of what lies behind still shows
    for (int i = 0; i < most; i++) {
        float a = t0 + float(i) * step_len;
        if (a >= t1) break;
        float len = min(step_len, t1 - a);                // the last step may be a part one
        float at_t = a + jitter * len;
        vec3 at = o + s * at_t;                           // a point of this step, in the cube
        vec4 texel = volume_texel(at);
        float sigma = max(texel.a, 0.0) * march.y;
        float pass_through = exp(-sigma * len);
        float w = sigma > 1e-5 ? (1.0 - pass_through) / sigma : len;   // the step's own light, exactly
        vec3 j = max(texel.rgb, vec3(0.0));
        if (medium) {
            if (sigma <= 1e-5) continue;                  // nothing there to scatter, nothing taken out
            j = min(j, vec3(1.0)) * sigma * in_scatter(at, eye + dir * at_t, dir);
        }
        light += j * (through * march.x * w);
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
    return vec4(light * clear + fog_tint(dir) * ((1.0 - clear) * cover), cover);
}

// The ray through the box: o and s in the cube's units, and where it enters
// and leaves the cube (t0 at least 0: an eye inside starts where it is).
// False when it misses (the slab test, as depth3_volume_hit).
bool volume_ray(vec3 eye, vec3 dir, out vec3 o, out vec3 s, out float t0, out float t1)
{
    vec3 half_size = vec3(axis_x.w, axis_y.w, axis_z.w);
    mat3 frame = mat3(axis_x.xyz, axis_y.xyz, axis_z.xyz);
    o = ((eye - centre.xyz) * frame) / half_size;   // v * M: the dot of v with each column
    s = (dir * frame) / half_size;
    vec3 inv = 1.0 / mix(s, vec3(1e-12), lessThan(abs(s), vec3(1e-12)));
    vec3 ta = (-1.0 - o) * inv, tb = (1.0 - o) * inv;
    vec3 tmin = min(ta, tb), tmax = max(ta, tb);
    t0 = max(max(max(tmin.x, tmin.y), tmin.z), 0.0);
    t1 = min(min(tmax.x, tmax.y), tmax.z);
    return t1 > t0;
}

// A fixed dither 0..1 for a pixel ("interleaved gradient noise"):
// neighbours differ a lot, so the steps' rings break up into a fine grain.
float volume_dither(vec2 pixel)
{
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

#endif   // VOLUME_TEXEL_ONLY
