// assets/shaders/engine_shadow3d_mesh.vert: retained meshes in the sun's shadow pass (render3d/depth3d_mesh.h)
// Runs once per vertex of every casting instance: the mesh's vertex moved
// by the instance's transform (as engine_depth3d_mesh.vert), then through the
// sun's orthographic matrix, depth only. As engine_shadow3d.vert, the sky,
// glowing things (the emissive times the instance's glow, unless the
// instance has a glow colour of its own) and see-through faces (their own
// see-through joined with the instance's) cast nothing: their triangles are
// sent off the map.
#version 450

layout(location = 0) in vec3 in_position;   // Depth3Vertex.x/y/z
layout(location = 1) in vec3 in_material;   // Depth3Vertex.emissive, pattern, see_through
layout(location = 2) in vec4 inst_pos;      // the instance: xyz its origin, w its glow
layout(location = 3) in vec4 inst_x;        // its axes (w: the tint, unused here)
layout(location = 4) in vec4 inst_y;
layout(location = 5) in vec4 inst_z;
layout(location = 6) in vec4 inst_glow;     // rgb: its glow colour (set: it casts whatever its glow), a: its see-through

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};

const float PATTERN_SKY = 5.0;   // Depth3Pattern in render3d/depth3d.h
const float NO_CAST_GLOW = 0.5;  // as engine_shadow3d.vert
const float NO_CAST_SEE = 0.5;

void main()
{
    float pattern = mod(floor(in_material.y + 0.5), 16.0);
    bool coloured = max(inst_glow.r, max(inst_glow.g, inst_glow.b)) > 0.0;
    float extra = clamp(inst_glow.a, 0.0, 1.0);
    float see = in_material.z >= 2.0 ? in_material.z : 1.0 - (1.0 - in_material.z) * (1.0 - extra);   // a veil (2..3) never casts
    if (pattern == PATTERN_SKY || (!coloured && in_material.x * inst_pos.w > NO_CAST_GLOW) || see > NO_CAST_SEE) {
        gl_Position = vec4(4.0, 4.0, 0.5, 1.0);   // far outside the map: the triangle is dropped
        return;
    }
    vec3 world = inst_pos.xyz + inst_x.xyz * in_position.x + inst_y.xyz * in_position.y + inst_z.xyz * in_position.z;
    gl_Position = sun_matrix * vec4(world, 1.0);
}
