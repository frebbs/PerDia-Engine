/* =============================================================================
 * game/water_demo.h: a proving ground for the lit pass's water
 *
 * OFF unless PERDIA_HALLS_DEPTH_DEMO=water (game/depth_demo.h reads it), so
 * the game looks and plays exactly as without it. Set, the halls are not
 * drawn: a beach of GPU ground (render3d/depth3d_terrain.h) running down
 * into a sea (render3d/depth3d_water.h), a boat bobbing on the waves the
 * rules see (depth3_water_height_at, _normal_at), its wake and a cannon
 * ball's splash now and then (depth3_water_ripple), seen from a fixed eye
 * on the beach that turns slowly. Two more variables choose the weather:
 *   PERDIA_HALLS_WATER_SEA=calm|rough|storm|none the waves (storm amount 0.1, 0.5, 1; none: no water, to measure)
 *   PERDIA_HALLS_WATER_LIGHT=day|dusk|storm|night the light and air (night: lamps along the shore)
 * With PERDIA_BENCH=1 it measures the water's cost; with PERDIA_SNAP its look.
 *
 * OWNERSHIP: the ground is this file's (a static), made on the first frame
 * with a GPU and released by water_demo_shutdown (the GPU shutdown hook,
 * before the pass). The sea is a plain value (no GPU objects of its own:
 * the pass keeps them).
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* The beach, the sea and the boat into 'd' (between depth3_begin and
 * depth3_end), at 'time' seconds. */
void water_demo_draw(Depth3 *d, double time);
/* The demo's eye on the beach and its view at 'time' (out). */
void water_demo_view(Vec3 *eye, float *yaw, float *pitch, double time);
/* The light and air for PERDIA_HALLS_WATER_LIGHT, over the halls' own, and
 * at night the shore's lamps (as lights). */
void water_demo_scene(Depth3Scene *s);
/* Releases the beach (safe if nothing). */
void water_demo_shutdown(void);
