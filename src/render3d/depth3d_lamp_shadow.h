/* =============================================================================
 * render3d/depth3d_lamp_shadow.h: shadows from lamps (spots and point lamps)
 *
 * WHY. The sun's shadow maps (depth3d_shadow.c) are the only shadows the lit
 * pass draws on its own: a lamp (render3d/depth3d_lights.h) lights the far
 * side of a pillar as brightly as the near side. A lamp that CASTS sees the
 * scene once more from where it stands, keeping only depth, and every pixel
 * it lights asks: is something nearer to the lamp than I am, on my line to
 * it? Then the lamp's light is left out there.
 *
 * WHAT A LAMP DRAWS. A SPOT (a cone up to 60 degrees off its axis) draws one
 * perspective FACE along its axis; a POINT lamp, or a wider spot, six faces,
 * one along each axis (+x, -x, +y, -y, +z, -z: a cube round the lamp). Every
 * face is a square TILE of one depth texture, the ATLAS (depth 32-bit float,
 * 4096 texels a side by default: 64 MiB), cut once into tiles of three sizes:
 *     8 large  (atlas / 4:  1024 texels at 4096),
 *    24 middle (atlas / 8:   512),
 *    32 small  (atlas / 16:  256): 64 faces in all.
 *
 * THE BUDGET, not a count a game tunes. Each frame the lamps that ask to cast
 * (Depth3Lamp.shadow, or every scene light with Depth3LampShadows.scene_lights)
 * and that the light pick kept (in view, not faded out) are put in order of
 * IMPORTANCE (depth3_lamp_importance: brightness, size and nearness to the
 * eye), and given faces in that order: each the size its sphere spans on the
 * screen asks for, or the next smaller with room. The first lamp that finds no
 * room, and every lamp after it, is REFUSED: it lights without a shadow, as
 * every lamp did before. A lamp whose importance comes near the first refused
 * one's fades its shadow out (ls3_strength), so a lamp crossing the budget's
 * edge as the eye moves neither pops in nor out. Which lamps cast, and how
 * large their tiles are, follow from the frame's scene and camera alone: a
 * recorded run draws the same picture again.
 *
 * CACHED. A lamp's tiles keep their depth from frame to frame and are drawn
 * again only when what they show may have changed:
 *   - the lamp is new to its tiles: it moved or turned, its reach, cone or
 *     tile size changed, it did not hold them in the frame before, or its
 *     faces went to another lamp;
 *   - its SIGNATURE changed: a 64-bit sum over every caster inside its sphere
 *     of reach of what the shadow pass reads of it: each streamed triangle's
 *     corners (summed as they are written, depth3_triangle and
 *     depth3_vertices), each mesh copy's place and its mesh's refill count,
 *     each still model copy's place, a MORPHING copy's place and its weights
 *     (read back from the frame's rows: a change of weights draws its lamps'
 *     tiles again, equal weights keep them). A sum does
 *     not care in which order the casters come, so a frame that draws the
 *     same things in another order changes nothing; a caster that LEAVES the
 *     sphere leaves the sum too;
 *   - something inside its sphere moves in ways the CPU does not see: a
 *     skinned copy, a model that bends, copies or a mesh a compute shader
 *     writes. Those redraw the tiles they reach every frame;
 *   - the atlas was made again, the shadow pipelines' bias changed, or the
 *     game called depth3_lamp_shadows_reset (after changing a model's
 *     vertices in place, which no count follows).
 * A room whose lamps and things stand still therefore draws no tile after its
 * first frame. Nothing is listed per thing that the pass did not list already:
 * the streamed sums ride on the vertices as they are written, the copies' on
 * the culling's own loop.
 *
 * THE LOOK. Each tile is read through the sun's compare sampler with nine
 * filtered taps (PCF) spread 'softness' texels apart: an edge about three
 * texels wide at the tile's size, sharper near a lamp than far from it. Acne
 * is kept off by the shadow pipeline's slope bias (Depth3Scene.shadow_slope_bias)
 * and by moving each receiving point 'normal_bias' texels out along its normal
 * (ls3_normal_offset); a face's guard band of LS3_GUARD texels lets the taps
 * of a point at a cube face's edge stay on that face, so the six meet with no
 * seam.
 *
 * WHO RECEIVES. Every opaque thing the lit pass draws: faces, mesh copies,
 * the ground, textured models, skinned copies (engine_depth3d.frag and
 * engine_depth3d_model.frag). Blended quads, particles, water, height fields
 * and volumes are lit by lamps without their shadows. Every caster the sun's
 * shadow pass draws casts here too (streamed casters, mesh copies, models,
 * skinned copies, the ground), each kind through the sun's own pipeline.
 *
 * COST. A game that never asks pays nothing: no atlas, no buffer, no pass.
 * The atlas and its two small buffers are made on the first frame a lamp asks
 * (gpu.depth3.lamp_shadow in the GPU ledger).
 *
 * OWNERSHIP: Depth3LampShadows is a value in Depth3Scene; the atlas, its
 * buffers and the tiles' records are the Depth3's (Depth3.lamp_shadow, made
 * by the first lamp that casts, released by depth3_shutdown). The pure
 * helpers below keep nothing.
 *
 * Example (from labs/game/lab_lamp_shadows.c):
 *     for (int i = 0; i < LAMPS; i++) out[i].shadow = !off;       // lamps_at: each lamp asks to cast
 *     ...
 *         depth3_add_light(d, &lamps[i]);                         // draw_world, as any lamp
 *     ...
 *     scene.lamp_shadows.max_lamps = BUDGET;                      // three lamps cast at once
 *     depth3_end(d, r, &scene);
 *     ...
 *         const Depth3LampShadowStats st = depth3_lamp_shadow_stats(d);   // draw_hud: drawn, kept, refused
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/math3d.h"

enum {
    DEPTH3_LAMP_SHADOW_CLASSES = 3,     /* tile sizes: atlas / 4, / 8, / 16 */
    DEPTH3_LAMP_SHADOW_FACES = 64,      /* tiles in the atlas: 8 + 24 + 32 */
    DEPTH3_LAMP_SHADOW_MAX_LAMPS = 32,  /* lamps that may cast at once, at most */
    DEPTH3_LAMP_SHADOW_LAMPS = 16,      /* ... by default (Depth3LampShadows.max_lamps 0) */
    DEPTH3_LAMP_SHADOW_ATLAS = 4096,    /* the atlas's side by default (texels; 64 MiB at 32 bits) */
};
/* A spot wider than this (half-angle, radians: 60 degrees) draws six faces, as a point lamp. */
#define DEPTH3_LAMP_SHADOW_SPOT_MAX 1.0471976f

