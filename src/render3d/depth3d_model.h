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
 * colour, the fine relief, the roughness, the metal and the glow from
 * PICTURES at every pixel. A few thousand triangles then show detail as
 * fine as the pictures' texels: pores, seams, lips, an iris, a weave. This
 * is how the people and things of a game that should pass for real are drawn.
 *
 * A MODEL (Depth3Model) is vertices and triangles as vertex numbers, kept
 * on the GPU, with a CPU copy (for tests, collecting passes and a refill).
 * A vertex may carry a colour of its own (Depth3ModelVertex.colour, glTF's
 * COLOR_0): the base colour is multiplied by it; a model whose vertices'
 * colours are all 0 has none (white).
 *
 * A MATERIAL (Depth3Material) is glTF's METALLIC-ROUGHNESS material
 * (assets/shaders/engine_pbr3d.glsl explains the light it sends back): up to
 * three square pictures made from bytes the game gives (a generator bakes
 * them, or render3d/depth3d_gltf.h from a file's), with their mipmaps, and
 * the numbers they are multiplied by:
 *   - the COLOUR picture: r, g, b the BASE colour (the pass's own colours,
 *     as a vertex's r, g, b times 255: not sRGB-decoded, below), a the
 *     COVERAGE (255 solid; read by the alpha modes);
 *   - the FINISH picture: r, g the NORMAL's lean along the tangent and the
 *     bitangent (128: none; depth3_model_lean_byte), b the ROUGHNESS (0 a
 *     mirror .. 255 chalk), a the METALNESS (0 a dielectric .. 255 a bare metal);
 *   - the LIGHT picture: r, g, b the GLOW, light of the surface's own (a
 *     screen, an ember), a the OCCLUSION: how much of the light from all
 *     round (the ambient, the sky, the mirrored sky) reaches the texel
 *     (255: all; a crease's floor less).
 * The numbers (the game's to change at any time outside depth3_end): the
 * base colour factor, metallic, roughness, relief (the lean's scale: glTF's
 * normal scale), occlusion (its strength), glow (a colour, in the scene's
 * light units: it may pass 1; the lens's exposure applies to it as to all
 * the light), the ALPHA mode with its cutoff, double-sided, and how the
 * pictures repeat past their edges. One model may be drawn with any
 * material, and a material on any model.
 *
 * COLOURS ARE NOT sRGB-DECODED (decided 2026-12-18, kept): the lit pass
 * writes its picture to an 8-bit swap chain with no transfer curve
 * (SDL_GPU_SWAPCHAINCOMPOSITION_SDR), so every colour of the pass, a
 * vertex's, a surface's, a material's, is used as the number it is. A
 * picture's bytes are read the same way, so a model sits among the rest of
 * a scene in the same colours. The finish and light pictures are data,
 * read as they are too. When the pass gains a transfer curve, the colour
 * and light pictures become sRGB textures (one format each) with it.
 *
 * ALPHA. OPAQUE ignores the coverage. MASK leaves out (discards) a pixel
 * whose coverage is below 'cutoff': a leaf, a fence, lace. BLEND (glass, a
 * veil) is drawn as a SCREEN DOOR, the pass's own see-through
 * (depth3_set_see_through): a 4 x 4 ordered dither keeps that share of the
 * pixels, so it needs no sorting, takes the fog and the lights as every
 * other pixel, and casts a shadow as thin as it is; it shows the dither as a
 * fine halftone close up (the blended sub-pass, render3d/depth3d_blend.h,
 * draws quads only). The sun's and the lamps' shadows are cut the same way.
 * A cut-out copy is drawn by pipelines of its own (made the first time one
 * is drawn), so the opaque ones keep the GPU's early depth test.
 *
 * DOUBLE-SIDED. Every copy is drawn from both sides (no face is culled: a
 * mirrored copy needs no other pipeline). A DOUBLE-SIDED material's back
 * faces are lit as fronts (their normal turned to the eye); a one-sided
 * one's back faces are lit with the normal as made (as glTF would not show
 * them, keep the material double-sided where they can be seen).
 *
 * TANGENTS. The finish picture leans the normal along the surface, so each
 * vertex says which way along the surface the picture's u grows (its
 * TANGENT, tx, ty, tz) and on which side v grows (tw: +1 or -1).
 * depth3_model_tangents works both out from the triangles' corners and
 * their u, v: call it on the vertices before depth3_model_init (a file's
 * own tangents are used as they are: render3d/depth3d_gltf.h). It is
 * MikkTSpace's idea, not its exact code: the same tangent a triangle, the
 * same weighting by each corner's angle, but no vertex is split where the
 * handedness changes (a vertex takes its triangles' majority), and the
 * bitangent is rebuilt from the normal and tangent, not kept. A normal
 * picture BAKED against MikkTSpace's tangents then shows faint shading
 * seams where a model's u, v mirror or its triangles are long and thin;
 * on even, unmirrored triangles the two agree to a degree or two.
 *
 * DRAWING: depth3_model_draw adds one copy this frame, placed by a
 * Depth3Instance (render3d/depth3d_mesh.h: a place, three axes, a tint
 * times the base colour; its 'glow' scales the material's glow). Each copy is ONE draw of its own (not
 * instanced: a model is something there are tens or hundreds of, each with
 * its own pictures; a thousand copies of one rock are a Depth3Mesh). A
 * copy added before depth3_end_casters casts a shadow. Copies outside the
 * camera's view, or outside a shadow map, are left out of that pass
 * (render3d/depth3d_cull.h), by a sphere round the model.
 *
 * OWNERSHIP AND LIFETIME: the caller owns the Depth3Model and
 * Depth3Material structs (statics or fields; never copied while in use).
 * A model owns its two GPU buffers and its CPU copies; a material owns its
 * textures (one to three: a picture it was not given is the pass's one-texel
 * stand-in, shared); both borrow the pass's device: release them before
 * depth3_shutdown. Both must stay alive until the depth3_end of every frame
 * they were drawn in. The frame's list is fixed (DEPTH3_MAX_MODEL_DRAWS,
 * allocated once with the first model or material): no allocation per frame.
 *
 * A MODEL THAT BENDS: render3d/depth3d_model_skin.h gives a model joints
 * and weights; its copies share this list and are drawn the same way, bent
 * on the GPU by a pose. A MODEL WHOSE SHAPE CHANGES:
 * render3d/depth3d_model_morph.h gives it morph targets (a blink, a wound
 * that swells), morphed on the GPU before any bending.
 *
 * TESTS AND HEADLESS: on a collecting pass, or one with no GPU, a model is
 * its CPU copy and a material only its numbers; depth3_model_draw into a
 * collecting pass writes the model's triangles as plain Depth3Vertex (moved
 * as the shader moves them, coloured by the tint alone), counted and
 * checked like any others.
 *
 * Example (from labs/game/lab_model.c):
 *     depth3_model_tangents(g_vertices, LAB_MODEL_VERTICES, g_indices, LAB_MODEL_INDICES);
 *     (void)depth3_model_init(&g_model, d, g_vertices, LAB_MODEL_VERTICES, g_indices, LAB_MODEL_INDICES);
 *     lab_model_bake(g_colour, g_finish, g_light);
 *     const Depth3ModelPictures px = { .size = LAB_MODEL_PICTURE, .colour = g_colour, .finish = g_finish, .light = g_light };
 *     if (depth3_material_init(&g_material, d, &px)) {
 *         g_material.roughness = ROUGHNESS;   // the numbers are the game's to set once it is made
 *     }
 *     ...
 *     // each frame, between depth3_begin and depth3_end:
 *     depth3_model_draw(d, &g_model, &g_material, &left);
 *     ...
 *     // in the GPU shutdown hook, before depth3_shutdown:
 *     depth3_material_release(&g_material);
 *     depth3_model_release(&g_model);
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
 * inputs, in this order): 52 bytes. */
