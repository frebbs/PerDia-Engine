// assets/shaders/engine_clouds3d.glsl: a planet's cloud deck in the lit pass's fragment shaders (render3d/depth3d_clouds.h)
// Included at the end of engine_lit3d.glsl, after the air (engine_air3d.glsl:
// air_on, air_sphere, air_sun_through are used here). Read by
// engine_depth3d.frag: each face's clouds between the eye and it
// (clouds_over_face), the clouds' shadow on it (clouds_shadow); the sky's
// pixels walk the deck in engine_clouds3d_sky.glsl. The rows clouds_shape ..
// clouds_axis_z of the block Scene (all zero: no deck) are filled by
// depth3_clouds_uniforms (render3d/depth3d_clouds.c), which is also this
// arithmetic on the CPU, step for step: a change to one is made to the
// other (tests/test_depth3d_clouds.c finds the C file's constants here).
// THE INCLUDING FILE declares v_world (as engine_lit3d.glsl asks).
//
// The rows' spare w slots: clouds_axis_x.w a single cloud's cell (metres),
// clouds_axis_y.w those cells across the planet's radius, clouds_axis_z.w
// the weather's cell over the clouds' (the wind's slide in their cells).

const int   CLOUDS_OCTAVES    = 7;      // DEPTH3_CLOUDS_OCTAVES: the weather's and the clouds' own, together
const int   WEATHER_OCTAVES   = 3;      // DEPTH3_CLOUDS_WEATHER_OCTAVES: the first ones, the weather's
const int   CLOUDS_SKY_STEPS  = 12;     // DEPTH3_CLOUDS_SKY_STEPS: samples along a sky pixel's ray
const int   CLOUDS_FACE_STEPS = 6;      // DEPTH3_CLOUDS_FACE_STEPS: and along a face pixel's ...
const int   CLOUDS_INSIDE_STEPS = 8;    // DEPTH3_CLOUDS_INSIDE_STEPS: ... while the eye is inside the deck,
const float CLOUDS_FOG_OCTAVES = 4.0;   // ... with this many octaves at most
const float CLOUDS_SKY_OCTAVES = 6.0;   // a sky pixel's most octaves (its looks are many: the finest is left out)
const float CLOUDS_FACE_OCTAVES = 6.0;  // a face pixel's (it runs for every face drawn over the pixel)
const float CLOUDS_SIDE_OCTAVES = 2.0;  // the second look's, of the single clouds' (it only shades)
const int   CLOUDS_SKY_LOOKS  = 5;      // DEPTH3_CLOUDS_SKY_LOOKS: coverage look-ups along a sky pixel's ray at most
const int   CLOUDS_FACE_LOOKS = 2;      // DEPTH3_CLOUDS_FACE_LOOKS: and along a face pixel's
const int   CLOUDS_LOOKS_MOST = 5;      // the larger of the two (the arrays' size)
const uint  HASH_MUL    = 0x9e3779b1u;  // the hash's multiplier (2^32 over the golden ratio, odd)
const uint  CORNER_X    = 0x8da6b343u;  // a cube corner's x, y, z, each times its own odd number
const uint  CORNER_Y    = 0xd8163841u;
const uint  CORNER_Z    = 0xcb1ab31fu;
const uint  PUFF_SEED   = 0x5bd1e995u;  // the clouds' own noise's seed, mixed into the weather's
const float CONTRAST    = 1.6;          // the octaves' sum, stretched round 0.5
const float GAIN        = 0.55;         // each octave's strength over the one before's
const float WARP        = 0.9;          // how far the first octave bends the rest, in their cells
const float SPREAD      = 1.5;          // how far the weather moves the local share of cloud from the cover
const float PUFF_MID    = 0.424;        // the clouds' threshold for a share k: MID - TILT (k - 0.5) - BEND (k - 0.5)^3,
const float PUFF_TILT   = 0.435;        // ... so that their coverage is k on average (measured; the test holds it)
const float PUFF_BEND   = 1.117;
const float EDGE_OUT    = 0.05;         // the noise from a cloud's faint outer wisp to its outline (the threshold) ...
const float EDGE        = 0.2;          // ... and from there up to its thick middle (a dome: thicker, taller inwards)
const float LOW_TOP     = 0.3;          // a thin cloud's top (0..1 up the deck): thick ones reach 1
const float SHADOW_FULL = 0.6;          // the coverage whose shadow is whole
const float SHADOW_OCTAVES = 4.0;       // the most octaves a shadow takes (a soft shadow needs few)
// The look of the light on them (the shader's alone: no CPU copy needs it).
const float CLOUDS_ALBEDO = 0.9;                        // the share of the light a cloud sends on
const vec3  CLOUDS_SKY_TINT = vec3(0.34, 0.40, 0.52);   // the sky's light on them, a share of the sun's
const float CLOUDS_NIGHT = 0.004;                       // the faint light of a night cloud (stars, a town's glow)
const float CLOUDS_HAZE = 60000.0;                      // metres over which the ground's haze hides far clouds ...
const float CLOUDS_CLEAR_REACH = 8000.0;                // ... beyond this many metres (nearer ones are whole)
const float CLOUDS_MULTI = 0.35;                        // the share of the sun's light on a cloud scattered more than once
const float CLOUDS_SUN_DIM = 0.5;                       // the cloud towards the sun: this share of its density dims the light
const float CLOUDS_FOOT = 4.0;                          // a noise cell's least size, in pixels, before an octave stops
const float CLOUDS_PROBE = 0.3;                         // how far towards the sun a second look reads a cloud's side, in its cells
const float CLOUDS_SIDE = 0.6;                          // how much of the light a cloud's side towards the sun takes

