/* =============================================================================
 * render3d/depth3d_terrain.h: ground kept on the GPU, drawn round the eye
 *
 * OPTIONAL, beside the rest of the lit pass (render3d/depth3d.h): a game
 * that never calls depth3_terrain_init pays nothing.
 *
 * WHY. Ground built on the CPU costs every frame: a grid of vertices round
 * the eye, each height and normal worked out and sent to the GPU again (a
 * 100,000-vertex ground is milliseconds of CPU a frame). Here the HEIGHTS
 * are given ONCE, as a square HEIGHT FIELD of N x N texels (the game fills
 * a float array from its own height function), kept on the GPU as a
 * texture; a FIXED grid mesh is kept there too; and each frame the vertex
 * shader places the grid round the eye and reads each vertex's height and
 * normal from the texture. The CPU only works out a few numbers a frame.
 *
 * THE RINGS ("geometry clipmaps"). Near the eye the ground needs fine
 * cells, far away coarse ones do. The grid is drawn as nested RINGS: ring 0
 * is a square of DEPTH3_TERRAIN_GRID x DEPTH3_TERRAIN_GRID cells of one
 * texel each, round the eye; ring 1 is the same number of cells, each twice
 * as wide, with a hole where ring 0 lies; ring 2 twice again; and so on, so
 * a few rings reach kilometres. Each ring moves with the eye in steps of two
 * of its own cells (it is "snapped" to its own grid), so a vertex always
 * lands on the same places of the height field and nothing swims. Its hole
 * then sits one cell off the middle or not: ten index lists (no hole, and
 * the hole in each of nine places) are made once, and each ring is drawn
 * with the one that fits.
 *
 * NO CRACKS, NO POPPING. Where a fine ring meets the coarse one round it,
 * every second vertex of the fine ring lies half way along an edge of the
 * coarse ring. Over the outer quarter of each ring, its vertices MORPH
 * towards the coarse ring's surface by their distance from the eye, so at
 * its edge they lie exactly on the coarse ring's edges (no gap), and a
 * place handed from one ring to the next as the eye moves looks the same
 * in both (no jump). Coarse rings read a smaller copy of the height field
 * (a mipmap, each level a blur of the one above), so a far ring is the
 * ground's shape at its size, not a sampling of its tiny bumps.
 *
 * THE FIELD WRAPS: texel (N, z) is texel (0, z); the ground repeats every
 * N x metres_per_texel metres, as a wrapping world (physics/wrap.h) does.
 * Texel (x, z) is the height at world (x, z) times metres_per_texel.
 *
 * THE LOOK (Depth3TerrainLook): the colour (a tint, times an optional
 * albedo texture of the same layout: depth3_terrain_upload_albedo), two
 * materials (depth3_material_code: a pattern with its detail picture), one
 * where the ground is flat and one where it is steep, chosen per pixel by
 * the slope with a dithered band between them; the number of rings; and
 * an optional CURVE: the ground drops by distance^2 / (2 x radius), so it
 * falls away to a near horizon, as on a small moon (things on it are the
 * game's to drop by as much: depth3_terrain_drop). The lighting,
 * fog and shadows are the lit pass's own: the ground casts and receives sun
 * shadows (drawn in the shadow pass too, the far rings left out where no
 * shadow can reach).
 *
 * CULLING (render3d/depth3d_cull.h). Each ring is drawn as 8 x 8 BLOCKS of
 * 16 x 16 cells; a block is left out of a pass when a box round it cannot
 * be seen (the main pass) or cannot shadow what is seen (a shadow map).
 * The box's heights come from the lowest and highest height of the field
 * over the block (kept per tile of 16 x 16 texels and per larger tile,
 * worked out again as uploads change them), so it always holds the block.
 *
 * A SAMPLED COPY. The texture is a copy of the game's heights at its
 * texels: detail finer than a texel is not in it, and between texels the
 * ground is flat triangles. The game keeps its own height function for its
 * rules (standing, collisions): the drawn ground and that function agree
 * at the texels. depth3_terrain_vertex is the vertex shader's arithmetic on
 * the CPU (tests use it; a game may, to put a thing exactly on the drawn
 * ground far away, where the coarse rings smooth it).
 *
 * OWNERSHIP AND LIFETIME: the caller owns the Depth3Terrain struct; it owns
 * its textures, index buffer and a CPU copy of every level of the heights
 * (N x N floats and a third more: 22 MB for N = 2048), freed by
 * depth3_terrain_release (before depth3_shutdown: it borrows the pass's
 * device). An upload of up to 1 MB of texels (a rectangle a frame, as the
 * ground is dug or flooded) goes through a transfer buffer the terrain
 * keeps (render/gpu_staging.h): it makes no GPU object and allocates
 * nothing, so it may come every frame. A bigger one (the whole field at
 * set-up) makes a transfer buffer for itself and releases it: now and then,
 * not every frame. depth3_terrain_draw allocates nothing and must be given
 * a terrain that lives until depth3_end.
 *
 * HEADLESS: on a collecting pass or one with no GPU, a terrain is its CPU
 * copy only; uploads update it (and its levels); depth3_terrain_draw only
 * counts (d->terrain_count): the ground is not expanded into vertices (it
 * is far too many); test it through depth3_terrain_rings and _vertex.
 *
 * Example (as a game's moon would use it: 512 m wrapping, 0.25 m texels):
 *     static Depth3Terrain g_ground;   // the game's, for the run
 *     static float heights[2048 * 2048];   // static: 16 MB is not for the stack
 *     (void)depth3_terrain_init(&g_ground, &g_pass, 2048, 0.25f);
 *     for (int z = 0; z < 2048; z++)
 *         for (int x = 0; x < 2048; x++) heights[z * 2048 + x] = moon_height((float)x * 0.25f, (float)z * 0.25f);
 *     (void)depth3_terrain_upload(&g_ground, heights, 0, 0, 2048, 2048);
 *     // each frame, between depth3_begin and depth3_end:
 *     Depth3TerrainLook look;
 *     depth3_terrain_look_default(&look);
 *     look.flat_material = depth3_material_code(DEPTH3_PATTERN_SAND, 1, 1.0f);
 *     look.steep_material = depth3_material_code(DEPTH3_PATTERN_ROCK, 0, 0.0f);
 *     look.curve_radius = 1200.0f;
 *     depth3_terrain_draw(&g_pass, &g_ground, &look);
 *     depth3_terrain_release(&g_ground);   // in the GPU shutdown hook, before depth3_shutdown
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

enum {
    DEPTH3_TERRAIN_GRID = 128,        /* cells a side of every ring (each ring's hole: half that) */
    DEPTH3_TERRAIN_MAX_RINGS = 12,    /* rings at most */
    DEPTH3_TERRAIN_MIN_TEXELS = 16,   /* the field's size: a power of two, 16 .. 8192 */
    DEPTH3_TERRAIN_MAX_TEXELS = 8192,
    DEPTH3_MAX_TERRAINS = 4,          /* terrain draws a frame */
    DEPTH3_TERRAIN_BLOCKS = 8,        /* blocks a side of every ring, culled one by one (8 x 8, 16 cells each) */
    DEPTH3_TERRAIN_BLOCK_CELLS = DEPTH3_TERRAIN_GRID / DEPTH3_TERRAIN_BLOCKS,
    DEPTH3_TERRAIN_TILE = 16,         /* texels a side of the smallest tile whose lowest and highest height are kept */
};

