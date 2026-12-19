/* =============================================================================
 * systems/gltf_anim.c: layers, IK, aiming and root motion by the tick (see gltf_anim.h)
 *
 * A LAYER'S PHASE p runs 0..1 through its clip(s). With two clips of
 * lengths da and db mixed by m, one turn lasts d = da + (db - da) m
 * seconds, so a tick of dt moves the phase on by dt x speed / d, and each
 * clip is sampled at p x its own length: the two stay in step (the left
 * foot lands at the same phase in both) whatever their lengths.
 *
 * ROOT MOTION. A tick takes the phase from p0 to p1, passing the end of a
 * looped clip 'loops' times (p1 = p0 + step, loops = floor(p1), p1 minus
 * it). The root's travel in a clip of length d is then
 * gltf_clip_travel(p0 d, p1 d, loops): two samples and whole turns, never
 * a speed times dt, so the ticks' travels add up to the clip's exactly (as
 * far as floats add). The pose holds the root's x and z where its clip
 * starts (sample_clip), so what the copy is moved by is what the pose no
 * longer does: the feet stay put in the world.
 * ============================================================================= */

#include "systems/gltf_anim.h"

#include <SDL3/SDL.h>
#include "systems/gltf_ik.h"
#include "systems/gltf_layers.h"

/* ---- The rig ------------------------------------------------------------------------ */

void gltf_anim_rig_init(GltfAnimRig *rig, const GltfModel *m)
{
    SDL_memset(rig, 0, sizeof *rig);
    rig->joint_count = m->joint_count;
    rig->root = -1;
}

/* The joint named 'name', or -1 (logged as 'what'). */
static int joint_named(const GltfModel *m, const char *name, const char *what)
{
    const int j = name != NULL ? gltf_model_joint(m, name) : -1;
    if (j < 0) SDL_Log("gltf_anim: %s: no joint named \"%s\"", what, name != NULL ? name : "(none)");
    return j;
}

int gltf_anim_rig_mask(GltfAnimRig *rig, const GltfModel *m, const char *joint, float weight)
{
    if (rig->mask_count >= GLTF_ANIM_MAX_MASKS) {
        SDL_Log("gltf_anim: a figure has at most %d masks", (int)GLTF_ANIM_MAX_MASKS);
        return -1;
    }
    const int j = joint_named(m, joint, "a mask");
    if (j < 0) return -1;
    float *mask = rig->mask[rig->mask_count];
    gltf_mask_fill(mask, m, 0.0f);
    (void)gltf_mask_branch(mask, m, j, weight);
    return rig->mask_count++;
}

bool gltf_anim_rig_mask_add(GltfAnimRig *rig, const GltfModel *m, int mask, const char *joint, float weight)
{
    const int j = joint_named(m, joint, "a mask's branch");
    if (mask < 0 || mask >= rig->mask_count || j < 0) {
        if (j >= 0) SDL_Log("gltf_anim: no mask %d", mask);
        return false;
    }
    return gltf_mask_branch(rig->mask[mask], m, j, weight);
}

int gltf_anim_rig_chain(GltfAnimRig *rig, const GltfModel *m, const char *root, const char *middle, const char *end,
                        bool keep_end)
{
    if (rig->chain_count >= GLTF_ANIM_MAX_CHAINS) {
        SDL_Log("gltf_anim: a figure has at most %d limbs", (int)GLTF_ANIM_MAX_CHAINS);
        return -1;
    }
    GltfAnimChain c = { { joint_named(m, root, "a limb"), joint_named(m, middle, "a limb"), joint_named(m, end, "a limb") },
                        keep_end };
    for (int k = 0; k < 3; k++) {
        if (c.joint[k] < 0) return -1;
    }
    for (int k = 1; k < 3; k++) {   /* each below the one before */
        int j = c.joint[k];
        while (j >= 0 && j != c.joint[k - 1]) j = m->joints[j].parent;
        if (j < 0 || c.joint[k] == c.joint[k - 1]) {
            SDL_Log("gltf_anim: a limb's joints %s, %s, %s are not in a line", root, middle, end);
            return -1;
        }
    }
    rig->chain[rig->chain_count] = c;
    return rig->chain_count++;
}

