/* =============================================================================
 * systems/gltf_read.h: reading a model from a glTF 2.0 file (.glb or .gltf)
 *
 * glTF is the open format modelling programs (Blender and the rest) and
 * model generators write. This header reads one into plain arrays: a
 * GltfModel, the CPU's copy of what the file holds that a game draws and
 * animates. Nothing here draws or touches the GPU: the lit pass turns a
 * GltfModel into its own models and materials (render3d/depth3d_gltf.h),
 * and its skeleton and clips are posed by systems/gltf_pose.h. The two
 * halves stay apart so the tests read and pose models with no window.
 *
 * WHAT IS READ:
 *   - the default scene's nodes, each mesh where its node puts it: every
 *     triangle PRIMITIVE becomes a PART (its vertices and its 32-bit vertex
 *     numbers, one material). A mesh used by two nodes gives two parts. A
 *     still part's points and normals are moved into the model's own space
 *     by its node's whole transform when read, so a part needs no
 *     transform of its own: one placement draws the whole model.
 *   - per vertex: POSITION; NORMAL (worked out from the triangles, area
 *     weighted, when the file has none); TEXCOORD_0 (0, 0 when none);
 *     TANGENT (as the file gives it, glTF's handedness in w; all 0 and the
 *     part's 'tangents' false when none: the lit pass works them out);
 *     COLOR_0 (r, g, b, a 0..1, a 1 for a file's three-number colours; 1,
 *     1, 1, 1 and the part's 'colours' false when none); and for a skinned
 *     part JOINTS_0 and WEIGHTS_0 (the weights made to add up to 1).
 *     Numbers may be bytes, shorts or floats, normalised or not, and
 *     sparse: cgltf unpacks them. A still part's tangents are moved with
 *     its normals (by its node's matrix, w flipped by a mirroring one).
 *   - MORPH TARGETS of ONE mesh (the first of the scene's nodes whose mesh
 *     has targets: a face, a wound): each target a POSITION and a NORMAL
 *     delta a vertex (TANGENT deltas are not read: the lit pass makes the
 *     tangent square to the normal at every pixel), sparse or not; the
 *     targets' names (the mesh's extras.targetNames, as Blender writes
 *     them; "" when the file has none: a target is then known by its
 *     number) and default weights (the node's, else the mesh's). Every part
 *     of that mesh holds its deltas (GltfModelPart.targets), moved with its
 *     points into the model's space as a still part is. The targets of a
 *     second mesh are not read (logged): one set of weights drives a model.
 *   - MATERIALS (glTF's metallic-roughness): every number (the base colour,
 *     metallic, roughness and emissive factors, the normal picture's scale,
 *     the occlusion's strength, the alpha mode and its cutoff, double-sided,
 *     and the emissive strength of KHR_materials_emissive_strength) and the
 *     pictures of the five slots (GltfSlot), each decoded to RGBA bytes as
 *     the file stores them (PNG or JPEG, inside the file, as a data:
 *     address, or a file beside it; no colour space applied), with how its
 *     sampler repeats it. A picture the file names twice is decoded twice
 *     (once a slot it fills). render3d/depth3d_gltf.h says how the lit pass
 *     uses them. Left out, on purpose: a texture's own texture coordinates
 *     when it names a set other than TEXCOORD_0 (it is read with set 0,
 *     logged), its transform (KHR_texture_transform), its sampler's filters
 *     (the lit pass always filters smoothly) and every other extension.
 *   - ONE SKIN (the first a mesh uses): its joints in an order where every
 *     parent comes before its children (the file's order is not trusted:
 *     the vertices' joint numbers are renumbered to match), each joint's
 *     rest translation, rotation and scale, and inverse bind matrix; a joint
 *     keeps the transform of the nodes between it and the joint above it
 *     that are not joints (an "armature" node's turn or scale). A part
 *     skinned by another skin
 *     is read as a still part (logged).
 *   - ANIMATIONS: each clip's channels that move a joint of that skin
 *     (translation, rotation, scale; linear, step or cubic spline), and
 *     those that move the targets' WEIGHTS (of a node of the mesh whose
 *     targets are read). A channel moving a node that is not a joint, or the
 *     weights of another mesh, is skipped (counted in 'skipped_channels').
 *
 * NEVER FATAL. A missing file, a broken one, one that fails cgltf's
 * checks, or one past the limits below gives false (logged) and a zeroed
 * model, and the game draws its vector shape instead (the engine's rule:
 * a picture, or a model, is optional). A primitive that is not triangles,
 * or is compressed (Draco, meshopt), is skipped and logged; a texture that
 * cannot be decoded leaves the material its factor alone.
 *
 * OWNERSHIP AND LIFETIME: the caller owns the GltfModel struct (a static or
 * a field); every array in it is the model's own, allocated while it is
 * read (load time only: nothing here runs in the game loop) and freed by
 * gltf_model_free. Read the fields; change nothing. Depends on SDL, cgltf
 * (src/third_party) and stb_image; no game, no GPU.
 *
 * Example (from labs/game/lab_gltf.c: the file read, made on the lit pass, freed):
 *     static GltfModel file;   // the CPU copy, only while the pass's is made
 *     const bool ok = gltf_model_load(&file, path) && depth3_gltf_init(out, d, &file);
 *     gltf_model_free(&file);   // false: logged, and the game draws its vector shape
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "systems/gltf_write.h"   /* GltfTarget, GltfInterpolation, GltfSlot, GltfAlpha, GltfWrap: the writer's and the reader's names */

