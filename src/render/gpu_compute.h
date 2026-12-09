/* =============================================================================
 * render/gpu_compute.h: compute shaders on the GPU, and the textures they write
 *
 * WHAT IT IS FOR. A COMPUTE SHADER is a GPU program that draws nothing: it
 * runs one small function on thousands of GPU threads at once, each thread
 * reading and writing textures and buffers by index. It is how a grid
 * of numbers is stepped every frame on the GPU instead of the CPU (a
 * reaction-diffusion pattern, a fluid, particles, a cloud of density in a
 * 3D texture), and the results are then drawn like any other texture.
 *
 * THE PIECES.
 *   GpuCompute         a compute pipeline: one .comp shader compiled by the
 *                      build (perdia_add_shader; "x.comp" -> "x.comp.spv"),
 *                      read from "<exe dir>/shaders/" like every shader
 *                      (render/shader.h; the .msl on macOS), with the counts
 *                      of what it reads and writes, given by the caller
 *                      (GpuComputeDesc). Made with gpu_compute_load, released
 *                      with gpu_compute_release; counted by the GPU ledger
 *                      (render/gpu_ledger.h, kind GPU_KIND_COMPUTE).
 *   GpuComputeTexture  a 2D or 3D texture a compute shader WRITES (read-write
 *                      storage) and any shader then SAMPLES (a sprite through
 *                      the 2D batch, a volume another compute shader marches
 *                      through). gpu_compute_texture_2d / _3d make one,
 *                      gpu_compute_texture_release gives it back; counted.
 *   gpu_compute_buffer a storage buffer compute shaders read and write
 *                      (released with gpu_release_buffer).
 *   gpu_compute_dispatch  one dispatch in a compute pass of its own, on a
 *                      command buffer, with everything bound (GpuComputeBinds).
 *
 * WHEN IN THE FRAME. Compute work goes on the frame's command buffer
 * (renderer_frame_commands, render/renderer.h) BEFORE anything that reads its
 * results draws: in a draw function, before depth3_begin (the lit pass opens
 * its render passes there) and at any point before renderer_end_frame for the
 * 2D batch (which records its passes at the end of the frame). With no GPU (a
 * collecting renderer: the tests) renderer_frame_commands is NULL and
 * gpu_compute_dispatch returns false at once, so the same draw code runs
 * headless.
 *
 * ONE PASS A DISPATCH, ON PURPOSE. SDL_GPU does not order reads and writes
 * inside one compute pass: a dispatch that reads what the one before it
 * wrote must be in a NEW pass. gpu_compute_dispatch opens and closes a pass
 * for every call, so dispatches in a row (ping-ponging between two grids)
 * always see each other's results. The cost is small (a barrier each).
 *
 * HOW THE SHADER NUMBERS ITS RESOURCES (SPIR-V, SDL_GPU's rule):
 *   set 0: the sampled textures, then the read-only storage textures, then
 *          the read-only storage buffers (bindings 0, 1, 2... in that order)
 *   set 1: the read-write storage textures, then the read-write storage buffers
 *   set 2: the uniform buffers
 * and its local_size_x/y/z are the desc's threads_x/y/z.
 *
 * A TEXTURE CANNOT BE SAMPLED AND WRITTEN IN ONE DISPATCH: a
 * GpuComputeTexture is made for sampling and for writing (not for both at
 * once). To step a grid, keep two and swap them every step ("ping-pong"):
 * sample the one, write the other.
 *
 * OWNERSHIP. Everything made here is the CALLER's and must be released
 * before the GPU device is destroyed (a game's or a host's GPU shutdown
 * hook); the ledger reports what is left as a leak. The structs are plain
 * values; nothing here allocates on the CPU.
 *
 * Example (from tests/data/outside_host/main.c, a host outside the engine;
 * labs/game/lab_compute.c ping-pongs a grid and fills a volume the same way):
 *     const GpuComputeDesc desc = { .readwrite_textures = 1, .uniform_buffers = 1,
 *                                   .threads_x = THREADS, .threads_y = THREADS, .threads_z = 1 };
 *     o->made = gpu_compute_load(&o->waves, gpu, "outside_waves.comp.spv", &desc, "outside.waves") &&
 *               gpu_compute_texture_2d(&o->picture, gpu, PICTURE, PICTURE, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
 *                                      "outside.picture");
 *     ...   // in the draw, each frame:
 *     const float params[4] = { (float)o->time, 0.0f, 0.0f, 0.0f };   // a vec4: std140's unit
 *     SDL_GPUTexture *written[1] = { o->picture.texture };
 *     const GpuComputeBinds binds = { .readwrite_textures = written, .uniforms = { params },
 *                                     .uniform_sizes = { sizeof params } };
 *     const Uint32 groups = gpu_compute_groups(PICTURE, THREADS);
 *     gpu_compute_dispatch(renderer_frame_commands(r), &o->waves, &binds, groups, groups, 1);
 *     const Texture sprite = gpu_compute_texture_sprite(&o->picture);   // borrowed
 *     renderer_sprite(r, &sprite, vec2(960.0f, 540.0f), 900.0f, 900.0f, 0.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
 *     ...   // in the GPU shutdown callback:
 *     gpu_compute_release(&o->waves, h->gpu);
 *     gpu_compute_texture_release(&o->picture, h->gpu);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/texture.h"   /* Texture: a compute texture lent to the 2D batch */

