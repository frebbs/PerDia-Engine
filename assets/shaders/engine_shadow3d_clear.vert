// assets/shaders/engine_shadow3d_clear.vert: clears one tile of the lamps'
// shadow atlas (render3d/depth3d_lamp_shadow_pass.c)
// A render pass cannot clear part of a texture, and the atlas's other tiles
// hold cached depth that must stay. So a face drawn again is first covered by
// ONE triangle at the far plane (depth 1: nothing there), its pipeline
// writing depth whatever is there already; the viewport and scissor keep it
// inside the tile. Its three corners come from the vertex's number alone,
// with no vertex buffer: (-1, -1), (3, -1), (-1, 3) cover the square -1..1.
#version 450

void main()
{
    vec2 corner = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));   // (0, 0), (2, 0), (0, 2)
    gl_Position = vec4(corner * 2.0 - 1.0, 1.0, 1.0);
}
