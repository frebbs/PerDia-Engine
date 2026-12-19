/* =============================================================================
 * render3d/depth3d_blocks_internal.h: what the block world's files share
 *                                     (see depth3d_blocks.h)
 *
 * PRIVATE to depth3d_blocks.c (the CPU side: what changed, the jobs, the
 * pool's ranges), depth3d_blocks_gpu.c (pipelines, buffers, culling, draws)
 * and the lit pass's files that call the hooks at the end (depth3d.c,
 * depth3d_shadow.c, depth3d_lamp_shadow_pass.c, depth3d_blend_gpu.c).
 *
 * OWNERSHIP: struct Depth3BlockPass is the Depth3's (Depth3.blocks), made by
 * the first depth3_blocks_draw, released by depth3_blocks_release (which
 * depth3_shutdown calls); every array and GPU object in it is its own.
 *
 * Example (from depth3d.c, the main pass):
 *     depth3_blocks_draw_lit(d, pass, cmd, vu, &uniforms);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_blocks.h"
#include "render3d/block3d_mesh.h"
#include "physics/block3d_origin.h"
#include "physics/blocklight3d.h"

struct Depth3VertexUniforms;
struct Depth3FragmentUniforms;

enum {
    BLOCK3_POOL_BLOCK_BYTES = 4096,             /* the pool's unit: 512 vertices */
    BLOCK3_GPU_LOOK_ROWS = 4,                   /* vec4 rows of one look on the GPU (depth3d_blocks_draw.c) */
    BLOCK3_GPU_KIND_ROWS = 3 * BLOCK3_GPU_LOOK_ROWS,   /* ... of a kind: a look for each Block3FaceGroup (block_kind_rows) */
    BLOCK3_LISTS = 9,                           /* the draw lists of a frame (enum below) */
    BLOCK3_INDIRECT_BYTES = 20,                 /* SDL_GPUIndexedIndirectDrawCommand */
};

/* A frame's draw lists: one indirect call each (the clear one in pieces). */
enum {
    BLOCK3_LIST_MAIN_OPAQUE, BLOCK3_LIST_MAIN_CUTOUT, BLOCK3_LIST_CLEAR,
    BLOCK3_LIST_SUN0_OPAQUE, BLOCK3_LIST_SUN0_CUTOUT, BLOCK3_LIST_SUN1_OPAQUE, BLOCK3_LIST_SUN1_CUTOUT,
    BLOCK3_LIST_LAMP_OPAQUE, BLOCK3_LIST_LAMP_CUTOUT,
};

/* One section's mesh in the pool. */
typedef struct Depth3BlockMesh {
    Sint32 cx, cz, sy;        /* its section */
    Uint32 gsec;              /* the grid's section number: column slot x sections + sy */
    Uint32 first;             /* its first vertex in the pool */
    Uint32 blocks;            /* pool blocks it holds (from first / 512) */
    Uint32 quads[BLOCK3_MESH_OUTPUTS];   /* its quads, by run: opaque from 'first', then cutout, then clear */
    Uint32 faces;             /* the unit faces they cover */
    Uint32 generation;        /* rises at each re-mesh (the lamps' signatures) */
    bool   live;
} Depth3BlockMesh;

/* What the pass knows of each section of the grid (by its number). */
typedef struct Depth3BlockSection {
    Uint64 hash;        /* the content of its 27 sections when last meshed (0: never) */
    Uint64 light_hash;  /* the light it was meshed with (its padded bytes, hashed; 0: none given) */
    Sint32 mesh;        /* its mesh, -1 none */
    bool   pending;     /* on the list of sections to mesh */
    bool   refused;     /* its last mesh found no room in the pool: tried again when room is freed */
} Depth3BlockSection;

/* A waiting section's place in the order of meshing: nearest the focus first, ties by position. */
typedef struct Depth3BlockOrder {
    float  d2;
    Sint32 cx, cz, sy;
    Uint32 gsec;
} Depth3BlockOrder;

/* One meshing job of a frame: the main thread fills its input, a worker meshes. */
typedef struct Depth3BlockJob {
    struct Depth3BlockPass *pass;
    Uint32           gsec;
    Sint32           cx, cz, sy;
    Uint64           hash;
    Uint64           light_hash;
    Block3Cell       cells[BLOCK3_PADDED_CELLS];   /* the padded section, copied on the main thread */
    Uint8            light[BLOCK3_PADDED_CELLS];   /* ... and its light (blocklight3_near_padded), when a light is given */
    bool             lit;      /* 'light' holds the light */
    Block3MeshCounts counts;
    Block3MeshVertex *verts;   /* OWNED: its vertices, copied out of the worker's buffer (grown as needed) */
    Uint32           cap;      /* ... their room, in vertices */
    bool             made;     /* the copy succeeded (false: out of memory, the section waits) */
    Uint32           offset;   /* where its vertices went in the upload (bytes) */
    bool             fits;     /* they found room in this frame's upload */
    int              slot;     /* its job slot, -1 when meshed on the main thread */
} Depth3BlockJob;

