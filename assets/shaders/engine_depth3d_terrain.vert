// assets/shaders/engine_depth3d_terrain.vert: the ground in the lit pass (render3d/depth3d_terrain.h)
// Runs once per vertex of a ring of the ground's grid: places it round the
// eye from the height field (engine_terrain3d.glsl), colours it from the
// albedo texture at the ring's size, and gives engine_depth3d.frag what any
// face gives it. Its material is -1: "the ground", which the fragment
// shader turns into the flat or the steep material by the pixel's slope
// (its 'terrain' uniform row).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec3 v_albedo;
layout(location = 3) out vec4 v_material;
layout(location = 4) out vec3 v_shadow;
layout(location = 5) out vec3 v_shadow_far;
layout(location = 6) out vec3 v_glow;   // no glow colour of its own (engine_depth3d.frag)
layout(location = 7) out vec4 v_pattern;          // patterns placed by the world (engine_depth3d.vert): w 0
layout(location = 8) out vec3 v_pattern_normal;
layout(location = 9) out vec3 v_air_in;        // the air between the eye and this vertex: its light (engine_air3d_walk.glsl) ...
layout(location = 10) out vec3 v_air_through;   // ... and the share of the face still seen through it

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, slot 0.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];   // the near and the far shadow map (DEPTH3_SHADOW_CASCADES)
    vec4 shadow_bias;     // x, y: metres out along the normal, for the near and the far map
    // A PLANET'S AIR (render3d/depth3d_air.h), for each vertex's walk (engine_air3d_walk.glsl):
    vec4 eye_time;        // xyz: the eye
    vec4 sun_dir;         // xyz: towards the sun (length 1)
    vec4 sun_color;       // rgb
    vec4 air_centre;      // as the fragment block's rows of the same names (engine_lit3d.glsl); all zero: no air
    vec4 air_shell;
    vec4 air_scatter;
    vec4 air_mix;
};

#include "engine_air3d_walk.glsl"

#include "engine_terrain3d.glsl"

const float MATERIAL_GROUND = -1.0;   // engine_depth3d.frag: choose by slope

void main()
{
    vec3 world, n;
    float m;
    terrain_vertex(world, n, m);
    // The albedo at this ring's size: texel x sits at world x metres_per_texel.
    vec2 uv = (world.xz / tint.a + 0.5) / eye.w;
    vec3 albedo = textureLod(albedo_map, uv, lod.x + m).rgb;
    v_world = world;
    v_normal = n;
    v_albedo = tint.rgb * albedo;
    v_material = vec4(0.0, MATERIAL_GROUND, 0.0, 0.0);   // w: the water's level, the sea's own
    v_glow = vec3(0.0);
    v_pattern = vec4(world, 0.0);
    v_pattern_normal = n;
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