/* A height field on the GPU and its CPU copy. The caller owns the struct;
 * the fields are the terrain's own: read them, change nothing. Zeroed by a
 * failed init and by release, so a zeroed terrain is a safe "nothing". */
typedef struct Depth3Terrain {
    SDL_GPUDevice  *gpu;              /* BORROWED: the pass's device (NULL: CPU only) */
    SDL_GPUTexture *heights;          /* OWNED: R32 float, texels x texels, level_count levels */
    SDL_GPUTexture *albedo;           /* OWNED: RGBA, the same layout with mipmaps; 1 x 1 white until uploaded */
    SDL_GPUSampler *height_sampler;   /* OWNED: nearest (the shader reads whole texels) */
    SDL_GPUSampler *albedo_sampler;   /* OWNED: filtered, mipmapped, repeating */
    SDL_GPUBuffer  *indices;          /* OWNED: the ring grid's ten index lists, one after another */
    float          *levels;           /* OWNED: every level's heights, level 0 first (depth3_terrain_texel) */
    int             texels;           /* N: texels a side of level 0 */
    int             level_count;      /* levels: N, N/2 ... 1 texels a side */
    float           metres_per_texel;
    bool            has_albedo;       /* an albedo texture was uploaded */
    GpuStaging      staging;          /* OWNED: the transfer buffer kept between uploads (render/gpu_staging.h) */
    float          *bounds;           /* OWNED: each tile's lowest and highest height (level 0), tiles of
                                       * DEPTH3_TERRAIN_TILE texels, then of twice that ... up to one: for culling */
    int             bound_levels;     /* levels of 'bounds' */
} Depth3Terrain;

