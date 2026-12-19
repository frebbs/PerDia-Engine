// =============================================================================
// assets/shaders/engine_lens3d_glow_up.frag: one step UP the lens's glow
// chain: a level blurred and mixed into the bigger one (render3d/depth3d_glow.c)
//
// One full-screen triangle (fullscreen.vert) over the bigger level, or over
// the lit picture itself for the last step: a 3 x 3 tent over the smaller
// level 'src' (engine_lens3d_glow.glsl: glow3_tent_weight), written with
// alpha 'params.z'. The pipeline BLENDS by that alpha, so the target becomes
// target x (1 - z) + tent x z: the spread between two levels, the share
// on the picture (glow3_mix). Mixing, not adding: the light is kept.
// =============================================================================
#version 450
#extension GL_GOOGLE_include_directive : require

#include "engine_lens3d_glow.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D src;   // the smaller level

layout(set = 3, binding = 0) uniform Up {
    vec4 params;   // x, y: one pixel of 'src' in uv units; z: the share mixed in (the alpha); w: unused
};

void main()
{
    vec3 sum = vec3(0.0);
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            sum += texture(src, v_uv + vec2(float(x), float(y)) * params.xy).rgb * glow3_tent_weight(x, y);
        }
    }
    out_color = vec4(sum, params.z);
}