typedef struct Depth3ModelVertex {
    float x, y, z;          /* the point, in the model's own space */
    float nx, ny, nz;       /* the surface's normal there: length 1, pointing out */
    float tx, ty, tz, tw;   /* the TANGENT: the way u grows along the surface (length 1), and tw, +1 or -1:
                             * the side v grows (depth3_model_tangents fills all four) */
    float u, v;             /* where the pictures are read: 0..1 across, 0..1 down */
    Uint8 colour[4];        /* r, g, b, a 0..255: the base colour and coverage times these (glTF's COLOR_0);
                             * all 0 in every vertex of a model: none (as white) */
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
    bool               coloured;       /* a vertex's colour is not 0: the vertices' colours are drawn */
} Depth3Model;

/* The bytes a brush SURFACE's two pictures are made from (render3d/depth3d_surface.h,
 * and the ready-made ones of render3d/material3d.h; a model's material takes
 * Depth3ModelPictures, below). BORROWED for the call: the caller's arrays may
 * go after it. Each picture is size x size texels of four bytes, row after row
 * from the top (v = 0). */
typedef struct Depth3MaterialPixels {
    Uint32       size;      /* texels a side: a power of two, DEPTH3_MATERIAL_MIN_SIZE to DEPTH3_MATERIAL_MAX_SIZE */
    const Uint8 *colour;    /* r, g, b: the albedo (a vertex's 0..1 times 255), a: unused (255) */
    const Uint8 *surface;   /* r, g: the normal's lean along the tangent and the bitangent (depth3_model_lean_byte;
                             * 128: none), b: specular 0..255, a: glow 0..255. NULL: flat, no shine, no glow */
} Depth3MaterialPixels;

