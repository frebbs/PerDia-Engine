// shape.frag: fragment shader for shapes and sprites.
// Runs once per pixel covered by a triangle and outputs its colour:
// texture colour x vertex colour. Flat shapes sample a 1x1 white texture,
// so for them this is just the vertex colour.
//
// The output is PREMULTIPLIED (rgb already multiplied by alpha), to match
// the blend state in renderer.c. The texture is premultiplied at load time,
// so only the vertex colour still needs it.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 out_color;

// SDL_GPU convention for SPIR-V: fragment-shader samplers live in set 2.
layout(set = 2, binding = 0) uniform sampler2D tex;

void main()
{
    vec4 texel = texture(tex, v_uv);
    out_color = texel * vec4(v_color.rgb * v_color.a, v_color.a);
}
