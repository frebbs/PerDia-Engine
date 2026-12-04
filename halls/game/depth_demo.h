/* =============================================================================
 * game/depth_demo.h: a proving ground for the lit pass's GPU geometry
 *
 * OFF unless the environment variable PERDIA_HALLS_DEPTH_DEMO is set, so the
 * game looks and plays exactly as without it. Set, scene_draw_world draws
 * this instead of the halls: rolling ground 512 m round (it wraps), with
 * 700 rocks on it, round the walking eye, drawn one of two ways so the same
 * picture can be measured both ways (PERDIA_BENCH=1, docs/guide/08-testing.md):
 *   PERDIA_HALLS_DEPTH_DEMO=stream   all built on the CPU every frame: the ground a grid of
 *                                  128 x 128 one-metre cells round the eye (98,304 vertices),
 *                                  every rock by props3_rock (about 100,000 vertices)
 *   PERDIA_HALLS_DEPTH_DEMO=gpu      the ground a Depth3Terrain (render3d/depth3d_terrain.h),
 *                                  the rocks four meshes, 700 instances (render3d/depth3d_mesh.h)
 *   PERDIA_HALLS_DEPTH_DEMO=water    a beach and a sea with a boat, buoys and crates on it, seen from a fixed eye
 *                                  (or PERDIA_HALLS_WATER_DEMO=1)
 *                                  (render3d/depth3d_water.h; game/water_demo.h has its weather)
 * PERDIA_HALLS_DEPTH_DEMO_ROCKS=n stands n rocks (1 .. 8000; default 700) on a
 * square of cells wide enough: a stress test for the culling (with more
 * than 729 the rocks stand differently, the first 700 among them).
 * PERDIA_HALLS_DEPTH_DEMO_RINGS=n draws the GPU ground with n rings (default
 * 6); with 1 it is the same 128 x 128 cells as the streamed grid, so the two
 * ways draw the same triangles. PERDIA_HALLS_DEPTH_DEMO_PULSE (with gpu)
 * sends a 32 x 32 patch of the ground again every frame: the soak run's
 * check that such an upload makes no GPU object (render/gpu_ledger.h). The
 * rules (the World) are untouched: only the drawing changes.
 *
 * OWNERSHIP: the meshes and the terrain are this file's (statics), made on
 * the first frame with a GPU and released by depth_demo_shutdown (the GPU
 * shutdown hook, before the pass).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"

/* True when PERDIA_HALLS_DEPTH_DEMO names a way to draw (read once). */
bool depth_demo_on(void);
/* The demo's world into 'd' (between depth3_begin and depth3_end), seen
 * from 'eye' (the halls' walking eye, 1.7 m over y = 0; the ground stays
 * below 0), at 'time' seconds. */
void depth_demo_draw(Depth3 *d, Vec3 eye, double time);
/* The water demo's own eye and view (in, out); nothing for the others. */
void depth_demo_view(Vec3 *eye, float *yaw, float *pitch, double time);
/* The water demo's light and air over the scene's; nothing for the others. */
void depth_demo_scene(Depth3Scene *s);
/* Releases what the demo keeps on the GPU (safe if nothing). */
void depth_demo_shutdown(void);
