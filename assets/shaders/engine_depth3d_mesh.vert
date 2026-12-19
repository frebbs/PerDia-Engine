// assets/shaders/engine_depth3d_mesh.vert: retained meshes in the lit pass (render3d/depth3d_mesh.h)
// Runs once per vertex of every INSTANCE of a mesh: the mesh's own vertex
// (slot 0, as engine_depth3d.vert reads a Depth3Vertex) is moved by this
// instance's transform (slot 1, stepped once per instance, not per vertex):
// world = pos + x * p.x + y * p.y + z * p.z. The normal is moved by the
// INVERSE TRANSPOSE of the basis [x y z], so it stays at right angles to
// the surface even when the instance is stretched: that matrix is the
// "cofactor" matrix (the columns y cross z, z cross x, x cross y) divided by
// the determinant; the division is only a length, which normalize takes
// away, but its SIGN matters (a mirrored instance would turn normals
// inwards), so it is kept. Then the same outputs as engine_depth3d.vert, so
// engine_depth3d.frag lights it as any face; depth3_instance_vertex
// (render3d/depth3d_mesh.c) is this arithmetic on the CPU.
// An ANCHORED mesh (depth3_mesh_set_anchored) has its patterns placed by
// its own vertex (in_position, in_normal: the mesh as made) instead of the
// world point, so they ride with every copy wherever it is drawn. The flag
// is one per mesh, so it is a uniform block pushed before each mesh's
// instanced draw, not an instance input (all five instance rows are full).
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;   // Depth3Vertex.x/y/z, in the mesh's own space
layout(location = 1) in vec3 in_normal;     // Depth3Vertex.nx/ny/nz
layout(location = 2) in vec3 in_albedo;     // Depth3Vertex.r/g/b
layout(location = 3) in vec4 in_material;   // Depth3Vertex.emissive, pattern, see_through, water
layout(location = 4) in vec4 inst_pos;      // the instance: xyz its origin, w its glow (times the emissive)
layout(location = 5) in vec4 inst_x;        // xyz: where the mesh's x axis goes (its length: the scale), w: tint red
layout(location = 6) in vec4 inst_y;        // ... its y axis, w: tint green
layout(location = 7) in vec4 inst_z;        // ... its z axis, w: tint blue
layout(location = 8) in vec4 inst_glow;     // rgb: its own glow colour (0: the albedo's, as made), a: its see-through

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec3 v_albedo;
layout(location = 3) out vec4 v_material;
layout(location = 4) out vec3 v_shadow;
layout(location = 5) out vec3 v_shadow_far;
layout(location = 6) out vec3 v_glow;
layout(location = 7) out vec4 v_pattern;          // where the patterns are placed: xyz, w 1 in the mesh's own space
layout(location = 8) out vec3 v_pattern_normal;   // the normal in that space (picks the pattern's axes)
layout(location = 9) out vec3 v_air_in;        // the air between the eye and this vertex: its light (engine_air3d_walk.glsl) ...
layout(location = 10) out vec3 v_air_through;   // ... and the share of the face still seen through it

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, member for member.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];   // the near and the far shadow map (DEPTH3_SHADOW_CASCADES)
    vec4 shadow_bias;     // x, y: metres out along the normal, for the near and the far map
    // A PLANET'S AIR (render3d/depth3d_air.h), for each vertex's walk (engine_air3d_walk.glsl):
    vec4 eye_time;        // xyz: the eye
    vec4 sun_dir;         // xyz: towards the sun (length 1)
    vec4 sun_color;       // rgb
    vec4 air_centre;      // as the fragment block's rows of the same names (engine_lit3d.glsl); all zero: no air
    vec4 air_shell;
    vec4 air_scatter;
    vec4 air_mix;
};

#include "engine_air3d_walk.glsl"

// The mesh being drawn (Depth3MeshUniforms in render3d/depth3d_mesh.c),
// pushed before each mesh's draw: x 1 if it is anchored, else 0.
layout(set = 1, binding = 1) uniform Mesh {
    vec4 mesh_flags;
};

const float VEIL = 2.0;   // DEPTH3_VEIL: a veil's see-through is VEIL + 0..1

// The face's see-through joined with the instance's: what is left of each
// is multiplied; a veil stays a veil (depth3_instance_vertex on the CPU).
float joined_see_through(float own, float extra)
{
    extra = clamp(extra, 0.0, 1.0);
    if (extra <= 0.0) return own;
    bool veil = own >= VEIL;
    float joined = 1.0 - (1.0 - (veil ? own - VEIL : own)) * (1.0 - extra);
    return veil ? VEIL + joined : joined;
}

void main()
{
    vec3 world = inst_pos.xyz + inst_x.xyz * in_position.x + inst_y.xyz * in_position.y + inst_z.xyz * in_position.z;
    mat3 cofactor = mat3(cross(inst_y.xyz, inst_z.xyz), cross(inst_z.xyz, inst_x.xyz), cross(inst_x.xyz, inst_y.xyz));
    float det = dot(inst_x.xyz, cofactor[0]);
    vec3 n = cofactor * in_normal * (det < 0.0 ? -1.0 : 1.0);
    float len = length(n);
    n = len > 1e-12 ? n / len : in_normal;   // a flattened instance: the normal as made
    v_world = world;
    v_normal = n;
    bool anchored = mesh_flags.x > 0.5;
    v_pattern = anchored ? vec4(in_position, 1.0) : vec4(world, 0.0);
    v_pattern_normal = anchored ? in_normal : n;
    v_albedo = in_albedo * vec3(inst_x.w, inst_y.w, inst_z.w);
    // The glow: the albedo's colour (in v_material.x), or the instance's own glow colour (v_glow).
    float glow = in_material.x * inst_pos.w;
    bool coloured = max(inst_glow.r, max(inst_glow.g, inst_glow.b)) > 0.0;
    v_material = vec4(coloured ? 0.0 : glow, in_material.y, joined_see_through(in_material.z, inst_glow.a), in_material.w);
    v_glow = coloured ? inst_glow.rgb * glow : vec3(0.0);
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
