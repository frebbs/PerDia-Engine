// assets/shaders/engine_depth3d_field.frag: the look of a height field (render3d/depth3d_field.h)
// Runs once per pixel of a field, in one of two looks (f_window.w):
//   THE MAP: the value as a colour (four stops), matt, lit as every face
//     of the pass is (the sun and its shadow, the sky's ambient, the lamps),
//     glowing a little on the highest values;
//   THE WATER: every pixel worked out as light does it in a tank:
//     - the eye's ray is bent into the water by Snell's law (refract, 1/n)
//       and followed down to the FLOOR (or to a side of the tank, if it
//       meets one first); the floor's squared lines show the bending;
//     - the floor is lit by the lamp (or the sun) through the same waves:
//       THE CAUSTIC (engine_field3d.glsl: bright lines under the crests);
//     - under a GLASS FLOOR the ray goes on out of the water (bent again)
//       down to the SCREEN, lit through the waves the same way
//       (field_screen_share: the lamp's spread and the longer lever);
//   THE SCREEN (look 2): the screen's own quad round the tank, as seen
//     through the water: the caustics, the frame's shadow, the lamp past it;
//     - on the way down and back up the water takes a share of each colour
//       a unit of path (Beer-Lambert) and gives back its own body colour;
//     - the surface MIRRORS a share (Schlick's Fresnel term): the sky's cube
//       map and the studio (as engine_depth3d.frag's shiny faces), and the
//       glints of the sun, the lamp and the pass's lights.
// Light, shadows, lamps and fog are engine_lit3d.glsl's: the same lines as
// every other face of the pass. Output: HDR, opaque (opaque_alpha).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in float v_value;
layout(location = 3) in vec3 v_shadow;
layout(location = 4) in vec3 v_shadow_far;
layout(location = 5) in vec3 v_air_in;
layout(location = 6) in vec3 v_air_through;

// Sampler 1, after the shadow map (engine_lit3d.glsl's sampler 0): the sky's
// cube map (render3d/depth3d_reflect.c; a stand-in while reflect_info.x is 0).
layout(set = 2, binding = 1) uniform samplerCube sky_cube;

layout(location = 0) out vec4 out_color;

// The lights' two storage buffers come after this shader's two samplers ...
#define LIT3D_LAMPS 2
#define LIT3D_CLUSTERS 3
#include "engine_lit3d.glsl"

// ... and the field's values after them.
layout(std430, set = 2, binding = 4) readonly buffer Values { float value[]; };

#define FIELD_SET 3
#include "engine_field3d.glsl"

// TUNED for the screen: how much brighter the sun's and the lamps' glints are
// than the highlight formula gives (a real sun or bulb is far brighter than
// the light it sheds, and water mirrors only a few per cent of it).
const float FIELD_GLINT = 5.0;

// THE MAP: the value's colour, lit, glowing towards the top.
vec3 field_map(vec3 n, float sun_in)
{
    float q = clamp(v_value / max(f_map.x, 1e-6), 0.0, 1.0);
    float x = q * 3.0;
    int i = int(min(floor(x), 2.0));
    vec3 albedo = mix(f_stops[i].rgb, f_stops[i + 1].rgb, x - float(i));
    vec3 light = ambient.rgb + sky_up.rgb * clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    light += sun_color.rgb * (max(dot(n, sun_dir.xyz), 0.0) * sun_in);
    light += lamps_light(n);
    return albedo * light + albedo * (f_map.y * q * q * q);
}

// Where the ray from 'from' along 't' (into the water) first meets the
// tank: the floor, or a side of the window drawn. 'side' is set when it is
// a side; returns the distance along t.
float field_tank_hit(vec3 from, vec3 t, out bool side)
{
    float floor_y = f_place.z - f_lens.y;
    float to_floor = (from.y - floor_y) / max(-t.y, 0.02);
    vec2 lo = f_place.xy + f_grid.zw * f_window.z;
    vec2 hi = lo + (f_window.xy - 1.0) * f_window.z;
    vec2 to_side = vec2(1e9);
    if (t.x > 1e-5) to_side.x = (hi.x - from.x) / t.x; else if (t.x < -1e-5) to_side.x = (lo.x - from.x) / t.x;
    if (t.z > 1e-5) to_side.y = (hi.y - from.z) / t.z; else if (t.z < -1e-5) to_side.y = (lo.y - from.z) / t.z;
    float wall = max(min(to_side.x, to_side.y), 0.0);
    side = wall < to_floor;
    return side ? wall : to_floor;
}