/* SDL_GPU's limits on what one compute pipeline binds. */
enum {
    GPU_COMPUTE_MAX_SAMPLERS  = 16,   /* sampled textures */
    GPU_COMPUTE_MAX_STORAGE   = 8,    /* each of: read-only textures, read-only buffers, read-write textures, read-write buffers */
    GPU_COMPUTE_MAX_UNIFORMS  = 4,    /* uniform buffers */
    GPU_COMPUTE_MAX_THREADS   = 1024, /* threads_x * threads_y * threads_z, a group's threads */
    GPU_COMPUTE_MAX_SIZE_2D   = 16384,/* a compute texture's side, texels */
    GPU_COMPUTE_MAX_SIZE_3D   = 2048, /* a volume's side, texels */
};

/* What a compute shader binds, and its group's size: the numbers in its
 * GLSL ('layout(set = ..., binding = ...)' and 'local_size_x = ...') given
 * to the GPU when the pipeline is made. Zero-initialise and fill in what
 * the shader has. */
typedef struct GpuComputeDesc {
    Uint32 samplers;             /* sampled textures (set 0, first) */
    Uint32 readonly_textures;    /* read-only storage textures (set 0, after the samplers) */
    Uint32 readonly_buffers;     /* read-only storage buffers (set 0, last) */
    Uint32 readwrite_textures;   /* read-write storage textures (set 1, first): at least one of these */
    Uint32 readwrite_buffers;    /* read-write storage buffers (set 1, after them): or of these */
    Uint32 uniform_buffers;      /* uniform blocks (set 2) */
    Uint32 threads_x, threads_y, threads_z;   /* local_size_x/y/z: each at least 1 */
} GpuComputeDesc;

/* A compute pipeline and the counts it was made with (gpu_compute_dispatch
 * checks a dispatch's bindings against them). A plain value; 'pipeline' is
 * OWNED (gpu_compute_release). */
typedef struct GpuCompute {
    SDL_GPUComputePipeline *pipeline;   /* OWNED; NULL if not made */
    GpuComputeDesc          desc;
} GpuCompute;

/* What one dispatch binds: arrays as long as the pipeline's desc says (an
 * array whose count is 0 may be NULL). All BORROWED for the call. Each
 * read-write texture is bound at its first level and layer (a 3D texture:
 * all its depth slices), keeping its contents. */
