/* =============================================================================
 * systems/gltf_read.c: a glTF 2.0 file into a GltfModel (see gltf_read.h)
 *
 * THE STEPS. cgltf parses the JSON (cgltf_parse), reads the buffers
 * (cgltf_load_buffers: inside a .glb, data: addresses, or files beside a
 * .gltf, through SDL's file reading) and checks that every accessor fits
 * its buffer (cgltf_validate). Then the model is COPIED out of cgltf's
 * structures into arrays of its own: the skeleton first (its order
 * renumbers the vertices' joints: gltf_read_skin.c), then the materials
 * (their numbers and pictures: gltf_read_material.c),
 * then a part for every triangle primitive of every node of the scene
 * (with its morph targets' deltas: gltf_read_morph.c), then the clips. cgltf's data is freed before returning: the model keeps
 * nothing of it.
 *
 * ON A FAILURE everything allocated so far is freed (gltf_model_free on the
 * half-made model: every array it counts is whole or NULL) and the model
 * is left zeroed. Each step that can fail logs why.
 *
 * A STILL PART is moved into the model's space when read: its points by
 * its node's world matrix, its normals by that matrix's cofactor (the
 * inverse transpose, up to a factor that the normalising removes; its sign
 * kept for a mirrored node), its tangents by the matrix itself (they lie
 * in the surface; w flipped by a mirrored node, as the handedness of the
 * frame flips), so a single placement draws the whole model.
 * A SKINNED part stays as bound: glTF says the skinned mesh's node
 * transform is ignored, the joints carry it.
 * ============================================================================= */

#include "systems/gltf_read_internal.h"

#include <float.h>   /* FLT_MAX */
#include <SDL3/SDL.h>

/* ---- cgltf's file reading and memory, through SDL ---------------------------- */

static void *cg_alloc(void *user, cgltf_size size)
{
    (void)user;
    return SDL_malloc(size);
}

static void cg_free(void *user, void *ptr)
{
    (void)user;
    SDL_free(ptr);
}

/* 'file->user_data' is non-NULL when files may be read (a model read from
 * memory reads none: its buffers must all be inside it). */
static cgltf_result cg_read(const struct cgltf_memory_options *mem, const struct cgltf_file_options *file, const char *path,
                            cgltf_size *size, void **data)
{
    (void)mem;
    if (file->user_data == NULL) return cgltf_result_file_not_found;
    size_t n = 0;
    void *bytes = SDL_LoadFile(path, &n);   /* SDL's allocator: cg_release frees it */
    if (bytes == NULL) return cgltf_result_file_not_found;
    *size = n;
    *data = bytes;
    return cgltf_result_success;
}

static void cg_release(const struct cgltf_memory_options *mem, const struct cgltf_file_options *file, void *data)
{
    (void)mem;
    (void)file;
    SDL_free(data);
}

/* Any non-NULL pointer: "files may be read" (cg_read). */
static int g_files_allowed;

cgltf_options gltf_read_options(bool files)
{
    cgltf_options o;
    SDL_memset(&o, 0, sizeof o);
    o.file.user_data = files ? &g_files_allowed : NULL;
    o.memory.alloc_func = cg_alloc;
    o.memory.free_func = cg_free;
    o.file.read = cg_read;
    o.file.release = cg_release;
    return o;
}

/* ---- Small maths ------------------------------------------------------------------- */

static void grow(float *lo, float *hi, const float *p)
{
    for (int k = 0; k < 3; k++) {
        lo[k] = SDL_min(lo[k], p[k]);
        hi[k] = SDL_max(hi[k], p[k]);
    }
}

static void normalise3(float *v, float fx, float fy, float fz)
{
    const float len = SDL_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-20f) {
        v[0] /= len; v[1] /= len; v[2] /= len;
    } else {
        v[0] = fx; v[1] = fy; v[2] = fz;
    }
}

