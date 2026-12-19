// assets/shaders/engine_morph3d.glsl: morph targets, shared by engine_depth3d_model_morph.vert and
// engine_shadow3d_model_morph.vert (render3d/depth3d_model_morph.h). Include after engine_skin3d.glsl:
// the copy's WEIGHTS are in the frame's rows (one float a target, four a row, from the copy's
// weights row), and the model's DELTAS are a second storage buffer (SDL_GPU's rule for SPIR-V: a
// vertex shader's storage buffers are in set 0 after its samplers; these shaders have none, the rows
// are binding 0, so binding 1). Six floats a vertex a target, target after target: delta k of vertex
// v in target t is deltas[(t * vertices + v) * 6 + k] (point x, y, z, normal x, y, z).
// A vertex goes to p0 + sum of w_t dp_t, its normal to normalise(n0 + sum of w_t dn_t); a target whose
// weight is 0 is not read (the same for every vertex of a copy: the loop's branch costs little).
// depth3_model_vertex_morphed (render3d/depth3d_model_morph.c) is this arithmetic on the CPU.

layout(std430, set = 0, binding = 1) readonly buffer Deltas {
    float deltas[];
};

// Vertex 'vertex' of a model of 'vertices' vertices: its point 'p' and normal 'n' morphed by the
// 'targets' weights from row 'weights_row' (targets 0: as made).
void morph_vertex(inout vec3 p, inout vec3 n, int vertex, float weights_row, float targets, float vertices)
{
    int count = int(targets + 0.5);
    if (count <= 0) return;
    int base = int(weights_row + 0.5), stride = int(vertices + 0.5);
    vec3 m = n;
    for (int t = 0; t < count; t++) {
        float w = rows[base + t / 4][t % 4];
        if (w == 0.0) continue;
        int at = (t * stride + vertex) * 6;
        p += w * vec3(deltas[at], deltas[at + 1], deltas[at + 2]);
        m += w * vec3(deltas[at + 3], deltas[at + 4], deltas[at + 5]);
    }
    float len = length(m);
    n = len > 1e-12 ? m / len : n;   // the normal as made when the deltas cancel it out
}