typedef struct GpuComputeBinds {
    const SDL_GPUTextureSamplerBinding *samplers;   /* each texture made with SAMPLER usage */
    SDL_GPUTexture *const *readonly_textures;       /* made with COMPUTE_STORAGE_READ usage */
    SDL_GPUBuffer *const  *readonly_buffers;        /* made with COMPUTE_STORAGE_READ usage */
    SDL_GPUTexture *const *readwrite_textures;      /* made with COMPUTE_STORAGE_WRITE usage */
    SDL_GPUBuffer *const  *readwrite_buffers;       /* made with COMPUTE_STORAGE_WRITE usage */
    const void *uniforms[GPU_COMPUTE_MAX_UNIFORMS]; /* slot i's data (std140 layout), pushed before the dispatch */
    Uint32 uniform_sizes[GPU_COMPUTE_MAX_UNIFORMS]; /* its bytes */
} GpuComputeBinds;

/* A texture compute shaders write and other shaders sample: 2D (depth 1)
 * or 3D. A plain value; 'texture' is OWNED (gpu_compute_texture_release). */
typedef struct GpuComputeTexture {
    SDL_GPUTexture      *texture;              /* OWNED; NULL if not made */
    Uint32               width, height, depth; /* texels; depth 1 for 2D */
    SDL_GPUTextureFormat format;
    bool                 volume;               /* a 3D texture (sampler3D / image3D in GLSL) */
} GpuComputeTexture;

/* True if 'desc' could make a pipeline: something to write (a read-write
 * texture or buffer), every count within SDL_GPU's limits above, every
 * thread count at least 1 and a group of at most GPU_COMPUTE_MAX_THREADS.
 * Pure: no GPU (the tests call it). */
bool gpu_compute_desc_ok(const GpuComputeDesc *desc);

/* True if 'binds' gives every array 'desc' counts, with no NULL entry,
 * and a pointer and a size above 0 for every uniform buffer. Pure. */
bool gpu_compute_binds_ok(const GpuComputeDesc *desc, const GpuComputeBinds *binds);

/* How many groups of 'threads' cover 'size' items (rounded up; 0 for 0). */
Uint32 gpu_compute_groups(Uint32 size, Uint32 threads);

/* The most groups a dispatch puts along x when it splits a long run of
 * groups into rows (a power of two below 65535, the least every GPU takes
 * along one direction: maxComputeWorkGroupCount). */
enum { GPU_COMPUTE_ROW_GROUPS = 32768 };

/* Lays 'groups' groups out as rows of at most GPU_COMPUTE_ROW_GROUPS:
 * '*x' along x, '*y' rows (rounded up; both 0 for 0). The shader numbers its
 * group gl_WorkGroupID.x + gl_WorkGroupID.y * x (told x in a uniform) and
 * skips the numbers past 'groups' in the last row. Pure. */
void gpu_compute_split_groups(Uint32 groups, Uint32 *x, Uint32 *y);

/* Zeroes '*out', then reads the compiled compute shader 'filename' ("x.comp.spv")
 * from "<exe dir>/shaders/" and makes its pipeline with the counts in
 * 'desc' (copied), tagged 'tag' in the GPU ledger (a string literal). False
 * (logged) if 'gpu' is NULL, 'desc' is not gpu_compute_desc_ok, the file is
 * missing or the GPU refused it; '*out' is then left zeroed. */
bool gpu_compute_load(GpuCompute *out, SDL_GPUDevice *gpu, const char *filename, const GpuComputeDesc *desc,
                      const char *tag);

/* Releases the pipeline and zeroes '*c'. Safe on a zeroed one. */
void gpu_compute_release(GpuCompute *c, SDL_GPUDevice *gpu);

/* One dispatch of 'c' on 'cmd', in a compute pass of its own: binds what
 * 'binds' gives, pushes its uniforms, runs groups_x * groups_y * groups_z
 * groups (gpu_compute_groups), ends the pass. False and nothing recorded
 * if 'cmd' is NULL (no GPU this frame: quietly), or (logged) if the
 * pipeline is not made, the bindings do not match its desc, or a group
 * count is 0. Call it before any render pass that reads its results is
 * begun, never inside one. */