/* The limits of a model read here (a file past one is refused, logged).
 * Vertices and numbers a part are the lit pass's model limits
 * (render3d/depth3d_model.h: the bridge checks they agree). */
enum {
    GLTF_MODEL_MAX_PARTS     = 256,
    GLTF_MODEL_MAX_MATERIALS = 64,
    GLTF_MODEL_MAX_JOINTS    = 128,
    GLTF_MODEL_MAX_CHANNELS  = 2048,
    GLTF_MODEL_MAX_CLIPS     = 64,
    GLTF_MODEL_MAX_VERTICES  = 262144,
    GLTF_MODEL_MAX_INDICES   = 1572864,
    GLTF_MODEL_MAX_PICTURE   = 8192,   /* a texture's texels a side */
    GLTF_MODEL_NAME_MAX      = 32,
    GLTF_MODEL_MAX_TARGETS   = 64,     /* morph targets (a mesh of more: its targets not read, logged and counted) */
    GLTF_MODEL_TARGET_FLOATS = 6,      /* a vertex's delta in a target: position x, y, z, normal x, y, z */
};

/* One vertex as read: 88 bytes. 'joints' and 'weights' are all 0 in a
 * still part. */
typedef struct GltfModelVertex {
    float  position[3];   /* in the model's own space (a skinned part: as bound to its skeleton) */
    float  normal[3];     /* length 1 */
    float  uv[2];         /* u across the picture, v DOWN it (glTF's and the lit pass's way alike) */
    float  tangent[4];    /* xyz: the way u grows (length 1), w: +1 or -1, glTF's handedness (the bitangent is
                           * cross(normal, tangent) * w); all 0 in a part with no tangents */
    float  color[4];      /* COLOR_0: r, g, b, a 0..1 (1, 1, 1, 1 in a part with none) */
    Uint16 joints[4];     /* joints of the model's skeleton (its order, below 'joint_count') */
    float  weights[4];    /* their shares, adding up to 1 */
} GltfModelVertex;

/* One part: a primitive of a mesh where a node puts it. */
typedef struct GltfModelPart {
    GltfModelVertex *vertices;      /* OWNED */
    Uint32          *indices;       /* OWNED: three a triangle, each below vertex_count */
    Uint32           vertex_count;
    Uint32           index_count;
    int              material;      /* into 'materials', or -1: none (white) */
    bool             skinned;       /* its vertices follow the skeleton */
    bool             tangents;      /* the file gave its tangents */
    bool             colours;       /* the file gave its vertices' colours */
    float            min[3], max[3];   /* the box round its vertices (as made: no target applied) */
    float           *targets;       /* OWNED, or NULL (a part of no mesh with targets): the model's target_count
                                     * targets, each vertex_count deltas of GLTF_MODEL_TARGET_FLOATS: delta k of
                                     * vertex v in target t at targets[(t * vertex_count + v) * 6 + k] */
} GltfModelPart;

/* One picture of a material: width x height texels of four bytes (r, g, b,
 * a), row after row from the top, as the file stores them; 'pixels' NULL:
 * the slot is empty (or its picture could not be decoded, logged). */
typedef struct GltfModelPicture {
    Uint8   *pixels;          /* OWNED, or NULL */
    Uint32   width, height;
    GltfWrap wrap_u, wrap_v;  /* its sampler's (glTF's default: both repeat) */
} GltfModelPicture;

/* One material, glTF's numbers as the file gives them (its defaults where
 * it gives none: base colour 1, metallic 1, roughness 1, emissive 0, scale
 * and strengths 1, opaque, cutoff 0.5, one-sided). */
