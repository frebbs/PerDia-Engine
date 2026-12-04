// ui.frag: fragment shader for the interface's runs (render/layer.h).
// Like shape.frag (texture colour x vertex colour, premultiplied), with two
// more KINDS of run, chosen by the uniform 'mode.x' (a RenderKind):
//
//   0  PLAIN     texture x colour, as shape.frag.
//   1  DISTANCE  the texture's alpha is a DISTANCE FIELD: 0.5 on a glyph's
//                outline, more inside, less outside (render/sdffont.h). The
//                pixel's opacity is that distance cut at 0.5 over a ramp one
//                pixel wide, so the edge is sharp at any size. fwidth(d) is
//                how much d changes from this pixel to the next: the ramp's
//                width in the field's own units.
//   2  CORNER    no texture: (u, v) is a place in a quarter circle of radius
//                1 centred on (0, 0). Opaque inside, clear outside, the rim
//                one pixel wide. A flat part of a shape has (u, v) = (0, 0)
//                all over and is opaque (renderer_round_rect).
//   3  EDGE      no texture: (u, v) is a place in a box that runs -1..1
//                both ways (a line in an interface layer: renderer_line).
//                Opaque inside, clear outside, the rim one pixel wide on
//                every side. A flat shape has the same (u, v) all over,
//                inside the box, and is opaque.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 out_color;

// SDL_GPU convention for SPIR-V: fragment-shader samplers live in set 2.
layout(set = 2, binding = 0) uniform sampler2D tex;

// SDL_GPU convention for SPIR-V: fragment-shader uniforms live in set 3.
// One vec4 (std140: 16 bytes), matching the C array pushed in render/layer.c.
layout(set = 3, binding = 0) uniform UiUniforms {
    vec4 mode;   // x: the run's kind (0..3); y, z, w unused
};

void main()
{
    vec4 color = vec4(v_color.rgb * v_color.a, v_color.a);   // premultiplied
    if (mode.x < 0.5) {
        out_color = texture(tex, v_uv) * color;
    } else if (mode.x < 1.5) {
        float d = texture(tex, v_uv).a;
        float w = max(fwidth(d) * 0.75, 0.0001);
        out_color = color * smoothstep(0.5 - w, 0.5 + w, d);
    } else if (mode.x < 2.5) {
        float d = length(v_uv);
        out_color = color * clamp((1.0 - d) / max(fwidth(d), 0.000001) + 0.5, 0.0, 1.0);
    } else {
        // How many pixels inside each pair of sides this pixel is, plus the
        // half pixel that puts the 50% point on the side itself.
        vec2 inside = (1.0 - abs(v_uv)) / max(fwidth(v_uv), vec2(0.000001)) + 0.5;
        out_color = color * clamp(inside.x, 0.0, 1.0) * clamp(inside.y, 0.0, 1.0);
    }
}