bool gpu_compute_dispatch(SDL_GPUCommandBuffer *cmd, const GpuCompute *c, const GpuComputeBinds *binds,
                          Uint32 groups_x, Uint32 groups_y, Uint32 groups_z);

/* True if a compute texture of this size can be made: each side at least 1,
 * at most GPU_COMPUTE_MAX_SIZE_2D (2D, 'depth' 1) or GPU_COMPUTE_MAX_SIZE_3D
 * (a volume). Pure. */
bool gpu_compute_texture_size_ok(Uint32 width, Uint32 height, Uint32 depth, bool volume);

/* Zeroes '*out', then makes a width x height 2D texture of 'format' that
 * compute shaders write (image2D) and any shader samples, one level, tagged
 * 'tag'. Its texels start undefined: a shader writes them all first. False
 * (logged) if 'gpu' is NULL, the size is not gpu_compute_texture_size_ok,
 * the device cannot sample and write 'format' (SDL_GPU lists the formats
 * every device can: R8G8B8A8_UNORM, R16G16B16A16_FLOAT, R32G32B32A32_FLOAT...)
 * or the GPU refused. */
bool gpu_compute_texture_2d(GpuComputeTexture *out, SDL_GPUDevice *gpu, Uint32 width, Uint32 height,
                            SDL_GPUTextureFormat format, const char *tag);

/* The same for a width x height x depth VOLUME (a 3D texture: image3D to
 * write, sampler3D to read, filtered between texels in all three
 * directions with a linear sampler). */
bool gpu_compute_texture_3d(GpuComputeTexture *out, SDL_GPUDevice *gpu, Uint32 width, Uint32 height, Uint32 depth,
                            SDL_GPUTextureFormat format, const char *tag);

/* Releases the texture and zeroes '*t'. Safe on a zeroed one. */
void gpu_compute_texture_release(GpuComputeTexture *t, SDL_GPUDevice *gpu);

/* A 2D compute texture as a Texture for the 2D batch (renderer_sprite...):
 * a BORROWED view, never released itself (the GpuComputeTexture owns the
 * GPU texture). A zeroed Texture (drawn as nothing) for a volume or a
 * texture not made. The batch samples it with premultiplied alpha
 * (render/texture.h): write colour times alpha, or alpha 1. */
Texture gpu_compute_texture_sprite(const GpuComputeTexture *t);

/* Makes a storage buffer of 'bytes' that compute shaders read and write
 * (and graphics shaders may read), tagged 'tag'. Its contents start
 * undefined. NULL (logged) if 'gpu' is NULL, 'bytes' is 0 or the GPU
 * refused. The CALLER OWNS it: gpu_release_buffer (render/gpu_ledger.h). */
SDL_GPUBuffer *gpu_compute_buffer(SDL_GPUDevice *gpu, Uint32 bytes, const char *tag);

/* WAITING FOR THE GPU. The two calls below stop the CPU until the GPU has
 * finished: right for a check, a measurement or a tool, wrong for every
 * frame (the GPU's queue empties and the frame waits). */

/* Submits 'cmd' (a command buffer of the caller's own, from
 * SDL_AcquireGPUCommandBuffer: never the frame's) and waits until the GPU has
 * run it. False if 'gpu' or 'cmd' is NULL, or (logged) if the submit or the
 * wait failed; 'cmd' is used up either way (submitted, or cancelled when
 * 'gpu' is NULL). */
bool gpu_compute_submit_wait(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd);

/* Copies 'bytes' from 'buffer' at 'offset' into 'out' (the caller's memory),
 * through a transfer buffer made and released for the call, waiting for
 * the GPU (it sees everything submitted before it). False (logged) if
 * 'gpu', 'buffer' or 'out' is NULL, 'bytes' is 0 or the GPU refused. */
bool gpu_compute_buffer_read(SDL_GPUDevice *gpu, SDL_GPUBuffer *buffer, Uint32 offset, void *out, Uint32 bytes);
