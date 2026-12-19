// assets/shaders/engine_shadow3d_block_cut.frag: a block world's CUT-OUT shadows (render3d/depth3d_blocks.h)
// Depth only, as engine_shadow3d.frag, but a pixel the kind's cut leaves out
// (engine_block3d_cut.glsl's block3_cover below a half, the very rule the lit
// cut-out faces keep their pixels by) is left out of the map too: a leaf
// casts a leaf's shadow with its holes, a grating a grating's. The same
// shader draws into the sun's maps and the lamps' atlas.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 v_pattern;   // the world place, wrapped (engine_block3d_place.glsl)
layout(location = 1) flat in vec4 v_cut;
layout(location = 2) in float v_rise;

#include "engine_block3d_cut.glsl"

void main()
{
    if (block3_cover(v_cut.x, v_pattern, v_rise, v_cut.y, v_cut.z > 0.5) < 0.5) discard;
}
