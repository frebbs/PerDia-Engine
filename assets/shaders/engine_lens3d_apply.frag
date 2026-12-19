// =============================================================================
// assets/shaders/engine_lens3d_apply.frag: the metered exposure laid on the
// lit picture (render3d/depth3d_lens.h)
//
// One full-screen triangle (fullscreen.vert) over the lit pass's own picture,
// in AUTO mode only, after engine_lens3d_adapt.comp has written the exposure.
// The pipeline BLENDS by multiplying: picture = picture x this colour (the
// picture's alpha kept), so the shader reads only the 1 x 1 exposure, never
// the picture. The 2D batch then draws the exposed picture as one sprite, and
// everything 2D drawn after it is left as it was.
// =============================================================================
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D exposure;   // 1 x 1: red, the multiplier 2^EV

void main()
{
    float e = texture(exposure, vec2(0.5)).r;
    out_color = vec4(e, e, e, 1.0);
}
