// assets/shaders/engine_shadow3d_skin.vert: skinned copies in the sun's shadow pass (render3d/skin3d.h)
// Runs once per vertex of every casting copy: the vertex skinned by the
// copy's pose (engine_skin3d.glsl) and placed by its transform, as
// engine_depth3d_skin.vert does, then through the sun's orthographic
// matrix, depth only. A copy more than half see-through casts nothing.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;   // Skin3Vertex.x/y/z
layout(location = 1) in uvec4 in_bones;     // Skin3Vertex.bone
layout(location = 2) in vec4 in_weights;    // Skin3Vertex.weight, 0..1
layout(location = 3) in vec4 inst_pos;      // the copy: xyz its origin
layout(location = 4) in vec4 inst_x;        // its axes (w: the tint, unused here)
layout(location = 5) in vec4 inst_y;
layout(location = 6) in vec4 inst_z;
layout(location = 7) in vec4 inst_ref;      // x: its pose's first row (-1: as made), z: its see-through

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};

#include "engine_skin3d.glsl"

const float NO_CAST_SEE = 0.5;   // as engine_shadow3d.vert

void main()
{
    if (inst_ref.z > NO_CAST_SEE) {
        gl_Position = vec4(4.0, 4.0, 0.5, 1.0);   // far outside the map: the triangle is dropped
        return;
    }
    vec3 p = skin_point(in_position, in_bones, in_weights, inst_ref.x);
    vec3 world = inst_pos.xyz + inst_x.xyz * p.x + inst_y.xyz * p.y + inst_z.xyz * p.z;
    gl_Position = sun_matrix * vec4(world, 1.0);
}
