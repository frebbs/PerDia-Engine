// assets/shaders/engine_shadow3d_model.vert: textured models into the sun's shadow map (render3d/depth3d_model.h)
// The position: the copy's transform (block Model, as
// engine_depth3d_model.vert's first four rows), then the sun's matrix (or a
// lamp's face's). The u, v and the vertex's coverage go on to a cut-out
// copy's fragment shader (engine_shadow3d_model_cut.frag), which leaves out
// what its material leaves out, so a leaf casts a leaf's shadow.
#version 450

layout(location = 0) in vec3 in_position;
layout(location = 3) in vec2 in_uv;       // where the colour picture is read (a cut-out copy's coverage)
layout(location = 6) in vec4 in_colour;   // the vertex's colour: its a times the coverage (m_tint.a 1)

// For a cut-out copy's fragment shader (engine_shadow3d_model_cut.frag); the opaque ones' reads neither.
layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_alpha;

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
    vec4 m_pose;
};

void main()
{
    vec3 world = m_pos.xyz + m_x.xyz * in_position.x + m_y.xyz * in_position.y + m_z.xyz * in_position.z;
    gl_Position = sun_matrix * vec4(world, 1.0);
    v_uv = in_uv;
    v_alpha = m_tint.a > 0.5 ? in_colour.a : 1.0;
}
