// bloom_down.frag: halves the image with a soft 13-sample filter.
//
// Sampling 13 points in a 4x4-pixel neighbourhood (with linear filtering,
// each sample already averages 4 pixels) and weighting them avoids the
// shimmering "box" artefacts a plain 2x2 average gives on moving thin lines.
//
// Each tap's light counts times its ALPHA. The scene layer's alpha is 1
// everywhere (cleared to 1, and premultiplied blending keeps it there), so
// this changes nothing, except where a picture with a glow of its own was
// handed over as a RENDER_KIND_OWN_GLOW run (render/layer.h): it writes 0
// there, so the renderer's glow leaves it out, and 2D drawn over it puts its
// own coverage back. The bloom levels' alpha is 1 too, so the later passes
// are as they were.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D src;   // SDL_GPU: fragment samplers in set 2

layout(set = 3, binding = 0) uniform Params {         // SDL_GPU: fragment uniforms in set 3
    vec2  texel;       // one source pixel in uv units
    float ceiling;     // above 0 on the first downsample (from the scene) only: the brightest a
                       // pixel may be to the glow (the rest of its light is left out of it)
    float threshold;   // first pass: brightness below which nothing blooms
};

vec3 tap(float x, float y)
{
    vec4 t = texture(src, v_uv + vec2(x, y) * texel);
    return t.rgb * t.a;
}

// Brightness as the eye sees it (green looks brightest).
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

// "Karis average": weight a group by 1/(1+brightness), so one tiny, very
// bright pixel can't produce a big flickering blob ("firefly").
float karis_weight(vec3 c) { return 1.0 / (1.0 + luma(c)); }

void main()
{
    vec3 a = tap(-2.0, -2.0), b = tap(0.0, -2.0), c = tap(2.0, -2.0);
    vec3 d = tap(-2.0,  0.0), e = tap(0.0,  0.0), f = tap(2.0,  0.0);
    vec3 g = tap(-2.0,  2.0), h = tap(0.0,  2.0), i = tap(2.0,  2.0);
    vec3 j = tap(-1.0, -1.0), k = tap(1.0, -1.0);
    vec3 l = tap(-1.0,  1.0), m = tap(1.0,  1.0);

    // Five overlapping 2x2 groups: the centre one counts for half.
    vec3 g0 = (j + k + l + m) * 0.25;
    vec3 g1 = (a + b + d + e) * 0.25;
    vec3 g2 = (b + c + e + f) * 0.25;
    vec3 g3 = (d + e + g + h) * 0.25;
    vec3 g4 = (e + f + h + i) * 0.25;

    vec3 result;
    bool first_pass = ceiling > 0.0;
    if (first_pass) {
        float w0 = 0.5   * karis_weight(g0);
        float w1 = 0.125 * karis_weight(g1);
        float w2 = 0.125 * karis_weight(g2);
        float w3 = 0.125 * karis_weight(g3);
        float w4 = 0.125 * karis_weight(g4);
        result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    } else {
        result = g0 * 0.5 + (g1 + g2 + g3 + g4) * 0.125;
    }
    result = max(result, vec3(0.0));

    // Threshold (first pass only): keep only light ABOVE 'threshold', so the
    // dark background and dim stars don't glow and wash out the picture.
    // The "knee" makes the cut-off gradual (a curve instead of a hard step),
    // so things don't pop in and out of the glow as they brighten.
    if (first_pass) {
        float bright = max(result.r, max(result.g, result.b));
        float knee   = threshold * 0.5;
        float soft   = clamp(bright - threshold + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 0.00001);
        float keep = max(soft, bright - threshold) / max(bright, 0.00001);
        result *= keep;
        // THE CEILING: a sharp highlight or a thousand points of light drawn
        // over each other can be a hundred times as bright as a white wall,
        // and its glow would then drown everything near it. Past the
        // ceiling a pixel's glow stops growing (its colour kept: all three
        // channels are scaled alike).
        float kept = max(result.r, max(result.g, result.b));
        if (kept > ceiling) result *= ceiling / kept;
    }
    out_color = vec4(result, 1.0);
}
