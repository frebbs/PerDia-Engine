// assets/shaders/engine_depth3d_model_cut.frag: the look of CUT-OUT textured models (render3d/depth3d_model.h)
// engine_depth3d_model_shade.glsl with MODEL3D_CUT: a pixel whose material leaves
// it out (a MASK's coverage below its cutoff, a BLEND's beyond its share of the
// screen door: engine_pbr3d.glsl's pbr3_keeps) is discarded, the rest drawn as an
// opaque copy's. Its own pipelines (render3d/depth3d_model_pipes.c), so only these
// copies lose the GPU's early depth test.
#version 450
#extension GL_GOOGLE_include_directive : require

#define MODEL3D_CUT
#include "engine_depth3d_model_shade.glsl"
