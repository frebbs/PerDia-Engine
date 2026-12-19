/* =============================================================================
 * render3d/depth3d_model_morph.h: textured models whose SHAPE changes
 * (morph targets: a blink, an open mouth, a wound that swells)
 *
 * WHAT IT IS. A MORPH TARGET is a shape a model can be pushed towards,
 * given as a DELTA for every vertex: how far its point moves, and how its
 * normal leans, at weight 1. A copy is drawn with a WEIGHT for each target,
 * and each vertex goes to
 *     p = p0 + sum over t of w_t dp_t
 *     n = normalise(n0 + sum over t of w_t dn_t)
 * (glTF's morph targets: systems/gltf_read.h reads them from a file). The
 * tangent is not morphed: the lit pass makes it square to the normal at
 * every pixel (engine_depth3d_model.frag), which is what a morph changes.
 * Weights are any numbers (below 0 and past 1 too, as glTF allows).
 *
 * ON ANY MODEL, STILL OR SKINNED. The morph comes first, then the skin
 * (render3d/depth3d_model_skin.h: the joints carry the morphed shape, so a
 * face blinks while its head nods), then the copy's place; lit, shadowed
 * and culled as every model copy is, in the same frame's list. The shadow
 * pass morphs the points too: a swelling casts its own shadow.
 *
 * THE GPU LAYOUT (decided 2026-12-19). The deltas are ONE storage buffer a
 * model (a Depth3ModelMorph), dense, target after target and in each
 * target vertex after vertex, six floats a vertex: delta k of vertex v in
 * target t is float (t x vertex_count + v) x 6 + k. Target-major, so the
 * GPU's neighbouring vertices read neighbouring memory for the same
 * target. A copy's WEIGHTS go in the FRAME'S ROWS (render3d/skin3d.h, the
 * storage buffer the poses are in), one float a target, four a row, through
 * depth3_model_morph_put: a handle, shared by any number of copies and by
 * every part of a model. The copy's block 'Model' names them in m_pose's
 * free lanes (y: their first row, z: the target count, w: the model's
 * vertex count): the block stays 96 bytes. The vertex shader
 * (engine_depth3d_model_morph.vert, engine_shadow3d_model_morph.vert, both
 * through engine_morph3d.glsl) walks every target and reads the deltas of
 * those whose weight is not 0, so a face of 52 targets with 3 moving pays
 * for 3. A model with no morph keeps its own pipelines: nothing changes for
 * it, and nothing costs.
 *
 * THE BUDGET:
 *   - targets a model: DEPTH3_MODEL_MAX_TARGETS (64), all of them may be
 *     active at once on a copy (no cap on active targets: none is ever
 *     dropped); more are refused at init (logged);
 *   - memory a model: 24 bytes a vertex a target on the GPU and as much
 *     for its CPU copy (a face of 5000 vertices and 52 targets: 6.2 MB
 *     each), and 4 bytes a target;
 *   - a copy: one row a four targets of the frame's rows (16 rows for 64:
 *     the rows are SKIN3_MAX_ROWS, 262144, shared with the poses), one draw
 *     a part as every model copy;
 *   - the first morph made on a GPU pass turns on the frame's rows (about
 *     12 MB with their GPU copies, render3d/skin3d.h) if no skin has, and
 *     two pipelines.
 * Refused, counted in d->instances_dropped: a copy whose weights are not a
 * handle of this frame or hold fewer than the morph's targets.
 *
 * CULLING. A copy's sphere grows by the farthest its targets can move a
 * point: the sum over targets of |w_t| times the longest point delta of
 * target t (its REACH, kept per target at init), times the most the skin's
 * joints and the copy stretch. So a copy is never culled while any part of
 * its morphed shape is in view.
 *
 * DETERMINISTIC WHERE A WORLD READS IT. The weights are game state (in a
 * World: systems/gltf_anim.h); the morphed vertices are only a picture. The
 * CPU's arithmetic (depth3_model_vertex_morphed, then
 * depth3_model_vertex_skinned) is the shaders', and a collecting pass draws
 * through it, so headless tests see what the GPU draws.
 *
 * OWNERSHIP AND LIFETIME. The caller owns the Depth3ModelMorph (a static or
 * a field, never copied while in use); it owns its GPU buffer and its CPU
 * copies, borrows the pass's device and is released before depth3_shutdown.
 * The model it was made for must live as long; both, and any skin, must
 * live until the depth3_end of every frame they are drawn in.
 *
 * Example (from render3d/depth3d_gltf.c: a part's targets made, then a copy drawn with this frame's weights):
 *     ok = depth3_model_morph_init(&g->morphs[i], d, &g->parts[i], part->targets, g->target_count);
 *     ...
 *     const Uint32 w = morphed ? depth3_model_morph_put(d, weights, g->target_count) : 0;   // once: every part shares them
 *     ...
 *     depth3_model_draw_morphed(d, &g->parts[i], &g->morphs[i], w, bent ? &g->skins[i] : NULL, pose, mat, in);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"         /* Depth3Instance */
