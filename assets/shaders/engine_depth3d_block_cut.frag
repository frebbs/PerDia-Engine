// assets/shaders/engine_depth3d_block_cut.frag: a block world's CUT-OUT faces (leaves, gratings, plants: render3d/depth3d_blocks.h)
// engine_depth3d_block_shade.glsl with BLOCK3_CUT: a pixel the kind's cut
// leaves out (engine_block3d_cut.glsl's block3_cover, below a half) is
// discarded. Its own pipeline, so only these faces lose the early depth test.
#version 450
#extension GL_GOOGLE_include_directive : require

#define BLOCK3_CUT
#include "engine_depth3d_block_shade.glsl"
