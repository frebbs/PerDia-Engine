/* =============================================================================
 * systems/gltf_read_morph.c: a glTF file's morph targets (see gltf_read.h)
 *
 * A MORPH TARGET is a shape a mesh can be pushed towards: for each vertex
 * a DELTA, how far its point (and its normal) moves at weight 1. A copy
 * drawn with weights w_t has each vertex at
 *     p = p0 + sum over t of w_t dp_t,     n = normalise(n0 + sum of w_t dn_t)
 * (render3d/depth3d_model_morph.h does that sum, on the GPU and the CPU).
 *
 * ONE MESH'S TARGETS are read, as ONE skin is: the first node of the scene
 * whose mesh has targets picks it. One set of weights then drives the
 * model (a face's "blink" means the same on every part of the face); a
 * second mesh with targets of its own would need weights of its own, and
 * its targets are left out (logged, counted in skipped_targets).
 *
 * SPARSE targets (most vertices of a face's "blink" do not move, so
 * exporters write only those that do) are read through
 * cgltf_accessor_unpack_floats, which fills in the zeros; the plain
 * per-element reader of cgltf refuses sparse accessors.
 *
 * A STILL PART'S DELTAS are moved into the model's space with its points
 * (systems/gltf_read.c, place_vertex): a point delta by the node's 3 x 3
 * part alone (a difference of two points carries no translation); a normal
 * delta by the signed cofactor matrix C, as the normal itself, and divided
 * by the length |C n0| that normalising the placed normal divides by. Then
 * n0' + sum w dn' = C (n0 + sum w dn) / |C n0|, which points the way the
 * placed morphed normal should: normalising it gives exactly that normal.
 * ============================================================================= */

#include "systems/gltf_read_internal.h"

#include <SDL3/SDL.h>

void gltf_read_cofactor(const float *w, float c[3][3], float *sign)
{
    /* The cofactor matrix's columns: the cross products of the basis' columns. */
    const float *x = &w[0], *y = &w[4], *z = &w[8];
    c[0][0] = y[1] * z[2] - y[2] * z[1]; c[0][1] = y[2] * z[0] - y[0] * z[2]; c[0][2] = y[0] * z[1] - y[1] * z[0];
    c[1][0] = z[1] * x[2] - z[2] * x[1]; c[1][1] = z[2] * x[0] - z[0] * x[2]; c[1][2] = z[0] * x[1] - z[1] * x[0];
    c[2][0] = x[1] * y[2] - x[2] * y[1]; c[2][1] = x[2] * y[0] - x[0] * y[2]; c[2][2] = x[0] * y[1] - x[1] * y[0];
    const float det = x[0] * c[0][0] + x[1] * c[0][1] + x[2] * c[0][2];
    *sign = det < 0.0f ? -1.0f : 1.0f;
}

void gltf_read_morph_choose(GltfModel *m, const cgltf_node *const *nodes, int count, GltfSkinMap *map)
{
    map->morph = NULL;
    const cgltf_node *chosen = NULL;
    const cgltf_mesh *left_out[16];   /* meshes already counted as left out (a mesh used by many nodes counts once) */
    int left = 0;
    for (int i = 0; i < count; i++) {
        const cgltf_mesh *mesh = nodes[i]->mesh;
        if (mesh == NULL || mesh->primitives_count == 0 || mesh->primitives[0].targets_count == 0) continue;
        if (chosen == NULL && mesh->primitives[0].targets_count <= GLTF_MODEL_MAX_TARGETS) {
            chosen = nodes[i];
            map->morph = mesh;
            continue;
        }
        if (mesh == map->morph) continue;   /* another node of the chosen mesh: its parts hold the same targets */
        bool seen = false;
        for (int k = 0; k < left; k++) seen = seen || left_out[k] == mesh;
        if (seen) continue;
        if (left < 16) left_out[left++] = mesh;
        m->skipped_targets += (int)mesh->primitives[0].targets_count;
        SDL_Log("glTF: a mesh's %u morph targets are not read (only one mesh's are, of at most %d)",
                (unsigned)mesh->primitives[0].targets_count, GLTF_MODEL_MAX_TARGETS);
    }
    if (chosen == NULL) return;
    const cgltf_mesh *mesh = map->morph;
    m->target_count = (int)mesh->primitives[0].targets_count;
    for (int t = 0; t < m->target_count; t++) {
        gltf_read_name(m->target_names[t], (cgltf_size)t < mesh->target_names_count ? mesh->target_names[t] : NULL);
        /* The node's weights, else the mesh's, else 0 (glTF's order). */
        const bool own = chosen->weights_count == (cgltf_size)m->target_count;
        const bool mesh_has = mesh->weights_count == (cgltf_size)m->target_count;
        m->target_weights[t] = own ? chosen->weights[t] : mesh_has ? mesh->weights[t] : 0.0f;
    }
}

