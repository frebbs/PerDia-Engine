/* =============================================================================
 * systems/gltf_anim.h: a glTF figure's animation beyond clips: layers,
 * masks, IK, aiming and root motion, by the fixed tick
 *
 * WHAT IT IS. systems/gltf_pose.h poses a skeleton from one clip, or two
 * crossfaded. A figure in a game does more at once: its legs walk (or
 * run, or something between, by its speed) while its upper body aims;
 * its feet land on steps the clip never saw; its hands hold a weapon; its
 * body moves through the world as far as its steps carry it, so its feet
 * do not slide. This header puts that together from the pure pieces of
 * systems/gltf_layers.h (layers and masks) and systems/gltf_ik.h (two-bone
 * IK and aiming), in two parts:
 *
 *   - a GltfAnimRig: the SET-UP, made once per model when it is read, from
 *     joint NAMES in the file: its masks (gltf_anim_rig_mask: a branch of
 *     the skeleton), its limbs (gltf_anim_rig_chain: three joints), its
 *     aiming joints (gltf_anim_rig_aim), its ROOT (gltf_anim_rig_root:
 *     the joint whose travel is the figure's root motion) and the MORPH
 *     TARGETS the game drives itself (gltf_anim_rig_morph: by the target's
 *     name in the file). Read only after.
 *   - a GltfAnim: the STATE, a small value (about 500 bytes) that belongs
 *     in a game's World: its layers (each a clip, or two clips mixed by a
 *     parameter, how far through them, a weight that fades), its limbs'
 *     and aims' goals (a target, a pole, a weight that fades) and its
 *     morph targets' weights (each fading towards a goal: a blink, a wound
 *     that swells). The game sets the fields it wants (they are named for
 *     it); the engine moves them on by time.
 *
 * EACH FIXED TICK the World calls gltf_anim_step: every layer's PHASE
 * moves on (0 to 1 through its clip: a layer mixing two clips walks both
 * in step, by a length mixed between theirs, so a walk and a run of the
 * same steps stay in step whatever the mix); every weight moves towards
 * its goal; and the ROOT MOTION of that tick comes back, a Vec3 in the
 * model's space: how far the root joint's clips carried it, mixed and
 * weighted as the layers are. Each tick's travel is a DIFFERENCE of two
 * samples of the clip (gltf_clip_travel), so the ticks of a whole turn of
 * a clip add up to the clip's own travel, and the figure moves exactly as
 * far as its feet do. The game turns the delta by its copy's facing and
 * adds it to its place.
 *
 * TO DRAW (or to read where a hand is), gltf_anim_pose makes the pose:
 *   1. the rest pose;
 *   2. the layers in order, each its clip(s) at its phase, laid over what is
 *      there by its weight and its mask (override or additive: layer 0 is
 *      usually the base, weight 1, no mask); the root joint's travel along
 *      x and z is TAKEN OUT of every clip as sampled (held where the clip
 *      starts: the game moves the copy instead), its height kept (the bob
 *      of a step stays in the pose); the morph WEIGHTS a layer's clips move
 *      are laid over by its weight alone (systems/gltf_layers.h: a mask
 *      weighs joints, not weights), starting from the file's defaults;
 *   2b. the game's own morph weights ADDED to what the layers give
 *      (decided 2026-12-19: added, so a clip's talking mouth and the
 *      game's swelling wound show together; a game that wants its value
 *      alone plays no clip that moves that target);
 *   3. the aims, in order (a spine turned towards a target);
 *   4. the limbs, in order (feet onto the ground, hands onto a grip placed
 *      on the aimed spine).
 * Drawing between two ticks: gltf_anim_lerp makes the state at the moment
 * drawn from the World's last two (phases the short way round a loop,
 * weights, targets), and gltf_anim_pose poses that, as the engine draws
 * everything else interpolated.
 *
 * WHAT IT DOES NOT DO (on purpose, for now): root motion is a translation
 * alone (a clip's turn is not taken out, a game turns its figure itself);
 * additive layers carry no root motion; a layer's clips loop or clamp as a
 * whole, with no events at given times.
 *
 * LIMITS: GLTF_ANIM_MAX_LAYERS layers, GLTF_ANIM_MAX_MASKS masks,
 * GLTF_ANIM_MAX_CHAINS limbs, GLTF_ANIM_MAX_AIMS aims and
 * GLTF_ANIM_MAX_MORPHS morph targets driven by the game a figure (clips
 * drive all of a model's targets); fixed arrays, nothing allocated, ever.
 *
 * PURE AND DETERMINISTIC: every function is a function of its arguments;
 * the scratch (GltfAnimWork, about 23 KB) is the caller's, a static or a
 * field, one per thread that poses. A replay repeats, headless too.
 *
 * OWNERSHIP: the rig, the state and the work are the caller's values; the
 * model is only read, and must be the one the rig was made from.
 *
 * Example (from labs/game/lab_anim.c: a figure that walks or runs by its speed, aims, and plants its feet):
 *     gltf_anim_rig_init(&g_rig, &g_file);
 *     g_upper = gltf_anim_rig_mask(&g_rig, &g_file, "arm_l", 1.0f);
 *     ...
 *     // each fixed tick, in the World:
 *     s->anim.layer[0].mix = s->run * s->run * (3.0f - 2.0f * s->run);   // eased
 *     ...
 *     const Vec3 moved = gltf_anim_step(&s->anim, &g_rig, &g_file, t->dt);
 *     ...
 *     // to draw, between the last two ticks:
 *     gltf_anim_lerp(&s->prev_anim, &s->anim, alpha, &now);
 *     ...
 *     gltf_anim_pose(&now, &g_rig, &g_file, &g_draw_work, &pose);
 *     ...
 *     depth3_gltf_draw_posed(d, &g_figure, &in, depth3_gltf_put_pose(d, &g_file, &pose), pose.weights);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"
#include "systems/gltf_pose.h"

enum {
    GLTF_ANIM_MAX_LAYERS = 4,   /* layers a figure: a base, an upper body, two more (a crossfade's, an additive's) */
    GLTF_ANIM_MAX_MASKS  = 4,
    GLTF_ANIM_MAX_CHAINS = 4,   /* limbs: two feet and two hands */
    GLTF_ANIM_MAX_AIMS   = 2,   /* a spine and a head */
    GLTF_ANIM_MAX_MORPHS = 8,   /* morph targets the game drives: two blinks, a wound or two, ... */
};

