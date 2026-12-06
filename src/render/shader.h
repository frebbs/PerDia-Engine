/* =============================================================================
 * render/shader.h: loads compiled shaders (SPIR-V, or MSL on macOS) from disk
 *
 * Shared by the shape renderer (renderer.c) and the post-processing chain
 * (postfx.c), so the file-loading code exists only once. The 3D passes
 * (render3d/depth3d.c) and the compute pipelines (render/gpu_compute.c,
 * through shader_read) use it too. A game draws through those and normally
 * never calls it. One pure loader: no state of its own; the shader it
 * returns is the caller's.
 *
 * Example (from render/renderer.c):
 *     SDL_GPUShader *vs = shader_load(gpu, "shape.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
 *     SDL_GPUShader *fs = shader_load(gpu, "shape.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
 *     // ... build the pipeline from vs and fs ...
 *     if (vs) gpu_release_shader(gpu, vs);
 *     if (fs) gpu_release_shader(gpu, fs);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* Loads "<exe dir>/shaders/<filename>" and creates a GPU shader from it.
 * 'filename' names the SPIR-V file ("x.spv"); on a device that takes MSL
 * and not SPIR-V (Metal, on macOS) it reads "x.msl", made by the build.
 *
 * The GPU needs to know up front how many resources a shader uses:
 *   num_samplers         textures the shader reads (fragment: set = 2)
 *   num_uniform_buffers  small blocks of parameters (vertex: set = 1,
 *                        fragment: set = 3)
 * These counts must match the 'layout(set = ...)' declarations in the GLSL.
 *
 * Returns NULL on failure (the reason is logged). The CALLER OWNS the
 * returned shader and must release it with gpu_release_shader
 * (render/gpu_ledger.h: it was counted when made, and a shader released
 * past the ledger would be reported as a leak). Usually that happens right
 * after building a pipeline from it. */
SDL_GPUShader *shader_load(SDL_GPUDevice *gpu, const char *filename, SDL_GPUShaderStage stage,
                           Uint32 num_samplers, Uint32 num_uniform_buffers);

/* The same, for a shader that also reads 'num_storage_buffers' read-only
 * STORAGE BUFFERS: arrays of any length the GPU reads by index (SPIR-V:
 * fragment set = 2, numbered after its samplers; the lit pass's lights,
 * render3d/depth3d_lights.h). shader_load is this with none. */
SDL_GPUShader *shader_load_storage(SDL_GPUDevice *gpu, const char *filename, SDL_GPUShaderStage stage,
                                   Uint32 num_samplers, Uint32 num_storage_buffers, Uint32 num_uniform_buffers);

/* Reads the compiled shader 'filename' ("x.spv", or "x.msl" on a device that
 * takes MSL and not SPIR-V, as shader_load) from "<exe dir>/shaders/" into
 * memory, for a caller that makes another kind of GPU object from it (a
 * compute pipeline: render/gpu_compute.h). '*out_size' gets its bytes and
 * '*out_msl' whether it is MSL (whose entry point is "main0", not "main").
 * Returns NULL on failure (logged; a missing file is reported as one). The
 * CALLER OWNS the returned memory and frees it with SDL_free once the GPU
 * object is made. */
void *shader_read(SDL_GPUDevice *gpu, const char *filename, size_t *out_size, bool *out_msl);
