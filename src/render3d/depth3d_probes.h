/* =============================================================================
 * render3d/depth3d_probes.h: the lit pass lit by baked irradiance probes
 *
 * WHY. Without probes the lit pass fills everything a lamp or the sun does
 * not reach straight with one flat ambient colour, the same in a cellar as
 * in a courtyard. A bake of irradiance probes (render3d/probe3d.h) holds
 * the light that BOUNCES: the sky as it reaches a point (less in a room,
 * none in a cellar), a lamp's light off the walls (a room lit by one lamp
 * has no black corners), a red wall's tint on the floor beside it. Bound
 * to a Depth3, that light replaces the ambient terms wherever a grid of
 * the bake holds the point; the lamps' and the sun's own light are added
 * by the pass as before.
 *
 * WHAT IS READ, AND WHERE. Every lit pixel shader with an ambient term
 * reads the block through engine_probe3d_read.glsl:
 *   - brush faces, textured surfaces, mesh copies, skinned copies and the
 *     ground (engine_depth3d.frag): the ambient by the pixel's normal; a
 *     shiny face's mirror reads the probes along its reflected ray in
 *     place of the sky's cube map;
 *   - textured models, still, bending and morphing (engine_depth3d_model_
 *     shade.glsl): the matt layer by the lit normal; the metals' mirror,
 *     the probes along the reflected ray in place of the sky (a diffuse
 *     mirror: first-order harmonics hold no sharper picture);
 *   - blended quads and particles (engine_depth3d_blend.frag): per pixel,
 *     by the puff's ball normal; a pane's mirror as a shiny face's.
 * Kept as they are, on purpose: water and a planet's sea (they mirror the
 * open sky, and lie outdoors), volumes (a march of their own) and height
 * fields (a science view's plots). AMBIENT OCCLUSION (Depth3Scene.ambient_
 * occlusion) still multiplies the whole opaque picture after: the probes
 * are a metre apart and know nothing of a chair leg's contact shadow.
 * Outside every grid the light is today's ambient to the bit; in a band one
 * grid spacing wide outside each grid's box the grid's light gives way
 * smoothly to the coarser grid's, then to the ambient (pr3_lit in
 * assets/shaders/engine_probe3d.glsl; probe3_lit_at is the same on the CPU).
 *
 * LIGHTS THAT LIVE. A bake keeps a layer per switching source (the sky,
 * the sun, the lamps that never change, each lamp group: probe3d.h). The
 * pass mixes them on the GPU into the one block its shaders read, in the
 * frame a weight changes and no other (probe3_gpu_mix, recorded in
 * depth3_end before the shadow and main passes): a switched or flickering
 * lamp costs one small compute dispatch and no upload. The weights:
 *   - the SKY layer follows the scene's ambient: (ambient + sky_up / 2) of
 *     the scene over the same of the bake, each colour channel (a sky that
 *     dims at dusk dims the probes; the two colours' ratio is the bake's);
 *   - the SUN layer follows the scene's sun colour over the bake's (its
 *     direction is the bake's: a sun that moves needs another bake);
 *   - the STATIC layer is 1;
 *   - each lamp group's layer: what the game sets (depth3_probes_set_
 *     weight), or, with lamps that live in a Lamps3 pool, one call a frame
 *     (systems/lamps3d_probes.h: lamps3_probes_feed).
 *
 * WHAT IT COSTS. A game that binds no block pays no buffer and no pipeline:
 * the pass's struct holds one pointer (NULL), the frame's uniform block one
 * more row (16 bytes, zeros), every lit shader one more storage binding
 * (the lamps' buffer stands in, never read) and one branch on a uniform
 * round each read. With a block bound: its two GPU buffers (the layers, and
 * the grids, free rows and mixed light in one: about 48 x (layers + 1) + 32
 * bytes a probe), the mix's compute pipeline, and in the pixel shaders a
 * read of the 8 probes round the point (2 free rows and 3 light rows each)
 * for each ambient term and each mirror.
 *
 * OWNERSHIP. The pass OWNS what it makes from the block (its GPU copy and
 * the mix's pipeline: made by depth3_probes_bind, released by
 * depth3_probes_unbind, a new bind or depth3_shutdown). The block and the
 * level given to depth3_probes_bind are only READ during the call: the
 * caller may free them after (probe3_free).
 *
 * Example (from halls/game/probes.c):
 *     g_probes.bound = depth3_probes_bind(d, &block, &level);   // once: the bake (or its cache) and the level it was baked from
 *     probe3_free(&block);   // the pass keeps its own GPU copy
 *     ...   // each frame, between depth3_begin and depth3_end:
 *     lamps3_probes_feed(&w->lamps, &g_probes.map, d, alpha);   // the lamp groups' bounce follows the lamps
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"     /* Color */
#include "render3d/probe3d.h"    /* Probe3Block, Probe3Level */

struct Depth3;

/* What the pass's probes cost and did (depth3_probes_stats). */
typedef struct Depth3ProbeStats {
    bool   bound;              /* a block is bound */
    int    probes, layers, grids;
    Uint64 gpu_bytes;          /* the block's two GPU buffers */
    Uint32 mixes;              /* mixes recorded since the block was bound */
    bool   mixed_this_frame;   /* the last depth3_end recorded one (a weight changed) */
    float  strength;
} Depth3ProbeStats;

/* Binds bake 'b' to the pass for every frame from the next depth3_end
 * until depth3_probes_unbind: uploads it (its layers, grids and free rows;
 * a block bound before is released first) and makes the mix's pipeline on
 * first use. 'baked' is the level the block was baked from, read for its
 * sun and sky colours only (the sun and sky layers' weights are the
 * scene's colours over these); its other fields may be anything. Every
 * layer's weight starts at 1 (white), the strength at 1. False (logged;
 * no block bound) if 'b' is empty or a GPU object could not be made, or
 * the pass has no GPU (a collecting pass). */
bool depth3_probes_bind(struct Depth3 *d, const Probe3Block *b, const Probe3Level *baked);

/* Releases the bound block (the pass is lit by the ambient terms again,
 * exactly as before it was bound). Safe with none bound. */
void depth3_probes_unbind(struct Depth3 *d);

/* Is a block bound? */
bool depth3_probes_bound(const struct Depth3 *d);

/* Sets layer 'layer''s weight (rgb; a lamp group's brightness now, in
 * white: { b, b, b, 1 }), from PROBE3_LAYER_STATIC up: the sky's and the
 * sun's follow the scene and are not set here. Mixed at the next
 * depth3_end if it changed. Out of range, or none bound: nothing. */
void depth3_probes_set_weight(struct Depth3 *d, int layer, Color weight);

/* The artist's dial: the probes' light times 'strength' (0 and above; 1
 * by default, as baked). Kept across frames and across binds. 0 is a
 * DARK level (no bounced light, no sky): not "probes off" (unbind for
 * that). */
void depth3_probes_set_strength(struct Depth3 *d, float strength);

/* The stats now. A pass with none bound: all zero but the strength. */
Depth3ProbeStats depth3_probes_stats(const struct Depth3 *d);
