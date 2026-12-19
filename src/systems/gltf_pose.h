/* =============================================================================
 * systems/gltf_pose.h: posing a glTF model's skeleton from its clips
 *
 * A POSE is each joint's translation, rotation (a unit quaternion) and
 * scale relative to its parent, and the model's morph target WEIGHTS: what
 * a glTF clip animates. This header
 * makes poses from a model's clips (systems/gltf_read.h), blends two, and
 * turns a pose into what drawing and attaching need:
 *   - each joint's WORLD matrix, in the model's own space (a hand, a
 *     muzzle: gltf_matrix_point places a point held in it);
 *   - each joint's SKINNING matrix: its world matrix times its inverse bind
 *     matrix, which takes a vertex of the mesh as bound to where that joint
 *     carries it now (3 rows of 4: render3d/depth3d_gltf.h puts them in the
 *     lit pass's frame, where the GPU skins the vertices).
 *
 * PURE AND DETERMINISTIC: a pose is a function of the model, the clip, the
 * time and the blend alone (no clock, no state, nothing allocated), so the
 * World of a game may hold the times and the tests check poses at known
 * times. Sampling, glTF's rules:
 *   - a time before a channel's first key takes the first key, after its
 *     last the last (clamped); a LOOPED clip's time wraps by its duration;
 *   - LINEAR: translation and scale straight between two keys, rotation by
 *     the shorter way round (slerp; the second key negated when the two are
 *     more than half a turn apart, as q and -q are the same turn);
 *   - STEP: each key held until the next;
 *   - CUBIC SPLINE: the Hermite curve through the two values, the tangents
 *     scaled by the time between the keys (a rotation made unit after).
 * A joint no channel of the clip moves keeps its rest pose; with no weights
 * channel the weights keep their rest (the file's defaults). The weights
 * are numbers, not turns: linear, step and cubic spline as a translation's,
 * never clamped (glTF allows weights below 0 and above 1).
 *
 * WHICH WEIGHTS A POSE SETS. 'weights_set' has bit t set when a clip's
 * channel moved weight t: the layers (systems/gltf_layers.h) lay a pose's
 * weights over another's only where it sets them, so a walk that moves no
 * weight leaves a face's talk as it is.
 *
 * THE WORLD MATRIX of joint j: world(parent) x above_j x T_j R_j S_j, the
 * parents worked out first (the model's joints are in that order);
 * above_j is the transform of the nodes between the joint and its parent
 * that are not joints (gltf_read.h).
 *
 * MATRICES: a GltfMatrix is 4 x 4, column after column (glTF's order). A
 * GltfSkinMatrix is the top three ROWS of one, four numbers each (the
 * layout of render3d/skin3d.h's Skin3Matrix and of the GPU's rows).
 *
 * OWNERSHIP: every struct is the caller's value (a GltfPose is about 5.4 KB:
 * a static or a field, not the stack of a deep call); the model is only
 * read. Depends on core/math.h and render3d/math3d.h (Vec3) alone.
 *
 * Example (from labs/game/lab_gltf.c: two clips crossfaded, then put in the frame):
 *     static GltfPose pose;
 *     gltf_pose_crossfade(&pose, &g_bar_file, s->clip_from, s->time_from, s->clip, s->time, fade);
 *     const Uint32 posed = depth3_gltf_put_pose(d, &g_bar_file, &pose);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/math3d.h"
#include "systems/gltf_read.h"

/* A joint's place relative to its parent, for every joint of a model, and
 * the model's morph target weights. A value. */
typedef struct GltfPose {
    int    count;                                  /* the model's joint_count */
    float  translation[GLTF_MODEL_MAX_JOINTS][3];
    float  rotation[GLTF_MODEL_MAX_JOINTS][4];     /* unit quaternions: x, y, z, w */
    float  scale[GLTF_MODEL_MAX_JOINTS][3];
    int    weight_count;                           /* the model's target_count */
    float  weights[GLTF_MODEL_MAX_TARGETS];        /* each target's weight (render3d/depth3d_gltf.h draws with them) */
    Uint64 weights_set;                            /* bit t: a clip's channel set weight t (see above) */
} GltfPose;

/* A 4 x 4 matrix, column after column: m[column * 4 + row]. A value. */
typedef struct GltfMatrix {
    float m[16];
} GltfMatrix;

