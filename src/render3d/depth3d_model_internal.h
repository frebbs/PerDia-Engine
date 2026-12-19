/* =============================================================================
 * render3d/depth3d_model_internal.h: what the textured models' files share
 *
 * PRIVATE to render3d/depth3d_model.c (still models: their buffers, the
 * frame's list and its draws), render3d/depth3d_model_material.c (the
 * materials: their pictures, the pass's samplers and stand-in pictures, the
 * numbers each draw is given), render3d/depth3d_model_pipes.c (every
 * pipeline the models are drawn with), render3d/depth3d_model_skin.c
 * (models that bend: their weights, their copies' culling) and
 * render3d/depth3d_model_morph.c (models whose shape changes: their
 * deltas, their weights in the rows). A game uses render3d/depth3d_model.h,
 * render3d/depth3d_model_skin.h and render3d/depth3d_model_morph.h. Every
 * kind of copy goes in ONE list, the pass's (struct Depth3ModelPass, which
 * depth3d.h only names), in the order they were added; each pass draws
 * each KIND of copy (still, bending, morphing) by a pipeline of its own,
 * and of each kind the opaque copies first, then the CUT-OUT ones (a
 * material that masks or blends: Depth3Material.alpha) by a second
 * pipeline whose fragment shader may discard: 3 x 2 pipelines for the
 * main pass, 3 x 2 for the shadow maps (the sun's and the lamps').
 *
 * OWNERSHIP: the Depth3 owns its Depth3ModelPass (made by the first model
 * or material on the pass, freed by depth3_model_shutdown); the pass owns
 * its pipelines, its samplers and its two one-texel stand-in pictures. 'd'
 * is borrowed for every call.
 * ============================================================================= */
#pragma once

#include <stddef.h>   /* offsetof */
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_model.h"
#include "render3d/depth3d_model_morph.h"
#include "render3d/depth3d_model_skin.h"

/* The block 'Model' (set 1, binding 1) of engine_depth3d_model.vert,
 * engine_shadow3d_model.vert and their bending forms (..._model_skin.vert),
 * member for member (std140: six vec4s; render3d/depth3d_internal.h says
 * why it is checked when the code compiles). */
typedef struct Depth3ModelPlaceUniforms {
    float pos[4];    /* xyz: where the model's origin goes */
    float x[4];      /* xyz: where its axes go */
    float y[4];
    float z[4];
    float tint[4];   /* rgb; a: 1 when the model's vertices' colours are drawn (Depth3Model.coloured) */
    float pose[4];   /* x: the first row of its pose in the frame's rows (render3d/skin3d.h); -1: as made. A morphing
                      * copy's y: its weights' first row, z: the morph's targets, w: the model's vertices (0, 0, 0: none) */
} Depth3ModelPlaceUniforms;
_Static_assert(sizeof(Depth3ModelPlaceUniforms) == 96, "engine_depth3d_model.vert, block Model: 96 bytes");
_Static_assert(offsetof(Depth3ModelPlaceUniforms, tint) == 64, "engine_depth3d_model.vert, block Model: m_tint");
_Static_assert(offsetof(Depth3ModelPlaceUniforms, pose) == 80, "engine_depth3d_model_skin.vert, block Model: m_pose");

/* The block 'Material' of engine_depth3d_model_shade.glsl (set 3, binding
 * 1) and of engine_shadow3d_model_cut.frag (set 3, binding 0), member for
 * member: a Depth3Material's numbers as each draw gives them
 * (depth3_material_uniforms). */
typedef struct Depth3ModelMaterialUniforms {
    float base[4];     /* the base colour and coverage factor */
    float finish[4];   /* x: metallic, y: roughness, z: relief (the lean's scale), w: occlusion's strength */
    float glow[4];     /* rgb: the glow (the material's times the copy's), a: the cutoff */
    float mode[4];     /* x: the alpha mode (PBR3_ALPHA_ in engine_pbr3d.glsl: Depth3Alpha's numbers), y: 1 double-sided */
} Depth3ModelMaterialUniforms;
_Static_assert(sizeof(Depth3ModelMaterialUniforms) == 64, "engine_depth3d_model_shade.glsl, block Material: 64 bytes");
_Static_assert(offsetof(Depth3ModelMaterialUniforms, mode) == 48, "engine_depth3d_model_shade.glsl, block Material: m_mode");

/* The kinds of copy, each drawn by pipelines of its own. */
typedef enum Depth3ModelKind {
    DEPTH3_MODEL_STILL,     /* engine_depth3d_model.vert */
    DEPTH3_MODEL_BENT,      /* engine_depth3d_model_skin.vert: bent by a pose */
    DEPTH3_MODEL_MORPHED,   /* engine_depth3d_model_morph.vert: morphed, then bent or not */
    DEPTH3_MODEL_KINDS,
} Depth3ModelKind;

/* One entry of the frame's list. */
typedef struct Depth3ModelItem {
    const Depth3Model       *model;      /* BORROWED until depth3_end */
    const Depth3Material    *material;   /* BORROWED until depth3_end */
    const Depth3ModelSkin   *skin;       /* BORROWED until depth3_end: NULL, a still copy */
    const Depth3ModelMorph  *morph;      /* BORROWED until depth3_end: NULL, no morph (drawn by the morph pipeline if not) */
    Uint32                   casts;      /* 1: added before depth3_end_casters */
    Uint32                   cut;        /* 1: its material masks or blends (the cut-out pipelines draw it) */
    Uint32                   passes;     /* the passes it is drawn in (bit 0 main, 1 + c shadow map c): depth3_model_prepare */
    float                    sphere[4];  /* x, y, z: the centre of the sphere round it, w: its radius (world) */
    float                    glow;       /* the copy's own (Depth3Instance.glow) */
    Depth3ModelPlaceUniforms place;
} Depth3ModelItem;

