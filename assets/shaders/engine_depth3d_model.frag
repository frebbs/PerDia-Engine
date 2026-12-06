// assets/shaders/engine_depth3d_model.frag: the look of textured models (render3d/depth3d_model.h)
// Runs once per pixel of a model. Where engine_depth3d.frag takes a face's
// colour and normal from its vertices, this reads them from two PICTURES
// at the pixel's v_uv, so the detail is as fine as the pictures' texels,
// however few triangles the model has:
//   - colour_map: r, g, b the albedo (times the copy's tint);
//   - surface_map: r, g the NORMAL's lean along the tangent and the
//     bitangent (128 of 255: none), b how strongly the surface shines
//     (SPECULAR), a how much it glows in its own colour (EMISSIVE).
// THE NORMAL MAP. The picture stores a normal relative to the surface: its
// x along the TANGENT (the way u grows over the surface), its y along the
// BITANGENT (the way v grows), its z along the vertex normal. The three
// are rebuilt here per pixel (the tangent made square to the normal, the
// bitangent their cross product on the side v_tangent.w says), and the
// stored lean tilts the normal the light is worked out with: a pore, a
// wrinkle or a seam catches the light with no triangles of its own.
// THE SHINE is Blinn-Phong: the half-way direction between the light and
// the eye, compared with the normal and raised to the material's GLOSS
// (a high power: a small sharp highlight), scaled so a glossier surface's
// highlight is brighter as it gets smaller. The sun's shine is shadowed
// with its light; every lamp of the pixel's box adds its own.
// Light, shadows, lamps and fog are engine_lit3d.glsl's: the same lines as
// every other face of the pass. Output: HDR, alpha 1 (engine_lit3d.glsl's opaque_alpha).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec3 v_tint;
layout(location = 3) in vec2 v_uv;
layout(location = 4) in vec3 v_shadow;      // the point on the sun's NEAR shadow map
layout(location = 5) in vec3 v_shadow_far;  // ... and on the FAR one
layout(location = 6) in vec4 v_tangent;     // xyz: the way u grows (world), w: the bitangent's side
layout(location = 7) in vec3 v_air_in;      // a planet's air between the eye and here (engine_air3d_walk.glsl) ...
layout(location = 8) in vec3 v_air_through; // ... and the share of the surface seen through it

// Samplers 1 and 2, after the shadow map (engine_lit3d.glsl's sampler 0).
layout(set = 2, binding = 1) uniform sampler2D colour_map;
layout(set = 2, binding = 2) uniform sampler2D surface_map;

layout(location = 0) out vec4 out_color;

// The two storage buffers come after this shader's three samplers.
#define LIT3D_LAMPS 3
#define LIT3D_CLUSTERS 4
#include "engine_lit3d.glsl"

// The material being drawn (Depth3ModelMaterialUniforms in render3d/depth3d_model.c).
layout(set = 3, binding = 1) uniform Material {
    vec4 shine;   // x: the specular's strength, y: the gloss (Blinn-Phong power), z: the glow's strength, w: the relief's strength
};

// highlight and lamps_shine (the highlights of the sun and the lamps) are
// engine_lit3d.glsl's, shared with engine_depth3d.frag's shiny faces.

void main()
{
    vec4 colour = texture(colour_map, v_uv);
    vec4 surface = texture(surface_map, v_uv);
    vec3 albedo = colour.rgb * v_tint;

    // The surface's frame, and the normal the picture leans in it. A byte
    // of 128 is "no lean": (b - 128) / 127 is exactly 0 there.
    vec3 n = normalize(v_normal);
    vec3 t = v_tangent.xyz - n * dot(n, v_tangent.xyz);
    float t_len = length(t);
    if (t_len > 1e-6) {
        t /= t_len;
        vec3 b = cross(n, t) * (v_tangent.w < 0.0 ? -1.0 : 1.0);
        vec2 lean = (surface.rg * 255.0 - 128.0) / 127.0 * shine.w;
        float up = sqrt(max(1.0 - dot(lean, lean), 0.0));
        n = normalize(t * lean.x + b * lean.y + n * max(up, 0.05));
    }

    vec3 to_eye = eye_time.xyz - v_world;
    float dist = length(to_eye);
    vec3 view = to_eye / max(dist, 1e-4);
    // Less gloss where the normal changes within the pixel (engine_lit3d.glsl's antialiased_gloss).
    float gloss = antialiased_gloss(dFdx(n), dFdy(n), max(shine.y, 1.0));

    // Light: ambient (more on faces that look up), the sun, the lamps; and what each shines back.
    vec3 light = ambient.rgb + sky_up.rgb * clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 spec = vec3(0.0);
    float sun_facing = max(dot(n, sun_dir.xyz), 0.0);
    if (sun_facing > 0.0) {
        float sun_in = sun_visible();
        if (sky_kind.a > 0.5 && atmos.y > 0.0) {
            vec2 above = v_world.xz + sun_dir.xz / max(sun_dir.y, 0.1) * (look_cloud.x - v_world.y);
            sun_in *= 1.0 - look_cloud2.x * cloud_density(above);
        }
        vec3 sun = sun_color.rgb * air_sunlight(v_world);   // through a planet's air (engine_air3d.glsl)
        light += sun * (sun_facing * sun_in);
        spec += sun * (sun_in * highlight(n, sun_dir.xyz, view, gloss));
    }
    vec3 lamp_diffuse, lamp_spec;
    lamps_shine(n, view, gloss, lamp_diffuse, lamp_spec);
    light += lamp_diffuse;
    spec += lamp_spec;
    vec3 color = albedo * light + spec * (surface.b * shine.x) + albedo * (surface.a * shine.z);

    color = air_fog(color, to_eye, dist, v_air_in, v_air_through);   // the fog, or a planet's air from high up (engine_air3d.glsl)
    out_color = vec4(color, opaque_alpha());
}