int gltf_anim_rig_aim(GltfAnimRig *rig, const GltfModel *m, const char *joint, Vec3 axis, float limit)
{
    if (rig->aim_count >= GLTF_ANIM_MAX_AIMS) {
        SDL_Log("gltf_anim: a figure has at most %d aims", (int)GLTF_ANIM_MAX_AIMS);
        return -1;
    }
    const int j = joint_named(m, joint, "an aim");
    if (j < 0) return -1;
    rig->aim[rig->aim_count] = (GltfAnimAim){ j, axis, SDL_max(limit, 0.0f) };
    return rig->aim_count++;
}

bool gltf_anim_rig_root(GltfAnimRig *rig, const GltfModel *m, const char *joint)
{
    rig->root = joint != NULL ? joint_named(m, joint, "the root") : -1;
    return joint == NULL || rig->root >= 0;
}

int gltf_anim_rig_morph(GltfAnimRig *rig, const GltfModel *m, const char *target)
{
    if (rig->morph_count >= GLTF_ANIM_MAX_MORPHS) {
        SDL_Log("gltf_anim: a figure has at most %d morph weights of the game's", (int)GLTF_ANIM_MAX_MORPHS);
        return -1;
    }
    const int t = gltf_model_target(m, target);
    if (t < 0) {
        SDL_Log("gltf_anim: no morph target named \"%s\"", target != NULL ? target : "(none)");
        return -1;
    }
    rig->morph[rig->morph_count] = t;
    return rig->morph_count++;
}

/* ---- The state ----------------------------------------------------------------------- */

void gltf_anim_init(GltfAnim *a)
{
    SDL_memset(a, 0, sizeof *a);
    for (int i = 0; i < GLTF_ANIM_MAX_LAYERS; i++) {
        a->layer[i].clip = a->layer[i].clip_b = a->layer[i].mask = -1;
        a->layer[i].speed = 1.0f;
    }
}

void gltf_anim_play(GltfAnim *a, int layer, int clip, bool loop, float fade)
{
    if (layer < 0 || layer >= GLTF_ANIM_MAX_LAYERS) return;
    GltfAnimLayer *l = &a->layer[layer];
    const float weight = l->clip >= 0 ? l->weight : 0.0f;   /* a layer that was off fades in from nothing */
    *l = (GltfAnimLayer){ .clip = clip, .clip_b = -1, .speed = 1.0f, .loop = loop, .mask = -1,
                          .weight = weight, .goal = 1.0f, .fade = fade };
}

static bool has_clip(const GltfModel *m, int clip)
{
    return clip >= 0 && clip < m->clip_count;
}

static float clip_length(const GltfModel *m, int clip)
{
    return has_clip(m, clip) ? m->clips[clip].duration : 0.0f;
}

/* The mix actually used: 0 with no second clip. */
static float layer_mix(const GltfModel *m, const GltfAnimLayer *l)
{
    return has_clip(m, l->clip_b) ? SDL_clamp(l->mix, 0.0f, 1.0f) : 0.0f;
}

/* 'value' moved towards 'goal' by dt over a fade of 'fade' seconds for 0..1. */
static float fade_towards(float value, float goal, float fade, float dt)
{
    if (fade <= 0.0f) return goal;
    const float step = dt / fade;
    return value < goal ? SDL_min(value + step, goal) : SDL_max(value - step, goal);
}

/* The root's travel in layer 'l' as its phase goes from p0 to p1 past 'loops' ends: its clips' mixed, y left out. */
static Vec3 layer_travel(const GltfModel *m, int root, const GltfAnimLayer *l, float p0, float p1, int loops)
{
    const float da = clip_length(m, l->clip);
    Vec3 t = gltf_clip_travel(m, l->clip, root, p0 * da, p1 * da, loops);
    const float mix = layer_mix(m, l);
    if (mix > 0.0f) {
        const float db = clip_length(m, l->clip_b);
        t = vec3_lerp(t, gltf_clip_travel(m, l->clip_b, root, p0 * db, p1 * db, loops), mix);
    }
    return vec3(t.x, 0.0f, t.z);
}

