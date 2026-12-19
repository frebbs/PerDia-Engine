/* =============================================================================
 * render3d/depth3d_lamp_shadow_internal.h: the lamps' shadows' hooks inside
 * the lit pass
 *
 * PRIVATE to the 3D pass: depth3d.c, depth3d_lights.c, depth3d_mesh.c,
 * depth3d_model.c and depth3d_lamp_shadow_gpu.c call these; a game uses
 * depth3d_lamp_shadow.h only (Depth3Scene.lamp_shadows, Depth3Lamp.shadow,
 * the stats).
 *
 * THE FRAME, in the order depth3_begin .. depth3_end calls it:
 *   depth3_lamp_shadow_begin      the streamed sums start again (depth3_begin)
 *   depth3_lamp_shadow_note       each streamed casting triangle, as written,
 *                                 summed into the lamps it reaches (only while
 *                                 some lamp held tiles in the frame before)
 *   depth3_lamp_shadow_plan       the budget: which kept lamps cast, their
 *                                 faces, matrices and strengths (depth3_lights_prepare)
 *   depth3_lamp_shadow_fold /     each mesh copy inside a casting lamp's reach
 *   depth3_lamp_shadow_moving     folded into its signature, or marked moving
 *                                 (depth3_mesh_upload_lamps, after the culling)
 *   depth3_lamp_shadow_pass       the rest folded, the tiles to draw chosen and
 *                                 drawn (depth3_end, after the sun's shadow pass)
 *   depth3_lamp_shadow_bind       the atlas and the faces' buffer, for the shaders
 *                                 that read them (engine_depth3d.frag, _model.frag)
 *
 * OWNERSHIP: everything here is Depth3.lamp_shadow's (struct
 * Depth3LampShadowPass, private to depth3d_lamp_shadow_gpu.c), made by the
 * first plan in which a lamp asks to cast, released by depth3_lamp_shadow_release
 * (depth3_shutdown).
 *
 * Example (from depth3_end in depth3d.c):
 *     const bool shadow_ok = depth3_shadow_pass(d, cmd, scene, &vu.sun_matrix[0][0]);
 *     if (shadow_ok) depth3_lamp_shadow_pass(d, cmd);   // the lamps' tiles that changed, drawn by the sun's pipelines
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"   /* Depth3Lamp, Depth3LampRank, Depth3LightGrid */

/* ---- The pass's own state (depth3d_lamp_shadow_gpu.c and _pass.c) ------------------------ */

enum {
    LS3_INFO_FLOATS = 4,    /* a kept light's record: first face record (-1: none), faces, strength, push a metre */
    LS3_FACE_FLOATS = 20,   /* a face record: the matrix's four rows, then the tile (u, v, size, tap step) */
    LS3_RECORD_FLOATS = DEPTH3_MAX_SHADED_LIGHTS * LS3_INFO_FLOATS + DEPTH3_LAMP_SHADOW_FACES * LS3_FACE_FLOATS,
    LS3_MAX_LAMPS = DEPTH3_LAMP_SHADOW_MAX_LAMPS,
};
_Static_assert((int)DEPTH3_CULL_LAMPS == (int)DEPTH3_LAMP_SHADOW_MAX_LAMPS, "the culling holds every casting lamp's sphere");

/* One face of the atlas, kept between frames. */
typedef struct Depth3LampFace {
    Uint64 key;     /* the lamp whose depth it holds (0: none) */
    Uint64 sig;     /* that lamp's signature when it was drawn */
    int    role;    /* which of the lamp's faces (0 .. 5) */
    bool   valid;   /* it holds that depth (false: never drawn, or drawn empty) */
    bool   held;    /* given to a lamp this frame */
} Depth3LampFace;

/* One lamp that casts this frame. */
typedef struct Depth3LampTile {
    Uint64 key;          /* where it is, its axis, reach, cone and class: equal keys draw equal faces */
    Vec3   pos, dir;
    float  cone, reach;
    Vec3   centre;       /* its sphere of reach (depth3_lamp_sphere) */
    float  radius;
    int    tile_class, faces;
    int    slot[6];      /* its atlas faces, by role */
    int    watch;        /* its place on the watch list (-1: it did not cast last frame) */
    Uint64 sig;          /* this frame's signature */
    bool   moving;       /* something inside its sphere moves unseen */
    bool   draw;         /* its faces are drawn this frame */
} Depth3LampTile;

struct Depth3LampShadowPass {
    SDL_GPUTexture          *atlas;      /* OWNED: depth, atlas x atlas (NULL until the first casting frame) */
    SDL_GPUBuffer           *records;    /* OWNED: the records the shaders read (storage) */
    SDL_GPUTransferBuffer   *transfer;   /* OWNED: their upload */
    SDL_GPUGraphicsPipeline *clear;      /* OWNED: writes the far plane over a tile */
    int                      atlas_size;
    SDL_GPUTextureFormat     format;     /* the atlas's (the sun's map's, so its pipelines draw here) */
    float                    drawn_bias; /* the shadow pipelines' slope bias the faces were drawn with */
    bool                     fresh;      /* the atlas is new: cleared whole by the next pass */
    bool                     reset;      /* depth3_lamp_shadows_reset: every face drawn again */
    bool                     ready;      /* this frame's records are on the GPU: the shaders may read them */
    Depth3LampFace                 faces[DEPTH3_LAMP_SHADOW_FACES];
    Depth3LampTile                 tiles[LS3_MAX_LAMPS];
    int                      tile_count;
    int                      asked;      /* lamps that asked this frame */
    /* THE WATCH LIST: last frame's casting lamps, their spheres, the box round them all, and this frame's streamed sums. */
    Uint64                   watch_key[LS3_MAX_LAMPS];
    float                    watch[LS3_MAX_LAMPS][4];
    Uint64                   watch_sum[LS3_MAX_LAMPS];
    int                      watch_count;
    Vec3                     watch_lo, watch_hi;
    float                    softness, bias;   /* this frame's, from the scene */
    Depth3LampShadowAsk      asks[DEPTH3_MAX_SHADED_LIGHTS];
    Depth3LampShadowGrant    grants[DEPTH3_MAX_SHADED_LIGHTS];
    Depth3LampRank           order[DEPTH3_MAX_SHADED_LIGHTS];   /* the asking lamps: importance, kept index */
    float                    rec[LS3_RECORD_FLOATS];
    Depth3LampShadowStats    stats;
};