/* 'v''s point, normal and tangent moved by the world matrix 'w' (column after column). */
static void place_vertex(GltfModelVertex *v, const float *w)
{
    const float *p = v->position, *n = v->normal;
    float q[3], c[3][3], sign;
    for (int r = 0; r < 3; r++) q[r] = w[r] * p[0] + w[4 + r] * p[1] + w[8 + r] * p[2] + w[12 + r];
    gltf_read_cofactor(w, c, &sign);
    float m[3];
    for (int r = 0; r < 3; r++) m[r] = sign * (c[0][r] * n[0] + c[1][r] * n[1] + c[2][r] * n[2]);
    SDL_memcpy(v->position, q, sizeof q);
    normalise3(m, n[0], n[1], n[2]);
    SDL_memcpy(v->normal, m, sizeof m);
    const float *t = v->tangent;
    if (t[0] == 0.0f && t[1] == 0.0f && t[2] == 0.0f) return;   /* no tangent: none to move */
    float tt[3];
    for (int r = 0; r < 3; r++) tt[r] = w[r] * t[0] + w[4 + r] * t[1] + w[8 + r] * t[2];
    normalise3(tt, t[0], t[1], t[2]);
    SDL_memcpy(v->tangent, tt, sizeof tt);
    v->tangent[3] *= sign;   /* a mirroring node flips the frame's handedness */
}

/* Normals from the triangles, for a part whose file gave none: each
 * triangle's cross product (as long as twice its area) added to its corners. */
static void make_normals(GltfModelPart *part)
{
    for (Uint32 i = 0; i < part->vertex_count; i++) SDL_memset(part->vertices[i].normal, 0, sizeof part->vertices[i].normal);
    for (Uint32 i = 0; i + 2 < part->index_count; i += 3) {
        GltfModelVertex *a = &part->vertices[part->indices[i]], *b = &part->vertices[part->indices[i + 1]],
                        *c = &part->vertices[part->indices[i + 2]];
        float e1[3], e2[3];
        for (int k = 0; k < 3; k++) { e1[k] = b->position[k] - a->position[k]; e2[k] = c->position[k] - a->position[k]; }
        const float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        for (int k = 0; k < 3; k++) { a->normal[k] += n[k]; b->normal[k] += n[k]; c->normal[k] += n[k]; }
    }
    for (Uint32 i = 0; i < part->vertex_count; i++) normalise3(part->vertices[i].normal, 0.0f, 1.0f, 0.0f);
}

/* ---- Parts --------------------------------------------------------------------------- */

/* Reads attribute 'a' (count vertices) into each vertex's field at 'field'
 * ('width' floats), or the joints as numbers. */
static void read_floats(const cgltf_accessor *a, GltfModelVertex *v, Uint32 count, size_t field, int width)
{
    float tmp[4];
    for (Uint32 i = 0; i < count; i++) {
        (void)cgltf_accessor_read_float(a, i, tmp, (cgltf_size)width);
        SDL_memcpy((Uint8 *)&v[i] + field, tmp, (size_t)width * sizeof(float));
    }
}

/* The skin's joints and weights of each vertex, renumbered to the model's
 * order; weights made to add up to 1 (none: all to the first joint). */
static void read_skin_attributes(const cgltf_accessor *joints, const cgltf_accessor *weights, GltfModelPart *part,
                                 const GltfSkinMap *map)
{
    for (Uint32 i = 0; i < part->vertex_count; i++) {
        GltfModelVertex *v = &part->vertices[i];
        cgltf_uint j[4] = { 0, 0, 0, 0 };
        float w[4] = { 0, 0, 0, 0 };
        (void)cgltf_accessor_read_uint(joints, i, j, 4);
        (void)cgltf_accessor_read_float(weights, i, w, 4);
        float sum = 0.0f;
        for (int k = 0; k < 4; k++) {
            const bool ok = j[k] < map->skin->joints_count && w[k] > 0.0f;
            v->joints[k] = ok ? (Uint16)map->order[j[k]] : 0;
            v->weights[k] = ok ? w[k] : 0.0f;
            sum += v->weights[k];
        }
        if (sum <= 0.0f) {
            v->weights[0] = 1.0f;
            sum = 1.0f;
        }
        for (int k = 0; k < 4; k++) v->weights[k] /= sum;
    }
}