bool clouds_on() { return clouds_sky.z > 0.5 && air_on(); }

// A 32-bit integer mix, cheap: one multiply spreads every bit of x into the
// high bits of the answer, one shift folds them down (the noise takes the
// top 24 bits; x already mixes the corner's x, y and z).
uint clouds_hash(uint x)
{
    x *= HASH_MUL;
    return x ^ (x >> 15);
}

// A cube corner's value, 0..1 (24 bits: exact in a float), from its x, y
// and z already times their odd numbers ('h': (i.x CORNER_X) ^ (i.y
// CORNER_Y) ^ (i.z CORNER_Z), wrapping round 2^32).
float clouds_corner(uint h, uint seed)
{
    return float(clouds_hash(h ^ seed) >> 8) * (1.0 / 16777216.0);
}

// VALUE NOISE: the eight corners of the cube round q, blended smoothly. 0..1.
// A corner one further along x is (x + 1) CORNER_X = x CORNER_X + CORNER_X
// (unsigned numbers wrap round alike either way): six products, not 24.
float clouds_value(vec3 q, uint seed)
{
    vec3 fl = floor(q);
    ivec3 i = ivec3(fl);
    vec3 t = q - fl;
    vec3 u = t * t * (3.0 - 2.0 * t);
    uint x0 = uint(i.x) * CORNER_X, y0 = uint(i.y) * CORNER_Y, z0 = uint(i.z) * CORNER_Z;
    uint x1 = x0 + CORNER_X, y1 = y0 + CORNER_Y, z1 = z0 + CORNER_Z;
    float x00 = mix(clouds_corner(x0 ^ y0 ^ z0, seed), clouds_corner(x1 ^ y0 ^ z0, seed), u.x);
    float x10 = mix(clouds_corner(x0 ^ y1 ^ z0, seed), clouds_corner(x1 ^ y1 ^ z0, seed), u.x);
    float x01 = mix(clouds_corner(x0 ^ y0 ^ z1, seed), clouds_corner(x1 ^ y0 ^ z1, seed), u.x);
    float x11 = mix(clouds_corner(x0 ^ y1 ^ z1, seed), clouds_corner(x1 ^ y1 ^ z1, seed), u.x);
    return mix(mix(x00, x10, u.y), mix(x01, x11, u.y), u.z);
}

// Up to 'most' octaves added round 0.5, each twice as fine and GAIN times
// as strong, the last faded in by the fraction of 'octaves' (the first
// always whole); the first also bends the rest (a domain warp: it swirls).
float clouds_fbm(vec3 q, float octaves, int most, uint seed)
{
    float warp = clouds_value(q, seed) - 0.5;
    float sum = 0.5 * warp, amp = 0.5 * GAIN;
    q = q * 2.0 + vec3(0.37, 0.71, 0.13) + warp * vec3(WARP, -WARP, WARP);
    for (int o = 1; o < most; o++) {
        float w = clamp(octaves - float(o), 0.0, 1.0);
        if (w <= 0.0) break;
        sum += amp * w * (clouds_value(q, seed + uint(o)) - 0.5);
        q = q * 2.0 + vec3(0.37, 0.71, 0.13);
        amp *= GAIN;
    }
    return 0.5 + sum * CONTRAST;
}

// THE WEATHER'S SHARE of cloud above 'd' (length 1, from the planet's
// centre, in the PLANET'S frame), 0..1: the cover, moved up or down by the
// weather's noise ('octaves' of it, 1 .. WEATHER_OCTAVES), less as the
// cover nears 1 (an overcast sky is overcast everywhere).
float clouds_share(vec3 d, float octaves)
{
    float n = clouds_fbm(d * clouds_noise.x + clouds_drift.xyz, clamp(octaves, 1.0, float(WEATHER_OCTAVES)), WEATHER_OCTAVES,
                         uint(clouds_noise.w));
    float cover = min(clouds_shape.x, 1.0);
    return clamp(cover + (n - 0.5) * SPREAD * (1.0 - cover * cover * cover), 0.0, 1.0);
}