/* A limb of the rig: three joints, root to end, and whether its end keeps
 * its turn in the world (a foot level) or rides on its bones (a hand). */
typedef struct GltfAnimChain {
    int  joint[3];
    bool keep_end;
} GltfAnimChain;

/* An aiming joint of the rig: the direction of its own that points at the
 * target, and the most it turns (radians; 0: no limit). */
typedef struct GltfAnimAim {
    int   joint;
    Vec3  axis;
    float limit;
} GltfAnimAim;

/* A figure's set-up, made once per model. Its fields are its own after the
 * gltf_anim_rig_ calls: read, change nothing. A value (about 2.2 KB). */
typedef struct GltfAnimRig {
    int           joint_count;                  /* the model's */
    int           root;                         /* the root motion's joint, or -1: none */
    int           mask_count, chain_count, aim_count, morph_count;
    float         mask[GLTF_ANIM_MAX_MASKS][GLTF_MODEL_MAX_JOINTS];   /* 0..1 a joint */
    GltfAnimChain chain[GLTF_ANIM_MAX_CHAINS];
    GltfAnimAim   aim[GLTF_ANIM_MAX_AIMS];
    int           morph[GLTF_ANIM_MAX_MORPHS];  /* the model's target each of the game's weights moves */
} GltfAnimRig;

/* One layer of the state. The GAME'S to set (between ticks), except
 * 'phase' and 'weight', which gltf_anim_step moves on (the game may set
 * them too: a held pose chosen by a number, a layer cut in at once). */
typedef struct GltfAnimLayer {
    int   clip;       /* the clip it plays (-1: the layer is off) */
    int   clip_b;     /* a second clip mixed with it by 'mix' in step (-1: none) */
    float mix;        /* 0: 'clip' alone .. 1: 'clip_b' alone (walk to run by speed) */
    float phase;      /* 0..1 through the clip(s) */
    float speed;      /* how fast the phase moves: 1 as made, 0 held (the game sets 'phase'), below 0 backwards */
    bool  loop;       /* past the end: round again (else it stops at the end, or the start going back) */
    bool  additive;   /* added relative to its clips' first key (else laid over: override) */
    int   mask;       /* the rig's mask it takes, or -1: every joint */
    float weight;     /* 0..1: how much of it shows now */
    float goal;       /* the weight it fades towards ... */
    float fade;       /* ... over this many seconds for the whole 0..1 (0: at once) */
} GltfAnimLayer;

/* A limb's or an aim's goal. The game's to set, except 'weight', which
 * gltf_anim_step moves towards 'goal'. */
typedef struct GltfAnimGoal {
    Vec3  target;     /* where the end goes, or the aim points: the MODEL'S space */
    Vec3  pole;       /* a limb's bend direction, the model's space (unused by an aim) */
    float weight;     /* 0..1 */
    float goal;
    float fade;       /* seconds for the whole 0..1 (0: at once) */
} GltfAnimGoal;

/* A morph target's weight the game drives. The game's to set, except
 * 'weight', which gltf_anim_step moves towards 'goal' (the game may set it
 * too: a wound at once). Not clamped: a weight may go below 0 or past 1. */
typedef struct GltfAnimMorph {
    float weight;     /* added to the target's weight from the clips */
    float goal;
    float fade;       /* seconds a whole 0..1 takes (0: at once) */
} GltfAnimMorph;