/* Which lamps' faces are drawn this frame (the rest of the signatures folded
 * first), and the stats (depth3d_lamp_shadow_gpu.c). */
void depth3_lamp_shadow_choose(Depth3 *d, struct Depth3LampShadowPass *p);

/* This frame's casting lamps become the watch list of the next frame's streamed sums. */
void depth3_lamp_shadow_keep_watch(struct Depth3LampShadowPass *p);

/* The faces of every lamp drawn this frame now hold its depth at this frame's
 * signature ('empty': drawn empty, the benchmark's, so they hold nothing). */
void depth3_lamp_shadow_mark_drawn(struct Depth3LampShadowPass *p, bool empty);

/* ---- The hooks ------------------------------------------------------------------------------ */

/* A new frame: the streamed sums start from 0. */
void depth3_lamp_shadow_begin(Depth3 *d);

/* 'count' streamed vertices (whole triangles) just written by the game, read
 * from 'v' (the caller's, never the mapped buffer): each casting triangle's
 * hash added to the sums of the lamps (those that held tiles last frame)
 * whose sphere it meets. Does nothing when no lamp held tiles. */
void depth3_lamp_shadow_note(Depth3 *d, const Depth3Vertex *v, Uint32 count);

/* The frame's budget, from the light pick's 'kept' lamps ('rank[0 .. kept)'
 * into 'all'), seen from the grid's eye: the casting lamps, their tiles and
 * strengths, their spheres in d->cull for the culling. Called once a frame
 * by depth3_lights_prepare, whatever 'kept' is. */
void depth3_lamp_shadow_plan(Depth3 *d, const Depth3Scene *scene, const Depth3Lamp *all, const Depth3LampRank *rank,
                             int kept, const Depth3LightGrid *grid);

/* Folds a caster at 'centre', 'radius' with content hash 'hash' into the
 * signature of every casting lamp whose sphere it meets. */
void depth3_lamp_shadow_fold(Depth3 *d, Vec3 centre, float radius, Uint64 hash);

/* A still or morphing model copy's part of a signature: its model and morph
 * (by address), its place, axes and tint, and its morph 'weights' ('count' of
 * them; NULL for a still copy). Not its pose rows' numbers: equal shapes in
 * another frame order hash the same. */
struct Depth3ModelItem;
Uint64 depth3_lamp_shadow_model_hash(const struct Depth3ModelItem *it, const float *weights, int count);

/* A caster at 'centre', 'radius' that moves in ways the CPU does not see: the
 * tiles of every casting lamp whose sphere it meets are drawn this frame. */
void depth3_lamp_shadow_moving(Depth3 *d, Vec3 centre, float radius);

/* True when this frame has lamps that cast (the shaders then read their records). */
bool depth3_lamp_shadow_active(const Depth3 *d);

/* The rest of the signatures folded (models, skinned copies, GPU-written
 * runs), the tiles to draw chosen, the records uploaded and the tiles drawn,
 * on 'cmd'. After the sun's shadow pass (its pipelines draw the casters). */
void depth3_lamp_shadow_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd);

/* One texel of the atlas as a share of its side (0: no lamp casts this frame). */
float depth3_lamp_shadow_texel(const Depth3 *d);

/* The lights' buffer of lamps (depth3d_lights.c): bound where no records are, never read. */
SDL_GPUBuffer *depth3_lights_lamp_buffer(const Depth3 *d);

/* Binds the atlas as fragment sampler 'sampler_slot' and the faces' buffer
 * as fragment storage buffer 2 (after the lights' two). With no atlas, the
 * sun's map and the lamps' buffer stand in (never read: the uniforms say so). */
void depth3_lamp_shadow_bind(const Depth3 *d, SDL_GPURenderPass *pass, Uint32 sampler_slot);

/* Releases what 'd' made for lamps' shadows (safe with none). */
void depth3_lamp_shadow_release(Depth3 *d);

/* The mesh copies' part (depth3d_mesh.c): the copies of this frame with the
 * lamp bit, written to their own instance buffer (made the first time), and
 * drawn into one face through 'matrix' (16 floats, column by column). */
void depth3_mesh_upload_lamps(Depth3 *d, SDL_GPUCopyPass *copy);
void depth3_mesh_draw_lamp_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix);
void depth3_mesh_lamps_release(Depth3 *d);

/* The shader file's guard band (LS3_GUARD: texels drawn beyond each edge of a face), and its sums
 * (engine_lamp_shadow3d.glsl, compiled as C in depth3d_lamp_shadow.c). */
extern const float LS3_GUARD_TEXELS;
int ls3_cube_face(float x, float y, float z);
float ls3_drawn_tan(float tan_inner, float texels);
float ls3_depth(float near, float far, float ahead);
float ls3_normal_offset(float bias, float drawn_tan, float texels, float dist);
float ls3_strength(float importance, float cut);