// The floor's colour at q (world xz): its squared lines, antialiased over
// the pixel's footprint 'fw' (fwidth, taken by the caller outside any branch).
vec3 field_floor(vec2 q, vec2 fw)
{
    float spacing = f_floor.a;
    if (spacing <= 0.0) return f_floor.rgb;
    float half_width = 0.012 * spacing;
    vec2 to_line = abs(fract(q / spacing + 0.5) - 0.5) * spacing;   // distance to the nearest line each way
    vec2 on = 1.0 - smoothstep(vec2(half_width), vec2(half_width) + fw + 1e-5, to_line);
    return mix(f_floor.rgb, f_lines.rgb, max(on.x, on.y));
}

// THE SCREEN's colour at 'far' (a point of it: seen through the water, or
// the screen's own quad): the paper lit by the lamp (or the sun) through the
// water or past the tank (field_screen_share), the sky's light, and the
// pass's lamps. 'sun_in': the sun's shadow, for the light that missed the water.
vec3 field_screen_seen(vec3 far, vec2 fw, float sun_in)
{
    bool lamp = f_lamp.w > 0.5;
    vec3 to_light = lamp ? normalize(f_lamp.xyz - far) : sun_dir.xyz;
    vec3 light = lamp ? f_lamp_light.rgb : sun_color.rgb * step(0.0, sun_dir.y);
    bool through;
    float share = field_screen_share(far.xz, to_light.xz / max(to_light.y, 0.05), through);
    vec3 down = refract(-to_light, vec3(0.0, 1.0, 0.0), 1.0 / f_lens.z);
    vec3 passed = through ? exp(-f_absorb.rgb * (f_lens.y / max(-down.y, 0.05))) : vec3(lamp ? 1.0 : sun_in);
    vec3 lit = light * (share * max(to_light.y, 0.0)) * passed + ambient.rgb + sky_up.rgb + lamps_light(vec3(0.0, 1.0, 0.0));
    return field_floor(far.xz, fw) * lit;
}