/* Layer 'l' one tick on: its phase (out: from and to, and the ends passed). */
static void advance(const GltfModel *m, GltfAnimLayer *l, float dt, float *p0, float *p1, int *loops)
{
    const float da = clip_length(m, l->clip), length = da + (clip_length(m, l->clip_b) - da) * layer_mix(m, l);
    *p0 = l->phase;
    *p1 = l->phase + (length > 0.0f ? dt * l->speed / length : 0.0f);
    *loops = 0;
    if (l->loop) {
        const float turns = SDL_floorf(*p1);
        *loops = (int)turns;
        *p1 -= turns;
    } else {
        *p1 = SDL_clamp(*p1, 0.0f, 1.0f);
    }
    l->phase = *p1;
}

Vec3 gltf_anim_step(GltfAnim *a, const GltfAnimRig *rig, const GltfModel *m, float dt)
{
    Vec3 moved = vec3(0.0f, 0.0f, 0.0f);
    const int root = rig->root >= 0 && rig->root < m->joint_count ? rig->root : -1;
    for (int i = 0; i < GLTF_ANIM_MAX_LAYERS; i++) {
        GltfAnimLayer *l = &a->layer[i];
        if (!has_clip(m, l->clip)) continue;
        float p0, p1;
        int loops;
        advance(m, l, dt, &p0, &p1, &loops);
        if (root >= 0 && !l->additive && l->weight > 0.0f) {   /* laid over what came before, as the pose is */
            const float at_root = l->mask >= 0 && l->mask < rig->mask_count ? rig->mask[l->mask][root] : 1.0f;
            const float u = SDL_clamp(l->weight * at_root, 0.0f, 1.0f);
            moved = vec3_lerp(moved, layer_travel(m, root, l, p0, p1, loops), u);
        }
        l->weight = fade_towards(l->weight, SDL_clamp(l->goal, 0.0f, 1.0f), l->fade, dt);
    }
    for (int i = 0; i < GLTF_ANIM_MAX_CHAINS; i++) {
        a->chain[i].weight = fade_towards(a->chain[i].weight, SDL_clamp(a->chain[i].goal, 0.0f, 1.0f), a->chain[i].fade, dt);
    }
    for (int i = 0; i < GLTF_ANIM_MAX_AIMS; i++) {
        a->aim[i].weight = fade_towards(a->aim[i].weight, SDL_clamp(a->aim[i].goal, 0.0f, 1.0f), a->aim[i].fade, dt);
    }
    for (int i = 0; i < GLTF_ANIM_MAX_MORPHS; i++) {   /* not clamped: a morph's weight may pass 0..1 */
        a->morph[i].weight = fade_towards(a->morph[i].weight, a->morph[i].goal, a->morph[i].fade, dt);
    }
    return moved;
}

/* ---- The pose -------------------------------------------------------------------------- */

/* Clip 'clip' at 'phase' into 'out', the root's x and z held where the clip starts. */
static void sample_clip(const GltfModel *m, const GltfAnimRig *rig, int clip, float phase, GltfPose *out)
{
    gltf_pose_clip(out, m, clip, phase * clip_length(m, clip), false);
    float start[3];
    if (rig->root >= 0 && rig->root < out->count && gltf_clip_translation(m, clip, rig->root, 0.0f, start)) {
        out->translation[rig->root][0] = start[0];
        out->translation[rig->root][2] = start[2];
    }
}

/* Layer 'l' at 'phase' into 'out': its clip, or its two mixed ('spare': scratch). */
static void sample(const GltfModel *m, const GltfAnimRig *rig, const GltfAnimLayer *l, float phase, GltfPose *out,
                   GltfPose *spare)
{
    sample_clip(m, rig, l->clip, phase, out);
    const float mix = layer_mix(m, l);
    if (mix <= 0.0f) return;
    sample_clip(m, rig, l->clip_b, phase, spare);
    gltf_pose_blend(out, spare, mix, out);
}

