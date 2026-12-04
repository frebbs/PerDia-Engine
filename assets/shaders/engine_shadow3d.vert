// assets/shaders/engine_shadow3d.vert: the sun's shadow pass (render3d/depth3d_shadow.c)
// Runs once per vertex, drawing the scene as the SUN sees it, depth only:
// the world point through the sun's orthographic matrix. The sky and
// glowing things (lamps, flames, shots) cast no shadow, nor do faces more
// than half see-through (smoke, dust): their triangles are sent off the map,
// where the GPU drops them.
#version 450

layout(location = 0) in vec3 in_position;   // Depth3Vertex.x/y/z
layout(location = 1) in vec3 in_material;   // Depth3Vertex.emissive, pattern, see_through

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // depth3_shadow_matrix
};

const float PATTERN_SKY = 5.0;   // Depth3Pattern in render3d/depth3d.h
const float NO_CAST_GLOW = 0.5;  // emissive above this: a light, not a solid thing
const float NO_CAST_SEE = 0.5;   // see-through above this: a veil, not a solid thing (and every DEPTH3_VEIL corner, 2..3)

void main()
{
    float pattern = mod(floor(in_material.y + 0.5), 16.0);   // the code's pattern (depth3_material_code)
    if (pattern == PATTERN_SKY || in_material.x > NO_CAST_GLOW || in_material.z > NO_CAST_SEE) {
        gl_Position = vec4(4.0, 4.0, 0.5, 1.0);   // far outside the map: all three corners, so the triangle is dropped
        return;
    }
    gl_Position = sun_matrix * vec4(in_position, 1.0);
}
