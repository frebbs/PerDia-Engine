// assets/shaders/engine_points3d.vert: points of light read from a buffer (render3d/depth3d_points.h)
// Runs six times per point: the two triangles of a spot facing the eye.
// There is no vertex buffer: the vertex's number says which point (number /
// 6) and which corner (number % 6), and the point itself is READ from the
// caller's storage buffer, two vec4 a point (Depth3Point): place and radius,
// then light. A CHUNKED set (depth3_points.h, CHUNKS) reads its point's
// offset from the frame's chunk table instead of the set's one offset: the
// run of 'chunk_points' points it falls in picks the row. render3d/depth3d_points.c holds the same sums in C
// (depth3_points_shown), for the tests.
#version 450

layout(location = 0) out vec2 v_uv;       // -1..1 across the spot
layout(location = 1) out vec3 v_light;    // the light at its middle

// SDL_GPU numbers a vertex shader's storage buffers after its samplers, in set 0.
layout(std430, set = 0, binding = 0) readonly buffer PointList {
    vec4 rows[];   // rows[2 i]: xyz place, w radius; rows[2 i + 1]: rgb light, a times it
};
// The frame's chunk table: one offset a row (xyz; w unused). Bound for every
// set; read only by a chunked one.
layout(std430, set = 0, binding = 1) readonly buffer ChunkList {
    vec4 chunk_rows[];
};

// The lit pass's vertex block (Depth3VertexUniforms in render3d/depth3d_internal.h):
// its first row only is read here (what follows is pushed and not read).
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
};

// Depth3PointsUniforms in render3d/depth3d_points_internal.h.
layout(set = 1, binding = 1) uniform Points {
    vec4 right_ppu;      // xyz: the camera's right, w: pixels a unit covers one unit ahead
    vec4 up_min;         // xyz: the camera's up, w: the smallest radius drawn, pixels
    vec4 offset_scale;   // xyz: the set's offset, w: its scale
    vec4 gain;           // x: brightness, y: times the radius, z: the largest radius drawn, pixels
    uvec4 chunk;         // x: points a chunk (0: none), y: the set's first row, z: its rows, w: the set's first point
};

void main()
{
    const vec2 CORNER[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                   vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    int point = gl_VertexIndex / 6;
    vec2 c = CORNER[gl_VertexIndex % 6];
    vec4 place = rows[2 * point];
    vec4 light = rows[2 * point + 1];
    vec3 offset = offset_scale.xyz;
    if (chunk.x > 0u) {
        // depth3_points_chunk_row's sum: the run this point falls in, kept to the set's rows.
        uint run = min((uint(point) - chunk.w) / chunk.x, chunk.z - 1u);
        offset = chunk_rows[chunk.y + run].xyz;
    }
    vec3 centre = offset + place.xyz * offset_scale.w;
    float radius = place.w * offset_scale.w * gain.y;
    vec4 clip = view_projection * vec4(centre, 1.0);
    // clip.w is the distance ahead of the eye: the spot's true radius in pixels,
    // then the one it is drawn at, and how much its light is dimmed for it.
    float ahead = max(clip.w, 1e-6);
    float pixels = radius * right_ppu.w / ahead;
    float shown = clamp(pixels, up_min.w, gain.z);
    float share = min(pixels / up_min.w, 1.0);
    float drawn = shown * ahead / right_ppu.w;
    // Not a point (no radius, no light) or behind the eye: all six corners in
    // one place, a triangle with no area, which draws nothing.
    if (!(radius > 0.0) || !(light.a > 0.0) || clip.w <= 0.0) drawn = 0.0;
    vec3 world = centre + (right_ppu.xyz * c.x + up_min.xyz * c.y) * drawn;
    gl_Position = view_projection * vec4(world, 1.0);
    v_uv = c;
    v_light = light.rgb * (light.a * gain.x * share * share);
}
