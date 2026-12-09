// bloom_up.frag: upsamples one bloom level with a 3x3 "tent" blur.
// The pipeline BLENDS by this shader's alpha, so the result is MIXED into
// the bigger level that is already in the target: target = target * (1 -
// spread) + this * spread. Mixing, not adding, keeps the light the same:
// the glow SPREADS what was bright and makes none of its own, so a picture
// with six levels is no brighter than one with two (render/postfx.h).
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D src;

layout(set = 3, binding = 0) uniform Params {
    vec2  texel;    // one source pixel in uv units
    float radius;   // filter spread in source pixels
    float spread;   // 0..1: the share of the result the wider, smaller level gets
};

vec3 tap(float x, float y) { return texture(src, v_uv + vec2(x, y) * texel * radius).rgb; }

void main()
{
    // Weights 1-2-1 / 2-4-2 / 1-2-1, divided by their total (16).
    vec3 sum = tap(0.0, 0.0) * 4.0;
    sum += (tap(0.0, -1.0) + tap(-1.0, 0.0) + tap(1.0, 0.0) + tap(0.0, 1.0)) * 2.0;
    sum += tap(-1.0, -1.0) + tap(1.0, -1.0) + tap(-1.0, 1.0) + tap(1.0, 1.0);
    out_color = vec4(sum / 16.0, spread);
}
