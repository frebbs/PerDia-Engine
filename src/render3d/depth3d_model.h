/* =============================================================================
 * render3d/depth3d_model.h: textured models, their detail in pictures
 *
 * OPTIONAL, beside the streamed vertices (render3d/depth3d.h) and the
 * retained meshes (render3d/depth3d_mesh.h): a game that makes no model
 * pays nothing (no pipeline, no sampler, no list).
 *
 * WHY. A Depth3Vertex carries its colour and its normal, so a mesh's
 * detail is only as fine as its vertices: a face painted per vertex needs a
 * vertex every few millimetres, tens of thousands of them, and still shows
 * its triangles close up. A MODEL's vertex carries a place in a picture
 * instead (u, v: 0..1 across and down it), and the lit pass reads the
 * colour, the fine relief, the shine and the glow from PICTURES at every
 * pixel. A few thousand triangles then show detail as fine as the pictures'
 * texels: pores, seams, lips, an iris, a weave. This is how the people and
 * things of a game that should pass for real are drawn.
 *
 * A MODEL (Depth3Model) is vertices and triangles as vertex numbers, kept
 * on the GPU, with a CPU copy (for tests, collecting passes and a refill).
 * A MATERIAL (Depth3Material) is two square pictures made from bytes the
 * game gives (a generator bakes them; nothing is read from a file here),
 * with their mipmaps, and four numbers:
 *   - the COLOUR picture: r, g, b the albedo, as a vertex's r, g, b times
 *     255 (the pass's own colours, not sRGB-decoded); a is unused (255);
 *   - the SURFACE picture: r, g the NORMAL's lean along the tangent and the
 *     bitangent (128: none; depth3_model_lean_byte), b how strongly that
 *     texel shines (SPECULAR), a how much it glows in its own colour;
 *   - specular, gloss, glow, relief: the strengths of the last three, and
 *     how tight the highlight is (the game's to set after the init).
 * One model may be drawn with any material, and a material on any model.
 *
 * TANGENTS. The normal picture leans the normal along the surface, so each
 * vertex says which way along the surface the picture's u grows (its
 * TANGENT, tx, ty, tz) and on which side v grows (tw: +1 or -1).
 * depth3_model_tangents works both out from the triangles' corners and
 * their u, v: call it on the vertices before depth3_model_init.
 *
 * DRAWING: depth3_model_draw adds one copy this frame, placed by a
 * Depth3Instance (render3d/depth3d_mesh.h: a place, three axes, a tint; its
 * 'glow' scales the material's glow). Each copy is ONE draw of its own (not
 * instanced: a model is something there are tens or hundreds of, each with
 * its own pictures; a thousand copies of one rock are a Depth3Mesh). A
 * copy added before depth3_end_casters casts a shadow. Copies outside the
 * camera's view, or outside a shadow map, are left out of that pass
 * (render3d/depth3d_cull.h), by a sphere round the model.
 *
 * OWNERSHIP AND LIFETIME: the caller owns the Depth3Model and
 * Depth3Material structs (statics or fields; never copied while in use).
 * A model owns its two GPU buffers and its CPU copies; a material owns its
 * two textures; both borrow the pass's device: release them before
 * depth3_shutdown. Both must stay alive until the depth3_end of every frame
 * they were drawn in. The frame's list is fixed (DEPTH3_MAX_MODEL_DRAWS,
 * allocated once with the first model or material): no allocation per frame.
 *
 * TESTS AND HEADLESS: on a collecting pass, or one with no GPU, a model is
 * its CPU copy and a material only its numbers; depth3_model_draw into a
 * collecting pass writes the model's triangles as plain Depth3Vertex (moved
 * as the shader moves them, coloured by the tint alone), counted and
 * checked like any others.
 *
 * Example (as labs/game/lab_model.c draws its sphere):
 *     static Depth3ModelVertex v[VERTS];  static Uint32 ix[INDICES];   // built once
 *     depth3_model_tangents(v, VERTS, ix, INDICES);
 *     static Depth3Model ball;  static Depth3Material skin;             // the game's, for the run
 *     (void)depth3_model_init(&ball, &g_pass, v, VERTS, ix, INDICES);
 *     const Depth3MaterialPixels px = { .size = 512, .colour = colour_bytes, .surface = surface_bytes };
 *     (void)depth3_material_init(&skin, &g_pass, &px);
 *     skin.gloss = 48.0f;
 *     // each frame, between depth3_begin and depth3_end:
 *     const Depth3Instance at = depth3_instance(vec3(0, 1, 0), yaw, 1.0f);
 *     depth3_model_draw(&g_pass, &ball, &skin, &at);
 *     // in the GPU shutdown hook, before depth3_shutdown:
 *     depth3_material_release(&skin);
 *     depth3_model_release(&ball);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"   /* Depth3Instance: how a copy is placed */

