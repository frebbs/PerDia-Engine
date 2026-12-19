// assets/shaders/engine_depth3d_block_clear.frag: a block world's CLEAR faces (water, glass: render3d/depth3d_blocks.h)
// engine_depth3d_block_shade.glsl with BLOCK3_CLEAR: drawn in the blended
// sub-pass, the colour premultiplied by the kind's opacity (its colour's
// alpha), what is behind showing through the rest.
#version 450
#extension GL_GOOGLE_include_directive : require

#define BLOCK3_CLEAR
#include "engine_depth3d_block_shade.glsl"
