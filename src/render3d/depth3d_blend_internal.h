/* =============================================================================
 * render3d/depth3d_blend_internal.h: what the blended sub-pass's files share
 *
 * PRIVATE to the lit pass: depth3d_blend.c (the list, the pure helpers),
 * depth3d_blend_gpu.c (the GPU side), depth3d.c (which calls the hooks
 * below from depth3_begin, depth3_end and depth3_shutdown) and the
 * particles' files (which draw through the quads' pipeline) include it; a
 * game uses render3d/depth3d_blend.h only. It holds the pass's blend
 * struct (the frame's quads, the sort's keys and the GPU objects, in one
 * allocation made by the first quad), the bits of an instance's 'flags',
 * and the hooks.
 *
 * OWNERSHIP: the struct is the Depth3's (d->blend), freed by
 * depth3_blend_shutdown with every GPU object in it.
 *
 * Example (from depth3d.c, in depth3_end):
 *     const bool blend = shadow_ok && depth3_blend_prepare(d, scene);   // sorted, written for the copy pass
 *     // ... the main pass, keeping its colour and depth ..., then:
 *     if (blend) depth3_blend_pass(d, cmd, vu, &uniforms);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_blend.h"
#include "render3d/depth3d_internal.h"   /* the uniform blocks the second pass pushes again */
#include "render3d/depth3d_ao_internal.h"   /* Depth3Ao: the ambient occlusion this pass lays on the picture */

/* What depth3_begin sets the helpers' 'soft' to, metres. */
#define DEPTH3_BLEND_SOFT_DEFAULT 0.4f

/* Depth3BlendInstance.flags, added together (engine_depth3d_blend.frag takes them apart). */
#define DEPTH3_BLEND_FLAG_ADD       1.0f   /* added light; without it, alpha */
#define DEPTH3_BLEND_FLAG_LAMPS     2.0f   /* lit by the lamps too */
#define DEPTH3_BLEND_FLAG_NEAR_FADE 4.0f   /* thins away as it nears the eye (the look's veil_near_fade) */

/* The pass's blend objects. Private: depth3d.h only names the struct. */
struct Depth3BlendPass {
    SDL_GPUGraphicsPipeline *pipeline;         /* OWNED: the quads', blended, depth-tested, not depth-written */
    SDL_GPUGraphicsPipeline *alpha_pipeline;   /* OWNED: one triangle that puts the picture's alpha back to 1 */
    SDL_GPUBuffer           *buffer;           /* OWNED: this frame's instances, far to near */
    SDL_GPUTransferBuffer   *transfer;         /* OWNED: the way to it */
    SDL_GPUTexture          *scene;            /* OWNED: the opaque picture, resolved; its alpha is each pixel's depth */
    SDL_GPUSampler          *nearest;          /* OWNED: reads it texel by texel */
    Uint32                   scene_w, scene_h; /* the size 'scene' was made at */
    Uint32                   draw_count;       /* instances written this frame (depth3_blend_prepare) */
    float                    near;             /* this frame's near plane: a depth is near / distance ahead */
    bool                     failed;           /* the GPU objects could not be made (logged once): nothing blended is drawn */
    Depth3Ao                 ao;               /* AMBIENT OCCLUSION (depth3d_ao_internal.h): laid on the opaque picture, first in this pass */
    Depth3BlendQuad          quads[DEPTH3_BLEND_MAX_QUADS];   /* this frame's, as added */
    Depth3BlendKey           keys[DEPTH3_BLEND_MAX_QUADS];    /* their order, worked out by depth3_blend_prepare */
};

/* A new frame: no quads, the state back to its defaults (depth3_begin). */
void depth3_blend_begin_frame(Depth3 *d);
/* Before the frame's copy pass: makes the GPU objects if this is the first
 * frame with quads or volumes, sorts the quads for the scene's eye and writes them
 * into the transfer buffer, readies the volumes (depth3_volume_prepare). True when the second pass must run this frame
 * (the main pass then keeps its colour and depth, writes each pixel's
 * depth into the picture's alpha and resolves into depth3_blend_scene). */
bool depth3_blend_prepare(Depth3 *d, const Depth3Scene *scene);
/* Copies the instances to the GPU (inside the frame's copy pass; nothing if none). */
void depth3_blend_upload(Depth3 *d, SDL_GPUCopyPass *copy);
/* The texture the main pass resolves its opaque picture into, in a frame
 * depth3_blend_prepare said true for and with multisampling. */
SDL_GPUTexture *depth3_blend_scene(const Depth3 *d);
/* The second pass, after the main one ended: the quads over the kept colour,
 * tested against the kept depth, then the alpha put back to 1; resolved
 * into d->color. 'vu' and 'fu' are the main pass's own blocks. */
void depth3_blend_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu);
/* Draws 'count' instances from number 'first' of 'instances' (a vertex
 * buffer of Depth3BlendInstance) with the quads' own pipeline and bindings,
 * inside the second pass: the quads' sorted run, and the particles' quads
 * (depth3d_particles_gpu.c). Nothing before the pass's objects are made. */
void depth3_blend_draw_instances(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                                 const Depth3FragmentUniforms *fu, SDL_GPUBuffer *instances, Uint32 first, Uint32 count);
/* Releases the GPU objects and frees the list (depth3_shutdown; safe if
 * none, and on a collecting Depth3, which has the list only). */
void depth3_blend_shutdown(Depth3 *d);
