// =============================================================================
// assets/shaders/engine_lens3d_glow_down.frag: one step DOWN the lens's glow
// chain: a picture halved (render3d/depth3d_glow.c)
//
// One full-screen triangle (fullscreen.vert) into a level half the size of
// 'src': the lit picture itself for the first level, the level before for
// the others. 13 bilinear taps over a 4 x 4 neighbourhood, taken as five
// 2 x 2 groups with the weights of engine_lens3d_glow.glsl; on the first
// step each group weighted again against fireflies by its brightness as
// it is seen ('params.z': the exposure the picture is still to be shown
// with, 1 when it is already in it). No threshold: every pixel glows.
// =============================================================================
#version 450
#extension GL_GOOGLE_include_directive : require

#include "engine_lens3d_glow.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D src;   // the bigger picture (HDR, one sample a pixel)

layout(set = 3, binding = 0) uniform Down {
    vec4 params;   // x, y: one source pixel in uv units; z: the firefly weighting's exposure (0: none); w: unused
};

vec3 tap(float x, float y) { return max(texture(src, v_uv + vec2(x, y) * params.xy).rgb, vec3(0.0)); }

// Brightness as the eye sees it (Rec. 709's weights: green looks brightest).
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main()
{
    vec3 a = tap(-2.0, -2.0), b = tap(0.0, -2.0), c = tap(2.0, -2.0);
    vec3 d = tap(-2.0,  0.0), e = tap(0.0,  0.0), f = tap(2.0,  0.0);
    vec3 g = tap(-2.0,  2.0), h = tap(0.0,  2.0), i = tap(2.0,  2.0);
    vec3 j = tap(-1.0, -1.0), k = tap(1.0, -1.0);
    vec3 l = tap(-1.0,  1.0), m = tap(1.0,  1.0);
    vec3 group[5];
    group[0] = (j + k + l + m) * 0.25;   // the middle
    group[1] = (a + b + d + e) * 0.25;   // the four corners
    group[2] = (b + c + e + f) * 0.25;
    group[3] = (d + e + g + h) * 0.25;
    group[4] = (e + f + h + i) * 0.25;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int n = 0; n < 5; n++) {
        float w = glow3_group_weight(n);
        if (params.z > 0.0) w *= glow3_karis(luma(group[n]) * params.z);
        sum += group[n] * w;
        weight += w;
    }
    out_color = vec4(sum / weight, 1.0);
}
