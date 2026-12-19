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
 * objects in it: the pipelines, the compute shaders and, for each place of
 * the list, the light texture of a medium and the marched picture of a
 * volume marched at a lower resolution (made when first needed, made again
 * when their size changes). The textures in its list are BORROWED for the
 * frame.
 *
 * Example (from depth3d_blend_gpu.c, in depth3_blend_pass):
 *     depth3_volume_compute(d, cmd, vu, fu, p->scene, p->nearest);   // before its render pass
 *     depth3_volume_order(d, eye, volumes);   // far to near, as the quads
 *     depth3_volume_draw(d, pass, cmd, vu, fu, volumes[i].index, p->scene, p->nearest);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_blend.h"      /* Depth3BlendKey: the volumes are sorted as the quads are */
#include "render3d/depth3d_internal.h"   /* the uniform blocks the volume pipeline is given again */
#include "render/gpu_compute.h"           /* the light texture and the marched pictures: compute work */

/* The block 'Volume' of engine_volume3d.vert, engine_volume3d.frag,
 * engine_volume3d_up.frag (the second block of each) and the two compute
 * shaders, engine_volume3d_light.comp and engine_volume3d_march.comp
 * (std140, every member a vec4 or a mat4; engine_volume3d_block.glsl
 * declares it). Filled by depth3_volume_pack, the frame's rows (the sun,
 * the camera, the grid, the shadow maps) by depth3_volume_pack_frame. */
typedef struct Depth3VolumeUniforms {
    float centre[4];   /* xyz: the box's middle, w: unused */
    float axis_x[4];   /* xyz: its first axis (length 1), w: half its size along it */
    float axis_y[4];   /* ... its second */
    float axis_z[4];   /* ... its third */
    float march[4];    /* x: brightness, y: density, z: one step (world units), w: the most steps a ray takes */
    float surface[4];  /* x: the surface's level (0: a haze), y: its shine 0..1, z: its gloss 0..1, w: unused */
    float surface_light[4];   /* x: the scene's studio strength, y: its highlight ceiling (filled at the draw, from the
                               * frame's Scene block: depth3_volume_draw), z, w: unused */
    float kind[4];     /* x: the kind (Depth3VolumeKind), y: the ramp's stops (0: none), z: phase g, w: the scale (1, 2, 4) */
    float lighting[4]; /* x: times the sun, y: times the ambient, z: 1 if the solids' shadow is read, w: lamps */
    float sun_way[4];  /* xyz: towards the sun, length 1 (the frame's); w: 1 if the medium has a light texture */
    float lamp_at[DEPTH3_VOLUME_MAX_LAMPS][4];      /* xyz: where, w: its radius */
    float lamp_color[DEPTH3_VOLUME_MAX_LAMPS][4];   /* rgb: its colour (0: none) */
    float ramp_at[DEPTH3_VOLUME_RAMP_STOPS / 4][4]; /* the stops' numbers, four to a row */
    float ramp_color[DEPTH3_VOLUME_RAMP_STOPS][4];  /* rgba of each stop */
    float cam_right[4];   /* xyz: the camera's right over its x scale (a pixel's ray: forward + x right + y up), w: near */
    float cam_up[4];      /* xyz: its up over its y scale */
    float cam_forward[4]; /* xyz: its forward */
    float grid[4];        /* x, y: the picture's pixels; z, w: the marched grid's (the picture over the scale, rounded up) */
    float shadow_matrix[DEPTH3_SHADOW_CASCADES][16];   /* the sun's matrices (Depth3VertexUniforms.sun_matrix) */
} Depth3VolumeUniforms;
_Static_assert(DEPTH3_VOLUME_RAMP_STOPS % 4 == 0, "the ramp's numbers are packed four to a row");
_Static_assert(DEPTH3_SHADOW_CASCADES == 2, "engine_volume3d_block.glsl: two shadow matrices");
_Static_assert(sizeof(Depth3VolumeUniforms) == 38 * 16, "engine_volume3d_block.glsl, block Volume: 30 vec4s and 2 mat4s");
_Static_assert(offsetof(Depth3VolumeUniforms, march) == 64, "engine_volume3d_block.glsl, block Volume: march");
_Static_assert(offsetof(Depth3VolumeUniforms, cam_right) == 26 * 16, "engine_volume3d_block.glsl, block Volume: cam_right");

