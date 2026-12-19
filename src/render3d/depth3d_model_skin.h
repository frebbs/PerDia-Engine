/* =============================================================================
 * render3d/depth3d_model_skin.h: textured models that BEND (GPU skinning)
 *
 * WHAT IT IS. A textured model (render3d/depth3d_model.h) whose vertices
 * follow a skeleton: each vertex has up to four JOINTS and their WEIGHTS
 * (adding up to one), and each copy is drawn in a POSE, one skinning
 * matrix a joint (the matrix that takes a vertex of the model as bound to
 * where that joint carries it now). A monster's arms swing, a door's hinge
 * turns, a gun's slide moves: ONE model, its pictures read at every pixel
 * as a still model's are, bent on the GPU.
 *
 * NO PARALLEL PATH. The weights are a second vertex buffer beside the
 * model's own (a Depth3ModelSkin, made once for a Depth3Model); a copy
 * goes in the same frame's list as still model copies, is lit, shadowed
 * and culled the same way, and is drawn by the same fragment shader. The
 * POSES are put in the frame's ROWS, the storage buffer the skinned
 * figures of render3d/skin3d.h use (skin3_put_pose: three rows a joint;
 * many copies may share one pose). The vertex shader
 * (engine_depth3d_model_skin.vert, engine_shadow3d_model_skin.vert: the
 * shadows bend too) reads the copy's pose there and skins each vertex
 * before it places it. So the CPU's work per copy is its pose's matrices
 * (one 3 x 4 matrix a joint), never its vertices.
 *
 * THE BUDGET:
 *   - joints a pose: up to SKIN3_MAX_POSE_BONES (255; a glTF model read by
 *     systems/gltf_read.h has at most GLTF_MODEL_MAX_JOINTS, 128); a
 *     vertex's joints are bytes;
 *   - rows a frame: SKIN3_MAX_ROWS (262144), shared with the skinned
 *     figures: 3 a joint, so 682 different poses of 128 joints a frame,
 *     or 2730 of 32;
 *   - copies a frame: DEPTH3_MAX_MODEL_DRAWS (1024), shared with the still
 *     model copies (one a part of a model drawn).
 * Memory: the first skin made on a GPU pass turns on the skinned figures'
 * GPU objects whose rows it reads (about 12 MB with the GPU's copies:
 * render3d/skin3d.h), and two pipelines; a skin itself is 8 bytes a vertex
 * on the GPU and its CPU copy, and 16 bytes a joint.
 * A full list or full rows refuse more (counted in d->instances_dropped
 * and skin3_stats' dropped), never write past an array.
 *
 * CULLING. A bent copy may reach far outside its model's sphere as bound
 * (an arm raised). depth3_model_skin_init keeps, for each joint, a sphere
 * round the vertices that joint moves, as bound; a copy's sphere is the
 * sphere round those spheres each moved by its joint's matrix (a skinned
 * vertex is a weighted mean of points inside them, so inside it too): a
 * copy is never culled while any part of it is in view.
 *
 * OWNERSHIP AND LIFETIME. The caller owns the Depth3ModelSkin (a static or
 * a field, never copied while in use); it owns its GPU buffer and its CPU
 * copies, borrows the pass's device, and is released before
 * depth3_shutdown. The model it was made for must stay alive while it is;
 * both must live until the depth3_end of every frame they are drawn in.
 *
 * HEADLESS. On a collecting pass a copy's triangles are skinned on the CPU
 * by the same arithmetic as the shader (depth3_model_vertex_skinned) and
 * written as plain vertices, counted and checked like any others.
 *
 * Example (from render3d/depth3d_gltf.c: a part's weights made, then a copy drawn in a pose):
 *     ok = depth3_model_skin_init(&g->skins[i], d, &g->parts[i], w);
 *     ...
 *     depth3_model_draw_skinned(d, &g->parts[i], &g->skins[i], mat, in, pose);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"    /* Depth3Instance */
#include "render3d/depth3d_model.h"   /* Depth3Model, Depth3ModelVertex, Depth3Material */
#include "render3d/skin3d.h"          /* Skin3Matrix, skin3_put_pose: the poses and the frame's rows */