/* The top three rows of a 4 x 4 matrix, row after row: m[row * 4 + column]
 * (the last row of an affine matrix is always 0 0 0 1). A value: 48 bytes. */
typedef struct GltfSkinMatrix {
    float m[12];
} GltfSkinMatrix;

/* The rest pose of 'm' into 'out' (its joints' own translations, rotations
 * and scales; its default weights, none of them set). */
void gltf_pose_rest(GltfPose *out, const GltfModel *m);

/* Clip 'clip' of 'm' at 'time' seconds into 'out': the rest pose, then
 * each of the clip's channels sampled ('loop': the time wraps by the
 * clip's duration; otherwise it is clamped to the clip). A clip that is not
 * there (-1 or past the count): the rest pose. */
void gltf_pose_clip(GltfPose *out, const GltfModel *m, int clip, float time, bool loop);

/* 'out' = 'a' blended towards 'b' by 't' (0: a, 1: b; clamped), joint by
 * joint: translations and scales straight, rotations by the shorter way
 * round (slerp); the weights straight, set where either sets them. 'out'
 * may be 'a' or 'b'. The counts are the smaller of theirs. */
void gltf_pose_blend(const GltfPose *a, const GltfPose *b, float t, GltfPose *out);

/* A CROSSFADE: clip 'from' at 'from_time' blended into clip 'to' at
 * 'to_time' by 'fade' (0: all 'from', 1: all 'to'), both looped. Uses a
 * second pose on the stack (about 5 KB). */
void gltf_pose_crossfade(GltfPose *out, const GltfModel *m, int from, float from_time, int to, float to_time, float fade);

/* Each joint's world matrix for 'pose' of 'm' into 'out' (room for at
 * least 'room'). Returns how many were written: the model's joint count, or
 * 0 (nothing written) when 'room' is too small or the pose is not the
 * model's. */
int gltf_pose_world(const GltfModel *m, const GltfPose *pose, GltfMatrix *out, int room);

/* Each joint's skinning matrix (world x inverse bind) from the world
 * matrices 'world' (gltf_pose_world's) into 'out' (room for 'room').
 * Returns how many: the model's joint count, or 0 when 'room' is too small. */
int gltf_pose_skin(const GltfModel *m, const GltfMatrix *world, GltfSkinMatrix *out, int room);

/* The point 'p' moved by 'm'. */
Vec3 gltf_matrix_point(const GltfMatrix *m, Vec3 p);

/* The direction 'v' turned by 'm' (its scale kept; no move). */
Vec3 gltf_matrix_dir(const GltfMatrix *m, Vec3 v);

/* Channel 'c' sampled at 'time' (clamped to its keys) into 'out': 3
 * numbers, 4 for a rotation (made unit), c->width for the weights. The
 * arithmetic gltf_pose_clip uses for each channel. */
void gltf_pose_sample(const GltfModelChannel *c, float time, float *out);

/* ---- Quaternions: what the poses, the layers (systems/gltf_layers.h) and
 * the IK (systems/gltf_ik.h) share. Each is four floats x, y, z, w, a
 * unit length for a turn; 'out' may be an input. ---------------------------- */

/* out = a b: the turn b, then the turn a (as matrices multiply). */
void gltf_quat_mul(const float *a, const float *b, float *out);

/* out = a share 'u' (0..1) of the way from 'a' to 'b', the shorter way
 * round (slerp; a straight blend made unit when the two are nearly the
 * same, where slerp's division loses its digits). */
void gltf_quat_slerp(const float *a, const float *b, float u, float *out);

/* out = the shortest turn taking direction 'from' to direction 'to' (any
 * lengths above 0). Opposite directions: half a turn about an axis square
 * to them (a fixed choice, so a replay repeats). A zero direction: no turn. */
void gltf_quat_between(Vec3 from, Vec3 to, float *out);

/* out = the turn of the matrix 'm' (its upper 3 x 3 with each column made
 * length 1: a scale taken off; a shear is not undone). */
void gltf_quat_of_matrix(const GltfMatrix *m, float *out);

/* The direction 'v' turned by 'q'. */
Vec3 gltf_quat_rotate(const float *q, Vec3 v);
