// assets/shaders/engine_shadow3d_model_cut.frag: a CUT-OUT model's shadow (render3d/depth3d_model.h)
// Depth only, as engine_shadow3d.frag, but a pixel its material leaves out
// is left out of the shadow map too: a MASK's coverage below its cutoff, or
// a BLEND's pixel above its share of the 4 x 4 screen door
// (engine_pbr3d.glsl's pbr3_keeps, the very rule the lit pass's cut-out
// shader keeps its pixels by). So a leaf casts a leaf's shadow, not a
// square's, and a pane of glass half as covered casts a shadow half as dark
// (the dither averaged by the shadow map's filtered taps). The same shader
// draws into the sun's maps and the lamps' atlas.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 v_uv;      // engine_shadow3d_model.vert and its bending forms
layout(location = 1) in float v_alpha;  // the vertex's coverage

// Sampler 0: the material's colour picture (its a is the coverage).
layout(set = 2, binding = 0) uniform sampler2D colour_map;

// The material being drawn: the block of engine_depth3d_model_shade.glsl
// (Depth3ModelMaterialUniforms in render3d/depth3d_model_internal.h), pushed as it is.
layout(set = 3, binding = 0) uniform Material {
    vec4 m_base;     // a: the coverage's factor
    vec4 m_finish;   // unused here
    vec4 m_glow;     // a: the cutoff
    vec4 m_mode;     // x: the alpha mode (PBR3_ALPHA_)
};

#include "engine_pbr3d.glsl"

void main()
{
    float alpha = texture(colour_map, v_uv).a * m_base.a * v_alpha;
    float threshold = pbr3_dither(uint(gl_FragCoord.x), uint(gl_FragCoord.y));
    if (pbr3_keeps(m_mode.x, alpha, m_glow.a, threshold) < 0.5) discard;
}