/* How a scene's lamps cast (Depth3Scene.lamp_shadows). Zeroed, as
 * depth3_scene_default leaves it: only lamps with Depth3Lamp.shadow cast,
 * with the defaults below. */
typedef struct Depth3LampShadows {
    bool  scene_lights;   /* the scene's own lights (Depth3Scene.lights) cast too */
    int   max_lamps;      /* most lamps that cast at once (0: DEPTH3_LAMP_SHADOW_LAMPS; at most DEPTH3_LAMP_SHADOW_MAX_LAMPS) */
    int   atlas;          /* the atlas's side in texels, a power of two from 512 to 8192 (0: DEPTH3_LAMP_SHADOW_ATLAS) */
    float softness;       /* texels between the filter's taps (0: 1; kept from 0.25 to 1.5): wider is softer */
    float normal_bias;    /* texels a receiving point is moved out along its normal (0: 1.5) */
} Depth3LampShadows;

/* What the last depth3_end did with lamps' shadows (depth3_lamp_shadow_stats). */
typedef struct Depth3LampShadowStats {
    Uint32 lamps;          /* lamps that cast */
    Uint32 refused;        /* lamps that asked and were refused (over the budget): they light without a shadow */
    Uint32 faces_drawn;    /* tiles drawn this frame */
    Uint32 faces_cached;   /* tiles kept from the frame before, not drawn */
    Uint32 atlas;          /* the atlas's side in texels (0: none made) */
    Uint64 atlas_bytes;    /* its GPU memory */
} Depth3LampShadowStats;

struct Depth3;

/* What the last depth3_end on 'd' did (all zero on a pass where no lamp ever cast). */
Depth3LampShadowStats depth3_lamp_shadow_stats(const struct Depth3 *d);

/* Every tile is drawn again on the next frame: for a game that changed what a
 * caster looks like in a way no count follows (a model's vertices refilled in
 * place). Safe on a pass where no lamp ever cast. */
void depth3_lamp_shadows_reset(struct Depth3 *d);

