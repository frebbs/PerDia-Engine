/* =============================================================================
 * render3d/depth3d_ao_internal.h: AMBIENT OCCLUSION of the lit pass, the pass's own side
 *
 * PRIVATE to the lit pass (depth3d.c, depth3d_blend_gpu.c, depth3d_ao.c) and
 * its tests. What a game sets is in render3d/depth3d.h: Depth3Scene's
 * ambient_occlusion and ambient_occlusion_radius.
 *
 * Corners, creases and the ground under a thing get less of the scene's
 * ambient light than open faces do. The pass estimates how much from the
 * opaque picture's depth (assets/shaders/engine_ao3d.frag, at half size)
 * and multiplies the picture by it (engine_ao3d_apply.frag) before anything
 * blended (quads, volumes, points of light) is drawn over it: light added
 * later is not darkened.
 *
 * It rides on the BLENDED SUB-PASS (depth3d_blend_gpu.c), which already has
 * what it needs: in a frame with that pass, the main pass writes each
 * pixel's depth into the picture's alpha and resolves into a copy that can
 * be read. A scene that asks for occlusion makes that pass run even with
 * nothing blended.
 *
 * Ownership: the two pipelines, the half-size texture and its sampler are
 * the Depth3's (kept in its Depth3BlendPass), made on the first frame that
 * asks and released by depth3_ao_shutdown (depth3_blend_shutdown).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"

/* The occlusion's objects and this frame's numbers (inside Depth3BlendPass). */
typedef struct Depth3Ao {
    SDL_GPUGraphicsPipeline *pipeline;         /* OWNED: works the occlusion out, into 'map' */
    SDL_GPUGraphicsPipeline *apply_pipeline;   /* OWNED: multiplies the picture by it (in the blended sub-pass) */
    SDL_GPUTexture          *map;              /* OWNED: the occlusion, half the picture's size, one channel */
    SDL_GPUSampler          *linear;           /* OWNED: reads 'map' between its pixels */
    Uint32                   map_w, map_h;     /* the size 'map' was made at */
    bool                     failed;           /* the objects could not be made (logged once): no occlusion */
    bool                     on;               /* this frame: asked for, and everything is there */
    float                    strength, radius; /* this frame's: Depth3Scene's, kept in range */
    float                    tan_x, tan_y;     /* this frame's: the tangents of half the view across and up */
} Depth3Ao;

/* The ranges a scene's numbers are kept in. */
#define DEPTH3_AO_STRENGTH_MAX 2.0f
#define DEPTH3_AO_RADIUS_MIN   0.001f

/* The scene's strength kept within 0 .. DEPTH3_AO_STRENGTH_MAX (a NaN: 0, none). */
float depth3_ao_strength(const Depth3Scene *scene);
/* Its radius, metres: at least DEPTH3_AO_RADIUS_MIN (0 or less, or a NaN: 0.5, the default). */
float depth3_ao_radius(const Depth3Scene *scene);
/* How wide, as a share of the picture's width, a disc of 'radius' metres is
 * at 'distance' metres ahead, in a view whose half angle across has the
 * tangent 'tan_half': radius / (2 x tan_half x distance). The shader's own
 * rule (engine_ao3d.frag), in C for the tests. */
float depth3_ao_reach(float radius, float distance, float tan_half);

/* Before the frame's passes: true when 'scene' asks for occlusion and its
 * objects are there (made now if this is the first such frame). 'near' is
 * the frame's near plane. Sets ao->on. */
bool depth3_ao_prepare(Depth3 *d, Depth3Ao *ao, const Depth3Scene *scene);
/* A render pass of its own, after the main pass and before the blended
 * one: the occlusion into ao->map, read from 'scene_copy' (the opaque
 * picture with depth in its alpha). Nothing unless ao->on. */
void depth3_ao_compute(Depth3 *d, Depth3Ao *ao, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene_copy, SDL_GPUSampler *nearest,
                       float near);
/* Inside the blended sub-pass, first: the picture times the occlusion. Nothing unless ao->on. */
void depth3_ao_apply(Depth3 *d, const Depth3Ao *ao, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                     SDL_GPUTexture *scene_copy, SDL_GPUSampler *nearest);
/* Releases the objects (safe if none were made). */
void depth3_ao_shutdown(Depth3 *d, Depth3Ao *ao);
