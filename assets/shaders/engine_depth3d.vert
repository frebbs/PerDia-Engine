// assets/shaders/engine_depth3d.vert: the depth-buffered 3D pass (render3d/depth3d.h)
// Runs once per vertex. Moves a point of the WORLD (metres, x east, y up,
// z north) into clip space with the camera's view-projection matrix, and
// passes the world position, the normal and the material on to the
// fragment shader, which does the lighting per pixel. It also finds the
// point on the SUN's shadow map (render3d/depth3d_shadow.c), moved a little out along
// its normal first so a lit face never shadows itself.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 in_position;   // Depth3Vertex.x/y/z
layout(location = 1) in vec3 in_normal;     // Depth3Vertex.nx/ny/nz (length 1, pointing out of the face)
layout(location = 2) in vec3 in_albedo;     // Depth3Vertex.r/g/b: the surface's own colour
layout(location = 3) in vec4 in_material;   // Depth3Vertex.emissive, pattern, see_through, water

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec3 v_albedo;
layout(location = 3) out vec4 v_material;
layout(location = 4) out vec3 v_shadow;     // on the NEAR shadow map: x, y -1..1 across it, z its depth 0..1
layout(location = 5) out vec3 v_shadow_far; // the same on the FAR one
layout(location = 6) out vec3 v_glow;       // a glow colour of its own: none for streamed faces (engine_depth3d_mesh.vert has one)
// Where the fragment shader PLACES the patterns and detail pictures: xyz the
// point, w 1 when it is a mesh's own space (an anchored mesh), 0 the world.
// Streamed faces are placed by the world (v_world and w 0) unless their run
// has a pattern space of its own (the block Space below).
layout(location = 7) out vec4 v_pattern;
layout(location = 8) out vec3 v_pattern_normal;   // the normal in that same space (picks the pattern's axes)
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

// A PATTERN SPACE (render3d/depth3d_space.h; Depth3SpaceUniforms in
// render3d/depth3d_space.c), pushed before each run of streamed vertices:
// with space_flags.x 1 the patterns, details and surfaces of the run are
// placed at (space_row0.xyz . p + space_row0.w, ...) instead of the world
// point p, so they ride with the thing the run draws (a crate turned, a
// door sliding). It is then handled as an anchored mesh's own space (w 1).
layout(set = 1, binding = 1) uniform Space {
    vec4 space_row0;
    vec4 space_row1;
    vec4 space_row2;
    vec4 space_flags;
};

void main()
{
    v_world = in_position;
    v_normal = in_normal;
    v_albedo = in_albedo;
    v_material = in_material;
    v_glow = vec3(0.0);
    if (space_flags.x > 0.5) {
        vec4 p = vec4(in_position, 1.0);
        v_pattern = vec4(dot(space_row0, p), dot(space_row1, p), dot(space_row2, p), 1.0);
        vec3 pn = vec3(dot(space_row0.xyz, in_normal), dot(space_row1.xyz, in_normal), dot(space_row2.xyz, in_normal));
        float len = length(pn);
        v_pattern_normal = len > 1e-12 ? pn / len : in_normal;
    } else {
        v_pattern = vec4(in_position, 0.0);
        v_pattern_normal = in_normal;
    }
    v_shadow = (sun_matrix[0] * vec4(in_position + in_normal * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(in_position + in_normal * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(in_position, v_air_through);
    gl_Position = view_projection * vec4(in_position, 1.0);
}
