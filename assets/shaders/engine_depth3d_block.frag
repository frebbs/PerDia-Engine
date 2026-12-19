// assets/shaders/engine_depth3d_block.frag: a block world's OPAQUE faces in the lit pass (render3d/depth3d_blocks.h)
// engine_depth3d_block_shade.glsl with no pixel ever left out, so the GPU's
// early depth test stays on. Cut-out faces are engine_depth3d_block_cut.frag,
// water and glass engine_depth3d_block_clear.frag: the same body.
#version 450
#extension GL_GOOGLE_include_directive : require

#include "engine_depth3d_block_shade.glsl"
