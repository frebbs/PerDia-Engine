// assets/shaders/engine_depth3d_alpha.frag: the lit pass's picture made opaque again (render3d/depth3d_blend.h)
// In a frame with blended quads the main pass writes each pixel's DEPTH
// into the picture's alpha (the quads' shader reads it to fade in front of
// solids). The picture then goes into the 2D batch, where alpha means how
// much of a pixel is covered: so, after the quads, one triangle over the
// whole screen (fullscreen.vert) runs this shader through a pipeline whose
// write mask lets only the alpha through, and every pixel's alpha is 1.
#version 450

layout(location = 0) in vec2 v_uv;   // fullscreen.vert's; unused
layout(location = 0) out vec4 out_color;

void main()
{
    out_color = vec4(0.0, 0.0, 0.0, 1.0);   // the colour is masked off: only the 1 is written
}