enum {
    DEPTH3_MAX_MODEL_DRAWS     = 1024,      /* copies of models a frame, all models together */
    DEPTH3_MODEL_MAX_VERTICES  = 262144,    /* a model's vertices at most */
    DEPTH3_MODEL_MAX_INDICES   = 1572864,   /* ... and its vertex numbers (three a triangle) */
    DEPTH3_MATERIAL_MIN_SIZE   = 4,         /* a material's pictures: square, a power of two, texels a side */
    DEPTH3_MATERIAL_MAX_SIZE   = 4096,
};

/* One vertex of a model as the GPU sees it (engine_depth3d_model.vert's
 * inputs, in this order): 48 bytes. */
typedef struct Depth3ModelVertex {
    float x, y, z;          /* the point, in the model's own space */
    float nx, ny, nz;       /* the surface's normal there: length 1, pointing out */
    float tx, ty, tz, tw;   /* the TANGENT: the way u grows along the surface (length 1), and tw, +1 or -1:
                             * the side v grows (depth3_model_tangents fills all four) */
    float u, v;             /* where the pictures are read: 0..1 across, 0..1 down */
} Depth3ModelVertex;

/* A model kept on the GPU. Its fields are its own: read them, change
 * nothing. Zeroed by a failed depth3_model_init and by
 * depth3_model_release, so a zeroed model is a safe "nothing". */
typedef struct Depth3Model {
    SDL_GPUDevice     *gpu;            /* BORROWED: the pass's device (NULL: a CPU-only model) */
    SDL_GPUBuffer     *buffer;         /* OWNED: the vertices on the GPU (NULL when CPU-only) */
    SDL_GPUBuffer     *index_buffer;   /* OWNED: the vertex numbers on the GPU (32-bit) */
    Depth3ModelVertex *vertices;       /* OWNED: the CPU copy, 'vertex_count' of them */
    Uint32            *indices;        /* OWNED: the CPU copy, 'index_count' of them */
    Uint32             vertex_count;
    Uint32             index_count;    /* three a triangle */
    Vec3               centre;         /* a sphere round every vertex, in the model's own space (for culling) ... */
    float              radius;         /* ... its centre and radius */
} Depth3Model;

/* The bytes a material's pictures are made from (BORROWED for the call: the
 * caller's arrays may go after it). Each picture is size x size texels of
 * four bytes, row after row from the top (v = 0). */
typedef struct Depth3MaterialPixels {
    Uint32       size;      /* texels a side: a power of two, DEPTH3_MATERIAL_MIN_SIZE to DEPTH3_MATERIAL_MAX_SIZE */
    const Uint8 *colour;    /* r, g, b: the albedo (a vertex's 0..1 times 255), a: unused (255) */
    const Uint8 *surface;   /* r, g: the normal's lean along the tangent and the bitangent (depth3_model_lean_byte;
                             * 128: none), b: specular 0..255, a: glow 0..255. NULL: flat, no shine, no glow */
} Depth3MaterialPixels;

/* A material: two pictures on the GPU and four numbers. The pictures are
 * its own (change nothing); the four numbers are the GAME'S to set after
 * depth3_material_init, at any time outside depth3_end (they are read as
 * each copy is drawn). Zeroed by a failed init and by the release. */
typedef struct Depth3Material {
    SDL_GPUDevice  *gpu;       /* BORROWED: the pass's device (NULL: numbers only, headless) */
    SDL_GPUTexture *colour;    /* OWNED */
    SDL_GPUTexture *surface;   /* OWNED */
    Uint32          size;      /* texels a side */
    float           specular;  /* the highlight's strength, times the surface picture's b (1 as made; 0: matt) */
    float           gloss;     /* how tight the highlight is, 1 and up (32 as made: skin about 16 to 40, a wet eye 200) */
    float           glow;      /* the glow's strength, times the surface picture's a and the copy's 'glow' (1 as made) */
    float           relief;    /* the normal picture's strength (1 as made; 0: the vertices' normals alone) */
} Depth3Material;

/* The byte a normal's lean is stored as: 'lean' -1..1 (the normal's x or y
 * in the surface's frame) to 1..255, 128 for none (so "no lean" is exact). */
Uint8 depth3_model_lean_byte(float lean);

