// engine_ao3d_apply.frag: lays the AMBIENT OCCLUSION on the opaque picture
// (render3d/depth3d_ao.c). One triangle over the screen, first thing in the
// blended sub-pass; the pipeline MULTIPLIES what is there by this shader's
// colour (and leaves the alpha, the depth, alone).
//
// The occlusion was worked out at half size with a different turn of the
// samples at each pixel (engine_ao3d.frag), so it is noisy. Here it is
// BLURRED over 4 x 4 of its pixels, but only among pixels at about this
// pixel's depth: a blur across an edge would smear a ball's shade onto the
// wall far behind it ("depth-aware", or bilateral, blur).
//
// What gives off its own light is left alone: a glowing thing in a corner
// is not darkened (the brighter than white it is, the less).
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D ao_map;      // the occlusion, half size (linear)
layout(set = 2, binding = 1) uniform sampler2D scene_map;   // the opaque picture; alpha: depth (nearest)

layout(set = 3, binding = 0) uniform Apply {
    vec4 texel;   // x, y: one pixel of the occlusion in uv, z, w: unused
};

void main()
{
    vec4 here = texelFetch(scene_map, ivec2(gl_FragCoord.xy), 0);
    if (here.a <= 0.0) { out_color = vec4(1.0); return; }   // the sky
    float sum = 0.0, weight = 0.0;
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            vec2 uv = v_uv + (vec2(float(i), float(j)) - 1.5) * texel.xy;
            float d = textureLod(scene_map, uv, 0.0).a;
            // Depth is near / distance: a relative difference of depth is a relative difference of distance.
            float w = max(1.0 - abs(d - here.a) / here.a * 12.0, 0.0) + 1e-4;
            sum += textureLod(ao_map, uv, 0.0).r * w;
            weight += w;
        }
    }
    float open = sum / weight;
    float bright = max(here.r, max(here.g, here.b));
    open = mix(open, 1.0, smoothstep(1.0, 3.0, bright));   // light sources keep their light
    out_color = vec4(open, open, open, 1.0);
}