/* One vertex's joints and weights, as the GPU reads them: 8 bytes. The
 * weights are shares in 255ths adding up to exactly 255
 * (depth3_model_skin_weights makes them so). */
typedef struct Depth3ModelSkinVertex {
    Uint8 joint[4];
    Uint8 weight[4];
} Depth3ModelSkinVertex;
_Static_assert(sizeof(Depth3ModelSkinVertex) == 8, "engine_depth3d_model_skin.vert: 8 bytes a vertex's weights");

/* A model's weights on the GPU. Its fields are its own: read, change
 * nothing. Zeroed by a failed init and by the release. */
typedef struct Depth3ModelSkin {
    SDL_GPUDevice         *gpu;            /* BORROWED: the pass's device (NULL: a CPU-only skin) */
    SDL_GPUBuffer         *buffer;         /* OWNED: the weights on the GPU */
    Depth3ModelSkinVertex *vertices;       /* OWNED: the CPU copy, vertex_count of them (the model's count) */
    float                 *spheres;        /* OWNED: 4 a joint: a sphere (centre, radius) round the vertices it moves, as bound */
    Uint32                 vertex_count;
    int                    joints;         /* the highest joint a vertex names, plus one: a pose needs at least this many */
} Depth3ModelSkin;

/* 'v' with joints 'joints' and shares 'shares' (four each; any
 * non-negative numbers, not all 0): the shares as 255ths adding up to
 * exactly 255, the largest taking what rounding leaves. All 0: the first
 * joint takes everything. */
Depth3ModelSkinVertex depth3_model_skin_weights(const int joints[4], const float shares[4]);

/* Makes 's' (out: zeroed first) for model 'm' (BORROWED for the call: its
 * CPU copy gives the culling spheres) from m->vertex_count weights 'v'
 * (COPIED). Allocates (once: at set-up); on a GPU pass the first skin also
 * makes the bending pipelines and the frame's rows. False (logged, 's'
 * zeroed): bad arguments, no memory, or the GPU refused. */
bool depth3_model_skin_init(Depth3ModelSkin *s, Depth3 *d, const Depth3Model *m, const Depth3ModelSkinVertex *v);

/* Frees the skin's buffer and copies and zeroes 's'; safe on a zeroed one, and twice. */
void depth3_model_skin_release(Depth3ModelSkin *s);

/* Vertex 'v' of a model skinned by 'matrices' (its joints' entries; NULL:
 * as bound) with weights 'w': the point moved by the weighted sum of what
 * its joints make of it, the normal and the tangent turned the same way
 * and made length 1. The arithmetic of engine_depth3d_model_skin.vert's
 * first step, on the CPU (then depth3_model_vertex_placed places it). */
Depth3ModelVertex depth3_model_vertex_skinned(const Depth3ModelVertex *v, const Depth3ModelSkinVertex *w,
                                              const Skin3Matrix *matrices);

/* The sphere round a copy of 'm' with skin 's' in pose 'matrices'
 * ('count' of them), placed by 'in': its centre (out) and radius. */
float depth3_model_skin_bounds(const Depth3Model *m, const Depth3ModelSkin *s, const Skin3Matrix *matrices, int count,
                               const Depth3Instance *in, Vec3 *centre);

/* Adds one copy of 'm' bent by skin 's' in pose 'pose' (a handle of
 * skin3_put_pose this frame, with at least s->joints matrices), drawn with
 * 'mat' and placed by 'in' (copied), between depth3_begin and depth3_end.
 * Before depth3_end_casters it casts a shadow. 'm', 's' and 'mat' must live
 * until depth3_end. Refused, counted in d->instances_dropped: outside a
 * frame, a skin not made for a model of this many vertices, a handle not of
 * this frame or with too few matrices, a CPU-only model or skin on a GPU
 * pass, no bending pipeline, or the list is full. */
void depth3_model_draw_skinned(Depth3 *d, const Depth3Model *m, const Depth3ModelSkin *s, const Depth3Material *mat,
                               const Depth3Instance *in, Uint32 pose);