/* Fills tx, ty, tz, tw of every vertex from the triangles' corners and
 * their u, v ('indices': 'index_count' vertex numbers, three a triangle,
 * each below 'vertex_count'): each triangle's tangent (the way u grows
 * across it) is added to its three corners, then each vertex's sum is made
 * square to its normal and length 1; tw says whether v grows on the side
 * of normal x tangent (+1) or the other (-1). A vertex no triangle with an
 * area in u, v reaches gets any direction square to its normal, tw +1.
 * Pure: writes only 'vertices'. Bad numbers (out of range) are skipped. */
void depth3_model_tangents(Depth3ModelVertex *vertices, Uint32 vertex_count, const Uint32 *indices, Uint32 index_count);

/* Makes 'm' (out: zeroed first) from 'vertex_count' vertices (3 to
 * DEPTH3_MODEL_MAX_VERTICES) and 'index_count' vertex numbers (three a
 * triangle, 3 to DEPTH3_MODEL_MAX_INDICES, each below vertex_count), both
 * COPIED. On a pass with a GPU they go into buffers of the model's own (the
 * first model or material also makes the pass's model pipeline, sampler and
 * list); on a collecting pass or one with no GPU the model is its CPU
 * copies only. 'd' is BORROWED for the call. Allocates (once: at set-up).
 * False (logged, 'm' zeroed): bad arguments, no memory, or the GPU refused. */
bool depth3_model_init(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices, Uint32 vertex_count,
                       const Uint32 *indices, Uint32 index_count);

/* Replaces all of the vertices of 'm' with m->vertex_count new ones
 * (COPIED; the triangles stay): a face whose shape a slider changes, a
 * body morphed between two builds. Its culling sphere is worked out again.
 * Allocates nothing; the GPU buffer is cycled, so a frame still on the GPU
 * keeps drawing the old shape. Refill BEFORE drawing it in a frame. False
 * (logged, 'm' unchanged): bad arguments, a different pass's device, or
 * the GPU refused (then the CPU copy is new and the GPU's old: refill again). */
bool depth3_model_refill(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices);

/* Frees the model's buffers and CPU copies and zeroes 'm'; safe on a zeroed model, and twice. */
void depth3_model_release(Depth3Model *m);

/* Makes 'mat' (out: zeroed first) from 'px' (BORROWED for the call): two
 * textures of px->size a side with all their mipmaps (about 5.3 bytes a
 * texel each: 11 MB for both at 1024, 45 MB at 2048), specular 1, gloss 32,
 * glow 1, relief 1. On a collecting pass or one with no GPU: the numbers
 * and the size only. Allocates (once). False (logged, 'mat' zeroed): a bad
 * size, no colour picture, or the GPU refused. */
bool depth3_material_init(Depth3Material *mat, Depth3 *d, const Depth3MaterialPixels *px);

/* Paints 'mat''s pictures again from 'px' (BORROWED; px->size must be the
 * material's own; a NULL picture keeps the one there): a skin tone or a
 * tattoo changed in an editor. The textures are cycled, so a frame still
 * on the GPU keeps the old ones. Makes one transfer buffer for the call
 * (not for the game loop). False (logged): bad arguments or the GPU refused. */
bool depth3_material_refill(Depth3Material *mat, Depth3 *d, const Depth3MaterialPixels *px);

/* Frees the material's textures and zeroes 'mat'; safe on a zeroed one, and twice. */
void depth3_material_release(Depth3Material *mat);

/* Vertex 'v' of a model as a copy placed by 'in' draws it: the point moved,
 * the normal turned by the inverse transpose (length 1), the tangent by the
 * basis itself (length 1; tw flipped by a mirrored copy), u and v as they
 * were. The same arithmetic as engine_depth3d_model.vert: tests check it. */
Depth3ModelVertex depth3_model_vertex_placed(const Depth3Instance *in, const Depth3ModelVertex *v);

/* The sphere round copy 'in' of 'm' in the world: its centre (out) and
 * radius (returned), as the culling places it. */
float depth3_model_bounds(const Depth3Model *m, const Depth3Instance *in, Vec3 *centre);

/* Adds one copy of 'm' this frame (between depth3_begin and depth3_end),
 * drawn with 'mat' and placed by 'in' (its tint times the colour picture,
 * its glow times the material's; 'in' is copied; 'm' and 'mat' must stay
 * alive until depth3_end). A copy added after depth3_end_casters casts no
 * shadow. On a collecting pass its triangles are written as Depth3Vertex
 * (all, or none and counted in 'dropped'). Refused, counted in
 * d->instances_dropped: outside a frame, an empty model, a CPU-only model
 * or material on a GPU pass, or the frame's list is full. */
void depth3_model_draw(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3Instance *in);
