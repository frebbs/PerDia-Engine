/* =============================================================================
 * render/gpu_compute.c: compute pipelines, their dispatch, and the textures
 * and buffers they write (see gpu_compute.h)
 *
 * The checks (gpu_compute_desc_ok, _binds_ok, _texture_size_ok, _groups) are
 * pure functions of their arguments, so the tests run them with no GPU; the
 * rest wraps SDL_GPU's calls, making and releasing every object through the
 * GPU ledger (render/gpu_ledger.h).
 * ============================================================================= */

#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/shader.h"       /* shader_read: the compiled file, SPIR-V or MSL */

bool gpu_compute_desc_ok(const GpuComputeDesc *desc)
{
    if (desc == NULL) return false;
    if (desc->readwrite_textures + desc->readwrite_buffers == 0) return false;   /* nothing to write: no use */
    if (desc->samplers > GPU_COMPUTE_MAX_SAMPLERS || desc->uniform_buffers > GPU_COMPUTE_MAX_UNIFORMS) return false;
    if (desc->readonly_textures > GPU_COMPUTE_MAX_STORAGE || desc->readonly_buffers > GPU_COMPUTE_MAX_STORAGE ||
        desc->readwrite_textures > GPU_COMPUTE_MAX_STORAGE || desc->readwrite_buffers > GPU_COMPUTE_MAX_STORAGE) {
        return false;
    }
    if (desc->threads_x == 0 || desc->threads_y == 0 || desc->threads_z == 0) return false;
    /* Each factor is checked alone first, so the product cannot wrap round
     * (Uint32 arithmetic wraps silently past 4294967295). */
    if (desc->threads_x > GPU_COMPUTE_MAX_THREADS || desc->threads_y > GPU_COMPUTE_MAX_THREADS ||
        desc->threads_z > GPU_COMPUTE_MAX_THREADS) {
        return false;
    }
    return (Uint64)desc->threads_x * desc->threads_y * desc->threads_z <= GPU_COMPUTE_MAX_THREADS;
}

/* True if the first 'count' entries of 'items' (an array of pointers) are
 * all there, none NULL: a count of 0 needs nothing, not even the array. */
static bool all_there(const void *const *items, Uint32 count)
{
    if (count == 0) return true;
    if (items == NULL) return false;
    for (Uint32 i = 0; i < count; i++) {
        if (items[i] == NULL) return false;
    }
    return true;
}

bool gpu_compute_binds_ok(const GpuComputeDesc *desc, const GpuComputeBinds *binds)
{
    if (desc == NULL || binds == NULL) return false;
    if (desc->samplers > 0) {
        if (binds->samplers == NULL) return false;
        for (Uint32 i = 0; i < desc->samplers; i++) {
            if (binds->samplers[i].texture == NULL || binds->samplers[i].sampler == NULL) return false;
        }
    }
    /* SDL_GPUTexture *const * is "a pointer to constant pointers to
     * textures"; seen as const void *const * it is the same array of
     * addresses, which all_there only compares with NULL. */
    if (!all_there((const void *const *)binds->readonly_textures, desc->readonly_textures)) return false;
    if (!all_there((const void *const *)binds->readonly_buffers, desc->readonly_buffers)) return false;
    if (!all_there((const void *const *)binds->readwrite_textures, desc->readwrite_textures)) return false;
    if (!all_there((const void *const *)binds->readwrite_buffers, desc->readwrite_buffers)) return false;
    for (Uint32 i = 0; i < desc->uniform_buffers && i < GPU_COMPUTE_MAX_UNIFORMS; i++) {
        if (binds->uniforms[i] == NULL || binds->uniform_sizes[i] == 0) return false;
    }
    return true;
}

Uint32 gpu_compute_groups(Uint32 size, Uint32 threads)
{
    if (size == 0 || threads == 0) return 0;
    return (size - 1) / threads + 1;   /* rounded up, without the overflow of size + threads - 1 */
}