/* How the ground is drawn this frame (copied by depth3_terrain_draw). */
typedef struct Depth3TerrainLook {
    float flat_material;    /* material code (depth3_material_code) where the ground is flat */
    float steep_material;   /* ... and where it is steep */
    float steep_below;      /* the ground is steep where its normal's y (1: level) is below this */
    float blend;            /* the width in normal y of the dithered band between the two (0: a hard edge) */
    Color tint;             /* the albedo: times the albedo texture's colour (white without one) */
    float curve_radius;     /* metres: the ground drops by distance^2 / (2 x this); 0: flat */
    int   rings;            /* 1 .. DEPTH3_TERRAIN_MAX_RINGS */
} Depth3TerrainLook;

/* One ring as a frame draws it (depth3_terrain_rings): what the vertex
 * shader is told. A LATTICE index counts the ring's own cells from the
 * world's origin (world x = index x spacing). */
typedef struct Depth3TerrainRing {
    int   corner_x, corner_z;   /* the lattice index of its cell (0, 0): always even */
    float spacing;              /* metres a cell: metres_per_texel x 2^ring */
    int   level, step;          /* the height level it reads, and texels of that level a cell */
    int   coarse_level, coarse_step;   /* the same for the ring round it (morph targets) */
    bool  morphs;               /* false for the outermost ring */
    int   hole;                 /* which index list: 0 no hole (ring 0), 1..9 the hole's place */
    int   hole_x, hole_z;       /* the hole's first cell (-1: none); it is DEPTH3_TERRAIN_GRID / 2 cells a side */
} Depth3TerrainRing;

/* Fills '*look' (out) with: plain flat ground and rock where steep (normal
 * y below 0.8, a band of 0.06), white, flat (no curve), 7 rings. */
void depth3_terrain_look_default(Depth3TerrainLook *look);

/* Makes 't' (out: zeroed first) for a field of 'texels' x 'texels' (a power
 * of two, DEPTH3_TERRAIN_MIN_TEXELS .. MAX), 'metres_per_texel' apart, all
 * heights 0 until uploaded. On a pass with a GPU it makes the textures and
 * the ring grid (and, the first time, the pass's terrain pipelines); on a
 * collecting pass or one with no GPU, the CPU copy only. 'd' is BORROWED
 * for the call. Allocates (once). False (logged, 't' zeroed): bad
 * arguments, no memory, or the GPU refused. */
bool depth3_terrain_init(Depth3Terrain *t, Depth3 *d, int texels, float metres_per_texel);

