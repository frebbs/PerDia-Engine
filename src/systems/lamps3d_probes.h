/* =============================================================================
 * systems/lamps3d_probes.h: a level's lamps that live, in a bake of
 * irradiance probes, and the probes' light following them
 *
 * WHY. A bake of probes (render3d/probe3d.h) keeps the bounced light of
 * each SWITCHING source in a layer of its own, so a lamp switched off takes
 * its bounce with it and a flicker flickers the room's bounce too, with
 * nothing baked again (render3d/depth3d_probes.h mixes the layers on the
 * GPU). The bake needs to know which lamps change together; the pass needs
 * each layer's brightness every frame. This file says both for a Lamps3
 * pool (systems/lamps3d.h), so a game writes one line at load and one call
 * a frame.
 *
 * WHICH LAYER A LAMP LIGHTS (lamps3_probe_layers). A level text's links
 * (systems/links3d_level.h) can only switch a lamp by its NAME or its
 * GROUP, so with the level given (lamp k is the level's light k, as
 * lamps3_add_level makes them):
 *   - a lamp with a pattern (FLICKER, PULSE, STROBE): a layer of its own
 *     (its seed makes its brightness its own, even in a group);
 *   - a lamp with a name: a layer of its own (a link may switch it alone);
 *   - lamps of one group (and no name): one layer for the group;
 *   - the rest are STEADY and cannot be switched: on, the static layer
 *     (PROBE3_LAYER_STATIC, never mixed); off, not baked at all (they never
 *     light).
 * With no level (NULL: a pool a game fills in C, whose code may switch any
 * lamp) every lamp gets a layer of its own.
 * A bake has PROBE3_MAX_LAYERS - PROBE3_LAYER_LAMPS = 13 layers for groups.
 * With more groups, the first 13 (in the pool's order) keep theirs and each
 * one after is MERGED into the kept group whose lamps lie nearest (their
 * centres, weighted by power): bounced light of lamps close together falls
 * on the same walls, so a merged layer's weight (below) is the least wrong
 * there. 'merged' counts them; 0 means every layer is exact.
 *
 * A LAYER'S WEIGHT each frame (lamps3_probe_weights): the brightness of its
 * lamps (lamps3_brightness: fade times pattern), averaged with each lamp's
 * POWER as its weight (its colour's mean times its radius squared: the
 * light it sends out grows with both). Exact when the layer's lamps share
 * one brightness (a group switched together, or a lamp alone); an
 * approximation for a merged layer whose lamps differ.
 *
 * Plain data, no pointers: a Lamps3Probes may be kept in a World or beside
 * it as it is. Pure functions; the pool and the level are only read.
 *
 * Example (from halls/game/probes.c):
 *     lamps3_probe_layers(&w->lamps, level_text_level(), &g_probes.map);
 *     const int lamp_count = lamps3_probe_lamps(&w->lamps, &g_probes.map, lamps, LAMPS3_MAX);
 *     ...   // the bake's level takes .lamps = lamps, .lamp_count = lamp_count; each frame, between depth3_begin and depth3_end:
 *     lamps3_probes_feed(&w->lamps, &g_probes.map, d, alpha);   // the lamp groups' bounce follows the lamps
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render/renderer.h"            /* Color */
#include "render3d/depth3d.h"
#include "render3d/probe3d.h"           /* Probe3Lamp, the layers */
#include "systems/lamps3d.h"
#include "systems/level3d_text.h"

/* Which layer each lamp of a pool lights in a bake (lamps3_probe_layers). */
typedef struct Lamps3Probes {
    Sint8 layer[LAMPS3_MAX];   /* PROBE3_LAYER_STATIC, a group's layer (PROBE3_LAYER_LAMPS ..), or -1: not baked */
    float power[LAMPS3_MAX];   /* its weight in its layer's brightness: the colour's mean x radius^2 */
    int   lamps;               /* lamps of the pool this was made for (the pool's count then) */
    int   layer_count;         /* layers the bake makes: PROBE3_LAYER_LAMPS + the groups kept (at least 3) */
    int   groups;              /* groups found */
    int   merged;              /* groups merged into a kept one for want of layers (0: every layer exact) */
} Lamps3Probes;

/* Fills '*out' for pool 'ls' by the rules above; 'level' (may be NULL) is
 * the level text the pool's lamps came from, light k as lamp k. */
void lamps3_probe_layers(const Lamps3 *ls, const Level3 *level, Lamps3Probes *out);

/* The bake's lamps (probe3_lamp at full strength, each with its layer) into
 * 'out' (room for 'max'), in the pool's order, skipping the unbaked.
 * Returns how many. */
int lamps3_probe_lamps(const Lamps3 *ls, const Lamps3Probes *map, Probe3Lamp *out, int max);

/* Each group layer's weight now (white: { b, b, b, 1 }) into 'weights'
 * [PROBE3_LAYER_LAMPS .. map->layer_count - 1], between the last tick and
 * this ('alpha' 0..1); the other entries are not written. */
void lamps3_probe_weights(const Lamps3 *ls, const Lamps3Probes *map, float alpha, Color *weights);

/* lamps3_probe_weights into the pass's bound probes (depth3_probes_set_
 * weight): the one call a frame that makes the bounced light follow the
 * lamps. Nothing when 'd' has no probes bound. */
void lamps3_probes_feed(const Lamps3 *ls, const Lamps3Probes *map, Depth3 *d, float alpha);
