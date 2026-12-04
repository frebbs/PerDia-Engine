// assets/shaders/engine_depth3d_blend.vert: the lit pass's blended quads (render3d/depth3d_blend.h)
// Runs six times per quad (two triangles). There is no buffer of corners:
// the whole quad is ONE INSTANCE, five vec4s (Depth3BlendInstance), and
// each corner is made here from the vertex number: the centre -/+ u -/+ v,
// v scaled by the taper at the u = 1 end (a cone of light is narrow at the
// lamp and wide at the floor). The instance's numbers go on to the
// fragment shader FLAT (not interpolated: the same for every pixel), which
// finds its own place in the quad from the world point, so a tapered quad
// has no crease along the diagonal its two triangles share.
#version 450

layout(location = 0) in vec4 in_centre;   // xyz: the quad's middle (world), w: metres of fade in front of a solid
layout(location = 1) in vec4 in_u;        // xyz: half extent along u, w: the taper
layout(location = 2) in vec4 in_v;        // xyz: half extent along v (at u = -1), w: the seed
layout(location = 3) in vec4 in_color;    // rgb, a: opacity (alpha) or strength (added)
layout(location = 4) in vec4 in_kind;     // x: profile, y: flags, z: the profile's number, w: glow

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_shadow;       // on the NEAR shadow map (engine_lit3d.glsl reads it)
layout(location = 2) out vec3 v_shadow_far;   // on the FAR one
layout(location = 3) flat out vec4 v_centre;
layout(location = 4) flat out vec4 v_u;
layout(location = 5) flat out vec4 v_v;
layout(location = 6) flat out vec4 v_color;
layout(location = 7) flat out vec4 v_kind;

// The lit pass's vertex block (Depth3VertexUniforms in render3d/depth3d_internal.h).
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
    mat4 sun_matrix[2];
    vec4 shadow_bias;
};

void main()
{
    // Corners 0..5: two triangles, (-1,-1) (1,-1) (1,1) and (-1,-1) (1,1) (-1,1).
    const vec2 CORNER[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                   vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    vec2 c = CORNER[gl_VertexIndex];
    float width = mix(1.0, in_u.w, c.x * 0.5 + 0.5);
    vec3 p = in_centre.xyz + in_u.xyz * c.x + in_v.xyz * (c.y * width);
    v_world = p;
    v_shadow = (sun_matrix[0] * vec4(p, 1.0)).xyz;
    v_shadow_far = (sun_matrix[1] * vec4(p, 1.0)).xyz;
    v_centre = in_centre;
    v_u = in_u;
    v_v = in_v;
    v_color = in_color;
    v_kind = in_kind;
    gl_Position = view_projection * vec4(p, 1.0);
}
