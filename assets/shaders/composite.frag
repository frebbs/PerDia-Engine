// composite.frag: final image = tone_map(scene + bloom * strength),
// optionally with a CRT look on top.
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 2, binding = 0) uniform sampler2D scene;   // the HDR image of the game
layout(set = 2, binding = 1) uniform sampler2D bloom;   // bloom level 0 (half size, blurred)

layout(set = 3, binding = 0) uniform Params {
    float bloom_strength;
    float exposure;
    float crt;         // 0 = off, 1 = on
    float scanlines;   // scanline count over the image height
    vec2  texel;       // size of ONE output pixel in texture coordinates (1/width, 1/height)
    float tone;        // which tone map: 0 the film curve (aces), 1 the neutral one (neutral)
    float pad;         // unused: keeps the block a multiple of 16 bytes, like the C struct
};

// Colour fringing at the very edge of the screen, in real pixels. Measured
// in pixels (not as a fraction of the image) so a 4K screen gets the same
// thin fringe as a 1080p one instead of a fringe twice as wide, which made
// everything look blurry at 4K.
const float FRINGE_PIXELS = 2.0;

// Tone mapping squeezes 0..infinity into 0..1. This is Krzysztof Narkowicz's
// fit of the ACES film curve: a soft shoulder, so very bright colours fade
// towards white instead of being cut off flat. That's the "white-hot core"
// look of a real neon tube. f(1.0) is about 0.8, so plain 1.0 colours are
// slightly dimmed, leaving headroom for highlights.
vec3 aces(vec3 x)
{
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// THE NEUTRAL tone map (the Khronos group's "PBR Neutral", 2024): colours
// up to about 0.76 are shown AS THEY ARE (the film curve above darkens and
// adds contrast everywhere), and only what is brighter is compressed
// towards 1, the WHOLE colour scaled by one number, so its hue is kept: a
// bright orange stays orange where the film curve, working on red, green
// and blue each alone, turns it yellow and then white. Only the very
// brightest light is let fade towards white ('desaturation'). The curve for
// a picture that must be READ (a colour scale, a diagram): what is drawn
// is what is seen.
vec3 neutral(vec3 color)
{
    const float start = 0.8 - 0.04;      // compression starts here
    const float desaturation = 0.15;
    float low = min(color.r, min(color.g, color.b));
    float offset = low < 0.08 ? low - 6.25 * low * low : 0.04;   // takes off the 4 % a surface mirrors
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < start) return clamp(color, 0.0, 1.0);
    float d = 1.0 - start;
    float new_peak = 1.0 - d * d / (peak + d - start);           // peak start..infinity -> start..1
    color *= new_peak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return clamp(mix(color, vec3(new_peak), g), 0.0, 1.0);
}

vec3 hdr_at(vec2 uv)
{
    return texture(scene, uv).rgb + texture(bloom, uv).rgb * bloom_strength;
}

void main()
{
    vec3 hdr;
    if (crt > 0.5) {
        // Chromatic aberration: an old tube's three colour beams don't line
        // up perfectly, more so towards the edges. Sample red slightly
        // outwards and blue slightly inwards from the centre. from_centre
        // runs from -0.5 to 0.5, so (from_centre * 2) is -1..1: zero shift
        // in the middle, FRINGE_PIXELS at the edges.
        vec2 from_centre = v_uv - 0.5;
        vec2 shift = from_centre * 2.0 * FRINGE_PIXELS * texel;
        hdr.r = hdr_at(v_uv + shift).r;
        hdr.g = hdr_at(v_uv).g;
        hdr.b = hdr_at(v_uv - shift).b;
    } else {
        hdr = hdr_at(v_uv);
    }

    vec3 color = tone > 0.5 ? neutral(hdr * exposure) : aces(hdr * exposure);

    if (crt > 0.5) {
        // Scanlines: darken between the lines with a smooth cosine wave.
        float line = 0.5 + 0.5 * cos(v_uv.y * scanlines * 6.2831853);
        color *= mix(0.72, 1.0, line);
        // Vignette: corners slightly darker, like a curved glass tube.
        float dist = length(v_uv - 0.5);
        color *= mix(1.0, 0.7, smoothstep(0.35, 0.75, dist));
    }
    out_color = vec4(color, 1.0);
}