typedef struct GltfModelMaterial {
    char             name[GLTF_MODEL_NAME_MAX];
    float            base_color[4];        /* the base colour factor: r, g, b, a, 0..1 */
    float            metallic;             /* 0..1 */
    float            roughness;            /* 0..1 */
    float            emissive[3];          /* the emissive factor: r, g, b, 0..1 */
    float            emissive_strength;    /* KHR_materials_emissive_strength (1 without it) */
    float            normal_scale;         /* the normal picture's x and y times this */
    float            occlusion_strength;   /* 0: no occlusion, 1: all of the picture's */
    GltfAlpha        alpha;
    float            alpha_cutoff;
    bool             double_sided;
    GltfModelPicture picture[GLTF_SLOTS];  /* OWNED: each slot's picture (GltfSlot) */
} GltfModelMaterial;

/* One joint of the skeleton. 'parent' is an EARLIER joint, or -1. */
typedef struct GltfModelJoint {
    char  name[GLTF_MODEL_NAME_MAX];
    int   parent;
    float translation[3];    /* the rest pose, relative to the parent */
    float rotation[4];       /* a unit quaternion: x, y, z, w */
    float scale[3];
    float inverse_bind[16];  /* the model's space to the joint's, as bound (column after column) */
    float above[16];         /* the transform of the nodes between it and its parent joint (or the top of the
                              * scene) that are not joints: an armature's turn or scale (mostly the identity) */
} GltfModelJoint;

/* One channel: a joint's translation, rotation or scale, or the morph
 * targets' weights, through 'keys' keys. 'values' holds keys x 'width'
 * numbers (three times that for a cubic spline: in-tangent, value,
 * out-tangent each key). */
typedef struct GltfModelChannel {
    int               joint;    /* -1 for the weights */
    GltfTarget        target;
    GltfInterpolation interpolation;
    Uint32            keys;
    float            *times;    /* OWNED: rising, seconds */
    float            *values;   /* OWNED */
    Uint32            width;    /* numbers a value: the model's target_count for the weights (0 for a joint's
                                 * channel means its own: 3, or 4 for a rotation) */
} GltfModelChannel;

/* One clip: channels first_channel .. first_channel + channel_count - 1. */
typedef struct GltfModelClip {
    char  name[GLTF_MODEL_NAME_MAX];
    float duration;           /* its last key's time, seconds */
    int   first_channel;
    int   channel_count;
} GltfModelClip;

/* A model as read. Zeroed: no model (as a failed read leaves it). */
typedef struct GltfModel {
    GltfModelPart     *parts;       /* OWNED, part_count of them */
    GltfModelMaterial *materials;   /* OWNED */
    GltfModelJoint    *joints;      /* OWNED: the skeleton (NULL: none) */
    GltfModelChannel  *channels;    /* OWNED */
    GltfModelClip     *clips;       /* OWNED */
    int                part_count, material_count, joint_count, channel_count, clip_count;
    int                skipped_channels;   /* channels of the file not read (see above) */
    float              min[3], max[3];     /* the box round every part (skinned ones as bound) */
    int                target_count;       /* the morph targets (0: none); every part with 'targets' has them all */
    int                skipped_targets;    /* targets of the file not read (another mesh's, or past the limit) */
    char               target_names[GLTF_MODEL_MAX_TARGETS][GLTF_MODEL_NAME_MAX];   /* "": unnamed */
    float              target_weights[GLTF_MODEL_MAX_TARGETS];   /* the default weights: the shape at rest */
} GltfModel;

/* Reads the file at 'path' (.glb, or .gltf with its buffers inside it as
 * data: addresses or in files beside it) into 'm' (out: zeroed first).
 * Allocates. False (logged, 'm' zeroed): no such file, a broken one, one
 * that fails glTF's checks, one with no triangles, or one past the limits. */
bool gltf_model_load(GltfModel *m, const char *path);

/* The same from 'size' bytes in memory (BORROWED for the call): a .glb, or
 * a .gltf whose buffers and pictures are all inside it. */
bool gltf_model_read(GltfModel *m, const void *bytes, size_t size);

/* Frees everything the model owns and zeroes it; safe on a zeroed model, and twice. */
void gltf_model_free(GltfModel *m);

/* The clip named 'name' (exactly), or -1. */
int gltf_model_clip(const GltfModel *m, const char *name);

/* The joint named 'name' (exactly), or -1: a hand, a muzzle (systems/gltf_pose.h places a thing held there). */
int gltf_model_joint(const GltfModel *m, const char *name);

/* The morph target named 'name' (exactly), or -1: "blink", "jaw_open". */
int gltf_model_target(const GltfModel *m, const char *name);