void gpu_compute_split_groups(Uint32 groups, Uint32 *x, Uint32 *y)
{
    *x = groups < GPU_COMPUTE_ROW_GROUPS ? groups : GPU_COMPUTE_ROW_GROUPS;
    *y = groups == 0 ? 0 : gpu_compute_groups(groups, *x);
}

bool gpu_compute_load(GpuCompute *out, SDL_GPUDevice *gpu, const char *filename, const GpuComputeDesc *desc,
                      const char *tag)
{
    SDL_zerop(out);
    if (gpu == NULL || filename == NULL) return false;
    if (!gpu_compute_desc_ok(desc)) {
        SDL_Log("gpu_compute_load('%s'): the counts or the group size are out of range (gpu_compute_desc_ok)", filename);
        return false;
    }
    size_t size = 0;
    bool msl = false;
    void *code = shader_read(gpu, filename, &size, &msl);   /* OWNED here: freed below */
    if (code == NULL) return false;

    SDL_GPUComputePipelineCreateInfo info = {
        .code_size                      = size,
        .code                           = code,
        .entrypoint                     = msl ? "main0" : "main",
        .format                         = msl ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV,
        .num_samplers                   = desc->samplers,
        .num_readonly_storage_textures  = desc->readonly_textures,
        .num_readonly_storage_buffers   = desc->readonly_buffers,
        .num_readwrite_storage_textures = desc->readwrite_textures,
        .num_readwrite_storage_buffers  = desc->readwrite_buffers,
        .num_uniform_buffers            = desc->uniform_buffers,
        .threadcount_x                  = desc->threads_x,
        .threadcount_y                  = desc->threads_y,
        .threadcount_z                  = desc->threads_z,
    };
    out->pipeline = gpu_create_compute_pipeline(gpu, &info, tag);   /* counted: GPU_KIND_COMPUTE */
    SDL_free(code);   /* the driver has its own copy now */
    if (out->pipeline == NULL) {
        SDL_Log("SDL_CreateGPUComputePipeline('%s') failed: %s", filename, SDL_GetError());
        return false;
    }
    out->desc = *desc;   /* a copy: the caller's desc may be a local */
    return true;
}

void gpu_compute_release(GpuCompute *c, SDL_GPUDevice *gpu)
{
    if (c == NULL) return;
    gpu_release_compute_pipeline(gpu, c->pipeline);   /* safe on NULL */
    SDL_zerop(c);
}

bool gpu_compute_dispatch(SDL_GPUCommandBuffer *cmd, const GpuCompute *c, const GpuComputeBinds *binds,
                          Uint32 groups_x, Uint32 groups_y, Uint32 groups_z)
{
    if (cmd == NULL) return false;   /* no GPU this frame (a collecting renderer): nothing to do, nothing to say */
    if (c == NULL || c->pipeline == NULL || !gpu_compute_binds_ok(&c->desc, binds) ||
        groups_x == 0 || groups_y == 0 || groups_z == 0) {
        SDL_Log("gpu_compute_dispatch: no pipeline, bindings that do not match it, or no groups");
        return false;
    }
    const GpuComputeDesc *d = &c->desc;
    /* The written textures and buffers are named when the pass begins (that
     * is how SDL_GPU knows what to wait for); 'cycle = false' keeps their
     * contents, so a shader may write only part of one. Fixed arrays on the
     * stack: at most GPU_COMPUTE_MAX_STORAGE of each. */
    SDL_GPUStorageTextureReadWriteBinding tex[GPU_COMPUTE_MAX_STORAGE];
    SDL_GPUStorageBufferReadWriteBinding buf[GPU_COMPUTE_MAX_STORAGE];
    SDL_zeroa(tex);
    SDL_zeroa(buf);
    for (Uint32 i = 0; i < d->readwrite_textures; i++) tex[i].texture = binds->readwrite_textures[i];
    for (Uint32 i = 0; i < d->readwrite_buffers; i++) buf[i].buffer = binds->readwrite_buffers[i];

    SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, tex, d->readwrite_textures, buf, d->readwrite_buffers);
    if (pass == NULL) {
        SDL_Log("SDL_BeginGPUComputePass failed: %s", SDL_GetError());
        return false;
    }
    SDL_BindGPUComputePipeline(pass, c->pipeline);
    if (d->samplers > 0) SDL_BindGPUComputeSamplers(pass, 0, binds->samplers, d->samplers);
    if (d->readonly_textures > 0) SDL_BindGPUComputeStorageTextures(pass, 0, binds->readonly_textures, d->readonly_textures);
    if (d->readonly_buffers > 0) SDL_BindGPUComputeStorageBuffers(pass, 0, binds->readonly_buffers, d->readonly_buffers);
    /* Uniforms are pushed on the command buffer, not the pass: they hold for
     * the dispatches recorded after them. */
    for (Uint32 i = 0; i < d->uniform_buffers; i++) {
        SDL_PushGPUComputeUniformData(cmd, i, binds->uniforms[i], binds->uniform_sizes[i]);
    }
    SDL_DispatchGPUCompute(pass, groups_x, groups_y, groups_z);
    SDL_EndGPUComputePass(pass);
    return true;
}