/* How a material's coverage is used (glTF's alpha modes; ALPHA above). */
typedef enum Depth3Alpha {
    DEPTH3_ALPHA_OPAQUE,   /* the coverage ignored */
    DEPTH3_ALPHA_MASK,     /* a pixel below the cutoff left out */
    DEPTH3_ALPHA_BLEND,    /* that share of the pixels drawn, a screen door */
} Depth3Alpha;

/* How a material's pictures go on past their edges (u or v outside 0..1). */
typedef enum Depth3Wrap {
    DEPTH3_WRAP_CLAMP,    /* the edge's texel (as made: a model's pictures mostly do not repeat) */
    DEPTH3_WRAP_REPEAT,   /* tiled */
    DEPTH3_WRAP_MIRROR,   /* tiled, every other tile mirrored */
    DEPTH3_WRAPS,
} Depth3Wrap;

/* The bytes a material's pictures are made from (BORROWED for the call: the
 * caller's arrays may go after it). Each picture is size x size texels of
 * four bytes, row after row from the top (v = 0); the header says what each
 * channel holds. */
typedef struct Depth3ModelPictures {
    Uint32       size;      /* texels a side: a power of two, DEPTH3_MATERIAL_MIN_SIZE to DEPTH3_MATERIAL_MAX_SIZE */
    const Uint8 *colour;    /* r, g, b: the base colour, a: the coverage (255: solid) */
    const Uint8 *finish;    /* r, g: the normal's lean (depth3_model_lean_byte; 128: none), b: roughness, a: metalness.
                             * NULL: flat, and the material's roughness and metallic numbers alone */
    const Uint8 *light;     /* r, g, b: the glow (times 'glow'), a: the occlusion (255: none). NULL: no glow, no occlusion */
} Depth3ModelPictures;

/* A material: its pictures on the GPU and the numbers they are multiplied
 * by. The pictures are its own (change nothing); the numbers are the
 * GAME'S to set after depth3_material_init, at any time outside
 * depth3_end (they are read as each copy is drawn). Zeroed by a failed init
 * and by the release. */
