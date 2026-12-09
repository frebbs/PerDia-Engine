// =============================================================================
// assets/shaders/engine_neighbours.glsl: a neighbour grid on the shader side
// (render/gpu_neighbours.h): which cell a point is in, a cell's slot, and a
// loop over the particles in the 27 cells round a point
//
// Any compute shader may include it, the engine's and a game's or a host's
// own (the build passes the engine's shader folder to the compiler as an
// include path):
//
//     #extension GL_GOOGLE_include_directive : require
//     layout(std430, set = 0, binding = 0) readonly buffer Sorted { vec4 sorted[]; };   // GpuNeighbours.sorted
//     layout(std430, set = 0, binding = 1) readonly buffer Start  { uint start[]; };    // GpuNeighbours.start
//     layout(set = 2, binding = 0) uniform Step { NeighbourGrid grid; ... };   // gpu_neighbours_uniforms
//     #define NB_START(s)  start[s]      // the includer names its buffers ...
//     #define NB_SORTED(k) sorted[k]     // ... before the loop is used
//     #include "engine_neighbours.glsl"
//     ...
//     NB_FOR_EACH_NEIGHBOUR(grid, p, k, q)
//         vec3 d = q.xyz - p;            // q: the neighbour's vec4 (its place, and the w its source had)
//         if (dot(d, d) < h * h) density += kernel(...);   // k: its place in the sorted order
//     NB_END_FOR_EACH
//
// (The struct must be declared before a uniform block uses it: the include
// goes above the block, the two #defines above the include. They are used
// only when the loop is expanded.) The compiler searches the INCLUDING
// shader's own folder before the engine's: a file of a game's or a host's
// own named engine_neighbours.glsl (or any engine_*.glsl) would be taken
// instead of the engine's, so never name one so.
//
// THE LOOP visits the 27 cells round p's cell (x fastest, as the CPU's
// core/neighbours.c), skipping those outside a uniform grid's box, and for
// each the particles of its slot, start[slot] .. start[slot + 1] - 1, in the
// SORTED order: vec4 q is NB_SORTED(k), and the particle's own number is
// GpuNeighbours.order[k], if the includer binds that buffer too. In a
// hashed grid a slot may hold the particles of other cells too (a collision):
// the loop skips any whose own cell is not the one it is visiting, so a
// particle is met at most once. Every particle within
// neighbour_grid_reach of p is met (core/neighbours.h, THE REACH: a little
// under the cell's side, since the cells are found in floats), and some
// farther (the caller tests the distance). 'continue' in
// the body goes on to the next particle; 'break' leaves the cell only.
//
// THE NUMBERS are core/neighbours.h's, bit for bit: the cell is
// floor((p - origin) * inverse) with one rounding for each operation
// ('precise': no fused multiply-add, no reordering), clamped into the box or
// to +-2^30; the hash is the same 32-bit mix. (A GPU may flush denormal
// floats to 0: a point within about 1e-38 cells of a cell's edge may land in
// the next cell, still a touching one.)
// =============================================================================

// The grid, as gpu_neighbours_uniforms writes it (std140: three 16-byte rows).
struct NeighbourGrid {
    vec4  origin;   // xyz: the corner of cell (0, 0, 0); w: 1 / the cell's side
    ivec4 dims;     // xyz: cells along x, y, z (uniform); w: 0 uniform, 1 hashed
    uvec4 info;     // x: slots; y: slots - 1 (the hashed table's mask); z: particles; w: unused
};

const float NB_COORD_LIMIT = 1073741824.0;   // 2^30: NEIGHBOUR_COORD_LIMIT

// The cell of point p: clamped into a uniform grid's box, held to +-2^30 in a hashed one.
ivec3 nb_cell(NeighbourGrid g, vec3 p)
{
    precise vec3 f = floor((p - g.origin.xyz) * g.origin.w);
    if (g.dims.w != 0) return ivec3(clamp(f, vec3(-NB_COORD_LIMIT), vec3(NB_COORD_LIMIT)));
    return ivec3(clamp(f, vec3(0.0), vec3(g.dims.xyz - ivec3(1))));
}

// The 32-bit mix of core/neighbours.c (lowbias32: one to one, every bit felt).
uint nb_mix(uint h)
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return h;
}

// A cell's hash: neighbour_hash (core/neighbours.c) in GLSL.
uint nb_hash(ivec3 c)
{
    return nb_mix(uint(c.x) + nb_mix(uint(c.y) + nb_mix(uint(c.z))));
}

// True if cell c is searched: always (hashed), or inside the box (uniform).
bool nb_cell_inside(NeighbourGrid g, ivec3 c)
{
    return g.dims.w != 0 || (all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, g.dims.xyz)));
}

// The slot of cell c (nb_cell_inside must hold).
uint nb_slot(NeighbourGrid g, ivec3 c)
{
    if (g.dims.w != 0) return nb_hash(c) & g.info.y;
    return uint(c.x) + uint(g.dims.x) * (uint(c.y) + uint(g.dims.y) * uint(c.z));
}

// The loop (see above): 'k' and 'q' are names the body uses.
#define NB_FOR_EACH_NEIGHBOUR(g, p, k, q)                                                     \
    {                                                                                         \
        ivec3 nb_home_ = nb_cell(g, p);                                                       \
        for (int nb_i_ = 0; nb_i_ < 27; nb_i_++) {                                            \
            ivec3 nb_c_ = nb_home_ + ivec3(nb_i_ % 3 - 1, (nb_i_ / 3) % 3 - 1, nb_i_ / 9 - 1); \
            if (!nb_cell_inside(g, nb_c_)) continue;                                          \
            uint nb_s_ = nb_slot(g, nb_c_);                                                   \
            uint nb_end_ = NB_START(nb_s_ + 1u);                                              \
            for (uint k = NB_START(nb_s_); k < nb_end_; k++) {                                \
                vec4 q = NB_SORTED(k);                                                        \
                if (g.dims.w != 0 && nb_cell(g, q.xyz) != nb_c_) continue;
#define NB_END_FOR_EACH \
            }           \
        }               \
    }