/* One upload of a frame: bytes of the mapped transfer to a place in the pool (or in the places' buffer). */
typedef struct Depth3BlockCopy {
    Uint32 src, dst, bytes;
    bool   places;
} Depth3BlockCopy;

struct Depth3BlockPass {
    /* What it shows (borrowed each frame; kept only to notice a change). */
    const Block3Grid *grid;
    Block3Config      cfg;
    Uint64            grid_bytes;   /* the grid's block size: a grid made anew at the same address differs in time */
    const Block3Kind *kinds;
    Uint32            kind_count;
    Depth3BlocksConfig config;
    Uint32            mesh_flags;
    bool              wire;
    bool              looks_stale;   /* the kinds' looks to send to the GPU */
    Uint32            skip;
    Block3Pos         origin;
    Uint32            epoch_seen;    /* the grid's epoch at the last frame (the change list from just before it) */
    Uint64            world_hash;    /* the grid's hash at the last frame read of its change list */
    const BlockLight3 *light;        /* this frame's light (depth3_blocks_set_light; borrowed), or NULL */
    Uint64            light_world;   /* the light's hash at the last frame read of its change list */
    bool              ring;          /* on a ring (depth3_blocks_stream_attach): a column waits to be whole (and lit) */
    float             sky_scale;     /* depth3_blocks_set_daylight: the sky term's factor (1) */
    bool              room_freed;    /* pool blocks were given back since the refused sections were last tried */
    bool              active;        /* depth3_blocks_draw was called this frame */
    bool              failed;        /* its objects could not be made (logged once) */
    Vec3              focus;
    /* The grid's columns and sections as last seen. */
    Sint32             *col_cx, *col_cz;
    Uint8              *col_live;
    Uint8              *col_gate;   /* 1: the column may be meshed this frame (whole and lit, on a ring) */
    Depth3BlockSection *sections;   /* cfg.columns x cfg.sections */
    Uint32             *pending;    /* section numbers waiting to be meshed */
    Uint32              pending_count;
    Depth3BlockOrder   *order;          /* scratch for choosing the nearest */
    Uint32              pending_ready;  /* the first ones of 'pending' whose columns may be meshed now */
    /* The meshes. */
    Depth3BlockMesh *meshes;
    Uint32          *free_meshes;
    Uint32           free_count;
    Uint32           mesh_high;       /* meshes[0 .. mesh_high) ever used */
    Uint32           live_meshes;
    /* The pool: a bit a block, set when used. */
    Uint64 *pool_bits;
    Uint32  pool_blocks;
    Uint32  pool_used;
    /* This frame's meshing. */
    Depth3BlockJob    *jobs;           /* sections_a_frame */
    Block3MeshScratch *scratch;        /* one a worker, and one for the main thread */
    Block3MeshVertex  *out;            /* BLOCK3_MESH_MAX_VERTICES a worker, and the main thread's */
    int                workers;
    Uint8             *upload_map;     /* the mapped upload while jobs run */
    Depth3BlockCopy   *copies;         /* this frame's uploads: vertices, then places */
    Uint32             copy_count;
    Uint32            *place_dirty;    /* meshes made this frame (their places go to the GPU; kept until uploaded) */
    Uint32             place_count;
    bool               place_all;      /* every place again (the origin moved) */
    /* GPU objects (depth3d_blocks_gpu.c). */
    SDL_GPUBuffer *pool, *indices, *places, *lists, *looks;
    Uint32 looks_kinds;                    /* kinds the looks buffer holds */
    SDL_GPUTransferBuffer *upload, *list_upload, *look_upload;
    Uint32 upload_bytes;
    SDL_GPUGraphicsPipeline *lit[BLOCK3_MESH_OUTPUTS], *wire_pipeline;
    SDL_GPUGraphicsPipeline *shadow[2];    /* opaque, cutout */
    SDL_GPUTextureFormat shadow_format;
    float shadow_bias;
    bool shadow_failed;
    /* This frame's lists (in the list buffer one after another). */
    Uint32 list_first[BLOCK3_LISTS], list_count[BLOCK3_LISTS];
    SDL_GPUIndexedIndirectDrawCommand *cmds;   /* BLOCK3_LISTS x max_meshes: each list's commands, packed on upload */
    Uint32 *clear_order;                   /* the clear run's meshes, far to near ... */
    float  *clear_distance2;               /* ... and their centres' squared distances from the eye */
    Uint32  clear_drawn;                   /* clear commands drawn so far this frame (the blended pass's pieces) */
    bool    lists_ready;
    Depth3BlocksStats stats;
};

/* ---- depth3d_blocks.c: the CPU side ------------------------------------------------------------- */

