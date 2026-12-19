/* =============================================================================
 * render3d/depth3d_gltf.h: a model read from a glTF file, drawn in the lit pass
 *
 * WHAT IT IS. systems/gltf_read.h reads a glTF file into plain arrays (a
 * GltfModel: parts, materials, a skeleton, clips); this header turns one
 * into the lit pass's own TEXTURED MODELS (render3d/depth3d_model.h): each
 * part a Depth3Model, each material a Depth3Material. They are then drawn
 * as every textured model is: lit by the sun and the lamps, casting and
 * taking shadows, culled by a sphere, one draw a part. No parallel path:
 * this file is only the bridge from the file's numbers to the pass's.
 *
 * MANY COPIES of one model: one Depth3Gltf, drawn any number of times a
 * frame, each placed by its own Depth3Instance (a place, three axes, a
 * tint, a glow). Every part counts against DEPTH3_MAX_MODEL_DRAWS (1024
 * part-copies a frame, all models together): a model of 4 parts can be
 * drawn 256 times a frame.
 *
 * HOW A glTF MATERIAL BECOMES A Depth3Material (depth3_gltf_pictures and
 * depth3_gltf_material_numbers, pure, so the tests check them). The pass's
 * material IS glTF's metallic-roughness one (render3d/depth3d_model.h), so
 * the NUMBERS go across as they are: the base colour factor, metallic,
 * roughness, the normal scale as the relief, the occlusion strength, the
 * emissive factor times the emissive strength (KHR_materials_emissive_
 * strength) as the glow, the alpha mode and cutoff, double-sided, and the
 * wrap of the base colour picture's sampler (or of the first picture
 * there: the pass has one sampler a material). The game may change any of
 * them after the init. The PICTURES are packed into the pass's three, each
 * resampled (bilinear) to one square power of two, the next one up from the
 * longest side of any of them (depth3_gltf_picture_size: 4 to
 * DEPTH3_GLTF_MAX_PICTURE texels):
 *   - COLOUR: the base colour picture, r, g, b, a as they are (white where
 *     there is none). Decided 2026-12-18, kept: the texels are used AS THEY
 *     ARE, not decoded from sRGB, as the lit pass's surface pictures and
 *     vertex colours are (render3d/depth3d_model.h says why), so a model
 *     sits among the rest of a scene in the same colours.
 *   - FINISH (only when the file has a normal or a metallic-roughness
 *     picture): r, g the normal picture's lean (its y turned round: the
 *     conventions above), b the metallic-roughness picture's G (roughness),
 *     a its B (metalness); 128, 128 and 255, 255 where a picture is missing;
 *   - LIGHT (only when the file has an emissive or an occlusion picture):
 *     r, g, b the emissive picture (white where none: the factor alone), a
 *     the occlusion picture's R (255 where none).
 * Memory: each picture made costs about 5.3 bytes a texel with its mipmaps:
 * at 2048 a side 22 MB a picture, so 22 to 67 MB a material; a picture two
 * materials of the file share is made twice. A part with no material gets a
 * white, rough one of its own; a part's vertex colours (COLOR_0) and
 * tangents (TANGENT, w turned round) go across when the file has them.
 *
 * A SKINNED part (one that follows a skeleton) gets a Depth3ModelSkin
 * beside its model (render3d/depth3d_model_skin.h: its joints and weights,
 * bent on the GPU). To draw it posed, the game poses the skeleton
 * (systems/gltf_pose.h), PUTS the pose in the frame (depth3_gltf_put_pose:
 * one 3 x 4 matrix a joint in the frame's rows, a handle back; any number
 * of copies may share it) and draws with depth3_gltf_draw_posed. Drawn by
 * depth3_gltf_draw, a skinned part stands as it was bound. A still part of
 * a skinned model does not follow the skeleton (a sword under a hand's
 * node stays where the file put it): draw such a thing as a model of its
 * own, placed at the joint (gltf_pose_world, gltf_matrix_point).
 *
 * A part with MORPH TARGETS (a face that blinks, a wound that swells) gets
 * a Depth3ModelMorph beside its model (render3d/depth3d_model_morph.h: its
 * deltas on the GPU, morphed before it is bent). depth3_gltf_draw_posed
 * takes the model's weights (a GltfPose's 'weights': the file's defaults,
 * moved by clips and by the game, systems/gltf_anim.h), puts them in the
 * frame once and draws every morphing part with them; depth3_gltf_draw
 * draws the file's default weights (as made when they are all 0).
 *
 * THE BUDGET of posed drawing is render3d/depth3d_model_skin.h's: up to
 * GLTF_MODEL_MAX_JOINTS (128) joints a skeleton, the frame's rows shared
 * with the skinned figures (SKIN3_MAX_ROWS: 682 poses of 128 joints a
 * frame), DEPTH3_MAX_MODEL_DRAWS part-copies a frame in all.
 *
 * OWNERSHIP AND LIFETIME. The caller owns the Depth3Gltf struct (a static
 * or a field, never copied while in use). It OWNS its arrays and, through
 * them, every part's GPU buffers and every material's textures; it borrows
 * the pass's device: depth3_gltf_release comes before depth3_shutdown. The
 * GltfModel is only READ by depth3_gltf_init: free it afterwards if no
 * pose needs it. Allocates at set-up only; drawing allocates nothing.
 *
 * NEVER FATAL. A model that cannot be made (no memory, the GPU refused, a
 * part past the pass's limits) gives false, logged, and a zeroed
 * Depth3Gltf, which draws nothing: the game draws its vector shape.
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) the parts are their
 * CPU copies and the materials their numbers: drawing writes the parts'
 * triangles as plain vertices, counted and checked like any others.
 *
 * Example (from labs/game/lab_gltf.c):
 *     static Depth3Gltf g_box;   // the lab's, for the run
 *     static GltfModel file;     // the CPU copy, only while the pass's is made
 *     const bool ok = gltf_model_load(&file, path) && depth3_gltf_init(&g_box, d, &file);
 *     gltf_model_free(&file);    // the lit pass has its own copy now
 *     // each frame, between depth3_begin and depth3_end, a copy placed by a Depth3Instance:
 *     depth3_gltf_draw(d, &g_box, &in);
 *     // in the GPU shutdown hook, before depth3_shutdown:
 *     depth3_gltf_release(&g_box);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"    /* Depth3Instance */