void gltf_anim_pose(const GltfAnim *a, const GltfAnimRig *rig, const GltfModel *m, GltfAnimWork *w, GltfPose *out)
{
    gltf_pose_rest(out, m);
    for (int i = 0; i < GLTF_ANIM_MAX_LAYERS; i++) {
        const GltfAnimLayer *l = &a->layer[i];
        if (!has_clip(m, l->clip) || l->weight <= 0.0f) continue;
        const float *mask = l->mask >= 0 && l->mask < rig->mask_count ? rig->mask[l->mask] : NULL;
        sample(m, rig, l, l->phase, &w->a, &w->b);
        if (l->additive) {
            sample(m, rig, l, 0.0f, &w->ref, &w->b);   /* its reference: its own first key */
            gltf_pose_add(out, &w->a, &w->ref, mask, l->weight);
        } else {
            gltf_pose_layer(out, &w->a, mask, l->weight);
        }
    }
    for (int i = 0; i < rig->morph_count; i++) {   /* the game's weights, added (the header's step 2b) */
        const int t = rig->morph[i];
        if (t >= 0 && t < out->weight_count) out->weights[t] += a->morph[i].weight;
    }
    for (int i = 0; i < rig->aim_count; i++) {
        const GltfAnimAim *aim = &rig->aim[i];
        const GltfAnimGoal *g = &a->aim[i];
        if (g->weight > 0.0f) (void)gltf_ik_aim(out, m, aim->joint, aim->axis, g->target, aim->limit, g->weight, w->world);
    }
    for (int i = 0; i < rig->chain_count; i++) {
        const GltfAnimChain *c = &rig->chain[i];
        const GltfAnimGoal *g = &a->chain[i];
        if (g->weight > 0.0f) (void)gltf_ik_two_bone(out, m, c->joint, g->target, g->pole, g->weight, c->keep_end, w->world);
    }
}

/* ---- Between two ticks ------------------------------------------------------------------- */

static GltfAnimGoal goal_lerp(const GltfAnimGoal *a, const GltfAnimGoal *b, float t)
{
    GltfAnimGoal g = *b;
    g.target = vec3_lerp(a->target, b->target, t);
    g.pole = vec3_lerp(a->pole, b->pole, t);
    g.weight = lerpf(a->weight, b->weight, t);
    return g;
}

void gltf_anim_lerp(const GltfAnim *prev, const GltfAnim *now, float alpha, GltfAnim *out)
{
    const float t = SDL_clamp(alpha, 0.0f, 1.0f);
    GltfAnim r = *now;   /* built apart: 'out' may be 'prev' or 'now' */
    for (int i = 0; i < GLTF_ANIM_MAX_LAYERS; i++) {
        const GltfAnimLayer *a = &prev->layer[i], *b = &now->layer[i];
        if (a->clip != b->clip || a->clip_b != b->clip_b) continue;   /* a new clip: now's alone */
        GltfAnimLayer *l = &r.layer[i];
        float step = b->phase - a->phase;
        if (b->loop && step > 0.5f) step -= 1.0f;    /* round the end backwards */
        if (b->loop && step < -0.5f) step += 1.0f;   /* round the end forwards */
        l->phase = a->phase + step * t;
        if (b->loop) l->phase -= SDL_floorf(l->phase);
        l->mix = lerpf(a->mix, b->mix, t);
        l->weight = lerpf(a->weight, b->weight, t);
    }
    for (int i = 0; i < GLTF_ANIM_MAX_CHAINS; i++) r.chain[i] = goal_lerp(&prev->chain[i], &now->chain[i], t);
    for (int i = 0; i < GLTF_ANIM_MAX_AIMS; i++) r.aim[i] = goal_lerp(&prev->aim[i], &now->aim[i], t);
    for (int i = 0; i < GLTF_ANIM_MAX_MORPHS; i++) r.morph[i].weight = lerpf(prev->morph[i].weight, now->morph[i].weight, t);
    *out = r;
}
