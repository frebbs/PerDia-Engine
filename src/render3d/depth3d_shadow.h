/* =============================================================================
 * render3d/depth3d_shadow.h: the sun's shadow pass, inside depth3d
 *
 * PRIVATE to the 3D pass: depth3d.c calls these; a game uses depth3d.h
 * only (its Depth3Scene's shadow_ fields, depth3_shadow_matrix and
 * depth3_end_casters).
 *
 * The shadow objects (d->shadow_pipeline, shadow_map, shadow_sampler) are
 * OWNED by the Depth3: made on the first pass and again when the tuned size
 * or slope bias changes, released by depth3_shutdown. No game calls these.
 *
 * Example (from depth3_end in depth3d.c):
 *     for (int c = 0; c < DEPTH3_SHADOW_CASCADES; c++) depth3_shadow_matrix(scene, c, vu.sun_matrix[c]);
 *     const bool shadow_ok = depth3_shadow_pass(d, cmd, scene, &vu.sun_matrix[0][0]);
 *     // ... the main pass binds d->shadow_map, and draws only if shadow_ok ...
 *     depth3_shadow_release(d);   // in depth3_shutdown
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* Records the shadow pass on 'cmd' (the frame's command buffer): the frame's casting triangles (the
 * vertex buffer already holds them), depth only, through 'sun_matrix'
 * ('sun_matrices': DEPTH3_SHADOW_CASCADES matrices of 16 floats one after
 * the other, from depth3_shadow_matrix), one draw per cascade into its half
 * of the map. Makes the shadow map, its sampler and pipeline
 * first if needed. False: no shadow map could be made (logged); then the
 * main pass cannot bind one and draws nothing. A shadow pipeline of the
 * meshes or of the ground that cannot be made is not that: it is logged
 * once, that kind casts no shadow, and the answer is still true. With shadows off (a size or
 * strength of 0) a tiny map is still made and cleared. 'cmd', 'scene' and
 * 'sun_matrices' are BORROWED for the call. */
bool depth3_shadow_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, const float *sun_matrices);

/* Releases the shadow objects 'd' owns (safe if there are none). */
void depth3_shadow_release(Depth3 *d);