/* The accessor of attribute 'type' (set 0) of 'prim', or NULL. */
static const cgltf_accessor *attribute(const cgltf_primitive *prim, cgltf_attribute_type type)
{
    for (cgltf_size i = 0; i < prim->attributes_count; i++) {
        if (prim->attributes[i].type == type && prim->attributes[i].index == 0) return prim->attributes[i].data;
    }
    return NULL;
}

/* The part's TANGENT (xyz made length 1, w +1 or -1) and COLOR_0 (a three-
 * number colour's alpha 1) when the file has them; else all 0 and white. */
static void read_tangents_and_colours(GltfModelPart *part, const cgltf_primitive *prim)
{
    const cgltf_accessor *tan = attribute(prim, cgltf_attribute_type_tangent);
    const cgltf_accessor *col = attribute(prim, cgltf_attribute_type_color);
    part->tangents = tan != NULL && tan->type == cgltf_type_vec4;
    part->colours = col != NULL && (col->type == cgltf_type_vec3 || col->type == cgltf_type_vec4);
    for (Uint32 i = 0; i < part->vertex_count; i++) {
        GltfModelVertex *v = &part->vertices[i];
        float c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        if (part->colours) (void)cgltf_accessor_read_float(col, i, c, col->type == cgltf_type_vec4 ? 4 : 3);
        for (int k = 0; k < 4; k++) v->color[k] = SDL_clamp(c[k], 0.0f, 1.0f);
        if (!part->tangents) continue;
        (void)cgltf_accessor_read_float(tan, i, v->tangent, 4);
        normalise3(v->tangent, 1.0f, 0.0f, 0.0f);
        v->tangent[3] = v->tangent[3] < 0.0f ? -1.0f : 1.0f;
    }
}

/* Part 'part' from primitive 'prim' of node 'node'. False (logged) past
 * the limits or with no memory; a primitive that is skipped leaves the part
 * empty (vertex_count 0) and returns true. */
static bool read_part(GltfModelPart *part, const GltfModel *m, const cgltf_data *data, const cgltf_node *node,
                      const cgltf_primitive *prim, const GltfSkinMap *map)
{
    const cgltf_accessor *pos = attribute(prim, cgltf_attribute_type_position);
    if (prim->type != cgltf_primitive_type_triangles || pos == NULL || prim->has_draco_mesh_compression) {
        SDL_Log("glTF: a primitive that is not plain triangles is skipped");
        return true;
    }
    const cgltf_size vcount = pos->count, icount = prim->indices != NULL ? prim->indices->count : vcount;
    if (vcount < 3 || vcount > GLTF_MODEL_MAX_VERTICES || icount < 3 || icount % 3 != 0 || icount > GLTF_MODEL_MAX_INDICES) {
        SDL_Log("glTF: a primitive of %u vertices and %u numbers (3 to %d and %d)", (unsigned)vcount, (unsigned)icount,
                GLTF_MODEL_MAX_VERTICES, GLTF_MODEL_MAX_INDICES);
        return false;
    }
    part->vertices = SDL_calloc(vcount, sizeof *part->vertices);
    part->indices = SDL_malloc(icount * sizeof *part->indices);
    if (part->vertices == NULL || part->indices == NULL) return false;
    part->vertex_count = (Uint32)vcount;
    part->index_count = (Uint32)icount;
    part->material = prim->material != NULL ? (int)cgltf_material_index(data, prim->material) : -1;
    if (part->material >= m->material_count) part->material = -1;
    for (cgltf_size i = 0; i < icount; i++) {
        const cgltf_size k = prim->indices != NULL ? cgltf_accessor_read_index(prim->indices, i) : i;
        part->indices[i] = k < vcount ? (Uint32)k : 0u;   /* (cgltf_validate has checked them) */
    }
    read_floats(pos, part->vertices, part->vertex_count, offsetof(GltfModelVertex, position), 3);
    const cgltf_accessor *nrm = attribute(prim, cgltf_attribute_type_normal), *uv = attribute(prim, cgltf_attribute_type_texcoord);
    if (uv != NULL) read_floats(uv, part->vertices, part->vertex_count, offsetof(GltfModelVertex, uv), 2);
    read_tangents_and_colours(part, prim);
    if (nrm != NULL) {
        read_floats(nrm, part->vertices, part->vertex_count, offsetof(GltfModelVertex, normal), 3);
        for (Uint32 i = 0; i < part->vertex_count; i++) normalise3(part->vertices[i].normal, 0.0f, 1.0f, 0.0f);
    } else {
        make_normals(part);
    }
    if (!gltf_read_part_targets(part, m, node->mesh, prim, map, m->target_count)) return false;
    const cgltf_accessor *joints = attribute(prim, cgltf_attribute_type_joints), *weights = attribute(prim, cgltf_attribute_type_weights);
    part->skinned = node->skin != NULL && node->skin == map->skin && joints != NULL && weights != NULL;
    if (node->skin != NULL && !part->skinned) SDL_Log("glTF: a mesh of a second skin (or with no weights) is read as a still part");
    if (part->skinned) {
        read_skin_attributes(joints, weights, part, map);
    } else {
        float world[16];
        cgltf_node_transform_world(node, world);
        gltf_read_place_targets(part, m->target_count, world);   /* first: while the normals are still the file's */
        for (Uint32 i = 0; i < part->vertex_count; i++) place_vertex(&part->vertices[i], world);
    }
    for (int k = 0; k < 3; k++) { part->min[k] = FLT_MAX; part->max[k] = -FLT_MAX; }
    for (Uint32 i = 0; i < part->vertex_count; i++) grow(part->min, part->max, part->vertices[i].position);
    return true;
}