/* Copies heights into the field: 'heights' (read only, row by row, 'w' a
 * row) go to texels x0 .. x0 + w - 1, z0 .. z0 + h - 1 (inside the field).
 * The smaller levels over that rectangle are worked out again and the
 * changed texels sent to the GPU (one transfer, submitted at once). False
 * (logged) on bad arguments or a GPU failure (the CPU copy is updated
 * anyway). */
bool depth3_terrain_upload(Depth3Terrain *t, const float *heights, int x0, int z0, int w, int h);

/* Copies colours into the optional albedo texture, as depth3_terrain_upload
 * does heights: 'rgba' is 4 bytes a texel (red, green, blue, unused), row by
 * row. The first call makes the texture (the rest of it white); the
 * mipmaps are made again on the GPU. CPU-only terrains keep no colours
 * (true, nothing done). False (logged) on bad arguments or a GPU failure. */
bool depth3_terrain_upload_albedo(Depth3Terrain *t, const Uint8 *rgba, int x0, int z0, int w, int h);

/* Draws 't' this frame round the scene's eye (between depth3_begin and
 * depth3_end; 't' must live until depth3_end; 'look' is copied). Drawn
 * before depth3_end_casters it casts sun shadows, after it does not. At
 * most DEPTH3_MAX_TERRAINS a frame (more are counted in
 * d->instances_dropped). A collecting pass only counts it (d->terrain_count). */
void depth3_terrain_draw(Depth3 *d, const Depth3Terrain *t, const Depth3TerrainLook *look);

/* Frees the textures, the grid and the CPU copy, and zeroes 't'; safe on a zeroed terrain, and twice. */
void depth3_terrain_release(Depth3Terrain *t);

/* ---- Pure helpers (the CPU side; the tests use them) ------------------------ */

/* A texel of level 'level' (0: the field as uploaded), x and z wrapped into
 * the level. 0 for a terrain with no CPU copy or a level out of range. */
float depth3_terrain_texel(const Depth3Terrain *t, int level, int x, int z);

/* The rings a frame draws for 'look' seen from 'eye', into 'out' (room for
 * DEPTH3_TERRAIN_MAX_RINGS); returns how many (look->rings, clamped). */
int depth3_terrain_rings(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, Depth3TerrainRing *out);

/* How far the look's curve drops a point at 'p' seen from 'eye': the
 * horizontal distance squared over twice the curve's radius (0 with no
 * curve). The ground is drawn dropped; things standing on it (meshes, the
 * streamed shapes) are not, so a game with a curve moves them down by this
 * too: p.y -= depth3_terrain_drop(&look, eye, p). */
float depth3_terrain_drop(const Depth3TerrainLook *look, Vec3 eye, Vec3 p);

/* The lowest and highest height of level 0 (the field as uploaded) over
 * texels x0 .. x1, z0 .. z1 (inclusive; any whole numbers: they wrap), or a
 * little wider (whole tiles): '*lo' and '*hi' (out). 0 and 0 for a terrain
 * with no CPU copy. */
void depth3_terrain_height_range(const Depth3Terrain *t, int x0, int z0, int x1, int z1, float *lo, float *hi);

/* A box round block (bx, bz) (0 .. DEPTH3_TERRAIN_BLOCKS - 1 each) of
 * 'ring' as the vertex shader places it seen from 'eye': '*lo' and '*hi'
 * (out), its corners. Its heights hold every height the block's vertices
 * can take (morphing to the coarse ring included), dropped by the curve. */
void depth3_terrain_block_box(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, const Depth3TerrainRing *ring,
                              int bx, int bz, Vec3 *lo, Vec3 *hi);

/* Vertex (i, j) (0 .. DEPTH3_TERRAIN_GRID each) of 'ring' as the vertex
 * shader places it seen from 'eye': its world position (returned) and its
 * normal (out, length 1; may be NULL), morphed and dropped by the curve. */
Vec3 depth3_terrain_vertex(const Depth3Terrain *t, const Depth3TerrainLook *look, Vec3 eye, const Depth3TerrainRing *ring,
                           int i, int j, Vec3 *normal);
