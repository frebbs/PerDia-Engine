// shape.vert: vertex shader for shapes and sprites.
// Runs once per vertex on the GPU. Moves the vertex from game coordinates
// into clip space and passes its texture coordinate and colour on to the
// fragment shader.
#version 450

layout(location = 0) in vec2 in_position;   // matches Vertex.x/y in renderer.h
layout(location = 1) in vec2 in_uv;         // matches Vertex.u/v
layout(location = 2) in vec4 in_color;      // matches Vertex.r/g/b/a

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;

// SDL_GPU convention for SPIR-V: vertex-shader uniforms live in set 1.
layout(set = 1, binding = 0) uniform Uniforms {
    mat4 projection;
};

void main()
{
    v_uv = in_uv;
    v_color = in_color;
    gl_Position = projection * vec4(in_position, 0.0, 1.0);
}
