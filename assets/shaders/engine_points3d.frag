// assets/shaders/engine_points3d.frag: one point's spot (render3d/depth3d_points.h)
// A soft round spot: brightest in the middle, falling smoothly to nothing
// at the radius (the corners of its square draw nothing). Written as
// (light, 0) for the blended sub-pass's premultiplied blending: the light
// is ADDED to the picture, and the picture's alpha (the scene's depth
// there) is left as it was.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_light;
layout(location = 0) out vec4 out_color;

void main()
{
    float q = dot(v_uv, v_uv);       // 0 in the middle, 1 at the radius
    if (q >= 1.0) discard;
    float w = 1.0 - q;
    out_color = vec4(v_light * (w * w * w), 0.0);
}
