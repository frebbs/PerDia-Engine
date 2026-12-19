// =============================================================================
// assets/shaders/engine_block3d_place.glsl: where a block world's patterns
// are drawn from (render3d/depth3d_blocks.h, "FAR FROM THE START")
//
// A section is placed by its corner measured from the game's floating origin
// (physics/block3d_origin.h): small floats, which change whenever the origin
// moves. A pattern drawn by them would change too (each block's shade, the
// blotches, a leaf's holes would jump at every rebase), so the patterns are
// drawn by the WORLD place instead, wrapped into one period of 4096 cells
// (BLOCK3_LOOK_PERIOD): the section's corner plus the origin's own wrap
// (block3_origin_look) is the world corner modulo 4096, then wrapped into
// -2048 .. 2047. Every number here is whole and below 2^24, and 4096 a power
// of two, so each step is exact: the same corner for any origin, bit for bit
// (tests/test_block3d_origin.c does these sums in C). Within 2048 cells of the
// world's zero, with the origin at zero, it is the corner itself.
// Included by engine_depth3d_block.vert and engine_shadow3d_block.vert; not
// compiled alone (no #version).
// =============================================================================

const float BLOCK3_LOOK_PERIOD = 4096.0;   // BLOCK3_LOOK_PERIOD (physics/block3d_origin.h)

// The world place of a section's low corner, wrapped: 'place' is the corner from the origin (in_place),
// 'origin_wrap' the origin's wrap (the Block row's yzw).
vec3 block3_pattern_place(vec3 place, vec3 origin_wrap)
{
    vec3 c = place + origin_wrap;
    return c - BLOCK3_LOOK_PERIOD * floor((c + 0.5 * BLOCK3_LOOK_PERIOD) * (1.0 / BLOCK3_LOOK_PERIOD));
}