// THE WATER (above). 'far': where the eye's ray ends past the floor (the screen under a glass one; else the floor point).
vec3 field_water(vec3 n, vec3 view, float sun_in, float power, vec2 floor_fw, vec3 t, float path, bool side, vec3 far)
{
    // The light that makes the caustics: the lamp's, or the sun's; its way down through flat water.
    vec3 to_light = f_lamp.w > 0.5 ? normalize(f_lamp.xyz - v_world) : sun_dir.xyz;
    vec3 light = f_lamp.w > 0.5 ? f_lamp_light.rgb : sun_color.rgb * step(0.0, sun_dir.y);
    float ior = f_lens.z;
    vec3 down = refract(-to_light, vec3(0.0, 1.0, 0.0), 1.0 / ior);
    float cos_down = max(-down.y, 0.05);
    float depth = f_lens.y;

    vec3 hit = v_world + t * path;
    vec3 sky_light = ambient.rgb + sky_up.rgb;
    vec3 seen;
    if (side) {
        // A side of the tank: lit by the sky's light and a little of the lamp's, no caustic.
        seen = f_wall.rgb * (sky_light + light * 0.35);
    } else if (f_screen.x > 0.0) {
        // Through the glass floor to the screen below (the light's way down: field_screen_seen).
        seen = field_screen_seen(far, floor_fw, 1.0);
    } else {
        vec2 shift = down.xz * (depth / cos_down);
        float caustic = field_caustic(hit.xz, shift);
        vec3 lit = light * (caustic * cos_down) * exp(-f_absorb.rgb * (depth / cos_down)) + sky_light * exp(-f_absorb.rgb * depth);
        seen = field_floor(hit.xz, floor_fw) * lit;
    }
    // Back up to the eye through the water, and the water's own colour scattered from inside it.
    vec3 through = exp(-f_absorb.rgb * path);
    float murk = 1.0 - exp(-dot(f_absorb.rgb, vec3(1.0 / 3.0)) * path);
    vec3 below = seen * through + f_body.rgb * (sky_light + light * 0.5) * murk;

    // The mirror: Schlick's Fresnel term, the sky's cube map and the studio, the glints.
    float cos_v = clamp(dot(n, view), 0.0, 1.0);
    float f0 = (ior - 1.0) / (ior + 1.0);
    float fresnel = f0 * f0 + (1.0 - f0 * f0) * pow(1.0 - cos_v, 5.0);
    vec3 r = reflect(-view, n);
    r.y = abs(r.y);   // a steep wave's mirror image of the tank's own floor is not drawn: the sky instead
    float gloss = f_lens.w;
    vec3 env = vec3(0.0);
    if (reflect_info.x > 0.5) env = textureLod(sky_cube, r, (1.0 - gloss) * reflect_info.y).rgb * reflect_info.z;
    if (reflect_info.w > 0.0) env += studio_light(r, gloss) * reflect_info.w;
    vec3 spec = vec3(0.0);
    if (dot(n, sun_dir.xyz) > 0.0) spec += sun_color.rgb * (sun_in * highlight(n, sun_dir.xyz, view, power));
    if (f_lamp.w > 0.5 && dot(n, to_light) > 0.0) spec += f_lamp_light.rgb * highlight(n, to_light, view, power);
    vec3 lamp_diffuse, lamp_spec;
    lamps_shine(n, view, power, lamp_diffuse, lamp_spec);
    spec += lamp_spec;
    return below * (1.0 - fresnel) + (env + spec * FIELD_GLINT) * fresnel;
}

void main()
{
    vec3 n = normalize(v_normal);
    vec3 to_eye = eye_time.xyz - v_world;
    float dist = length(to_eye);
    vec3 view = to_eye / max(dist, 1e-4);
    float sun_in = dot(n, sun_dir.xyz) > 0.0 || f_window.w < 0.5 ? sun_visible() : 0.0;

    // What the derivatives need, outside any branch: the gloss widened where
    // the normal changes within the pixel, and the floor point's footprint.
    float power = antialiased_gloss(dFdx(n), dFdy(n), mix(64.0, 2048.0, f_lens.w));
    vec3 t = refract(-view, n, 1.0 / f_lens.z);
    if (dot(t, t) < 0.25) t = -n;   // never from air into water, but a NaN-free answer all the same
    bool side;
    float path = field_tank_hit(v_world, t, side);
    // Where the eye's ray ends: the floor; under a glass floor, out of the
    // water into air (bent again, by n) and on down to the screen. The
    // screen's own quad is that point itself.
    vec3 far = v_world + t * path;
    if (f_window.w > 1.5) {
        far = v_world;
    } else if (!side && f_screen.x > 0.0) {
        vec3 out_ray = refract(t, vec3(0.0, 1.0, 0.0), f_lens.z);
        if (dot(out_ray, out_ray) < 0.25) out_ray = t;   // never past the critical angle from above; NaN-free all the same
        far += out_ray * (f_screen.x / max(-out_ray.y, 0.05));
    }
    vec2 floor_fw = fwidth(far.xz);

    vec3 color;
    if (f_window.w > 1.5) color = field_screen_seen(far, floor_fw, sun_in);
    else if (f_window.w > 0.5) color = field_map(n, sun_in);
    else color = field_water(n, view, sun_in, power, floor_fw, t, path, side, far);
    color = air_fog(color, to_eye, dist, v_air_in, v_air_through);   // the fog, or a planet's air (engine_air3d.glsl)
    out_color = vec4(color, opaque_alpha());
}
