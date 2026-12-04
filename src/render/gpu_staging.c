/* =============================================================================
 * render/gpu_staging.c: one transfer buffer kept for many small uploads
 * (see gpu_staging.h)
 * ============================================================================= */
#include "render/gpu_staging.h"
#include "render/gpu_ledger.h"   /* every transfer buffer is counted */

Uint32 gpu_staging_size_for(Uint32 have, Uint32 bytes)
{
    if (bytes > GPU_STAGING_KEEP_MAX) return 0;
    if (bytes <= have) return have;
    Uint32 size = GPU_STAGING_MIN;
    while (size < bytes) size *= 2;   /* stops at GPU_STAGING_KEEP_MAX at most (a power of two) */
    return size;
}

void gpu_staging_init(GpuStaging *s, SDL_GPUDevice *gpu, const char *tag)
{
    SDL_zerop(s);
    s->gpu = gpu;
    s->tag = tag;
}

void *gpu_staging_begin(GpuStaging *s, Uint32 bytes, SDL_GPUTransferBuffer **tb)
{
    *tb = NULL;
    if (s->gpu == NULL || bytes == 0) return NULL;
    const Uint32 keep = gpu_staging_size_for(s->size, bytes);
    if (keep == 0) {
        /* Too big to keep: a buffer of its own, released by gpu_staging_end. */
        const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
        *tb = gpu_create_transfer(s->gpu, &info, s->tag);
        void *mapped = *tb != NULL ? SDL_MapGPUTransferBuffer(s->gpu, *tb, false) : NULL;
        if (mapped == NULL) {
            SDL_Log("gpu_staging: an upload of %u bytes failed: %s", (unsigned)bytes, SDL_GetError());
            gpu_release_transfer(s->gpu, *tb);
            *tb = NULL;
        }
        return mapped;
    }
    if (keep != s->size || s->buffer == NULL) {
        /* Grow (or make the first): the old one is freed by SDL once its copies are done. */
        gpu_release_transfer(s->gpu, s->buffer);
        const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = keep };
        s->buffer = gpu_create_transfer(s->gpu, &info, s->tag);
        s->size = s->buffer != NULL ? keep : 0;
    }
    /* cycle = true: if a copy out of it is still pending, SDL gives fresh memory behind the same buffer. */
    void *mapped = s->buffer != NULL ? SDL_MapGPUTransferBuffer(s->gpu, s->buffer, true) : NULL;
    if (mapped == NULL) {
        SDL_Log("gpu_staging: an upload of %u bytes failed: %s", (unsigned)bytes, SDL_GetError());
        return NULL;
    }
    *tb = s->buffer;
    return mapped;
}

void gpu_staging_unmap(GpuStaging *s, SDL_GPUTransferBuffer *tb)
{
    if (s->gpu != NULL && tb != NULL) SDL_UnmapGPUTransferBuffer(s->gpu, tb);
}

void gpu_staging_end(GpuStaging *s, SDL_GPUTransferBuffer *tb)
{
    if (tb != NULL && tb != s->buffer) gpu_release_transfer(s->gpu, tb);   /* a big upload's own */
}

bool gpu_staging_upload_buffer(GpuStaging *s, SDL_GPUBuffer *dst, Uint32 offset, const void *data, Uint32 bytes,
                               bool cycle)
{
    SDL_GPUTransferBuffer *tb = NULL;
    void *mapped = gpu_staging_begin(s, bytes, &tb);
    if (mapped == NULL) return false;
    SDL_memcpy(mapped, data, bytes);
    gpu_staging_unmap(s, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s->gpu);
    if (cmd == NULL) {
        SDL_Log("gpu_staging: no command buffer for an upload: %s", SDL_GetError());
        gpu_staging_end(s, tb);
        return false;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = tb, .offset = 0 };
    const SDL_GPUBufferRegion region = { .buffer = dst, .offset = offset, .size = bytes };
    SDL_UploadToGPUBuffer(copy, &src, &region, cycle);
    SDL_EndGPUCopyPass(copy);
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    if (!ok) SDL_Log("gpu_staging: an upload's submit failed: %s", SDL_GetError());
    gpu_staging_end(s, tb);
    return ok;
}

void gpu_staging_release(GpuStaging *s)
{
    if (s->gpu != NULL) gpu_release_transfer(s->gpu, s->buffer);
    s->buffer = NULL;
    s->size = 0;
}
