/* =============================================================================
 * render3d/glow3d.h: shared meshes for points of light, balls and rods,
 * drawn by instancing in the lit pass
 *
 * Points of light (a sampled electron, a star, a particle), solid balls (a
 * pendulum's bob, a planet) and rods (a string, a spring's axis) are drawn
 * again and again; one RETAINED MESH each (render3d/depth3d_mesh.h), made
 * once and drawn as instances, costs one draw call for thousands of copies.
 *
 * The meshes are made on the first draw that has a pass and released by
 * glow3_release, which the program calls in its GPU shutdown (before the
 * pass goes). On a collecting pass (the tests) they are CPU copies only.
 * They belong to the FIRST pass that made them: one Depth3 a program (a
 * second pass would draw with meshes of the first's device).
 *
 * Ownership: the meshes are this file's statics, alive between the first
 * glow3_ready and glow3_release.
 *
 * Example:
 *     glow3_point(d, star, 0.02f, (Color){ 4.0f, 3.6f, 3.0f, 1 });     // between depth3_begin and depth3_end
 *     glow3_ball(d, bob, 0.15f, (Color){ 0.8f, 0.2f, 0.2f, 1 }, 0.0f);
 *     glow3_rod(d, pivot, bob, 0.01f, (Color){ 0.7f, 0.7f, 0.7f, 1 }, 0.0f);
 *     glow3_release();                                                  // in the GPU shutdown
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"

/* Makes the meshes if they are not made yet (on 'd''s device). False: none. */
bool glow3_ready(Depth3 *d);
/* Releases them (the program's GPU shutdown, before the pass goes). */
void glow3_release(void);

/* A glowing point: a small ball (an icosahedron: 20 faces, cheap enough for
 * tens of thousands; the smooth ball of 320 from a radius of 0.08 up, where
 * 20 faces would show as a hexagon) of radius 'radius' shining 'color'
 * (HDR: more than 1 glows) at 'pos'. Not lit: only its own light. */
void glow3_point(Depth3 *d, Vec3 pos, float radius, Color color);
/* A lit solid ball (it casts a shadow when drawn before depth3_end_casters). */
void glow3_ball(Depth3 *d, Vec3 pos, float radius, Color color, float glow);
/* A lit rod from a to b, 'radius' thick. */
void glow3_rod(Depth3 *d, Vec3 a, Vec3 b, float radius, Color color, float glow);
/* A thin glowing line from a to b (a trail's piece, an axis). */
void glow3_line(Depth3 *d, Vec3 a, Vec3 b, float width, Color color);
