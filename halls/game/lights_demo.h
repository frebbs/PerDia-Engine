/* =============================================================================
 * game/lights_demo.h: a proving ground for many lights in the lit pass
 *
 * OFF unless the environment variable PERDIA_HALLS_LIGHTS is set to a number,
 * so the game looks and plays exactly as without it. Set (1 .. 4096), the
 * halls are drawn BY NIGHT (no sun, a dim sky) and lit by that many small
 * coloured lights scattered over the rooms and the courtyard, each circling
 * slowly; every sixth is a SPOT sweeping round like a car's headlight
 * (render3d/depth3d_lights.h). Each light has a small glowing marker: one
 * mesh drawn once per light, its glow in its light's colour and every
 * fourth half see-through (a Depth3InstanceLook, render3d/depth3d_mesh.h).
 * PERDIA_HALLS_LIGHTS_FADE=metres fades the lights out with distance from the
 * eye (default 80; 0: never); PERDIA_HALLS_LIGHTS_MARKERS=0 leaves the
 * markers out (to measure the lights alone). Measure it with PERDIA_BENCH=1 (the bench line
 * tells how many lights were shaded and dropped). The rules (the World)
 * are untouched: only the drawing changes.
 *
 * OWNERSHIP: the marker mesh is this file's (a static), made on the first
 * frame with a GPU and released by lights_demo_shutdown (the GPU shutdown
 * hook, before the pass).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"

/* True when PERDIA_HALLS_LIGHTS names a number of lights (read once). */
bool lights_demo_on(void);
/* Turns the scene into night and sets the lights' fade distance. */
void lights_demo_scene(Depth3Scene *s);
/* Adds the lights and their markers to 'd' (between depth3_begin and
 * depth3_end, after depth3_end_casters: the markers cast no shadow),
 * placed for 'time' seconds. */
void lights_demo_draw(Depth3 *d, float time);
/* Releases the marker mesh (safe if none). */
void lights_demo_shutdown(void);