/* Every node of the default scene (or of every scene's roots when there is
 * no default), depth first, into the list 'out' (room for 'room'). */
static int scene_nodes(const cgltf_data *data, const cgltf_node **out, int room)
{
    const cgltf_scene *scene = data->scene != NULL ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : NULL);
    int n = 0, top = 0;
    const cgltf_node *stack[256];
    if (scene == NULL) {   /* no scene: every node, as the file lists them */
        for (cgltf_size i = 0; i < data->nodes_count && n < room; i++) out[n++] = &data->nodes[i];
        return n;
    }
    for (cgltf_size i = scene->nodes_count; i > 0 && top < 256; i--) stack[top++] = scene->nodes[i - 1];
    while (top > 0 && n < room) {
        const cgltf_node *node = stack[--top];
        out[n++] = node;
        for (cgltf_size i = node->children_count; i > 0 && top < 256; i--) stack[top++] = node->children[i - 1];
    }
    return n;
}

static bool read_parts(GltfModel *m, const cgltf_data *data, GltfSkinMap *map)
{
    enum { NODES = 4096 };
    const cgltf_node **nodes = SDL_malloc(NODES * sizeof *nodes);
    if (nodes == NULL) return false;
    const int count = scene_nodes(data, nodes, NODES);
    gltf_read_morph_choose(m, nodes, count, map);
    int parts = 0;
    for (int i = 0; i < count; i++) parts += nodes[i]->mesh != NULL ? (int)nodes[i]->mesh->primitives_count : 0;
    if (parts < 1 || parts > GLTF_MODEL_MAX_PARTS) {
        SDL_Log("glTF: %d primitives in the scene (1 to %d are read)", parts, GLTF_MODEL_MAX_PARTS);
        SDL_free(nodes);
        return false;
    }
    m->parts = SDL_calloc((size_t)parts, sizeof *m->parts);
    bool ok = m->parts != NULL;
    for (int i = 0; ok && i < count; i++) {
        const cgltf_mesh *mesh = nodes[i]->mesh;
        for (cgltf_size p = 0; ok && mesh != NULL && p < mesh->primitives_count; p++) {
            GltfModelPart *part = &m->parts[m->part_count];
            ok = read_part(part, m, data, nodes[i], &mesh->primitives[p], map);
            if (part->vertices != NULL || part->indices != NULL || part->targets != NULL) m->part_count++;   /* counted: freed on a failure */
        }
    }
    SDL_free(nodes);
    if (ok && m->part_count == 0) {
        SDL_Log("glTF: no triangles in the scene");
        return false;
    }
    return ok;
}

/* ---- The calls ------------------------------------------------------------------------- */