/* ---- Pure helpers (no GPU; the pass and the tests use them) ------------------------ */

/* One lamp asking to cast, as the budget sees it. */
typedef struct Depth3LampShadowAsk {
    float importance;   /* depth3_lamp_importance: the order lamps are served in */
    float pixels;       /* how many of the picture's pixels its sphere of reach spans, middle to edge */
    int   faces;        /* 1 (a spot) or 6 (a point lamp, a wide spot): depth3_lamp_shadow_faces */
} Depth3LampShadowAsk;

/* What the budget gave one lamp. */
typedef struct Depth3LampShadowGrant {
    int   tile_class;   /* 0 large, 1 middle, 2 small; -1: refused */
    float strength;     /* 0..1 (ls3_strength against the first refused lamp) */
} Depth3LampShadowGrant;

/* The atlas's side for 'settings' (its 'atlas' made a power of two in 512 .. 8192). */
int depth3_lamp_shadow_atlas(const Depth3LampShadows *settings);

/* Faces a lamp draws: 1 for a spot of 'cone_outer' (radians) up to
 * DEPTH3_LAMP_SHADOW_SPOT_MAX, 6 for a point lamp (cone_outer 0, or pi and
 * more) or a wider spot. */
int depth3_lamp_shadow_faces(float cone_outer);

/* Texels a side of a tile of 'tile_class' in an atlas 'atlas' texels a side. */
int depth3_lamp_shadow_tile_texels(int atlas, int tile_class);

/* Where face 'slot' (0 .. DEPTH3_LAMP_SHADOW_FACES - 1) lies in the atlas:
 * its top-left texel and its class (slots 0-7 large, 8-31 middle, 32-63 small). */
int depth3_lamp_shadow_slot(int atlas, int slot, int *x, int *y);

/* The first slot of 'tile_class' and how many it has. */
int depth3_lamp_shadow_class_slots(int tile_class, int *first);

/* The class a lamp whose sphere spans 'pixels' (middle to edge) asks for:
 * the smallest whose tiles are at least as wide as the sphere on the screen. */
int depth3_lamp_shadow_class_wanted(int atlas, float pixels);

/* THE BUDGET: 'count' lamps asking, in order of importance (most first),
 * served in that order: each the class it asks for, or the next smaller with
 * room for its faces; the first that finds none, and every one after it, or
 * every one past 'max_lamps', refused. 'grants' (count entries) receives each
 * lamp's class and strength. Returns how many cast. */
int depth3_lamp_shadow_assign(const Depth3LampShadowAsk *asks, int count, int max_lamps, int atlas,
                              Depth3LampShadowGrant *grants);

/* The ROWS of the matrix that takes a world point to face 'face' of a lamp
 * at 'pos' (clip x, y, z, w; row r is rows[r][0..3], applied to (p, 1)): along
 * 'dir' for a spot (face 0, half-angle 'cone_outer'), along the face's axis
 * for a cube's (ls3_cube_face's numbering); near a five-hundredth of 'reach'
 * (2 cm at least), far at 'reach'; widened for a tile 'texels' a side
 * (ls3_drawn_tan). '*drawn_tan' (may be NULL): the tangent it was drawn with. */
void depth3_lamp_shadow_face_rows(Vec3 pos, Vec3 dir, float cone_outer, float reach, int face, int texels,
                                  float rows[4][4], float *drawn_tan);

/* The same matrix stored column by column (as the shadow pipelines take it),
 * from its 16 floats row by row ('&rows[0][0]' of depth3_lamp_shadow_face_rows's). */
void depth3_lamp_shadow_rows_to_matrix(const float *rows, float out[16]);

/* The face of a point lamp a direction (x, y, z) from it falls on (the
 * shader's own sum, engine_lamp_shadow3d.glsl). */
int depth3_lamp_shadow_cube_face(Vec3 dir);

/* 0..1: how strongly a lamp of 'importance' casts when the first refused
 * lamp's is 'cut' (0: none refused) (the shader file's ls3_strength). */
float depth3_lamp_shadow_strength(float importance, float cut);

/* A 64-bit mix of 'bytes' bytes at 'p' (FNV-1a, then a final scramble): the
 * signatures' pieces. Repeatable; never 0 for an empty input. */
Uint64 depth3_lamp_shadow_hash(const void *p, size_t bytes, Uint64 seed);
