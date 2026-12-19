// =============================================================================
// assets/shaders/engine_probe3d_bake.glsl: what the probe bake's three compute
// shaders share (render3d/probe3d_gpu.h): the uniform block, the thread's
// number, a probe's place
//
// Included by engine_probe3d_trace.comp, engine_probe3d_direct.comp and
// engine_probe3d_pass.comp AFTER engine_probe3d.glsl and their buffers. The
// block is Probe3GpuUniforms in render3d/probe3d_gpu.c (std140: every row
// a vec4 or a uvec4). A dispatch of more groups than one row holds is laid
// out as rows (gpu_compute_split_groups): a group's number is
// gl_WorkGroupID.x + gl_WorkGroupID.y * job.w.
// =============================================================================

layout(set = 2, binding = 0) uniform Probe3Bake {
    uvec4 counts;        // x: probes, y: rays a probe, z: brushes, w: grids
    uvec4 job;           // x: the rays' seed, y: the layer, z: the pass, w: groups along x (a row's width)
    ivec4 lamps;         // x: the layer's first lamp, y: its lamps, z, w: unused
    vec4  params;        // x: max_distance, y: bias_share, z: the lift off a face for shadow rays, w: unused
    vec4  kind;          // pr3_ray_light's 'kind' for this layer and pass
    vec4  sun;           // rgb the sun's colour, w 1 when this layer is the sun's
    vec4  sun_dir;       // xyz towards the sun (length 1)
    vec4  sky_ambient;   // rgb
    vec4  sky_up;        // rgb
};

const uint PR3_THREADS = 64u;   // local_size_x of all three

// This thread's number across the whole dispatch.
uint pr3_thread()
{
    return (gl_WorkGroupID.x + gl_WorkGroupID.y * job.w) * PR3_THREADS + gl_LocalInvocationID.x;
}

// Probe 'p''s place: the grid it belongs to (the last whose first probe is
// at or before it), then its column, row and layer in that grid.
vec3 pr3_place(uint p)
{
    for (int g = int(counts.w) - 1; g >= 0; g--) {
        vec4 grid = pr3_grid_row(uint(g * 2));
        vec4 count = pr3_grid_row(uint(g * 2 + 1));
        if (float(p) < count.w) continue;
        uint local = p - uint(count.w);
        uint nx = uint(count.x);
        uint ny = uint(count.y);
        uint i = local % nx;
        uint j = (local / nx) % ny;
        uint k = local / (nx * ny);
        return vec3(grid.x + float(i) * grid.w, grid.y + float(j) * grid.w, grid.z + float(k) * grid.w);
    }
    return vec3(0.0);
}
