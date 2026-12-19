/* =============================================================================
 * game/probes.h: the halls lit by baked irradiance probes
 *
 * OFF unless the environment variable PERDIA_HALLS_PROBES is set to 1, so
 * the halls look exactly as without it (and their approved pictures still
 * pass). On, the first frame with a GPU bakes the level's light that
 * bounces (render3d/probe3d.h: the sky's light with what hides it, the
 * sun's and the lamps' after a bounce) into probes every metre, or reads
 * the bake from its cache file beside the program (halls_probes.prb3, made
 * again when the level, its lamps or the sky change: the file's hash), and
 * binds it to the lit pass (render3d/depth3d_probes.h). The rooms are then
 * lit by the probes in place of the flat ambient: the light that comes in
 * through the courtyard's doorways, the rooms' lamps off the walls, dark
 * where no light reaches. Each lamp group of data/halls.level has a layer
 * of its own (systems/lamps3d_probes.h), so the store's lights, the
 * closet's flickering tube and the lift's pulsing lamp take their bounce
 * with them when they change; game/world_draw.c hands their brightness
 * over each frame. The rules (the World) are untouched.
 *
 * What the bake does NOT see: the doors (they are not level brushes: the
 * bake sees every doorway open, so light passes a shut door), the lifts and
 * the props, and the courtyard's lamp posts (things, not lamps of the
 * level text: their light is the pass's alone). An unattended run (a
 * snapshot, a benchmark, a budget run) bakes but writes no cache file.
 *
 * OWNERSHIP: the bake's GPU pipelines are made for the bake and released
 * at once; the block's GPU copy is the pass's (depth3_shutdown releases
 * it, in the GPU shutdown hook); this file keeps only the lamps' layers
 * and whether it bound.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "game/world.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"

/* True when PERDIA_HALLS_PROBES is 1 (read once). */
bool halls_probes_on(void);

/* Between depth3_begin and depth3_end, with the frame's 'scene' filled
 * (its sun and sky are the bake's): the first time, bakes or loads the
 * probes and binds them to 'd' (again if the pass was made again and lost
 * them: the GPU shut down and came back); every time, the lamp groups'
 * layers follow the World's lamps. Nothing when off. */
void halls_probes_frame(Depth3 *d, Renderer *r, const World *w, const Depth3Scene *scene, float alpha);
