/* =============================================================================
 * systems/gltf_read_skin.c: a glTF file's skeleton and clips (see gltf_read.h)
 *
 * THE ORDER. A skin lists its joints in any order; posing them in one pass
 * needs every parent before its children. Each joint's DEPTH (how many of
 * the skin's joints are above it) is counted, and the joints are sorted by
 * it, ties kept in the file's order (a stable sort): a parent is always
 * less deep than its child, so it comes first. order[i] is joint i's new
 * place; the vertices' JOINTS_0 and the channels' targets are renumbered
 * through it (gltf_read.c, gltf_read_clips).
 *
 * THE NODES BETWEEN. A joint's parent node need not be a joint (Blender
 * writes an "armature" node above the root bone, often with a turn or a
 * scale). The transforms of the nodes between a joint and the joint above
 * it (or the top of the scene) are multiplied into the joint's 'above'
 * matrix, so posing loses none of them.
 * ============================================================================= */

#include "systems/gltf_read_internal.h"

#include <SDL3/SDL.h>

void gltf_read_name(char out[GLTF_MODEL_NAME_MAX], const char *name)
{
    SDL_strlcpy(out, name != NULL ? name : "", GLTF_MODEL_NAME_MAX);
}

/* The place of 'node' in the skin's joints, or -1. */
static int skin_index(const cgltf_skin *skin, const cgltf_node *node)
{
    for (cgltf_size i = 0; i < skin->joints_count; i++) {
        if (skin->joints[i] == node) return (int)i;
    }
    return -1;
}

int gltf_skin_joint_of(const GltfSkinMap *map, const cgltf_node *node)
{
    if (map->skin == NULL || node == NULL) return -1;
    const int i = skin_index(map->skin, node);
    return i < 0 ? -1 : map->order[i];
}

/* c = a * b, 4 x 4, column after column ('c' may not be 'a' or 'b'). */
static void mul4(const float *a, const float *b, float *c)
{
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += a[k * 4 + row] * b[col * 4 + k];
            c[col * 4 + row] = sum;
        }
    }
}

static void identity4(float *m)
{
    for (int i = 0; i < 16; i++) m[i] = (i % 5 == 0) ? 1.0f : 0.0f;   /* 0, 5, 10, 15: the diagonal */
}

/* A rotation matrix's quaternion (x, y, z, w), from its 3 x 3 part
 * (columns of a 4 x 4, already divided by the scale): the usual branch on
 * the largest diagonal term keeps the square root away from 0. */
static void quat_of(const float *r, float q[4])
{
    const float m00 = r[0], m11 = r[5], m22 = r[10];
    const float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        const float s = SDL_sqrtf(trace + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (r[6] - r[9]) / s; q[1] = (r[8] - r[2]) / s; q[2] = (r[1] - r[4]) / s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = SDL_sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (r[6] - r[9]) / s; q[0] = 0.25f * s; q[1] = (r[4] + r[1]) / s; q[2] = (r[8] + r[2]) / s;
    } else if (m11 > m22) {
        const float s = SDL_sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (r[8] - r[2]) / s; q[0] = (r[4] + r[1]) / s; q[1] = 0.25f * s; q[2] = (r[9] + r[6]) / s;
    } else {
        const float s = SDL_sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (r[1] - r[4]) / s; q[0] = (r[8] + r[2]) / s; q[1] = (r[9] + r[6]) / s; q[2] = 0.25f * s;
    }
}

/* A node's rest translation, rotation and scale: as given, or taken apart
 * from its matrix (no shear: what glTF allows for an animated node). */
