// assets/shaders/engine_water3d.glsl: the water's numbers and its waves (render3d/depth3d_water.h)
// Included by engine_depth3d_water.vert (WATER_VERTEX defined: the block is
// its uniform slot 1) and engine_depth3d_water.frag (its slot 0), so both read
// the same waves. depth3_water_vertex and the helpers in
// render3d/depth3d_water.c do the same arithmetic on the CPU: change the
// two together.
//
// A WAVE: a surface point resting at p (on the calm water) is moved
//     sideways by H D cos(t) and up by A sin(t),  t = k D . (p - origin) + phase
// (a Gerstner wave). The phase is the CPU's, worked out in double and
// wrapped, and measured from 'origin', a point near the eye, so the numbers
// here stay small and exact. A wave is FADED by the size of what draws it:
// in the vertex shader by the ring's cell at its distance from the eye, in
// the pixel shader by the pixel's own size, so no wave is ever finer than
// what draws it (no shimmer).

const int WATER_MAX_WAVES = 8;     // DEPTH3_WATER_MAX_WAVES
const int WATER_MAX_RIPPLES = 16;  // DEPTH3_WATER_MAX_RIPPLES
const float WATER_FADE_CELLS = 32.0;   // DEPTH3_WATER_FADE_CELLS: a ring's cell is about distance / 32
const float WATER_FADE_FULL = 6.0;     // DEPTH3_WATER_FADE_FULL: a wave this many cells long is whole ...
const float WATER_FADE_GONE = 3.0;     // DEPTH3_WATER_FADE_GONE: ... and gone at this many

// WaterUniforms in render3d/depth3d_water_gpu.c, member for member (std140: all vec4).
#ifdef WATER_VERTEX
layout(set = 1, binding = 1) uniform Water {
#else
layout(set = 3, binding = 0) uniform Water {
#endif
    vec4 eye;            // xyz: the eye, w: the calm level
    vec4 origin;         // xy: the point phases are measured from (world x, z), z: the curve (1 / 2R), w: ring 0's cell
    vec4 counts;         // x: waves, y: ripples, z: storm 0..1, w: seconds (wrapped to an hour: the foam's drift)
    vec4 wave_a[WATER_MAX_WAVES];   // xy: the way it travels, z: k (2 pi / length), w: its phase at the origin now
    vec4 wave_b[WATER_MAX_WAVES];   // x: amplitude, y: sideways (steepness / (k x waves)), z: length
    vec4 deep;           // rgb: deep water, a: clarity (metres)
    vec4 shallow;        // rgb: shallow water, a: the shore's foam depth (metres)
    vec4 foam;           // rgb: foam, a: gloss (specular power)
    vec4 shore;          // x: 1 with a shore, y: its texels a side, z: metres a texel
    vec4 fog;            // rgb, a: density (as engine_depth3d.frag's)
    vec4 sun_dir;        // xyz: towards the sun, w: the sky (1: a planet's atmosphere)
    vec4 sun_color;      // rgb, a: the shadow's strength (0: none)
    vec4 ambient;        // rgb
    vec4 sky_up;         // rgb, a: one shadow-map texel (uv)
    vec4 zenith;         // rgb: the sky straight up, a: 1 drawn surface only (Depth3Water.surface_only)
    vec4 air;            // x: the fog's falloff with height, y: the sun's scatter in it, z, w: a surface-only water's fade (metres)
    vec4 ripples[WATER_MAX_RIPPLES];      // xy: where (world x, z), z: age (seconds), w: strength
    vec4 light_grid;     // the main pass's (engine_depth3d.frag): x, y pixels a tile, z slices per log of distance, w lights shaded
    vec4 light_depth;    // x: the near plane, y: the first slice's far end (metres)
    vec4 curve_top;      // xy: the world (x, z) the curve drops from: the eye's, or a planet's top (Depth3Water.curve_fixed)
};

// How much of a wave 'len' metres long a ring keeps 'dist' metres (the
// larger of the x and z distances) from the eye: 1 .. 0.
float water_fade(float len, float dist)
{
    float size = max(origin.w, dist / WATER_FADE_CELLS);
    return clamp((len / size - WATER_FADE_GONE) / (WATER_FADE_FULL - WATER_FADE_GONE), 0.0, 1.0);
}

// The waves' move of the point resting at 'p' (world x, z), each faded by
// its distance from the eye: xz sideways, y up.
vec3 water_displace(vec2 p)
{
    vec2 e = abs(p - eye.xz);
    float dist = max(e.x, e.y);
    vec3 d = vec3(0.0);
    int n = int(counts.x);
    for (int i = 0; i < WATER_MAX_WAVES; i++) {
        if (i >= n) break;
        float f = water_fade(wave_b[i].z, dist);
        if (f <= 0.0) continue;
        float t = wave_a[i].z * dot(wave_a[i].xy, p - origin.xy) + wave_a[i].w;
        float c = cos(t), s = sin(t);
        d.xz += f * wave_b[i].y * wave_a[i].xy * c;
        d.y += f * wave_b[i].x * s;
    }
    return d;
}
