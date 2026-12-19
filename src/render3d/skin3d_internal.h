/* =============================================================================
 * render3d/skin3d_internal.h: what the skinned models' files and the lit pass share
 *
 * PRIVATE to the lit pass: skin3d.c, skin3d_gpu.c, depth3d.c and
 * depth3d_shadow.c include it; a game uses render3d/skin3d.h. It holds the
 * pass's skinning objects (struct Skin3Pass, which depth3d.h only names) and
 * the hooks depth3_begin, depth3_end and the shadow pass call, each one line
 * beside the textured models' (render3d/depth3d_model.c), so the skinned
 * path stays in files of its own.
 *
 * OWNERSHIP: the Depth3 owns its Skin3Pass (d->skin: made by the first
 * skinned mesh or pose, freed by skin3_pass_shutdown from depth3_shutdown);
 * the pass owns its pipelines and buffers. 'd' is borrowed for every call.
 *
 * Example (from render3d/depth3d.c):
 *     skin3_pass_prepare(d, cmd);   // after the frame's own upload: cull, sort and copy the copies and rows
 *     // ... and inside the main pass:
 *     skin3_pass_draw_lit(d, pass, cmd, vu, &uniforms);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_cull.h"
#include "render3d/skin3d.h"

/* One copy on the GPU (the instance rows of engine_depth3d_skin.vert, locations
 * 6 to 10): five vec4s, 80 bytes. */
typedef struct Skin3Instance {
    float pos[4];   /* xyz: where the mesh's origin goes, w: its glow */
    float x[4];     /* xyz: where its x axis goes, w: tint red */
    float y[4];     /* ... y axis, w: tint green */
    float z[4];     /* ... z axis, w: tint blue */
    float ref[4];   /* x: its pose's first row (-1: as made), y: its palette's (-1: none), z: see-through, w: unused */
} Skin3Instance;
_Static_assert(sizeof(Skin3Instance) == 80, "engine_depth3d_skin.vert: an instance is 80 bytes");

/* One copy of the frame's list. */
typedef struct Skin3Item {
    const Skin3Mesh *mesh;     /* BORROWED until depth3_end */
    Uint32           casts;    /* 1: added before depth3_end_casters */
    Uint32           passes;   /* bit 0 the main pass, 1 + c shadow map c (skin3_pass_prepare) */
    Uint32           seq;      /* its place in the order the copies were added: the sort's tie-breaker */
    float            sphere[4];
    Skin3Instance    gpu;
} Skin3Item;

/* A run of one mesh's copies in one pass's part of the instance buffer. */
typedef struct Skin3Run {
    const Skin3Mesh *mesh;
    Uint32           first;
    Uint32           count;
} Skin3Run;

/* The passes a copy's runs are kept for: the main pass and each sun's map (parts of
 * 'instances'), then the lamps' tiles (DEPTH3_CULL_LAMP_BIT is bit DEPTH3_CULL_PASSES:
 * the same number), whose copies go to 'lamp_instances', made by the first casting lamp. */
enum { SKIN3_PASSES = DEPTH3_CULL_PASSES + 1 };

/* The pass's skinning objects: GPU objects (NULL on a collecting pass) and
 * the frame's fixed lists, all in one allocation made once. */
struct Skin3Pass {
    SDL_GPUGraphicsPipeline *pipeline;          /* OWNED: the main pass's */
    SDL_GPUGraphicsPipeline *shadow_pipeline;   /* OWNED: made with the shadow map */
    bool                     shadow_failed;     /* it could not be made (logged once): no shadows from skinned copies */
    bool                     gpu_failed;        /* the GPU objects could not be made (logged once) */
    SDL_GPUBuffer           *instances;         /* OWNED: the copies, one part a pass */
    SDL_GPUBuffer           *rows_buffer;       /* OWNED: the poses and palettes, a storage buffer */
    SDL_GPUTransferBuffer   *transfer;          /* OWNED: fills both */
    SDL_GPUBuffer           *lamp_instances;    /* OWNED: the copies lamps' shadow tiles draw (made by the first casting lamp that reaches one) */
    SDL_GPUTransferBuffer   *lamp_transfer;     /* OWNED: fills it */
    Uint32                   mesh_ids;          /* skinned meshes made on this pass */
    Uint32                   row_count;         /* rows put this frame */
    Uint32                   dropped;           /* refused this frame */
    Uint32                   in_main;           /* copies left in the main pass */
    bool                     ready;             /* this frame's copies and rows are on the GPU */
    bool                     rows_ready;        /* this frame's rows are on the GPU (skin3_pass_rows) */
    Uint32                   run_count[SKIN3_PASSES];
    Uint32                   pass_first[SKIN3_PASSES];   /* where each pass's copies start in 'instances' */
    float                    rows[SKIN3_MAX_ROWS][4];
    Uint8                    pose_bones[SKIN3_MAX_ROWS];   /* at a pose's first row: its bones (0: not a pose) */
    Skin3Item                items[SKIN3_MAX_DRAWS];
    Skin3Run                 runs[DEPTH3_CULL_PASSES][SKIN3_MAX_DRAWS];
    Skin3Run                *lamp_runs;         /* OWNED: the lamps' tiles' runs (SKIN3_MAX_DRAWS), made with lamp_instances */
};

/* d->skin, made (zeroed, CPU lists only) if it is not there yet. NULL (logged) with no memory. */
struct Skin3Pass *skin3_pass_get(Depth3 *d);
/* The GPU objects of d->skin on a pass with a GPU, made once. False when there are none (logged once). */
bool skin3_pass_enable_gpu(Depth3 *d);

/* depth3_begin: a new frame, nothing put or drawn. */
void skin3_pass_begin(Depth3 *d);
/* depth3_end, after the frame's own upload and the culling's set-up: which
 * passes each copy is drawn in, the copies sorted by mesh into each pass's
 * part, and they and the rows copied to the GPU (a copy pass of its own). */
void skin3_pass_prepare(Depth3 *d, SDL_GPUCommandBuffer *cmd);
/* The main pass: every mesh's copies, one instanced draw each. */
void skin3_pass_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                         const Depth3FragmentUniforms *fu);
/* The shadow pipeline, made with the shadow map (logged once on failure). */
void skin3_pass_shadow_init(Depth3 *d, float slope_bias);
/* Releases it with the shadow map it was made for (safe if none). */
void skin3_pass_shadow_release(Depth3 *d);
/* Shadow map 'cascade': the casting copies (the pipeline bound here). */
void skin3_pass_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                            int cascade);
/* The frame's rows on the GPU, for the textured models that bend
 * (render3d/depth3d_model_skin.c), or NULL when none were sent this frame. */
SDL_GPUBuffer *skin3_pass_rows(const Depth3 *d);
/* The matrices of pose 'handle' put this frame (skin3_put_pose), and in
 * 'bones' how many; NULL when the handle is not a pose of this frame. */
const Skin3Matrix *skin3_pass_pose(const Depth3 *d, Uint32 handle, int *bones);
/* Frees d->skin and its GPU objects (safe if none). */
void skin3_pass_shutdown(Depth3 *d);
