// assets/shaders/engine_depth3d_skin.vert: skinned copies in the lit pass (render3d/skin3d.h)
// Runs once per vertex of every copy of a skinned mesh. The vertex (slot 0,
// a Skin3Vertex) is first SKINNED: moved by its bones' matrices in this
// copy's pose (engine_skin3d.glsl), then PLACED by the copy's transform
// (slot 1, stepped once per copy) as a retained mesh's instance is
// (engine_depth3d_mesh.vert: world = pos + x * p.x + y * p.y + z * p.z,
// the normal by the cofactor matrix). Its colour is its own times its paint
// slot's colour in the copy's palette. Then the same outputs as the lit
// pass's other vertex shaders, so engine_depth3d.frag lights it as any face.
// skin3_vertex_posed (render3d/skin3d.c) is this arithmetic on the CPU.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;   // Skin3Vertex.x/y/z, in the mesh as made
layout(location = 1) in vec3 in_normal;     // Skin3Vertex.nx/ny/nz
layout(location = 2) in vec3 in_albedo;     // Skin3Vertex.r/g/b
layout(location = 3) in uvec4 in_bones;     // Skin3Vertex.bone: four bone numbers
layout(location = 4) in vec4 in_weights;    // Skin3Vertex.weight: their shares, 0..1, adding up to 1
layout(location = 5) in uvec4 in_paint;     // x: the palette slot (0: its own colour), y: the pattern
layout(location = 6) in vec4 inst_pos;      // the copy: xyz its origin, w its glow (unused: skinned faces have none)
layout(location = 7) in vec4 inst_x;        // xyz: where the mesh's x axis goes, w: tint red
layout(location = 8) in vec4 inst_y;        // ... its y axis, w: tint green
layout(location = 9) in vec4 inst_z;        // ... its z axis, w: tint blue
layout(location = 10) in vec4 inst_ref;     // x: its pose's first row (-1: as made), y: its palette's (-1: none), z: see-through

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec3 v_albedo;
layout(location = 3) out vec4 v_material;
layout(location = 4) out vec3 v_shadow;
layout(location = 5) out vec3 v_shadow_far;
layout(location = 6) out vec3 v_glow;
layout(location = 7) out vec4 v_pattern;
layout(location = 8) out vec3 v_pattern_normal;
layout(location = 9) out vec3 v_air_in;
layout(location = 10) out vec3 v_air_through;

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, member for member.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];
    vec4 shadow_bias;
    vec4 eye_time;
    vec4 sun_dir;
    vec4 sun_color;
    vec4 air_centre;
    vec4 air_shell;
    vec4 air_scatter;
    vec4 air_mix;
};

#include "engine_air3d_walk.glsl"
#include "engine_skin3d.glsl"

void main()
{
    vec3 p = skin_point(in_position, in_bones, in_weights, inst_ref.x);
    vec3 pn = skin_normal(in_normal, in_bones, in_weights, inst_ref.x);
    vec3 world = inst_pos.xyz + inst_x.xyz * p.x + inst_y.xyz * p.y + inst_z.xyz * p.z;
    mat3 cofactor = mat3(cross(inst_y.xyz, inst_z.xyz), cross(inst_z.xyz, inst_x.xyz), cross(inst_x.xyz, inst_y.xyz));
    float det = dot(inst_x.xyz, cofactor[0]);
    vec3 n = cofactor * pn * (det < 0.0 ? -1.0 : 1.0);
    float len = length(n);
    n = len > 1e-12 ? n / len : pn;
    vec3 colour = in_albedo;
    if (inst_ref.y >= 0.0 && in_paint.x > 0u && in_paint.x < 8u) {   // SKIN3_PAINTS
        colour *= rows[int(inst_ref.y + 0.5) + int(in_paint.x)].rgb;
    }
    v_world = world;
    v_normal = n;
    v_albedo = colour * vec3(inst_x.w, inst_y.w, inst_z.w);
    v_material = vec4(0.0, float(in_paint.y), clamp(inst_ref.z, 0.0, 1.0), 0.0);   // w: the water's level, the sea's own
    v_glow = vec3(0.0);
    v_pattern = vec4(world, 0.0);   // patterns placed by the world, as an unanchored mesh's
    v_pattern_normal = n;
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
