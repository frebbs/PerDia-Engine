// =============================================================================
// assets/shaders/engine_probe3d_read.glsl: the lit pass's pixels read the
// irradiance probes (render3d/depth3d_probes.h, render3d/probe3d.h)
//
// Included by the pixel shaders whose light has an AMBIENT term:
// engine_depth3d.frag (brush faces, surfaces, mesh copies, the ground),
// engine_depth3d_model_shade.glsl (textured models, still, bending and
// morphing) and engine_depth3d_blend.frag (smoke, glass: the blended
// quads). Not compiled alone (no #version).
//
// THE INCLUDING FILE, before the #include line: includes engine_lit3d.glsl
// (the block Scene, whose row 'probes' says whether a block is bound) and
// defines LIT3D_PROBES, the binding of the one storage buffer (SDL_GPU
// numbers a fragment shader's storage buffers after its samplers).
//
// THE BUFFER (Probe3GpuBlock.read in render3d/probe3d_gpu.h), vec4 rows: the
// grids' from 0 (two a grid), the free distances' from row 8 (two a probe:
// PROBE3_GPU_FREE_ROW), the light mixed as the lamps are lit now from row
// probes.z (three a probe: R, G, B). With no block bound the pass binds
// another buffer in its place, never read: probes.x is then 0 and every
// function below returns the light it was given, to the bit.
//
// THE SUMS are engine_probe3d.glsl's (PR3_READS: the sampling rule, the
// free distances that keep a wall from leaking, the grids' edges blended:
// pr3_lit), the very lines the CPU runs in probe3_lit_at, so the headless
// tests hold what a pixel reads.
// =============================================================================

layout(std430, set = 2, binding = LIT3D_PROBES) readonly buffer Probes { vec4 probe_rows[]; };

// The fetches engine_probe3d.glsl's reading part asks its includer for.
vec4 pr3_grid_row(uint row) { return probe_rows[row]; }
vec4 pr3_free_row(uint row) { return probe_rows[8u + row]; }
vec4 pr3_light_row(uint row) { return probe_rows[uint(probes.z) + row]; }

#define PR3_READS 1
#include "engine_probe3d.glsl"

// Is a block bound? (A uniform: every pixel of a draw takes the same branch.)
bool probes_on() { return probes.x > 0.5; }

// The light from all round a surface at 'x' facing 'n': where a grid holds
// the point, the probes' (the sky's light with what hides it, bounced lamp
// and sun light, glowing faces), times the scene's strength; beyond every
// grid 'today' (the pass's ambient terms, as with no probes); the grids'
// edges blended between the two (engine_probe3d.glsl, pr3_lit). Walled in
// with no probe counting: black (the ambient there would shine through).
vec3 probe_ambient(vec3 x, vec3 n, vec3 today)
{
    if (!probes_on()) return today;
    return pr3_lit(int(probes.x), x, n, probes.y, today, probes.w).rgb;
}

// What a MIRROR sees along 'r' (length 1) from 'x': where a grid holds the
// point, the probes' light for a surface facing 'r' (the room round it,
// blurred as a matt surface would see it: first-order harmonics hold no
// sharper picture), else 'sky' (the sky's cube or colours, as with no
// probes), blended at the grids' edges. Crude, said plainly: the probes are
// read as if the surface faced 'r', so a grazing ray reads the probes in
// front of 'r''s plane, not the surface's; but a mirror in a closed room no
// longer shows the open sky.
vec3 probe_mirror(vec3 x, vec3 r, vec3 sky)
{
    if (!probes_on()) return sky;
    return pr3_lit(int(probes.x), x, r, probes.y, sky, probes.w).rgb;
}