#include "render3d/depth3d_model.h"
#include "render3d/depth3d_model_morph.h"
#include "render3d/depth3d_model_skin.h"
#include "systems/gltf_pose.h"
#include "systems/gltf_read.h"

enum {
    DEPTH3_GLTF_MAX_PICTURE = 2048,   /* a material's pictures at most, texels a side (22 MB each with their mipmaps) */
    DEPTH3_GLTF_MIN_PICTURE = 4,
};

/* A glTF model on the lit pass. Its fields are its own: read, change
 * nothing (a material's four numbers excepted: the game's to set). Zeroed
 * by a failed init and by the release: a safe "nothing". */
typedef struct Depth3Gltf {
    Depth3Model    *parts;         /* OWNED: part_count of them, the GltfModel's parts in its order */
    Depth3Material *materials;     /* OWNED: the model's materials, then a white one (material_count in all) */
    int            *material_of;   /* OWNED: each part's material (into 'materials') */
    Depth3ModelSkin *skins;        /* OWNED: each part's skin (zeroed for a still part) */
    Depth3ModelMorph *morphs;      /* OWNED: each part's morph targets (zeroed for a part with none) */
    int             joint_count;   /* the skeleton's joints (0: none): a pose put for it has this many */
    int             target_count;  /* the morph targets (0: none): the weights drawn with have this many */
    bool            rest_morphed;  /* a default weight is not 0: depth3_gltf_draw draws with them */
    float           rest_weights[DEPTH3_MODEL_MAX_TARGETS];   /* the file's default weights */
    int             part_count;
    int             material_count;
    Vec3            centre;        /* a sphere round every part (as bound), in the model's own space */
    float           radius;
} Depth3Gltf;