static void rest_of(const cgltf_node *n, GltfModelJoint *j)
{
    if (!n->has_matrix) {
        for (int k = 0; k < 3; k++) {
            j->translation[k] = n->has_translation ? n->translation[k] : 0.0f;
            j->scale[k] = n->has_scale ? n->scale[k] : 1.0f;
        }
        for (int k = 0; k < 4; k++) j->rotation[k] = n->has_rotation ? n->rotation[k] : (k == 3 ? 1.0f : 0.0f);
        return;
    }
    const float *m = n->matrix;
    float r[16];
    identity4(r);
    for (int c = 0; c < 3; c++) {
        const float len = SDL_sqrtf(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
        j->scale[c] = len;
        for (int k = 0; k < 3; k++) r[c * 4 + k] = len > 0.0f ? m[c * 4 + k] / len : 0.0f;
        j->translation[c] = m[12 + c];
    }
    quat_of(r, j->rotation);
}

/* How many of the skin's joints are above 'node'. */
static int depth_of(const cgltf_skin *skin, const cgltf_node *node)
{
    int depth = 0;
    for (const cgltf_node *n = node->parent; n != NULL; n = n->parent) depth += skin_index(skin, n) >= 0 ? 1 : 0;
    return depth;
}

/* The first skin a node with a mesh uses, or NULL. */
static const cgltf_skin *first_skin(const cgltf_data *data)
{
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        if (data->nodes[i].mesh != NULL && data->nodes[i].skin != NULL) return data->nodes[i].skin;
    }
    return NULL;
}

/* Joint 'out' from skin joint 'i' (its node 'node'): its parent joint, its
 * rest, its inverse bind matrix, the nodes between it and its parent. */
static void read_joint(GltfModelJoint *out, const GltfSkinMap *map, cgltf_size i)
{
    const cgltf_skin *skin = map->skin;
    const cgltf_node *node = skin->joints[i];
    gltf_read_name(out->name, node->name);
    rest_of(node, out);
    identity4(out->inverse_bind);
    if (skin->inverse_bind_matrices != NULL) (void)cgltf_accessor_read_float(skin->inverse_bind_matrices, i, out->inverse_bind, 16);
    identity4(out->above);
    out->parent = -1;
    for (const cgltf_node *n = node->parent; n != NULL; n = n->parent) {
        const int k = skin_index(skin, n);
        if (k >= 0) {
            out->parent = map->order[k];
            break;
        }
        float local[16], next[16];
        cgltf_node_transform_local(n, local);
        mul4(local, out->above, next);   /* the higher node's transform applies after */
        SDL_memcpy(out->above, next, sizeof next);
    }
}

bool gltf_read_skeleton(GltfModel *m, const cgltf_data *data, GltfSkinMap *map)
{
    SDL_memset(map, 0, sizeof *map);
    map->skin = first_skin(data);
    if (map->skin == NULL) return true;
    const cgltf_size n = map->skin->joints_count;
    if (n == 0 || n > GLTF_MODEL_MAX_JOINTS) {
        SDL_Log("glTF: a skin of %u joints (1 to %d are read)", (unsigned)n, GLTF_MODEL_MAX_JOINTS);
        return false;
    }
    /* The order: by depth, ties in the file's order (each depth in turn). */
    int depth[GLTF_MODEL_MAX_JOINTS], deepest = 0, next = 0;
    for (cgltf_size i = 0; i < n; i++) {
        depth[i] = depth_of(map->skin, map->skin->joints[i]);
        deepest = SDL_max(deepest, depth[i]);
    }
    for (int dpt = 0; dpt <= deepest; dpt++) {
        for (cgltf_size i = 0; i < n; i++) {
            if (depth[i] == dpt) map->order[i] = next++;
        }
    }
    m->joints = SDL_calloc(n, sizeof *m->joints);
    if (m->joints == NULL) return false;
    m->joint_count = (int)n;
    for (cgltf_size i = 0; i < n; i++) read_joint(&m->joints[map->order[i]], map, i);
    return true;
}

/* ---- Clips ------------------------------------------------------------------------ */

/* The channel's numbers into 'out' (allocated), or false (logged) when its
 * sampler is not what glTF promises. 'joint' -1: the morph targets' weights
 * ('targets' of them a key). */