/* What the pass keeps for volumes. Private: depth3d.h only names the struct. */
struct Depth3VolumePass {
    SDL_GPUGraphicsPipeline *pipeline;   /* OWNED: the boxes' far faces, blended, not depth-tested */
    SDL_GPUGraphicsPipeline *up_pipeline;/* OWNED: the same, drawing a marched picture's upsample */
    SDL_GPUSampler          *linear;     /* OWNED: reads a volume texture blended between texels */
    bool                     failed;     /* the GPU objects could not be made (logged once): no volume is drawn */
    GpuCompute               light_shader;   /* OWNED: fills a medium's light texture (made with the first medium) */
    GpuCompute               march_shader;   /* OWNED: marches a volume at a lower resolution */
    bool                     compute_failed; /* those could not be made (logged once): media unlit, every volume full size */
    GpuComputeTexture        light[DEPTH3_MAX_VOLUMES];   /* OWNED: place i's light texture (3D, rgba16f) */
    GpuComputeTexture        low[DEPTH3_MAX_VOLUMES];     /* OWNED: place i's marched picture (premultiplied light, cover) */
    GpuComputeTexture        low_depth[DEPTH3_MAX_VOLUMES];   /* OWNED: the depth each of its pixels was marched to */
    bool                     ready_light[DEPTH3_MAX_VOLUMES]; /* this frame: place i's light texture was filled */
    bool                     ready_low[DEPTH3_MAX_VOLUMES];   /* this frame: place i was marched (draw its upsample) */
    Basis3                   camera;     /* this frame's camera (depth3_volume_prepare), for the marched rays */
    float                    camera_fov_x, camera_near;
    Depth3Volume             list[DEPTH3_MAX_VOLUMES];   /* this frame's, as added */
};

/* A volume's block for the shaders: the axes made length 1 (a zero one:
 * the world's own), the half sizes kept above 0, the steps between
 * DEPTH3_VOLUME_STEPS_MIN and _MAX (0: the default) and one step the box's
 * longest chord (its diagonal) over them. Pure. */
void depth3_volume_pack(const Depth3Volume *v, Depth3VolumeUniforms *out);

/* The scale a volume is marched at: 1, 2 or 4 (0 and 1: 1; 2 and 3: 2;
 * more: 4); a surface always 1. Pure. */
int depth3_volume_scale(const Depth3Volume *v);

/* Texels a side of a medium's light texture: light_side kept within 4 and
 * DEPTH3_VOLUME_LIGHT_SIDE_MAX (0: the default). Pure. */
Uint32 depth3_volume_light_side(const Depth3Volume *v);

/* The marched grid for a picture 'w' x 'h' at 'scale': each side over the
 * scale, rounded up (at least 1). Pure. */
void depth3_volume_grid(Uint32 w, Uint32 h, int scale, Uint32 *gw, Uint32 *gh);

/* The frame's rows of a block: the way to the sun (from 'fu'), the camera
 * (right, up and forward over their scales for a picture 'w' x 'h', the
 * near plane), the grid at the volume's scale and the shadow matrices
 * (from 'vu'). Pure. */
void depth3_volume_pack_frame(Depth3VolumeUniforms *u, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu,
                              const Basis3 *camera, float fov_x, float near, Uint32 w, Uint32 h);

/* The frame's volumes sorted far to near by their centres' distance from
 * 'eye' into 'keys' (d->volume_count of them), as depth3_blend_order sorts
 * quads. Pure. */
void depth3_volume_order(const Depth3 *d, Vec3 eye, Depth3BlendKey *keys);

/* A new frame: no volumes (depth3_begin). */
void depth3_volume_begin_frame(Depth3 *d);

/* Before the frame's passes: makes the pipeline and sampler if this is the
 * first frame with a volume, and keeps the scene's camera. True when
 * volumes are to be drawn this frame (the blended sub-pass must then run,
 * depth3d_blend_gpu.c). */
bool depth3_volume_prepare(Depth3 *d, const Depth3Scene *scene);

/* The frame's compute work for its volumes, on 'cmd' before the blended
 * sub-pass's render pass begins (depth3d_volume_compute.c): each medium's
 * light texture filled, each volume of scale 2 or 4 marched into its
 * picture ('scene': the opaque picture resolved, its alpha each pixel's
 * depth, read through 'nearest'). A volume whose work could not be done
 * is drawn at full size, a medium without its light texture unshadowed. */
void depth3_volume_compute(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu, SDL_GPUTexture *scene, SDL_GPUSampler *nearest);

/* Releases the compute shaders and the textures depth3_volume_compute made
 * (depth3_volume_shutdown; safe on none). */
void depth3_volume_compute_shutdown(Depth3 *d);

/* Draws volume 'index' of this frame inside the blended sub-pass's render
 * pass ('scene' is the opaque picture resolved, its alpha each pixel's
 * depth, read through 'nearest'). Binds its own pipeline: the caller binds
 * the quads' again before drawing quads. 'vu' and 'fu': the main pass's blocks. */
void depth3_volume_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                        const Depth3FragmentUniforms *fu, Uint32 index, SDL_GPUTexture *scene, SDL_GPUSampler *nearest);

/* Volume 'index''s block for this frame's draw or compute work: packed, the
 * frame's rows filled, the scene's studio and highlight ceiling copied, and
 * w of sun_way set when its light texture was filled. */
void depth3_volume_block(const Depth3 *d, Uint32 index, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu,
                         Depth3VolumeUniforms *u);

/* Releases the GPU objects and frees the list (depth3_shutdown; safe if
 * none, and on a collecting Depth3, which has the list only). */
void depth3_volume_shutdown(Depth3 *d);
