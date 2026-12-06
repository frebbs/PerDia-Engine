/* =============================================================================
 * render3d/depth3d_sea_internal.h: the sea's hooks in the lit pass
 *
 * PRIVATE to the lit pass's files (depth3d.c calls them; depth3d_sea.c
 * defines them): the sea's block of engine_depth3d.frag pushed with the
 * pass's own (depth3_bind_lit), and its release (depth3_shutdown). A game
 * uses render3d/depth3d_sea.h only.
 *
 * Example (from depth3d.c, depth3_bind_lit):
 *     SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
 *     depth3_sea_bind(d, cmd);   // slot 2: this frame's sea, or zeros
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* Pushes the block Sea (engine_sea3d.glsl, the lit fragment shader's slot
 * 2): the sea drawn this frame (depth3_sea_draw), or a block of zeros (no
 * sea: the shader leaves every pixel as it was). Every pipeline of
 * engine_depth3d.frag needs it, so depth3_bind_lit calls it each time. */
void depth3_sea_bind(Depth3 *d, SDL_GPUCommandBuffer *cmd);

/* Releases the sea's frame copy (safe when none was made). */
void depth3_sea_shutdown(Depth3 *d);