#include "render3d/depth3d_model.h"        /* Depth3Model, Depth3ModelVertex, Depth3Material */
#include "render3d/depth3d_model_skin.h"   /* Depth3ModelSkin: a morphed copy may bend too */

enum {
    DEPTH3_MODEL_MAX_TARGETS   = 64,   /* morph targets a model */
    DEPTH3_MODEL_TARGET_FLOATS = 6,    /* a vertex's delta: point x, y, z, then normal x, y, z */
};

/* A model's morph targets. Its fields are its own: read, change nothing.
 * Zeroed by a failed init and by the release. */
typedef struct Depth3ModelMorph {
    SDL_GPUDevice *gpu;            /* BORROWED: the pass's device (NULL: a CPU-only morph) */
    SDL_GPUBuffer *buffer;         /* OWNED: the deltas on the GPU (a storage buffer) */
    float         *deltas;         /* OWNED: the CPU copy, targets x vertex_count x 6 (the layout above) */
    float         *reach;          /* OWNED: each target's longest point delta, metres of the model's space */
    Uint32         vertex_count;   /* the model's */
    int            targets;        /* 1 to DEPTH3_MODEL_MAX_TARGETS */
} Depth3ModelMorph;

/* Makes 'mo' (out: zeroed first) for model 'm' (BORROWED for the call) from
 * 'targets' targets of m->vertex_count deltas each ('deltas': COPIED, the
 * layout above). Allocates (once, at set-up); on a GPU pass the first morph
 * also makes the morph pipelines and turns on the frame's rows. False
 * (logged, 'mo' zeroed): bad arguments (0 or more than
 * DEPTH3_MODEL_MAX_TARGETS targets, a delta not a finite number), no
 * memory, or the GPU refused. */
bool depth3_model_morph_init(Depth3ModelMorph *mo, Depth3 *d, const Depth3Model *m, const float *deltas, int targets);

/* Frees the morph's buffer and copies and zeroes 'mo'; safe on a zeroed one, and twice. */
void depth3_model_morph_release(Depth3ModelMorph *mo);

/* Puts 'count' weights (1 to DEPTH3_MODEL_MAX_TARGETS; COPIED) in this
 * frame's rows (between depth3_begin and depth3_end). Returns a handle for
 * depth3_model_draw_morphed, which any number of copies (of models with at
 * most 'count' targets) may share; 0 (counted in skin3_stats' dropped):
 * outside a frame, a bad count, or the rows are full. */
Uint32 depth3_model_morph_put(Depth3 *d, const float *weights, int count);

/* The weights of handle 'weights' put this frame, and in 'count' how many
 * the rows hold for it (a multiple of 12, the rest zeros); NULL when it is
 * not such a handle. What a collecting pass morphs by. */
const float *depth3_model_morph_weights(const Depth3 *d, Uint32 weights, int *count);

/* Vertex 'index' of a model ('v': its vertex) morphed by 'mo' with
 * 'weights' (mo->targets of them; NULL: as made): the point moved by the
 * weighted deltas, the normal by its deltas and made length 1 (as made when
 * they cancel it out), the rest as it was. The arithmetic of
 * engine_morph3d.glsl, on the CPU; then depth3_model_vertex_skinned and
 * depth3_model_vertex_placed. */
Depth3ModelVertex depth3_model_vertex_morphed(const Depth3ModelVertex *v, const Depth3ModelMorph *mo, Uint32 index,
                                              const float *weights);

/* The farthest 'weights' (mo->targets of them) can move any point of the
 * model: the sum of |w_t| times target t's reach. */
float depth3_model_morph_reach(const Depth3ModelMorph *mo, const float *weights);

/* Adds one copy of 'm' morphed by 'mo' with the weights of handle
 * 'weights' (depth3_model_morph_put's, this frame); bent by skin 's' in pose
 * 'pose' as depth3_model_draw_skinned bends it ('s' NULL or 'pose' 0: not
 * bent); drawn with 'mat', placed by 'in' (copied). Between depth3_begin
 * and depth3_end; before depth3_end_casters it casts a shadow. Everything
 * named must live until depth3_end. Refused, counted in
 * d->instances_dropped: what depth3_model_draw and
 * depth3_model_draw_skinned refuse, a morph not made for a model of this
 * many vertices, or weights that are not a handle of this frame for at
 * least mo->targets. */
void depth3_model_draw_morphed(Depth3 *d, const Depth3Model *m, const Depth3ModelMorph *mo, Uint32 weights,
                               const Depth3ModelSkin *s, Uint32 pose, const Depth3Material *mat, const Depth3Instance *in);