bool gpu_compute_texture_size_ok(Uint32 width, Uint32 height, Uint32 depth, bool volume)
{
    const Uint32 most = volume ? GPU_COMPUTE_MAX_SIZE_3D : GPU_COMPUTE_MAX_SIZE_2D;
    if (width == 0 || height == 0 || depth == 0) return false;
    if (!volume && depth != 1) return false;
    return width <= most && height <= most && depth <= most;
}

/* Both kinds: the size and the format checked, then made and counted. */
static bool make_texture(GpuComputeTexture *out, SDL_GPUDevice *gpu, Uint32 width, Uint32 height, Uint32 depth,
                         bool volume, SDL_GPUTextureFormat format, const char *tag)
{
    SDL_zerop(out);
    if (gpu == NULL) return false;
    if (!gpu_compute_texture_size_ok(width, height, depth, volume)) {
        SDL_Log("gpu_compute_texture: %u x %u x %u is not a size it can make", width, height, depth);
        return false;
    }
    /* SAMPLER: any shader may sample it. COMPUTE_STORAGE_WRITE: a compute
     * shader may write it (as image2D / image3D). Not both in one dispatch
     * (see the top of gpu_compute.h). */
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    const SDL_GPUTextureType type = volume ? SDL_GPU_TEXTURETYPE_3D : SDL_GPU_TEXTURETYPE_2D;
    if (!SDL_GPUTextureSupportsFormat(gpu, format, type, usage)) {
        SDL_Log("gpu_compute_texture: this GPU cannot sample and write format %d as a %s texture", (int)format,
                volume ? "3D" : "2D");
        return false;
    }
    SDL_GPUTextureCreateInfo info = {
        .type                 = type,
        .format               = format,
        .usage                = usage,
        .width                = width,
        .height               = height,
        .layer_count_or_depth = depth,   /* a 3D texture's depth; 1 for a 2D texture's one layer */
        .num_levels           = 1,
    };
    out->texture = gpu_create_texture(gpu, &info, tag);   /* counted, with its bytes */
    if (out->texture == NULL) {
        SDL_Log("gpu_compute_texture: SDL_CreateGPUTexture failed: %s", SDL_GetError());
        return false;
    }
    out->width = width;
    out->height = height;
    out->depth = depth;
    out->format = format;
    out->volume = volume;
    return true;
}

bool gpu_compute_texture_2d(GpuComputeTexture *out, SDL_GPUDevice *gpu, Uint32 width, Uint32 height,
                            SDL_GPUTextureFormat format, const char *tag)
{
    return make_texture(out, gpu, width, height, 1, false, format, tag);
}

