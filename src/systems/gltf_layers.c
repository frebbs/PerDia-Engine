/* =============================================================================
 * systems/gltf_layers.c: layers, masks and travel (see gltf_layers.h)
 *
 * A BRANCH of the skeleton is found in one pass: the model's joints are in
 * an order where every parent comes before its children (systems/gltf_read.h
 * makes it so), so a joint is in the branch when it is the branch's top or
 * its parent already is.
 *
 * THE ADDITIVE ROTATION. The layer's turn relative to its reference is
 * delta = reference^-1 x layer (the inverse of a unit quaternion is its
 * conjugate: x, y, z negated). It is applied on the base's side the joint
 * turns in, base x delta, after being scaled by the weight: slerp from no
 * turn (0, 0, 0, 1) to delta.
 * ============================================================================= */

#include "systems/gltf_layers.h"

#include <SDL3/SDL.h>

void gltf_mask_fill(float *mask, const GltfModel *m, float weight)
{
    for (int j = 0; j < m->joint_count && j < GLTF_MODEL_MAX_JOINTS; j++) mask[j] = weight;
}

bool gltf_mask_branch(float *mask, const GltfModel *m, int joint, float weight)
{
    if (joint < 0 || joint >= m->joint_count) return false;
    bool in[GLTF_MODEL_MAX_JOINTS] = { false };
    for (int j = joint; j < m->joint_count && j < GLTF_MODEL_MAX_JOINTS; j++) {
        const int parent = m->joints[j].parent;
        in[j] = j == joint || (parent >= joint && parent < j && in[parent]);   /* a child's parent is earlier */
        if (in[j]) mask[j] = weight;
    }
    return true;
}

/* The share joint 'j' takes: weight x mask[j], 0..1. */
static float share(const float *mask, int j, float weight)
{
    return SDL_clamp(weight * (mask != NULL ? mask[j] : 1.0f), 0.0f, 1.0f);
}

void gltf_pose_layer(GltfPose *base, const GltfPose *layer, const float *mask, float weight)
{
    const int n = SDL_min(base->count, layer->count);
    for (int j = 0; j < n; j++) {
        const float u = share(mask, j, weight);
        if (u <= 0.0f) continue;   /* the base's own: not even rounded */
        for (int k = 0; k < 3; k++) {
            base->translation[j][k] += (layer->translation[j][k] - base->translation[j][k]) * u;
            base->scale[j][k] += (layer->scale[j][k] - base->scale[j][k]) * u;
        }
        gltf_quat_slerp(base->rotation[j], layer->rotation[j], u, base->rotation[j]);
    }
    const float u = SDL_clamp(weight, 0.0f, 1.0f);
    const int w = SDL_min(base->weight_count, layer->weight_count);
    for (int t = 0; u > 0.0f && t < w; t++) {
        if (((layer->weights_set >> t) & 1u) == 0) continue;   /* a weight the layer's clips do not move */
        base->weights[t] += (layer->weights[t] - base->weights[t]) * u;
        base->weights_set |= (Uint64)1 << t;
    }
}

void gltf_pose_add(GltfPose *base, const GltfPose *layer, const GltfPose *reference, const float *mask, float weight)
{
    static const float NONE[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const int n = SDL_min(base->count, SDL_min(layer->count, reference->count));
    for (int j = 0; j < n; j++) {
        const float u = share(mask, j, weight);
        if (u <= 0.0f) continue;
        for (int k = 0; k < 3; k++) {
            base->translation[j][k] += u * (layer->translation[j][k] - reference->translation[j][k]);
            const float ref = reference->scale[j][k];
            if (SDL_fabsf(ref) > 1e-12f) base->scale[j][k] *= 1.0f + u * (layer->scale[j][k] / ref - 1.0f);
        }
        const float *r = reference->rotation[j];
        const float inverse[4] = { -r[0], -r[1], -r[2], r[3] };
        float delta[4], scaled[4];
        gltf_quat_mul(inverse, layer->rotation[j], delta);
        gltf_quat_slerp(NONE, delta, u, scaled);
        gltf_quat_mul(base->rotation[j], scaled, base->rotation[j]);
    }
    const float u = SDL_clamp(weight, 0.0f, 1.0f);
    const int w = SDL_min(base->weight_count, SDL_min(layer->weight_count, reference->weight_count));
    for (int t = 0; u > 0.0f && t < w; t++) {
        if (((layer->weights_set >> t) & 1u) == 0) continue;
        base->weights[t] += u * (layer->weights[t] - reference->weights[t]);
        base->weights_set |= (Uint64)1 << t;
    }
}

/* The channel of clip 'clip' moving joint 'joint''s translation, or NULL. */
static const GltfModelChannel *translation_channel(const GltfModel *m, int clip, int joint)
{
    const GltfModelClip *c = &m->clips[clip];
    for (int i = 0; i < c->channel_count; i++) {
        const GltfModelChannel *ch = &m->channels[c->first_channel + i];
        if (ch->joint == joint && ch->target == GLTF_TARGET_TRANSLATION) return ch;
    }
    return NULL;
}

bool gltf_clip_translation(const GltfModel *m, int clip, int joint, float time, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    if (clip < 0 || clip >= m->clip_count || joint < 0 || joint >= m->joint_count) return false;
    const GltfModelChannel *ch = translation_channel(m, clip, joint);
    if (ch != NULL) gltf_pose_sample(ch, time, out);   /* clamped to its keys */
    else SDL_memcpy(out, m->joints[joint].translation, 3 * sizeof *out);
    return true;
}

Vec3 gltf_clip_travel(const GltfModel *m, int clip, int joint, float from, float to, int loops)
{
    float a[3], b[3];
    if (!gltf_clip_translation(m, clip, joint, from, a) || !gltf_clip_translation(m, clip, joint, to, b)) return vec3(0, 0, 0);
    Vec3 travel = vec3(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
    if (loops != 0) {
        float start[3], end[3];
        (void)gltf_clip_translation(m, clip, joint, 0.0f, start);
        (void)gltf_clip_translation(m, clip, joint, m->clips[clip].duration, end);
        const Vec3 turn = vec3(end[0] - start[0], end[1] - start[1], end[2] - start[2]);
        travel = vec3_add(travel, vec3_scale(turn, (float)loops));
    }
    return travel;
}
