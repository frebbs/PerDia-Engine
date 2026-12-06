// assets/shaders/engine_depth3d_water.vert: the water in the lit pass (render3d/depth3d_water.h)
// Runs once per vertex of a ring of the water's grid (the ground's rings
// and index lists: render3d/depth3d_terrain.h). There are no vertex
// buffers: the vertex number gives its column and row, the ring's corner
// its LATTICE point g (world = g x the ring's cell). The point resting
// there is moved by the waves (engine_water3d.glsl), dropped by the curve, and
// over the ring's outer cells MORPHED towards the coarse ring's surface (on
// an odd lattice point: the middle of the coarse edge it lies on), so the
// ring's edge lies exactly on the coarse ring's: no cracks.
// depth3_water_vertex (render3d/depth3d_water.c) is this on the CPU.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) out vec3 v_world;       // the surface point, dropped by the curve
layout(location = 1) out vec3 v_rest;        // xz: where it rests on the calm water, y: its height without the curve
layout(location = 2) out vec3 v_shadow;      // on the sun's NEAR shadow map (as engine_depth3d.vert)
layout(location = 3) out vec3 v_shadow_far;  // ... and on the FAR one

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, slot 0.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];
    vec4 shadow_bias;
};

#define WATER_VERTEX
#include "engine_water3d.glsl"

// The ring being drawn (WaterRingUniforms in render3d/depth3d_water_gpu.c), slot 2.
layout(set = 1, binding = 2) uniform Ring {
    vec4 ring;    // xy: the lattice index of its corner, z: metres a cell, w: cells a side
    vec4 morph;   // x: cells from the eye where the morph starts, y: cells it takes, z: 1 if it morphs
};

// The surface point of lattice point g: moved by the waves, dropped by the curve.
vec3 own_point(ivec2 g)
{
    vec2 p = vec2(g) * ring.z;
    vec3 d = water_displace(p);
    vec2 e = p - curve_top.xy;
    return vec3(p.x + d.x, eye.w + d.y - origin.z * dot(e, e), p.y + d.z);
}

// The coarse ring's surface at g: on an odd point, the middle of the coarse edge.
vec3 coarse_point(ivec2 g)
{
    ivec2 o = g & ivec2(1);
    if (o.x == 0 && o.y == 0) return own_point(g);
    return 0.5 * (own_point(g - o) + own_point(g + o));
}

void main()
{
    int side = int(ring.w) + 1;   // vertices a row
    ivec2 g = ivec2(ring.xy) + ivec2(gl_VertexIndex % side, gl_VertexIndex / side);
    vec2 p = vec2(g) * ring.z;
    float m = 0.0;
    if (morph.z > 0.5) {
        float cells = max(abs(p.x - eye.x), abs(p.y - eye.z)) / ring.z;
        m = clamp((cells - morph.x) / morph.y, 0.0, 1.0);
    }
    vec3 world = own_point(g);
    if (m > 0.0) world = world * (1.0 - m) + coarse_point(g) * m;
    vec2 e = p - curve_top.xy;
    v_world = world;
    v_rest = vec3(p.x, world.y + origin.z * dot(e, e), p.y);
    const vec3 up = vec3(0.0, 1.0, 0.0);
    v_shadow = (sun_matrix[0] * vec4(world + up * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + up * shadow_bias.y, 1.0)).xyz;
    gl_Position = view_projection * vec4(world, 1.0);
}
