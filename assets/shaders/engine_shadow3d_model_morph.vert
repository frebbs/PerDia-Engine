// assets/shaders/engine_shadow3d_model_morph.vert: textured models whose shape changes, into the sun's
// shadow map (render3d/depth3d_model_morph.h). The position MORPHED by its copy's weights
// (engine_morph3d.glsl), SKINNED by its pose (engine_skin3d.glsl; row -1: not bent), then placed
// (block Model, as engine_depth3d_model_morph.vert's), then the sun's matrix: a swelling casts its
// own shadow.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;
layout(location = 3) in vec2 in_uv;       // where the colour picture is read (a cut-out copy's coverage)
layout(location = 6) in vec4 in_colour;   // the vertex's colour: its a times the coverage (m_tint.a 1)

// For a cut-out copy's fragment shader (engine_shadow3d_model_cut.frag); the opaque ones' reads neither.
layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_alpha;
layout(location = 4) in uvec4 in_joints;
layout(location = 5) in vec4 in_weights;

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};
layout(set = 1, binding = 1) uniform Model {
    vec4 m_pos;
    vec4 m_x;
    vec4 m_y;
    vec4 m_z;
    vec4 m_tint;   // a: 1 when the model's vertices' colours are drawn (their coverage counts); the block is the lit pass's
    vec4 m_pose;   // x: the first row of its pose (-1: as made); y: its weights' first row, z: the targets, w: the vertices
};

#include "engine_skin3d.glsl"    // the frame's rows: set 0, binding 0
#include "engine_morph3d.glsl"   // the model's deltas: set 0, binding 1

void main()
{
    vec3 mp = in_position, mn = vec3(0.0, 1.0, 0.0);   // (the normal is not needed here: any will do)
    morph_vertex(mp, mn, gl_VertexIndex, m_pose.y, m_pose.z, m_pose.w);
    vec3 p = skin_point(mp, in_joints, in_weights, m_pose.x);
    vec3 world = m_pos.xyz + m_x.xyz * p.x + m_y.xyz * p.y + m_z.xyz * p.z;
    gl_Position = sun_matrix * vec4(world, 1.0);
    v_uv = in_uv;
    v_alpha = m_tint.a > 0.5 ? in_colour.a : 1.0;
}
