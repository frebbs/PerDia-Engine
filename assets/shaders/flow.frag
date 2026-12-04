// flow.frag: the nebula's "always in flux" shader (M12, the user: "something
// like that in space would not be static exactly, it's always in flux").
//
// Same job as shape.frag (texture x vertex colour, premultiplied out), but
// before sampling it nudges the texture coordinate by a slowly changing,
// smooth flow field: a few sine waves at unrelated angles and speeds, added
// up ("domain warping"). Wisps of gas drift and curl a few pixels at a time,
// and patches brighten and dim very gently, so the cloud never sits still
// and never looks like it's sliding as one picture.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D tex;

// SDL_GPU convention for SPIR-V: fragment-shader uniforms live in set 3.
//   flow.x = time in seconds
//   flow.y = how far the gas drifts, in texture units (0.004 = ~8 px at 1080p)
//   flow.z = how much patches brighten and dim (0.08 = +-8 %)
layout(set = 3, binding = 0) uniform FlowUniforms {
    vec4 flow;
};

// The flow field at 'p' and time 't': two smooth "octaves" of sine waves.
vec2 field(vec2 p, float t)
{
    vec2 a = vec2(sin(p.y * 5.3 + t * 0.050) + sin(p.x * 3.1 - t * 0.037 + 1.7),
                  cos(p.x * 4.7 + t * 0.043) + sin(p.y * 2.9 + t * 0.031 + 4.1));
    vec2 b = vec2(sin((p.x + p.y) * 9.7 - t * 0.071 + 2.3),
                  cos((p.x - p.y) * 8.9 + t * 0.063 + 0.6));
    return a * 0.5 + b * 0.25;   // roughly -1.25 .. 1.25
}

void main()
{
    float t = flow.x;
    // Warp twice: the second step samples the field where the first one
    // pointed, which turns straight waves into slowly curling ones.
    vec2 w1 = field(v_uv, t);
    vec2 w2 = field(v_uv + w1 * 0.15, t * 1.3 + 17.0);
    vec2 uv = v_uv + (w1 * 0.6 + w2 * 0.4) * flow.y;
    vec4 texel = texture(tex, uv);
    // Gentle breathing: some patches a touch brighter, others dimmer, drifting.
    float breathe = 1.0 + flow.z * sin(dot(v_uv, vec2(6.1, 4.3)) + w2.x * 2.0 + t * 0.09);
    out_color = texel * vec4(v_color.rgb * v_color.a * breathe, v_color.a);
}
