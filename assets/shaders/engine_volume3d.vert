// assets/shaders/engine_volume3d.vert: a volume's box (render3d/depth3d_volume.h)
// Runs 36 times per volume: six faces, two triangles each. There is no
// buffer of corners: each corner is made here from the vertex number, on
// the cube -1..1 of the box's own units, then placed in the world along
// the box's three axes (each times its half size). The face's outward
// direction goes to the pixel shader FLAT (the same for the whole face),
// which keeps only the faces turned away from the eye.
#version 450

layout(location = 0) out vec3 v_world;            // the point on the face, in the world
layout(location = 1) flat out vec3 v_outward;     // the face's outward direction, in the world

// The lit pass's vertex block (Depth3VertexUniforms in render3d/depth3d_internal.h):
// its first row only is read here (what follows is pushed and not read).
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 view_projection;
};

// Depth3VolumeUniforms in render3d/depth3d_volume_internal.h: the vertex shader's second block.
layout(set = 1, binding = 1) uniform Volume {
    vec4 centre;   // xyz: the box's middle
    vec4 axis_x;   // xyz: its first axis (length 1), w: half its size along it
    vec4 axis_y;
    vec4 axis_z;
    vec4 march;    // read by the pixel shader
};

void main()
{
    // Corners of a face in its own two directions: (-1,-1) (1,-1) (1,1) and (-1,-1) (1,1) (-1,1).
    const vec2 CORNER[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                   vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    int face = gl_VertexIndex / 6;           // 0..5: -x, +x, -y, +y, -z, +z
    int axis = face / 2;
    float side = (face % 2 == 0) ? -1.0 : 1.0;
    vec2 c = CORNER[gl_VertexIndex % 6];
    vec3 p;                                  // the corner on the cube -1..1
    p[axis] = side;
    p[(axis + 1) % 3] = c.x;
    p[(axis + 2) % 3] = c.y;
    mat3 frame = mat3(axis_x.xyz, axis_y.xyz, axis_z.xyz);   // columns: the box's axes
    vec3 world = centre.xyz + frame * (p * vec3(axis_x.w, axis_y.w, axis_z.w));
    vec3 normal = vec3(0.0);
    normal[axis] = side;
    v_world = world;
    v_outward = frame * normal;
    gl_Position = view_projection * vec4(world, 1.0);
}