typedef struct Depth3Material {
    SDL_GPUDevice  *gpu;           /* BORROWED: the pass's device (NULL: numbers only, headless) */
    SDL_GPUTexture *colour;        /* OWNED */
    SDL_GPUTexture *finish;        /* OWNED, or NULL: none given (the pass's flat stand-in is read) */
    SDL_GPUTexture *light;         /* OWNED, or NULL: none given (the pass's stand-in: no glow, no occlusion) */
    Uint32          size;          /* texels a side */
    float           base[4];       /* the base colour and coverage times these (1, 1, 1, 1 as made) */
    float           metallic;      /* 0..1, times the finish picture's a (as made: 1 with a finish picture, else 0) */
    float           roughness;     /* 0..1, times the finish picture's b (1 as made: chalk, glTF's own default) */
    float           relief;        /* the lean's scale (1 as made; 0: the vertices' normals alone) */
    float           occlusion;     /* how much of the occlusion counts, 0..1 (1 as made) */
    float           glow[3];       /* r, g, b, times the light picture's r, g, b and the copy's 'glow' (as made: 1, 1, 1
                                    * with a light picture, else 0); in the scene's light units, may pass 1 */
    Depth3Alpha     alpha;         /* OPAQUE as made */
    float           cutoff;        /* a MASK's: 0.5 as made */
    bool            double_sided;  /* false as made */
    Depth3Wrap      wrap_u;        /* CLAMP as made */
    Depth3Wrap      wrap_v;
} Depth3Material;

/* The byte a normal's lean is stored as: 'lean' -1..1 (the normal's x or y
 * in the surface's frame) to 1..255, 128 for none (so "no lean" is exact). */
Uint8 depth3_model_lean_byte(float lean);

/* Fills tx, ty, tz, tw of every vertex from the triangles' corners and
 * their u, v ('indices': 'index_count' vertex numbers, three a triangle,
 * each below 'vertex_count'): each triangle's tangent (the way u grows
 * across it, made square to the corner's normal and length 1) is added to
 * each of its three corners weighted by the triangle's angle there, then
 * each vertex's sum is made square to its normal and length 1; tw says
 * whether v grows on the side of normal x tangent (+1) or the other (-1),
 * by its triangles' vote, each weighted as its tangent. A vertex no triangle with an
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

/* Makes 'mat' (out: zeroed first) from 'px' (BORROWED for the call): a
 * texture of px->size a side with all its mipmaps for each picture given
 * (about 5.3 bytes a texel each: 5.6 MB a picture at 1024, 22 MB at 2048,
 * so 67 MB for all three at 2048), and the numbers as Depth3Material says
 * they are made. On a collecting pass or one with no GPU: the numbers and
 * the size only. Allocates (once). False (logged, 'mat' zeroed): a bad
 * size, no colour picture, or the GPU refused. */
bool depth3_material_init(Depth3Material *mat, Depth3 *d, const Depth3ModelPictures *px);

/* Paints 'mat''s pictures again from 'px' (BORROWED; px->size must be the
 * material's own; a NULL picture keeps the one there, and a picture given
 * where there was none makes its texture): a skin tone or a tattoo changed
 * in an editor. The numbers are not changed. The textures are cycled, so a
 * frame still on the GPU keeps the old ones. Makes one transfer buffer for
 * the call (not for the game loop). False (logged): bad arguments or the
 * GPU refused. */
bool depth3_material_refill(Depth3Material *mat, Depth3 *d, const Depth3ModelPictures *px);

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
 * drawn with 'mat' and placed by 'in' (its tint times the base colour, its
 * glow times the material's; 'in' is copied; 'm' and 'mat' must stay
 * alive until depth3_end). A copy added after depth3_end_casters casts no
 * shadow. On a collecting pass its triangles are written as Depth3Vertex
 * (all, or none and counted in 'dropped'). Refused, counted in
 * d->instances_dropped: outside a frame, an empty model, a CPU-only model
 * or material on a GPU pass, or the frame's list is full. */
void depth3_model_draw(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3Instance *in);
