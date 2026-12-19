// assets/shaders/engine_volume3d_up.frag: a volume marched at a lower
// resolution, drawn full size (render3d/depth3d_volume.h, "RESOLUTION")
//
// Runs once per pixel the box covers (the box's far faces, as
// engine_volume3d.frag; the same vertex shader). It reads the four marched
// pixels nearest this one (engine_volume3d_march.comp's grid) and blends
// them: each by how near it is on the screen (bilinear) times how near the
// depth it was marched to is to this pixel's own (a "bilateral" upsample),
// so a solid's edge in front of the volume stays sharp. When none of the
// four was marched at a depth like this pixel's (a thin solid between
// them), the one nearest in depth is taken whole.
#version 450

layout(location = 0) in vec3 v_world;
layout(location = 1) flat in vec3 v_outward;

layout(set = 2, binding = 0) uniform sampler2D scene_map;   // the opaque picture: alpha is each pixel's depth
layout(set = 2, binding = 1) uniform sampler2D low_map;     // the marched picture (premultiplied light, cover)
layout(set = 2, binding = 2) uniform sampler2D low_depth;   // the depth each was marched to

layout(location = 0) out vec4 out_color;

#define VOLUME_UNIFORM_SET 3
#include "engine_volume3d_block.glsl"

// How alike two depths (near / ahead) are: their relative difference,
// which is the distances' too; two empty pixels (0 and 0) are alike.
float depth_gap(float a, float b)
{
    float m = max(a, b);
    return m > 1e-9 ? abs(a - b) / m : 0.0;
}

void main()
{
    if (dot(v_outward, v_world - eye_time.xyz) <= 0.0) discard;   // a face turned towards the eye
    float own = texelFetch(scene_map, ivec2(gl_FragCoord.xy), 0).a;
    float scale = kind.w;
    ivec2 last = ivec2(grid.zw) - 1;
    vec2 g = gl_FragCoord.xy / scale - 0.5;   // this pixel in the grid's units, from its pixels' middles
    ivec2 base = ivec2(floor(g));
    vec2 f = g - vec2(base);
    vec4 sum = vec4(0.0);
    float weight = 0.0, best_gap = 1e9;
    vec4 best = vec4(0.0);
    for (int k = 0; k < 4; k++) {
        ivec2 o = ivec2(k & 1, k >> 1);
        ivec2 c = clamp(base + o, ivec2(0), last);
        vec4 v = texelFetch(low_map, c, 0);
        float gap = depth_gap(texelFetch(low_depth, c, 0).r, own);
        float bilinear = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        float w = bilinear * exp(-40.0 * gap);
        sum += v * w;
        weight += w;
        if (gap < best_gap) {
            best_gap = gap;
            best = v;
        }
    }
    out_color = weight > 1e-3 ? sum / weight : best;
}