/* The side of the square pictures a material's are resampled to: the
 * smallest power of two at least as long as the longest side of any of its
 * pictures, DEPTH3_GLTF_MIN_PICTURE to DEPTH3_GLTF_MAX_PICTURE; the
 * smallest with no picture. */
Uint32 depth3_gltf_picture_size(const GltfModelMaterial *mat);

/* Whether the material has a picture for the pass's FINISH picture (a
 * normal or a metallic-roughness one), and for its LIGHT picture (an
 * emissive or an occlusion one). Pure. */
bool depth3_gltf_has_finish(const GltfModelMaterial *mat);
bool depth3_gltf_has_light(const GltfModelMaterial *mat);

/* The material's pictures, 'size' x 'size' texels of four bytes each
 * (arrays of the caller's, size * size * 4 bytes; 'finish' and 'light' may
 * be NULL: not made): as the header's notes say. 'mat' NULL: white. Pure. */
void depth3_gltf_pictures(const GltfModelMaterial *mat, Uint32 size, Uint8 *colour, Uint8 *finish, Uint8 *light);

/* The material's numbers into 'out' (its pictures untouched), as the
 * header's notes say. 'mat' NULL: a white, rough dielectric. Pure. */
void depth3_gltf_material_numbers(const GltfModelMaterial *mat, Depth3Material *out);

/* Makes 'g' (out: zeroed first) from 'm' (BORROWED for the call) on pass
 * 'd': a Depth3Model a part (tangents worked out from its u, v; a skinned
 * part also its Depth3ModelSkin, a part with targets its
 * Depth3ModelMorph), a Depth3Material a material and a white one.
 * Allocates (at set-up). False (logged, 'g' zeroed): an empty model, no
 * memory, or the GPU refused. */
bool depth3_gltf_init(Depth3Gltf *g, Depth3 *d, const GltfModel *m);

/* Adds one copy of the whole model this frame, placed by 'in' (copied):
 * each part one copy (depth3_model_draw: before depth3_end_casters it casts
 * a shadow), its morphing parts with the file's default weights. 'g' must
 * live until depth3_end. Nothing on a zeroed 'g'. */
void depth3_gltf_draw(Depth3 *d, const Depth3Gltf *g, const Depth3Instance *in);

/* Puts 'pose' of the skeleton of 'm' in this frame's rows (between
 * depth3_begin and depth3_end): each joint's skinning matrix
 * (gltf_pose_world, gltf_pose_skin) through skin3_put_pose. Returns its
 * handle for depth3_gltf_draw_posed (any number of copies may share it),
 * or 0 (counted in skin3_stats' dropped): no skeleton, a pose not of this
 * model, outside a frame, or the frame's rows are full. Uses about 14 KB of
 * stack. */
Uint32 depth3_gltf_put_pose(Depth3 *d, const GltfModel *m, const GltfPose *pose);

/* Adds one copy of the whole model this frame, placed by 'in', its skinned
 * parts bent by the pose 'pose' (depth3_gltf_put_pose's handle; 0: as
 * bound), its parts with targets morphed by 'weights' (g->target_count of
 * them, a GltfPose's 'weights'; NULL: as made), the rest as
 * depth3_gltf_draw draws them. 'g' must live until depth3_end. */
void depth3_gltf_draw_posed(Depth3 *d, const Depth3Gltf *g, const Depth3Instance *in, Uint32 pose, const float *weights);

/* Frees every part and material and zeroes 'g'; safe on a zeroed one, and twice. */
void depth3_gltf_release(Depth3Gltf *g);
