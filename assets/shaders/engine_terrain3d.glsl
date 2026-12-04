// assets/shaders/engine_terrain3d.glsl: the ground's vertex arithmetic (render3d/depth3d_terrain.h)
// Included by engine_depth3d_terrain.vert (the main pass) and
// engine_shadow3d_terrain.vert (the shadow pass), so both place the ground
// exactly alike. depth3_terrain_vertex (render3d/depth3d_terrain.c) is the
// same arithmetic on the CPU: change the two together.
//
// There are no vertex buffers: the grid's vertex number (gl_VertexIndex,
// from the ring's index list) gives its column i and row j, and the ring's
// corner gives its LATTICE point g (the ring's cells counted from the
// world's origin: world = g x spacing). Its height is read from the height
// field's level for this ring, then MORPHED, over the ring's outer cells,
// towards the coarse ring's surface (on an odd lattice point: the middle of
// the coarse edge it lies on), so the ring's edge lies exactly on the coarse
// ring's edges. The curve drops every height by distance^2 / (2 radius)
// before the morph, so the edges still meet. The normal comes from the
// heights either side.

// SDL_GPU's rule for SPIR-V: vertex-shader samplers live in set 0.
layout(set = 0, binding = 0) uniform sampler2D height_map;   // R32 float, one level per ring size
layout(set = 0, binding = 1) uniform sampler2D albedo_map;   // RGBA, mipmapped (white without one)

// The ring being drawn (RingUniforms in render3d/depth3d_terrain_gpu.c), set 1 slot 1.
layout(set = 1, binding = 1) uniform Ring {
    vec4 ring;    // x, y: the lattice index of its corner (whole numbers), z: metres a cell, w: cells a side
    vec4 lod;     // x: the height level it reads, y: texels of it a cell; z, w: the same for the coarse ring
    vec4 morph;   // x: cells from the eye where the morph starts, y: cells it takes, z: 1 if it morphs, w: the curve (1 / 2R)
    vec4 eye;     // xyz: the eye, w: texels a side of level 0
    vec4 tint;    // rgb: the albedo's tint, a: metres a texel
};

// A texel of 'level', wrapped (a power of two: & (size - 1), negative numbers too).
float texel(int level, ivec2 t)
{
    int size = int(eye.w) >> level;
    return texelFetch(height_map, t & ivec2(size - 1), level).r;
}

float drop_at(ivec2 g)
{
    vec2 d = vec2(g) * ring.z - eye.xz;
    return morph.w * dot(d, d);
}

float own_height(ivec2 g)
{
    return texel(int(lod.x), g * int(lod.y)) - drop_at(g);
}

float coarse_even(ivec2 g)
{
    return texel(int(lod.z), (g / 2) * int(lod.w)) - drop_at(g);
}

float coarse_height(ivec2 g)
{
    ivec2 o = g & ivec2(1);
    if (o.x == 0 && o.y == 0) return coarse_even(g);
    if (o.y == 0) return 0.5 * (coarse_even(g - ivec2(1, 0)) + coarse_even(g + ivec2(1, 0)));
    if (o.x == 0) return 0.5 * (coarse_even(g - ivec2(0, 1)) + coarse_even(g + ivec2(0, 1)));
    return 0.5 * (coarse_even(g - ivec2(1, 1)) + coarse_even(g + ivec2(1, 1)));
}

// This vertex of the ring: its world position, normal (length 1) and how
// far it has morphed (0..1).
void terrain_vertex(out vec3 world, out vec3 normal, out float morphed)
{
    int side = int(ring.w) + 1;   // vertices a row
    ivec2 g = ivec2(ring.xy) + ivec2(gl_VertexIndex % side, gl_VertexIndex / side);
    float s = ring.z;
    vec2 p = vec2(g) * s;
    float m = 0.0;
    if (morph.z > 0.5) {
        float cells = max(abs(p.x - eye.x), abs(p.y - eye.z)) / s;
        m = clamp((cells - morph.x) / morph.y, 0.0, 1.0);
    }
    float y = own_height(g) * (1.0 - m) + coarse_height(g) * m;
    float fx = (own_height(g + ivec2(1, 0)) - own_height(g - ivec2(1, 0))) / (2.0 * s);
    float fz = (own_height(g + ivec2(0, 1)) - own_height(g - ivec2(0, 1))) / (2.0 * s);
    float cx = (coarse_height(g + ivec2(2, 0)) - coarse_height(g - ivec2(2, 0))) / (4.0 * s);
    float cz = (coarse_height(g + ivec2(0, 2)) - coarse_height(g - ivec2(0, 2))) / (4.0 * s);
    vec2 slope = vec2(fx, fz) * (1.0 - m) + vec2(cx, cz) * m;
    world = vec3(p.x, y, p.y);
    normal = normalize(vec3(-slope.x, 1.0, -slope.y));
    morphed = m;
}
