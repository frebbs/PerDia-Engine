// assets/shaders/engine_shadow3d_terrain.vert: the ground in the sun's shadow pass (render3d/depth3d_terrain.h)
// Runs once per vertex of a ring of the ground's grid: places it exactly as
// engine_depth3d_terrain.vert does (engine_terrain3d.glsl), then through the
// sun's orthographic matrix, depth only.
#version 450
#extension GL_GOOGLE_include_directive : require

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};

#include "engine_terrain3d.glsl"

void main()
{
    vec3 world, n;
    float m;
    terrain_vertex(world, n, m);
    gl_Position = sun_matrix * vec4(world, 1.0);
}