// THE CLOUDS THEMSELVES where the weather's share is k: their own noise
// ('puffs' octaves of it: 0 .. CLOUDS_OCTAVES - WEATHER_OCTAVES, a
// fraction fading the next in) above a threshold that lets a share k of
// it through, so a cloud's coverage 0 (a gap) .. 1 (its thick middle).
// With no octave (too far for a pixel to show one cloud) the share itself:
// on average the same, as a haze of many.
float clouds_detail(vec3 d, float k, float puffs)
{
    if (puffs <= 0.0 || k <= 0.0 || k >= 1.0) return k;
    float x = k - 0.5;
    float t = PUFF_MID - PUFF_TILT * x - PUFF_BEND * x * x * x;
    float n = clouds_fbm(d * clouds_axis_y.w + clouds_drift.xyz * clouds_axis_z.w, max(puffs, 1.0),
                         CLOUDS_OCTAVES - WEATHER_OCTAVES, uint(clouds_noise.w) ^ PUFF_SEED);
    return mix(k, smoothstep(t - EDGE_OUT, t + EDGE, n), min(puffs, 1.0));
}

// THE COVERAGE, 0 clear .. 1 thick, above 'd', with 'octaves' of noise
// (the weather's first, then the clouds'): depth3_clouds_cover.
float clouds_cover(vec3 d, float octaves)
{
    if (clouds_shape.x <= 0.0) return 0.0;
    float o = clamp(octaves, 1.0, float(CLOUDS_OCTAVES));
    return clouds_detail(d, clouds_share(d, o), o - float(WEATHER_OCTAVES));
}

// How dense a cloud of coverage c is at h (0 the deck's base .. 1 its top):
// as the square of c, so a cloud's thin edge lets the sky through. depth3_clouds_density.
float clouds_density(float c, float h)
{
    float top = LOW_TOP + (1.0 - LOW_TOP) * c;
    return c * c * smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(top - 0.25, top, h));
}

// Octaves down to cells 'foot' metres across, or to 'finest' when that is
// larger; the weather's first, the clouds' own once all of the weather's
// are in. clouds_octaves: for clouds 'dist' metres away, cells down to
// CLOUDS_FOOT pixels across there.
float clouds_octaves_for(float foot)
{
    foot = max(foot, clouds_noise.z);
    float weather = clamp(log2(clouds_noise.y / foot) + 1.0, 1.0, float(WEATHER_OCTAVES));
    float puffs = clamp(log2(clouds_axis_x.w / foot) + 1.0, 0.0, float(CLOUDS_OCTAVES - WEATHER_OCTAVES));
    return weather < float(WEATHER_OCTAVES) ? weather : weather + puffs;
}

float clouds_octaves(float dist)
{
    return clouds_octaves_for(dist * clouds_drift.w * CLOUDS_FOOT);
}

// The size (metres) of the finest cell 'octaves' draw.
float clouds_cell(float octaves)
{
    float o = ceil(octaves - 0.001);
    return o > float(WEATHER_OCTAVES) ? clouds_axis_x.w * exp2(float(WEATHER_OCTAVES) + 1.0 - o)
                                      : clouds_noise.y * exp2(1.0 - o);
}

// The direction of p (from the planet's centre) in the planet's frame.
vec3 clouds_planet_dir(vec3 p)
{
    vec3 d = p / max(length(p), 1.0);
    return vec3(dot(d, clouds_axis_x.xyz), dot(d, clouds_axis_y.xyz), dot(d, clouds_axis_z.xyz));
}

// The first stretch of the ray o + d t (o from the centre, d length 1)
// between the deck's base and a sphere of radius 'top', up to t_end and
// the ground: x .. y (x >= y: none, the ray never crosses it). From above,
// it starts where the ray comes down into the top, not at the eye.
// depth3_clouds_segment.
vec2 clouds_segment(vec3 o, vec3 d, float t_end, float top_r)
{
    vec2 top = air_sphere(o, d, top_r);
    if (top.x > top.y || top.y <= 0.0) return vec2(1.0, 0.0);   // the top's sphere missed, or behind the eye
    vec2 base = air_sphere(o, d, clouds_shape.y);
    float t0, t1;
    if (length(o) < clouds_shape.y) {   // under the deck: up through its base, out through its top
        t0 = base.y;
        t1 = top.y;
    } else {                            // in it or above it: to its base if the ray meets it, else out
        t0 = max(top.x, 0.0);
        t1 = base.x <= base.y && base.x > 0.0 ? base.x : top.y;
    }
    vec2 ground = air_sphere(o, d, air_centre.w);
    if (ground.x <= ground.y && ground.x > 0.0) t1 = min(t1, ground.x);
    return vec2(t0, min(t1, t_end));
}

// A pixel's own offset 0..1 for the samples ("interleaved gradient noise"):
// neighbours differ evenly, so the steps' banding becomes a grain too fine
// to see, without the 4 x 4 checker of an ordered dither.
float clouds_jitter(vec2 pixel)
{
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

#include "engine_clouds3d_walk.glsl"