/* The accessor of target 't''s attribute 'type' of 'prim', or NULL. */
static const cgltf_accessor *target_attribute(const cgltf_primitive *prim, cgltf_size t, cgltf_attribute_type type)
{
    const cgltf_morph_target *target = &prim->targets[t];
    for (cgltf_size i = 0; i < target->attributes_count; i++) {
        if (target->attributes[i].type == type && target->attributes[i].index == 0) return target->attributes[i].data;
    }
    return NULL;
}

/* Accessor 'a' (VEC3 a vertex, 'count' of them) unpacked into 'tmp' and
 * copied to the deltas' three floats from 'at' of each vertex of 'out'. A
 * missing accessor, or one of the wrong size, leaves zeros (logged). */
static void read_deltas(const cgltf_accessor *a, Uint32 count, float *tmp, float *out, int at)
{
    if (a == NULL) return;   /* (a target may move the points alone: no normal deltas) */
    if (a->count != count || cgltf_num_components(a->type) != 3 ||
        cgltf_accessor_unpack_floats(a, tmp, (cgltf_size)count * 3u) != (cgltf_size)count * 3u) {
        SDL_Log("glTF: a morph target's deltas could not be read; left at zero");
        return;
    }
    for (Uint32 v = 0; v < count; v++) {
        for (int k = 0; k < 3; k++) out[(size_t)v * GLTF_MODEL_TARGET_FLOATS + (size_t)at + (size_t)k] = tmp[(size_t)v * 3u + (size_t)k];
    }
}

bool gltf_read_part_targets(GltfModelPart *part, const GltfModel *m, const cgltf_mesh *mesh, const cgltf_primitive *prim,
                            const GltfSkinMap *map, int target_count)
{
    (void)m;
    if (mesh == NULL || mesh != map->morph || target_count < 1 || prim->targets_count != (cgltf_size)target_count) return true;
    const size_t per_target = (size_t)part->vertex_count * GLTF_MODEL_TARGET_FLOATS;
    part->targets = SDL_calloc((size_t)target_count * per_target, sizeof *part->targets);   /* zeros: what is not read */
    float *tmp = SDL_malloc((size_t)part->vertex_count * 3u * sizeof *tmp);                  /* at load only: freed below */
    if (part->targets == NULL || tmp == NULL) {
        SDL_free(tmp);
        return false;   /* (part->targets, if made, is freed with the part) */
    }
    for (int t = 0; t < target_count; t++) {
        float *out = &part->targets[(size_t)t * per_target];
        read_deltas(target_attribute(prim, (cgltf_size)t, cgltf_attribute_type_position), part->vertex_count, tmp, out, 0);
        read_deltas(target_attribute(prim, (cgltf_size)t, cgltf_attribute_type_normal), part->vertex_count, tmp, out, 3);
    }
    SDL_free(tmp);
    return true;
}

void gltf_read_place_targets(GltfModelPart *part, int target_count, const float *w)
{
    if (part->targets == NULL) return;
    float c[3][3], sign;
    gltf_read_cofactor(w, c, &sign);
    for (Uint32 v = 0; v < part->vertex_count; v++) {
        const float *n0 = part->vertices[v].normal;
        float cn[3];
        for (int r = 0; r < 3; r++) cn[r] = sign * (c[0][r] * n0[0] + c[1][r] * n0[1] + c[2][r] * n0[2]);
        const float len = SDL_sqrtf(cn[0] * cn[0] + cn[1] * cn[1] + cn[2] * cn[2]);
        const float scale = len > 1e-20f ? 1.0f / len : 0.0f;   /* a normal flattened to nothing: its deltas too */
        for (int t = 0; t < target_count; t++) {
            float *d = &part->targets[((size_t)t * part->vertex_count + v) * GLTF_MODEL_TARGET_FLOATS];
            float p[3], n[3];
            for (int r = 0; r < 3; r++) {
                p[r] = w[r] * d[0] + w[4 + r] * d[1] + w[8 + r] * d[2];   /* no translation: a difference of points */
                n[r] = sign * (c[0][r] * d[3] + c[1][r] * d[4] + c[2][r] * d[5]) * scale;
            }
            for (int r = 0; r < 3; r++) { d[r] = p[r]; d[3 + r] = n[r]; }
        }
    }
}
