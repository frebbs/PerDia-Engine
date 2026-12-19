// assets/shaders/engine_depth3d_model.vert: textured models in the lit pass (render3d/depth3d_model.h)
// Runs once per vertex of a model's copy. The copy's transform comes in a
// uniform block pushed before its draw (a model is drawn one draw a copy,
// not by instancing): world = pos + x * p.x + y * p.y + z * p.z, as a mesh
// copy's (engine_depth3d_mesh.vert). The NORMAL is moved by the inverse
// transpose of the basis [x y z] (the cofactor matrix, its sign kept), so
// it stays at right angles to the surface under a stretch; the TANGENT
// lies IN the surface, so it is moved by the basis itself. The fragment
// shader (engine_depth3d_model.frag) builds the surface's frame from the
// two and reads the pictures at v_uv. depth3_model_vertex_placed
// (render3d/depth3d_model.c) is this arithmetic on the CPU.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;   // Depth3ModelVertex.x/y/z, in the model's own space
layout(location = 1) in vec3 in_normal;     // .nx/ny/nz
layout(location = 2) in vec4 in_tangent;    // .tx/ty/tz: the way u grows along the surface; .tw: +1 or -1 (which side v grows)
layout(location = 3) in vec2 in_uv;         // .u/.v: where the pictures are read
layout(location = 6) in vec4 in_colour;     // .colour: r, g, b, a 0..1 (all 0: none, m_tint.a 0)

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_tint;      // rgb: the copy's tint times the vertex's colour, a: the vertex's coverage
layout(location = 3) out vec2 v_uv;
layout(location = 4) out vec3 v_shadow;
layout(location = 5) out vec3 v_shadow_far;
layout(location = 6) out vec4 v_tangent;
layout(location = 7) out vec3 v_air_in;        // the air between the eye and this vertex: its light (engine_air3d_walk.glsl) ...
layout(location = 8) out vec3 v_air_through;   // ... and the share of the face still seen through it

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, member for member.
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

// The copy being drawn (Depth3ModelPlaceUniforms in render3d/depth3d_model.c).
layout(set = 1, binding = 1) uniform Model {
    vec4 m_pos;    // xyz: where the model's origin goes
    vec4 m_x;      // xyz: where its x axis goes (its length: the scale)
    vec4 m_y;
    vec4 m_z;
    vec4 m_tint;   // rgb: the base colour times this; a: 1 when the model's vertices' colours are drawn
    vec4 m_pose;   // unused here: the bending form's (engine_depth3d_model_skin.vert), one block for both
};

void main()
{
    vec3 world = m_pos.xyz + m_x.xyz * in_position.x + m_y.xyz * in_position.y + m_z.xyz * in_position.z;
    mat3 cofactor = mat3(cross(m_y.xyz, m_z.xyz), cross(m_z.xyz, m_x.xyz), cross(m_x.xyz, m_y.xyz));
    float det = dot(m_x.xyz, cofactor[0]);
    vec3 n = cofactor * in_normal * (det < 0.0 ? -1.0 : 1.0);
    float len = length(n);
    n = len > 1e-12 ? n / len : in_normal;   // a flattened copy: the normal as made
    vec3 t = m_x.xyz * in_tangent.x + m_y.xyz * in_tangent.y + m_z.xyz * in_tangent.z;
    v_world = world;
    v_normal = n;
    v_tangent = vec4(t, in_tangent.w * (det < 0.0 ? -1.0 : 1.0));   // a mirrored copy flips the side v grows
    v_tint = vec4(m_tint.rgb, 1.0) * (m_tint.a > 0.5 ? in_colour : vec4(1.0));
    v_uv = in_uv;
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
