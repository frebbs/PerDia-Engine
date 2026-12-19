// assets/shaders/engine_block3d_wire.frag: the edges of a block world's quads (render3d/depth3d_blocks.h, depth3_blocks_set_wire)
// One colour, unlit, bright enough to read over any face: a picture of how
// the mesher merged the faces (each quad's two triangles: its edges and the
// diagonal it was split along).
#version 450

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = vec4(0.1, 1.6, 0.9, 1.0);
}
