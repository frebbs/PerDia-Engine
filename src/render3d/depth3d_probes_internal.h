/* =============================================================================
 * render3d/depth3d_probes_internal.h: the lit pass's hooks for the irradiance
 * probes (see render3d/depth3d_probes.h)
 *
 * Called by depth3d.c (depth3_end, fill_uniforms, depth3_bind_lit,
 * depth3_shutdown), depth3d_model.c and depth3d_blend_gpu.c, never by a
 * game. The pass's state is private to depth3d_probes.c (struct
 * Depth3ProbePass, OWNED by the Depth3 through d->probes: NULL until the
 * first depth3_probes_bind or depth3_probes_set_strength).
 *
 * Example (from depth3d.c, depth3_bind_lit):
 *     depth3_probes_bind_buffer(d, pass, 3);   // storage buffer 3: the probes (engine_probe3d_read.glsl)
 * ============================================================================= */
#pragma once

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_internal.h"   /* Depth3FragmentUniforms */
#include "render3d/depth3d_probes.h"

/* Before the frame's passes (depth3_end, outside any pass): the sky's and
 * the sun's weights from 'scene', and, when any weight differs from the
 * last mix's (or nothing was mixed since the bind), the mix recorded on
 * 'cmd'. Nothing with none bound. */
void depth3_probes_prepare(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene);

/* The block Scene's 'probes' row: zeros with none bound (or the mix never
 * made), else the grids, the bias share, the light's first row and the
 * strength. */
void depth3_probes_uniforms(const Depth3 *d, Depth3FragmentUniforms *u);

/* Binds the probes' buffer as fragment storage buffer 'slot' (each shader
 * family's LIT3D_PROBES less its sampler count): the bound block's, or with
 * none the lamps' buffer as a stand-in that is never read (probes.x 0). */
void depth3_probes_bind_buffer(const Depth3 *d, SDL_GPURenderPass *pass, Uint32 slot);

/* Releases everything (depth3_shutdown). Safe on a pass with none. */
void depth3_probes_shutdown(Depth3 *d);
