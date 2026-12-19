// assets/shaders/engine_shadow3d_block.vert: a block world's sections in the sun's shadow maps and the lamps' tiles (render3d/depth3d_blocks.h)
// Runs once per corner of every casting quad: the corner unpacked and placed
// as engine_depth3d_block.vert places it, then through the map's matrix,
// depth only. A kind that does not cast (a glowing one: the pass's rule, so a
// lamp block does not shadow the lamp inside it) sends its triangles off the
// map. For the cut-out shadow (engine_shadow3d_block_cut.frag) the
// pattern's place (the world's, wrapped: engine_block3d_place.glsl), the cut
// and the face go on.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in uvec2 in_packed;   // Block3MeshVertex
layout(location = 1) in vec4 in_place;     // the section's low corner in the world (one a draw)

layout(location = 0) out vec3 v_pattern;
layout(location = 1) flat out vec4 v_cut;  // x: the cut, y: the face, z: 1 when the kind has a second colour (a plant's head)
layout(location = 2) out float v_rise;     // a plant's height up its quad (engine_depth3d_block.vert)

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 sun_matrix;   // the map's (depth3_shadow_matrix, or a lamp's face)
};

// The block world's own row, as engine_depth3d_block.vert's: yzw the origin wrapped into the patterns' period.
layout(set = 1, binding = 1) uniform Block {
    vec4 block_row;
};

layout(std430, set = 0, binding = 0) readonly buffer Kinds { vec4 block_kind_rows[]; };

const uint KIND_ROWS = 12u;  // BLOCK3_GPU_KIND_ROWS: three looks; the first (the sides') says all a shadow needs

#include "engine_block3d_place.glsl"

void main()
{
    uint a = in_packed.x, b = in_packed.y;
    uint kinds = uint(block_kind_rows.length()) / KIND_ROWS;
    uint kind = min(b & 0xFFFu, max(kinds, 1u) - 1u);
    vec4 look = block_kind_rows[kind * KIND_ROWS + 2u];
    if ((uint(look.w) & 1u) == 0u) {   // flags: 1 it casts
        gl_Position = vec4(4.0, 4.0, 0.5, 1.0);   // far outside the map: the triangle is dropped
        v_pattern = vec3(0.0);
        v_cut = vec4(0.0);
        v_rise = 0.0;
        return;
    }
    vec3 local = vec3(float(a & 511u), float((a >> 9) & 511u), float((a >> 18) & 511u)) / 16.0;
    vec3 world = in_place.xyz + local;
    v_pattern = block3_pattern_place(in_place.xyz, block_row.yzw) + local;
    v_rise = ((a >> 27) & 7u) >= 6u && (a >> 30) == 2u ? 1.0 : 0.0;
    v_cut = vec4(look.y, float((a >> 27) & 7u), (uint(look.w) & 4u) != 0u ? 1.0 : 0.0, 0.0);   // flags 4: a second colour
    gl_Position = sun_matrix * vec4(world, 1.0);
}