static bool read_channel(GltfModelChannel *out, const cgltf_animation_channel *c, int joint, int targets)
{
    const cgltf_animation_sampler *s = c->sampler;
    out->joint = joint;
    out->target = joint < 0                                               ? GLTF_TARGET_WEIGHTS
                : c->target_path == cgltf_animation_path_type_rotation ? GLTF_TARGET_ROTATION
                : c->target_path == cgltf_animation_path_type_scale    ? GLTF_TARGET_SCALE
                                                                       : GLTF_TARGET_TRANSLATION;
    out->interpolation = s->interpolation == cgltf_interpolation_type_step          ? GLTF_INTERP_STEP
                       : s->interpolation == cgltf_interpolation_type_cubic_spline ? GLTF_INTERP_CUBIC
                                                                                   : GLTF_INTERP_LINEAR;
    const cgltf_size keys = s->input->count;
    const bool weights = out->target == GLTF_TARGET_WEIGHTS;
    const cgltf_size width = weights ? (cgltf_size)targets : out->target == GLTF_TARGET_ROTATION ? 4u : 3u;
    const cgltf_size per = out->interpolation == GLTF_INTERP_CUBIC ? 3u : 1u;
    out->width = (Uint32)width;
    /* A joint's channel: one VEC3 or VEC4 a value. The weights': one number an element, 'targets' a value. */
    const cgltf_size elements = weights ? keys * per * width : keys * per, components = weights ? 1u : width;
    if (keys == 0 || width == 0 || s->output->count != elements || cgltf_num_components(s->output->type) != components) {
        SDL_Log("glTF: a channel whose keys and values do not match");
        return false;
    }
    out->keys = (Uint32)keys;
    out->times = SDL_malloc(keys * sizeof *out->times);
    out->values = SDL_malloc(keys * per * width * sizeof *out->values);
    if (out->times == NULL || out->values == NULL) return false;
    (void)cgltf_accessor_unpack_floats(s->input, out->times, keys);
    (void)cgltf_accessor_unpack_floats(s->output, out->values, keys * per * width);
    for (cgltf_size k = 1; k < keys; k++) {
        if (out->times[k] < out->times[k - 1]) {
            SDL_Log("glTF: a channel's times go backwards");
            return false;
        }
    }
    return true;
}

/* What a channel moves: a joint (its number), the weights of the mesh
 * whose targets are read (-1), or nothing read (-2: skipped). */
static int channel_joint(const cgltf_animation_channel *c, const GltfSkinMap *map)
{
    const cgltf_animation_path_type p = c->target_path;
    if (c->sampler == NULL || c->target_node == NULL) return -2;
    if (p == cgltf_animation_path_type_weights) return map->morph != NULL && c->target_node->mesh == map->morph ? -1 : -2;
    const bool trs = p == cgltf_animation_path_type_translation || p == cgltf_animation_path_type_rotation ||
                     p == cgltf_animation_path_type_scale;
    const int joint = trs ? gltf_skin_joint_of(map, c->target_node) : -1;
    return joint >= 0 ? joint : -2;
}

bool gltf_read_clips(GltfModel *m, const cgltf_data *data, const GltfSkinMap *map)
{
    if (data->animations_count == 0) return true;
    if (data->animations_count > GLTF_MODEL_MAX_CLIPS) {
        SDL_Log("glTF: %u animations (at most %d are read)", (unsigned)data->animations_count, GLTF_MODEL_MAX_CLIPS);
        return false;
    }
    int total = 0;
    for (cgltf_size a = 0; a < data->animations_count; a++) {
        for (cgltf_size c = 0; c < data->animations[a].channels_count; c++) {
            if (channel_joint(&data->animations[a].channels[c], map) >= -1) total++;
            else m->skipped_channels++;
        }
    }
    if (total > GLTF_MODEL_MAX_CHANNELS) {
        SDL_Log("glTF: %d animated joints' channels (at most %d are read)", total, GLTF_MODEL_MAX_CHANNELS);
        return false;
    }
    m->clips = SDL_calloc(data->animations_count, sizeof *m->clips);
    m->channels = total > 0 ? SDL_calloc((size_t)total, sizeof *m->channels) : NULL;
    if (m->clips == NULL || (total > 0 && m->channels == NULL)) return false;
    m->clip_count = (int)data->animations_count;
    for (cgltf_size a = 0; a < data->animations_count; a++) {
        const cgltf_animation *anim = &data->animations[a];
        GltfModelClip *clip = &m->clips[a];
        gltf_read_name(clip->name, anim->name);
        clip->first_channel = m->channel_count;
        for (cgltf_size c = 0; c < anim->channels_count; c++) {
            const int joint = channel_joint(&anim->channels[c], map);
            if (joint < -1) continue;
            GltfModelChannel *out = &m->channels[m->channel_count++];   /* counted: freed whatever happens next */
            if (!read_channel(out, &anim->channels[c], joint, m->target_count)) return false;
            clip->duration = SDL_max(clip->duration, out->times[out->keys - 1]);
            clip->channel_count++;
        }
    }
    return true;
}