/* Makes the pass's CPU arrays for grid config 'cfg' (d->blocks set). False (logged) when out of memory. */
bool depth3_blocks_make(struct Depth3BlockPass *p, const Block3Config *cfg);
/* Frees the CPU arrays (not the GPU objects). */
void depth3_blocks_free_cpu(struct Depth3BlockPass *p);
/* The place of mesh 'm' in the world: its section's low corner less the origin. */
Vec3 depth3_blocks_place(const struct Depth3BlockPass *p, const Depth3BlockMesh *m);

/* The pass's own bookkeeping, shared by depth3d_blocks.c and depth3d_blocks_scan.c. */
void depth3_blocks_drop_mesh(struct Depth3BlockPass *p, Uint32 gsec);
void depth3_blocks_forget(struct Depth3BlockPass *p, Uint32 gsec);
void depth3_blocks_pend(struct Depth3BlockPass *p, Uint32 gsec);

/* ---- depth3d_blocks_scan.c: what changed, what may be meshed, in what order ------------------------------- */

/* The neighbourhood hash of section 'sy' of near->cx, cz (its 27 sections' cell hashes, by place). Never 0. */
Uint64 depth3_blocks_neighbourhood(const Block3Grid *g, const Block3Near *near, Uint32 sy);
/* A hash of padded light bytes (never 0). */
Uint64 depth3_blocks_light_hash(const Uint8 light[BLOCK3_PADDED_CELLS]);
/* Columns come and gone, the gates, the grid's and the light's changes, the refused tried again (main thread). */
void depth3_blocks_scan(struct Depth3BlockPass *p, const Block3Grid *g);
/* The waiting sections in the order of meshing (nearest 'focus' first, ties by position; those whose column
 * may not be meshed yet last, and not counted in pending_ready); faceless sections settled at once. */
void depth3_blocks_sort(struct Depth3BlockPass *p, const Block3Grid *g, Vec3 focus);

/* ---- depth3d_blocks_gpu.c: the GPU side --------------------------------------------------------- */

/* The GPU objects the pass needs every frame (buffers, the lit pipelines). False (logged): none drawn. */
bool depth3_blocks_gpu_make(struct Depth3 *d, struct Depth3BlockPass *p);
/* Releases every GPU object of the pass. */
void depth3_blocks_gpu_release(struct Depth3 *d, struct Depth3BlockPass *p);
/* Maps the frame's upload (for the jobs to write into); NULL (logged) on failure. */
Uint8 *depth3_blocks_map_upload(struct Depth3 *d, struct Depth3BlockPass *p);
void depth3_blocks_unmap_upload(struct Depth3 *d, struct Depth3BlockPass *p);

/* ---- The lit pass's hooks (depth3d_blocks_gpu.c) ------------------------------------------------- */

/* depth3_begin: no block world this frame until depth3_blocks_draw says so. */
void depth3_blocks_begin(struct Depth3 *d);
/* depth3_end, after the culling is worked out: this frame's lists culled and written, the lamps' signatures
 * folded. */
void depth3_blocks_prepare(struct Depth3 *d);
/* True when this frame has something of the block world to upload (upload_frame's copy pass). */
bool depth3_blocks_pending(const struct Depth3 *d);
/* Inside the frame's copy pass: the new meshes, their places, the lists, the looks. */
void depth3_blocks_upload(struct Depth3 *d, SDL_GPUCopyPass *copy);
/* True when this frame draws a block world (main pass); with casting sections (shadow passes); with clear
 * sections (the blended sub-pass must run). */
bool depth3_blocks_any(const struct Depth3 *d);
bool depth3_blocks_casts(const struct Depth3 *d);
bool depth3_blocks_clear_any(const struct Depth3 *d);
/* The opaque and cutout sections into the main pass (and the wireframe). */
void depth3_blocks_draw_lit(struct Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                            const struct Depth3VertexUniforms *vu, const struct Depth3FragmentUniforms *fu);
/* The casting sections into shadow map 'cascade' (its viewport set; 'matrix' its 16 floats). */
void depth3_blocks_draw_shadow(struct Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix,
                               int cascade);
/* The sections in a casting lamp's reach into one of its tiles. */
void depth3_blocks_draw_lamp_shadow(struct Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix);
/* Makes the two shadow pipelines for the pass's shadow format and 'slope_bias' if they are not made for them. */
void depth3_blocks_shadow_init(struct Depth3 *d, float slope_bias);
/* THE CLEAR RUN in the blended sub-pass, in pieces: the squared distance from the eye of the next clear
 * section not drawn yet (-1: none left), and the next sections drawn while their squared distance is at least
 * 'limit2' ('beyond': above it). */
float depth3_blocks_clear_next(const struct Depth3 *d);
void depth3_blocks_draw_clear(struct Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                              const struct Depth3VertexUniforms *vu, const struct Depth3FragmentUniforms *fu, float limit2,
                              bool beyond);