bool gpu_compute_texture_3d(GpuComputeTexture *out, SDL_GPUDevice *gpu, Uint32 width, Uint32 height, Uint32 depth,
                            SDL_GPUTextureFormat format, const char *tag)
{
    return make_texture(out, gpu, width, height, depth, true, format, tag);
}

void gpu_compute_texture_release(GpuComputeTexture *t, SDL_GPUDevice *gpu)
{
    if (t == NULL) return;
    gpu_release_texture(gpu, t->texture);   /* safe on NULL */
    SDL_zerop(t);
}

Texture gpu_compute_texture_sprite(const GpuComputeTexture *t)
{
    Texture view = { 0 };
    if (t == NULL || t->texture == NULL || t->volume) return view;
    view.gpu_texture = t->texture;   /* borrowed: the GpuComputeTexture still owns it */
    view.width = (int)t->width;
    view.height = (int)t->height;
    return view;
}

SDL_GPUBuffer *gpu_compute_buffer(SDL_GPUDevice *gpu, Uint32 bytes, const char *tag)
{
    if (gpu == NULL || bytes == 0) return NULL;
    SDL_GPUBufferCreateInfo info = {
        .usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE |
                 SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
        .size  = bytes,
    };
    SDL_GPUBuffer *b = gpu_create_buffer(gpu, &info, tag);   /* counted, with its bytes */
    if (b == NULL) SDL_Log("gpu_compute_buffer: SDL_CreateGPUBuffer failed: %s", SDL_GetError());
    return b;
}

bool gpu_compute_submit_wait(SDL_GPUDevice *gpu, SDL_GPUCommandBuffer *cmd)
{
    if (cmd == NULL) return false;
    if (gpu == NULL) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    /* A FENCE is a flag the GPU raises when it has run the command buffer;
     * waiting on it stops this thread until then. Released after. */
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == NULL) {
        SDL_Log("gpu_compute_submit_wait: the submit failed: %s", SDL_GetError());
        return false;
    }
    const bool done = SDL_WaitForGPUFences(gpu, true, &fence, 1);
    if (!done) SDL_Log("gpu_compute_submit_wait: waiting for the GPU failed: %s", SDL_GetError());
    SDL_ReleaseGPUFence(gpu, fence);
    return done;
}

bool gpu_compute_buffer_read(SDL_GPUDevice *gpu, SDL_GPUBuffer *buffer, Uint32 offset, void *out, Uint32 bytes)
{
    if (gpu == NULL || buffer == NULL || out == NULL || bytes == 0) return false;
    /* A DOWNLOAD transfer buffer: memory the GPU copies into and the CPU
     * maps afterwards. OWNED here, released below. */
    const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = bytes };
    SDL_GPUTransferBuffer *tb = gpu_create_transfer(gpu, &info, "gpu_compute.read");
    SDL_GPUCommandBuffer *cmd = tb != NULL ? SDL_AcquireGPUCommandBuffer(gpu) : NULL;
    if (cmd == NULL) {
        SDL_Log("gpu_compute_buffer_read: no transfer buffer or command buffer: %s", SDL_GetError());
        gpu_release_transfer(gpu, tb);   /* safe on NULL */
        return false;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUBufferRegion from = { .buffer = buffer, .offset = offset, .size = bytes };
    const SDL_GPUTransferBufferLocation to = { .transfer_buffer = tb, .offset = 0 };
    SDL_DownloadFromGPUBuffer(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    bool ok = gpu_compute_submit_wait(gpu, cmd);
    if (ok) {
        const void *mapped = SDL_MapGPUTransferBuffer(gpu, tb, false);
        ok = mapped != NULL;
        if (ok) {
            SDL_memcpy(out, mapped, bytes);
            SDL_UnmapGPUTransferBuffer(gpu, tb);
        }
    }
    gpu_release_transfer(gpu, tb);
    return ok;
}
