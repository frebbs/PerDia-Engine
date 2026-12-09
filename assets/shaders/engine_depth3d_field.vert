// assets/shaders/engine_depth3d_field.vert: a height field in the lit pass (render3d/depth3d_field.h)
// Runs once per vertex of a field: six a cell, no vertex buffer. The vertex's
// number gives its cell (row after row of the window drawn) and its corner
// (two triangles a cell, wound to face up); the VALUE there is read from the
// caller's buffer ("vertex pulling", as engine_points3d.vert does), lifted
// into a height (engine_field3d.glsl), and the NORMAL worked out from the
// four neighbours' heights: n = (-dh/dx, 1, -dh/dz), made length 1.
// The SCREEN under a glass floor (look 2) is one flat quad instead.
#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out float v_value;       // the value itself (the map's colour)
layout(location = 3) out vec3 v_shadow;       // the point on the sun's NEAR shadow map (as engine_depth3d.vert)
layout(location = 4) out vec3 v_shadow_far;   // ... and on the FAR one
layout(location = 5) out vec3 v_air_in;       // the air between the eye and this vertex (engine_air3d_walk.glsl) ...
layout(location = 6) out vec3 v_air_through;  // ... and the share of the surface seen through it

// SDL_GPU's rule for SPIR-V: vertex-shader uniforms live in set 1.
// Depth3VertexUniforms in render3d/depth3d_internal.h, member for member.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];   // the near and the far shadow map (DEPTH3_SHADOW_CASCADES)
    vec4 shadow_bias;     // x, y: metres out along the normal, for the near and the far map
    vec4 eye_time;        // a planet's air (render3d/depth3d_air.h), for the walk below
    vec4 sun_dir;
    vec4 sun_color;
    vec4 air_centre;
    vec4 air_shell;
    vec4 air_scatter;
    vec4 air_mix;
};

#include "engine_air3d_walk.glsl"

// The values: vertex-shader storage buffers live in set 0, after its (no) samplers.
layout(std430, set = 0, binding = 0) readonly buffer Values { float value[]; };

#define FIELD_SET 1
#include "engine_field3d.glsl"

// The corners of a cell's two triangles, (a, c, b) and (b, c, e), wound so the face looks up.
const ivec2 CORNER[6] = ivec2[6](ivec2(0, 0), ivec2(0, 1), ivec2(1, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));

void main()
{
    if (f_window.w > 1.5) {
        // THE SCREEN under a glass floor: one quad, 'reach' past the window
        // each way, the gap below the floor (six vertices; no value read).
        vec2 lo = f_place.xy + f_grid.zw * f_window.z - f_screen.y;
        vec2 hi = f_place.xy + (f_grid.zw + f_window.xy - 1.0) * f_window.z + f_screen.y;
        vec2 at = mix(lo, hi, vec2(CORNER[gl_VertexIndex % 6]));
        vec3 flat_world = vec3(at.x, f_place.z - f_lens.y - f_screen.x, at.y);
        vec3 up = vec3(0.0, 1.0, 0.0);
        v_world = flat_world;
        v_normal = up;
        v_value = 0.0;
        v_shadow = (sun_matrix[0] * vec4(flat_world + up * shadow_bias.x, 1.0)).xyz;
        v_shadow_far = (sun_matrix[1] * vec4(flat_world + up * shadow_bias.y, 1.0)).xyz;
        v_air_in = air_to(flat_world, v_air_through);
        gl_Position = view_projection * vec4(flat_world, 1.0);
        return;
    }
    int cell = gl_VertexIndex / 6;
    int across = max(int(f_window.x) - 1, 1);   // cells a row
    ivec2 g = ivec2(f_grid.zw) + ivec2(cell % across, cell / across) + CORNER[gl_VertexIndex % 6];
    float v = field_raw(g);
    float c = f_window.z;
    float sx = (field_lifted(g + ivec2(1, 0)) - field_lifted(g - ivec2(1, 0))) / (2.0 * c);
    float sz = (field_lifted(g + ivec2(0, 1)) - field_lifted(g - ivec2(0, 1))) / (2.0 * c);
    vec3 n = normalize(vec3(-sx, 1.0, -sz));
    vec3 world = vec3(f_place.x + float(g.x) * c, f_place.z + field_lift(v), f_place.y + float(g.y) * c);
    v_world = world;
    v_normal = n;
    v_value = v;
    v_shadow = (sun_matrix[0] * vec4(world + n * shadow_bias.x, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(world + n * shadow_bias.y, 1.0)).xyz;
    v_air_in = air_to(world, v_air_through);
    gl_Position = view_projection * vec4(world, 1.0);
}
