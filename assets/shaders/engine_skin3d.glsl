// assets/shaders/engine_skin3d.glsl: skinning, shared by engine_depth3d_skin.vert and engine_shadow3d_skin.vert
// (render3d/skin3d.h). The frame's ROWS: one storage buffer of vec4s
// (SDL_GPU's rule for SPIR-V: a vertex shader's storage buffers are in set
// 0, after its samplers; these shaders have none, so binding 0). A pose is
// three rows a bone, from its first row: the bone's skinning matrix, rows
// of [turn | move] (Skin3Matrix). A palette is eight rows, one colour each.
// A vertex goes to the weighted sum of what its four bones make of it; the
// weights come in as 0..1 (UBYTE4_NORM) and add up to one.

layout(std430, set = 0, binding = 0) readonly buffer Rows {
    vec4 rows[];
};

// Point 'p' moved by bone 'bone' of the pose whose first row is 'base'.
vec3 skin_bone_point(int base, uint bone, vec3 p)
{
    int r = base + int(bone) * 3;
    vec4 q = vec4(p, 1.0);
    return vec3(dot(rows[r], q), dot(rows[r + 1], q), dot(rows[r + 2], q));
}

// Direction 'v' turned by that bone (no move).
vec3 skin_bone_dir(int base, uint bone, vec3 v)
{
    int r = base + int(bone) * 3;
    return vec3(dot(rows[r].xyz, v), dot(rows[r + 1].xyz, v), dot(rows[r + 2].xyz, v));
}

// The skinned point; 'base_row' below 0: the mesh as made.
vec3 skin_point(vec3 p, uvec4 bones, vec4 w, float base_row)
{
    if (base_row < 0.0) return p;
    int base = int(base_row + 0.5);
    return skin_bone_point(base, bones.x, p) * w.x + skin_bone_point(base, bones.y, p) * w.y
         + skin_bone_point(base, bones.z, p) * w.z + skin_bone_point(base, bones.w, p) * w.w;
}

// The skinned normal (length 1; as made when the turns cancel out to nothing).
vec3 skin_normal(vec3 n, uvec4 bones, vec4 w, float base_row)
{
    if (base_row < 0.0) return n;
    int base = int(base_row + 0.5);
    vec3 s = skin_bone_dir(base, bones.x, n) * w.x + skin_bone_dir(base, bones.y, n) * w.y
           + skin_bone_dir(base, bones.z, n) * w.z + skin_bone_dir(base, bones.w, n) * w.w;
    float len = length(s);
    return len > 1e-12 ? s / len : n;
}
