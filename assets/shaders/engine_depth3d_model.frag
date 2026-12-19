// assets/shaders/engine_depth3d_model.frag: the look of OPAQUE textured models (render3d/depth3d_model.h)
// Their whole look is engine_depth3d_model_shade.glsl's (glTF's metallic-roughness
// material, lit by the sun, the lamps and the sky); this file is it with no pixel
// ever left out, so the GPU's early depth test stays on. A cut-out material's
// copies are drawn by engine_depth3d_model_cut.frag, the same body that may leave
// a pixel out.
#version 450
#extension GL_GOOGLE_include_directive : require

#include "engine_depth3d_model_shade.glsl"
