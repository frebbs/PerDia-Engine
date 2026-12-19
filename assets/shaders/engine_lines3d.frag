// assets/shaders/engine_lines3d.frag: one piece of a line (render3d/depth3d_points.h, "LINES")
// A soft band: brightest along its middle, falling to nothing at its edges.
// Written as (light, 0), as a spot is (engine_points3d.frag): the light is
// ADDED to the picture and the picture's alpha (the scene's depth) is left
// as it was.
#version 450

layout(location = 0) in float v_across;
layout(location = 1) in vec3 v_light;
layout(location = 0) out vec4 out_color;

void main()
{
    float q = v_across * v_across;   // 0 along the middle, 1 at the edges
    if (q >= 1.0) discard;
    out_color = vec4(v_light * (1.0 - q), 0.0);
}
