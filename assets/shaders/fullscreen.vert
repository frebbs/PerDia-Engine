// fullscreen.vert: one triangle that covers the whole target.
//
// No vertex buffer is needed: the corners are worked out from the vertex
// number (0, 1, 2). The triangle is twice as big as the screen in each
// direction, and the GPU simply clips off the parts outside. One big
// triangle is slightly faster than a two-triangle quad, because no pixels
// along a shared diagonal get processed twice.
//
//   vertex 0 -> clip (-1,-1)   vertex 1 -> clip (3,-1)   vertex 2 -> clip (-1,3)
#version 450

layout(location = 0) out vec2 v_uv;   // texture coordinate: (0,0) top-left, (1,1) bottom-right

void main()
{
    vec2 corner = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));  // (0,0) (2,0) (0,2)
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    // SDL_GPU puts clip-space +y at the TOP of the image, but texture v = 0
    // is also the top row, so v has to be flipped relative to y.
    v_uv = vec2(corner.x, 1.0 - corner.y);
}