/* The model from cgltf's parsed 'data' (its buffers not yet read). */
static bool read_model(GltfModel *m, cgltf_data *data, const char *path)
{
    const cgltf_options o = gltf_read_options(path != NULL);
    if (cgltf_load_buffers(&o, data, path != NULL ? path : "") != cgltf_result_success) {
        SDL_Log("glTF: %s: its buffers could not be read", path != NULL ? path : "(memory)");
        return false;
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        SDL_Log("glTF: %s: fails glTF's checks (an accessor outside its buffer, a bad number)", path != NULL ? path : "(memory)");
        return false;
    }
    GltfSkinMap map;
    if (!gltf_read_skeleton(m, data, &map) || !gltf_read_materials(m, data, path) || !read_parts(m, data, &map) ||
        !gltf_read_clips(m, data, &map)) {
        return false;
    }
    for (int k = 0; k < 3; k++) { m->min[k] = m->parts[0].min[k]; m->max[k] = m->parts[0].max[k]; }
    for (int i = 1; i < m->part_count; i++) {
        grow(m->min, m->max, m->parts[i].min);
        grow(m->min, m->max, m->parts[i].max);
    }
    return true;
}

/* Parses, reads, and cleans up whatever happens. */
static bool load(GltfModel *m, const void *bytes, size_t size, const char *path)
{
    SDL_memset(m, 0, sizeof *m);
    const cgltf_options o = gltf_read_options(path != NULL);
    cgltf_data *data = NULL;
    if (bytes == NULL || cgltf_parse(&o, bytes, size, &data) != cgltf_result_success) {
        SDL_Log("glTF: %s: not a glTF file it can read", path != NULL ? path : "(memory)");
        return false;
    }
    const bool ok = read_model(m, data, path);
    cgltf_free(data);
    if (!ok) gltf_model_free(m);
    return ok;
}

bool gltf_model_load(GltfModel *m, const char *path)
{
    size_t size = 0;
    void *bytes = path != NULL ? SDL_LoadFile(path, &size) : NULL;
    if (bytes == NULL) {
        SDL_memset(m, 0, sizeof *m);
        if (path == NULL) SDL_Log("glTF: no file named");
        else SDL_Log("glTF: cannot open %s: %s", path, SDL_GetError());
        return false;
    }
    const bool ok = load(m, bytes, size, path);
    SDL_free(bytes);
    return ok;
}

bool gltf_model_read(GltfModel *m, const void *bytes, size_t size)
{
    return load(m, bytes, size, NULL);
}

void gltf_model_free(GltfModel *m)
{
    for (int i = 0; m->parts != NULL && i < m->part_count; i++) {
        SDL_free(m->parts[i].vertices);
        SDL_free(m->parts[i].indices);
        SDL_free(m->parts[i].targets);
    }
    for (int i = 0; m->materials != NULL && i < m->material_count; i++) {
        for (int k = 0; k < GLTF_SLOTS; k++) SDL_free(m->materials[i].picture[k].pixels);
    }
    for (int i = 0; m->channels != NULL && i < m->channel_count; i++) {
        SDL_free(m->channels[i].times);
        SDL_free(m->channels[i].values);
    }
    SDL_free(m->parts);
    SDL_free(m->materials);
    SDL_free(m->joints);
    SDL_free(m->channels);
    SDL_free(m->clips);
    SDL_memset(m, 0, sizeof *m);
}

int gltf_model_clip(const GltfModel *m, const char *name)
{
    for (int i = 0; name != NULL && i < m->clip_count; i++) {
        if (SDL_strcmp(m->clips[i].name, name) == 0) return i;
    }
    return -1;
}

int gltf_model_joint(const GltfModel *m, const char *name)
{
    for (int i = 0; name != NULL && i < m->joint_count; i++) {
        if (SDL_strcmp(m->joints[i].name, name) == 0) return i;
    }
    return -1;
}

int gltf_model_target(const GltfModel *m, const char *name)
{
    for (int i = 0; name != NULL && name[0] != '\0' && i < m->target_count; i++) {
        if (SDL_strcmp(m->target_names[i], name) == 0) return i;
    }
    return -1;
}