/* The pass's model objects. Private: depth3d.h only names the struct.
 * Pipelines are indexed [kind][cut]: cut 1 is the cut-out copies'. */
struct Depth3ModelPass {
    SDL_GPUGraphicsPipeline *lit[DEPTH3_MODEL_KINDS][2];      /* OWNED: the main pass's */
    SDL_GPUGraphicsPipeline *shadow[DEPTH3_MODEL_KINDS][2];   /* OWNED: into the shadow maps, made with them */
    bool                     wanted[DEPTH3_MODEL_KINDS][2];   /* in use: made when they can be (depth3d_model_pipes.c) */
    bool                     lit_failed[DEPTH3_MODEL_KINDS][2];      /* could not be made (logged once): not tried again */
    bool                     shadow_failed[DEPTH3_MODEL_KINDS][2];   /* (until the shadow maps are made again) */
    SDL_GPUSampler          *samplers[DEPTH3_WRAPS][DEPTH3_WRAPS];   /* OWNED: filtered, mipmapped, [wrap_u][wrap_v] */
    SDL_GPUTexture          *flat_finish;            /* OWNED: one texel, no lean, rough 1, metal 1 (the numbers alone) */
    SDL_GPUTexture          *plain_light;            /* OWNED: one texel, glow 1 (the number alone: 0 as made), no occlusion */
    Depth3ModelItem          items[DEPTH3_MAX_MODEL_DRAWS];
};

/* d->model made (its samplers, stand-in pictures and still pipeline) if it
 * is not there yet. False (logged) when it could not be. */
bool depth3_model_enable(Depth3 *d);

/* ---- depth3d_model_material.c ---- */

/* The pass's samplers and stand-in pictures (made by depth3_model_enable;
 * false, logged, when the GPU refused), and their release. */
bool depth3_model_material_enable(Depth3 *d);
void depth3_model_material_shutdown(Depth3 *d);

/* The Material block for a copy of 'mat' whose own glow is 'glow': every
 * number held to its range (a NaN to the number as made), so the shader
 * never reads one it cannot use. Pure. */
void depth3_material_uniforms(const Depth3Material *mat, float glow, Depth3ModelMaterialUniforms *out);

/* True when 'mat' masks or blends: its copies are drawn by the cut-out pipelines. Pure. */
bool depth3_material_cuts(const Depth3Material *mat);

/* The material's three pictures bound with its sampler, at sampler slots
 * 'first' .. 'first' + 2 of the fragment stage (colour, finish, light; the
 * pass's stand-ins where it has none), or the colour picture alone. */
void depth3_material_bind(const Depth3 *d, SDL_GPURenderPass *pass, const Depth3Material *mat, Uint32 first, bool colour_only);

/* ---- depth3d_model_pipes.c ---- */

/* The kind of copy 'it' is. */
Depth3ModelKind depth3_model_kind(const Depth3ModelItem *it);

/* Makes the wanted main-pass pipelines that are not made (and have not
 * failed): at the enables, and before each frame's passes (a cut-out
 * material first drawn this frame). */
void depth3_model_pipes_lit(Depth3 *d);

/* The main pass's pipeline for kind 'k', cut-out or not ('cut'), or NULL:
 * a cut-out one that could not be made falls back on the opaque one. */
SDL_GPUGraphicsPipeline *depth3_model_pipe(const Depth3 *d, Depth3ModelKind k, bool cut, bool shadow);

/* Every pipeline released (the shadow ones alone: with the shadow maps). */
void depth3_model_pipes_release(Depth3 *d, bool shadow_only);

/* What a copy of the list is drawn as (and by which pipeline). */
typedef struct Depth3ModelShape {
    const Depth3ModelSkin  *skin;      /* NULL: not bent */
    float                   pose_row;  /* its pose's first row (-1: none) */
    const Depth3ModelMorph *morph;     /* NULL: not morphed */
    float                   weights_row;   /* its weights' first row (morphed only) */
} Depth3ModelShape;

/* Appends a copy of 'm' to the frame's list (the checks done by the
 * caller): its place from 'in', its skin, pose, morph and weights from
 * 'shape', 'sphere' its centre and radius in the world. False when the
 * list is full (counted). */
bool depth3_model_list_add(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3ModelShape *shape,
                           const Depth3Instance *in, const float sphere[4]);

/* The bending copies' pipelines, made with the first Depth3ModelSkin on a
 * GPU pass (logged once on failure; their shadow ones with the shadow maps). */
void depth3_model_skin_enable(Depth3 *d);
/* The frame's rows (render3d/skin3d.h's storage buffer), or NULL when none went to the GPU this frame. */
SDL_GPUBuffer *depth3_model_skin_rows(const Depth3 *d);
/* The morphing copies' pipeline, made with the first Depth3ModelMorph on a
 * GPU pass (logged once on failure; its shadow one with the shadow maps). */
void depth3_model_morph_enable(Depth3 *d);
/* The most any of 'count' matrices stretches a length (its longest axis). */
float depth3_model_skin_stretch(const Skin3Matrix *matrices, int count);
