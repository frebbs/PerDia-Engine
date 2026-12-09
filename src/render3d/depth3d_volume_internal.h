/* =============================================================================
 * render3d/depth3d_volume_internal.h: what the volumes' files share with the pass
 *
 * PRIVATE to the lit pass: depth3d_volume.c (the list, the pure pieces, the
 * textures), depth3d_volume_gpu.c (the pipeline and the draw), depth3d.c
 * and depth3d_blend_gpu.c (which call the hooks below) include it, and the
 * volumes' test (for the uniform block's packing); a game uses
 * render3d/depth3d_volume.h only. It holds the struct the pass keeps for
 * volumes, the shaders' block 'Volume' and the hooks.
 *
 * OWNERSHIP: the struct is the Depth3's (d->volume), allocated by the first
 * volume a pass is given and freed by depth3_volume_shutdown with the GPU
 * objects in it. The textures in its list are BORROWED for the frame.
 *
 * Example (from depth3d_blend_gpu.c, in depth3_blend_pass):
 *     depth3_volume_order(d, eye, volumes);   // far to near, as the quads
 *     depth3_volume_draw(d, pass, cmd, vu, fu, volumes[i].index, p->scene, p->nearest);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_blend.h"      /* Depth3BlendKey: the volumes are sorted as the quads are */
#include "render3d/depth3d_internal.h"   /* the uniform blocks the volume pipeline is given again */

/* The block 'Volume' of engine_volume3d.vert and engine_volume3d.frag (the
 * second of each; std140, every member a vec4). Filled by
 * depth3_volume_pack. */
typedef struct Depth3VolumeUniforms {
    float centre[4];   /* xyz: the box's middle, w: unused */
    float axis_x[4];   /* xyz: its first axis (length 1), w: half its size along it */
    float axis_y[4];   /* ... its second */
    float axis_z[4];   /* ... its third */
    float march[4];    /* x: brightness, y: density, z: one step (world units), w: the most steps a ray takes */
    float surface[4];  /* x: the surface's level (0: a haze), y: its shine 0..1, z: its gloss 0..1, w: unused */
    float surface_light[4];   /* x: the scene's studio strength, y: its highlight ceiling (filled at the draw, from the
                               * frame's Scene block: depth3_volume_draw), z, w: unused */
} Depth3VolumeUniforms;
_Static_assert(sizeof(Depth3VolumeUniforms) == 112, "engine_volume3d.*, block Volume: seven vec4s");
_Static_assert(offsetof(Depth3VolumeUniforms, march) == 64, "engine_volume3d.*, block Volume: march");

/* What the pass keeps for volumes. Private: depth3d.h only names the struct. */
struct Depth3VolumePass {
    SDL_GPUGraphicsPipeline *pipeline;   /* OWNED: the boxes' far faces, blended, not depth-tested */
    SDL_GPUSampler          *linear;     /* OWNED: reads a volume texture blended between texels */
    bool                     failed;     /* the GPU objects could not be made (logged once): no volume is drawn */
    Depth3Volume             list[DEPTH3_MAX_VOLUMES];   /* this frame's, as added */
};

/* A volume's block for the shaders: the axes made length 1 (a zero one:
 * the world's own), the half sizes kept above 0, the steps between
 * DEPTH3_VOLUME_STEPS_MIN and _MAX (0: the default) and one step the box's
 * longest chord (its diagonal) over them. Pure. */
void depth3_volume_pack(const Depth3Volume *v, Depth3VolumeUniforms *out);

/* The frame's volumes sorted far to near by their centres' distance from
 * 'eye' into 'keys' (d->volume_count of them), as depth3_blend_order sorts
 * quads. Pure. */
void depth3_volume_order(const Depth3 *d, Vec3 eye, Depth3BlendKey *keys);

/* A new frame: no volumes (depth3_begin). */
void depth3_volume_begin_frame(Depth3 *d);

/* Before the frame's passes: makes the pipeline and sampler if this is the
 * first frame with a volume. True when volumes are to be drawn this frame
 * (the blended sub-pass must then run, depth3d_blend_gpu.c). */
bool depth3_volume_prepare(Depth3 *d);

/* Draws volume 'index' of this frame inside the blended sub-pass's render
 * pass ('scene' is the opaque picture resolved, its alpha each pixel's
 * depth, read through 'nearest'). Binds its own pipeline: the caller binds
 * the quads' again before drawing quads. 'vu' and 'fu': the main pass's blocks. */
void depth3_volume_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                        const Depth3FragmentUniforms *fu, Uint32 index, SDL_GPUTexture *scene, SDL_GPUSampler *nearest);

/* Releases the GPU objects and frees the list (depth3_shutdown; safe if
 * none, and on a collecting Depth3, which has the list only). */
void depth3_volume_shutdown(Depth3 *d);
