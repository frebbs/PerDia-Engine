// assets/shaders/engine_lines3d.vert: LINES read from a point buffer (render3d/depth3d_points.h, "LINES")
// Runs six times per piece: the two triangles of a flat band from one point
// to the next, facing the eye. As engine_points3d.vert there is no vertex
// buffer: the vertex's number says which piece (number / 6) and which
// corner (number % 6); the block's runs say which two points the piece
// joins (depth3_points_segment holds the same sums in C, for the tests),
// and both are READ from the caller's storage buffer (Depth3Point: place
// and radius, then light). Each end is as wide as a spot of its point
// would be (radius x scale x size in pixels, kept between the limits) but
// never dimmed for it. The band is widened ON THE SCREEN: each end is
// moved, in pixels, square to the piece's direction as the picture shows
// it, so a line keeps its width whichever way it runs.
#version 450

layout(location = 0) out float v_across;   // -1..1 across the band
layout(location = 1) out vec3 v_light;     // the light at this end

layout(std430, set = 0, binding = 0) readonly buffer PointList {
    vec4 rows[];   // rows[2 i]: xyz place, w radius; rows[2 i + 1]: rgb light, a times it
};
layout(std430, set = 0, binding = 1) readonly buffer ChunkList {
    vec4 chunk_rows[];
};

// The lit pass's vertex block: its first row only is read here.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
};

// Depth3PointsUniforms in render3d/depth3d_points_internal.h: all seven rows.
layout(set = 1, binding = 1) uniform Points {
    vec4 right_ppu;      // xyz: the camera's right (not read here), w: pixels a unit covers one unit ahead
    vec4 up_min;         // xyz: the camera's up (not read here), w: the smallest half width drawn, pixels
    vec4 offset_scale;   // xyz: the set's offset, w: its scale
    vec4 gain;           // x: brightness, y: times the radius, z: the largest half width drawn, pixels
    uvec4 chunk;         // x: points a chunk (0: none), y: the set's first row, z: its rows, w: the set's first point
    vec4 screen;         // xy: half the picture's width and height, pixels
    uvec4 strip;         // x: points a run, y: pieces a run, z: 1 when closed, w: the set's first point
};

// A point's place in the world: its chunk's offset (or the set's) + scale x its place.
vec3 place_of(uint k, vec4 place)
{
    vec3 offset = offset_scale.xyz;
    if (chunk.x > 0u) {
        uint run = min((k - chunk.w) / chunk.x, chunk.z - 1u);
        offset = chunk_rows[chunk.y + run].xyz;
    }
    return offset + place.xyz * offset_scale.w;
}

void main()
{
    // (end, side) of the six corners: 0 the piece's first point, 1 its second.
    const vec2 CORNER[6] = vec2[6](vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                   vec2(0.0, -1.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    uint piece = uint(gl_VertexIndex) / 6u;
    vec2 c = CORNER[gl_VertexIndex % 6];
    uint run = piece / strip.y, j = piece % strip.y;
    uint start = strip.w + run * strip.x;
    uint ka = start + j;
    uint kb = start + ((j + 1u == strip.x) ? 0u : j + 1u);
    vec4 pa = rows[2u * ka], pb = rows[2u * kb];
    vec4 la = rows[2u * ka + 1u], lb = rows[2u * kb + 1u];
    vec4 ca = view_projection * vec4(place_of(ka, pa), 1.0);
    vec4 cb = view_projection * vec4(place_of(kb, pb), 1.0);
    // An end behind the eye's plane (w, the distance ahead, too small) is
    // moved along the piece to just in front of it: clip coordinates are
    // straight-line in the world, so the cut is exact. Both behind: nothing.
    float least = 1e-5 * max(max(ca.w, cb.w), 1e-30);
    bool none = ca.w <= least && cb.w <= least;
    if (ca.w < least && !none) {
        float t = (least - ca.w) / (cb.w - ca.w);
        ca = mix(ca, cb, t);
        pa.w = mix(pa.w, pb.w, t);
        la = mix(la, lb, t);
    } else if (cb.w < least && !none) {
        float t = (least - cb.w) / (ca.w - cb.w);
        cb = mix(cb, ca, t);
        pb.w = mix(pb.w, pa.w, t);
        lb = mix(lb, la, t);
    }
    // The piece's direction on the screen, in pixels, and the one square to it.
    vec2 sa = ca.xy / ca.w * screen.xy, sb = cb.xy / cb.w * screen.xy;
    vec2 along = sb - sa;
    float length_px = length(along);
    along = length_px > 1e-6 ? along / length_px : vec2(1.0, 0.0);
    vec2 square = vec2(-along.y, along.x);
    // This end: its half width in pixels (as a spot's radius, never dimmed).
    bool second = c.x > 0.5;
    vec4 clip = second ? cb : ca;
    float radius = (second ? pb.w : pa.w) * offset_scale.w * gain.y;
    vec4 light = second ? lb : la;
    float pixels = max(radius, 0.0) * right_ppu.w / max(clip.w, 1e-30);
    float half_px = clamp(pixels, up_min.w, gain.z);
    // No light at either end breaks the line: no area, nothing drawn.
    if (none || !(la.a > 0.0) || !(lb.a > 0.0)) half_px = 0.0;
    // Pixels back to clip space: x pixels is x / screen of the NDC, times w.
    clip.xy += square * c.y * half_px / screen.xy * clip.w;
    gl_Position = clip;
    v_across = c.y;
    v_light = light.rgb * (light.a * gain.x);
}