/* A figure's animation state: a value for a game's World (copy it to keep
 * last tick's; compare it in a replay). */
typedef struct GltfAnim {
    GltfAnimLayer layer[GLTF_ANIM_MAX_LAYERS];
    GltfAnimGoal  chain[GLTF_ANIM_MAX_CHAINS];   /* chain i is the rig's chain i */
    GltfAnimGoal  aim[GLTF_ANIM_MAX_AIMS];
    GltfAnimMorph morph[GLTF_ANIM_MAX_MORPHS];   /* morph i is the rig's morph i */
} GltfAnim;

/* The scratch gltf_anim_pose works in: the caller's (about 23 KB: a static
 * or a field, one a thread that poses), its contents meaningless between calls. */
typedef struct GltfAnimWork {
    GltfPose   a, b, ref;
    GltfMatrix world[GLTF_MODEL_MAX_JOINTS];
} GltfAnimWork;

/* ---- The rig: once per model ------------------------------------------------ */

/* 'rig' (out) for model 'm': no masks, limbs or aims, no root. */
void gltf_anim_rig_init(GltfAnimRig *rig, const GltfModel *m);

/* A new mask: the joint named 'joint' and every joint below it at 'weight',
 * the rest at 0. Returns its number (for GltfAnimLayer.mask), or -1 (logged):
 * no joint of that name, or the masks are full. */
int gltf_anim_rig_mask(GltfAnimRig *rig, const GltfModel *m, const char *joint, float weight);

/* Mask 'mask' with the joint named 'joint' and every joint below it set to
 * 'weight' (an arm added to an upper body; a seam feathered). False
 * (logged): no such mask or joint. */
bool gltf_anim_rig_mask_add(GltfAnimRig *rig, const GltfModel *m, int mask, const char *joint, float weight);

/* A new limb of the joints named 'root', 'middle' and 'end' (each below the
 * one before). Returns its number (for GltfAnim.chain), or -1 (logged): a
 * name not found, joints not in a line, or the limbs are full. */
int gltf_anim_rig_chain(GltfAnimRig *rig, const GltfModel *m, const char *root, const char *middle, const char *end,
                        bool keep_end);

/* A new aiming joint named 'joint', its own direction 'axis' turned at
 * the target, at most 'limit' radians (0: no limit). Returns its number
 * (for GltfAnim.aim), or -1 (logged). */
int gltf_anim_rig_aim(GltfAnimRig *rig, const GltfModel *m, const char *joint, Vec3 axis, float limit);

/* The joint named 'joint' is the root motion's (NULL: none). False (logged,
 * no root) when there is no such joint. */
bool gltf_anim_rig_root(GltfAnimRig *rig, const GltfModel *m, const char *joint);

/* A morph target the game drives: the one named 'target' in the file
 * (gltf_model_target). Returns its number (for GltfAnim.morph), or -1
 * (logged): no target of that name, or the game's weights are full. */
int gltf_anim_rig_morph(GltfAnimRig *rig, const GltfModel *m, const char *target);

/* ---- The state: each tick, and to draw ---------------------------------------- */

/* 'a' (out) with every layer off (clip -1, speed 1, weight 0), every goal and every morph weight at 0. */
void gltf_anim_init(GltfAnim *a);

/* Layer 'layer' set to play clip 'clip' from its start ('loop' or once),
 * with no second clip, every joint, override, its weight fading to 1 over
 * 'fade' seconds from where it is. Out of range: nothing. */
void gltf_anim_play(GltfAnim *a, int layer, int clip, bool loop, float fade);

/* One fixed tick of 'dt' seconds: every layer's phase moved on, every
 * weight (a layer's, a goal's, a morph's) moved towards its goal. Returns the ROOT MOTION of the tick (the
 * model's space, x and z; y 0): each override layer's travel of the root,
 * its two clips' mixed, laid over the one before by its weight times its
 * mask's at the root, as the poses are (the weights as they were when the
 * tick began). Zero with no root. */
Vec3 gltf_anim_step(GltfAnim *a, const GltfAnimRig *rig, const GltfModel *m, float dt);

/* The pose of state 'a' into 'out' (the header's four steps), using the
 * scratch 'w'. */
void gltf_anim_pose(const GltfAnim *a, const GltfAnimRig *rig, const GltfModel *m, GltfAnimWork *w, GltfPose *out);

/* The state between 'prev' (last tick's) and 'now' at 'alpha' (0..1) into
 * 'out' (may be either): each layer's phase the short way (round a looped
 * clip's end), its mix and weight straight; each goal's target, pole and
 * weight straight; each morph's weight straight. A layer whose clip changed
 * between the two takes 'now''s alone. */
void gltf_anim_lerp(const GltfAnim *prev, const GltfAnim *now, float alpha, GltfAnim *out);
