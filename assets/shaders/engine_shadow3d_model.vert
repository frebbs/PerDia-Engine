// assets/shaders/engine_shadow3d_model.vert: textured models into the sun's shadow map (render3d/depth3d_model.h)
// Only the position is read: the copy's transform (block Model, as
// engine_depth3d_model.vert's first four rows), then the sun's matrix.
#version 450

layout(location = 0) in vec3 in_position;

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};
layout(set = 1, binding = 1) uniform Model {
    vec4 m_pos;
    vec4 m_x;
    vec4 m_y;
    vec4 m_z;
    vec4 m_tint;   // unused here: the block is the lit pass's, pushed as it is
};

void main()
{
    vec3 world = m_pos.xyz + m_x.xyz * in_position.x + m_y.xyz * in_position.y + m_z.xyz * in_position.z;
    gl_Position = sun_matrix * vec4(world, 1.0);
}
