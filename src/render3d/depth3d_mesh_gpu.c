/* =============================================================================
 * render3d/depth3d_mesh_gpu.c: runs of mesh copies whose instances a compute
 * shader wrote (depth3_mesh_draw_gpu: render3d/depth3d_mesh.h, "WRITTEN ON
 * THE GPU"), and the buffers they are read from
 *
 * A RUN is one mesh, one buffer of the caller's and a range of it. The pass
 * keeps this frame's runs in a fixed list (Depth3.gpu_runs). When the frame
 * is drawn, each run is culled as a whole (its sphere against the camera and
 * the shadow maps: the same test as a single copy, render3d/depth3d_cull.h)
 * and drawn in every pass it can show in with ONE instanced draw: the mesh's
 * vertices on slot 0 and the caller's buffer, at the run's first instance,
 * on slot 1, exactly where the pass's own instances go. So the mesh
 * pipelines (engine_depth3d_mesh.vert, engine_shadow3d_mesh.vert) draw them
 * unchanged: a GPU-written instance is the same 80 bytes as one the CPU
 * listed (Depth3GpuInstance).
 *
 * Nothing is sorted, copied or allocated a frame; the CPU's work is one
 * sphere test and one draw call a run.
 * ============================================================================= */
#include "render3d/depth3d_mesh.h"
#include "render/gpu_ledger.h"   /* gpu_create_buffer / gpu_release_buffer: every GPU object counted */
#include "render3d/depth3d_internal.h"

/* The most instances one buffer holds: 320 MB of them. */
enum { MAX_GPU_INSTANCES = 4 * 1024 * 1024 };

SDL_GPUBuffer *depth3_instances_buffer_create(Depth3 *d, Uint32 count)
{
    if (d == NULL || d->gpu == NULL || d->collecting || count == 0 || count > MAX_GPU_INSTANCES) {
        if (d != NULL && d->gpu != NULL && !d->collecting) {
            SDL_Log("depth3: an instance buffer holds 1 to %d copies, not %u", MAX_GPU_INSTANCES, (unsigned)count);
        }
        return NULL;
    }
    /* Read as instances by the mesh pipelines, written (and read) by compute shaders. */
    const SDL_GPUBufferCreateInfo info = {
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
        .size = count * (Uint32)sizeof(Depth3GpuInstance),
    };
    SDL_GPUBuffer *b = gpu_create_buffer(d->gpu, &info, "depth3.gpu_instances");
    if (b == NULL) SDL_Log("depth3: an instance buffer of %u copies could not be made: %s", (unsigned)count, SDL_GetError());
    return b;
}

void depth3_instances_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer)
{
    if (d != NULL && d->gpu != NULL && buffer != NULL) gpu_release_buffer(d->gpu, buffer);
}

bool depth3_instances_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const Depth3GpuInstance *instances)
{
    if (d == NULL || d->gpu == NULL || buffer == NULL || instances == NULL || count == 0 || count > MAX_GPU_INSTANCES) {
        SDL_Log("depth3: an instance upload needs a GPU, a buffer and 1 to %d copies", MAX_GPU_INSTANCES);
        return false;
    }
    /* cycle = true: a frame still on the GPU may be reading the old copies. */
    return depth3_upload_buffer(d, buffer, 0, instances, count * (Uint32)sizeof *instances, true);
}

bool depth3_mesh_draw_gpu(Depth3 *d, const Depth3Mesh *m, SDL_GPUBuffer *instances, Uint32 first, Uint32 count,
                          Vec3 centre, float radius)
{
    if (!d->in_frame || m == NULL || m->count == 0 || count == 0 || d->gpu_run_count >= DEPTH3_MAX_GPU_RUNS) {
        d->instances_dropped++;
        return false;
    }
    Depth3GpuRun *run = &d->gpu_runs[d->gpu_run_count++];
    *run = (Depth3GpuRun){
        .mesh = m, .instances = instances, .first = first, .count = count, .centre = centre,
        .radius = SDL_max(radius, 0.0f),
        .casts = d->cast_end == UINT32_MAX,   /* no depth3_end_casters yet: it casts */
    };
    return true;
}

void depth3_mesh_gpu_cull(Depth3 *d)
{
    const bool skip = (d->cull.skip & RENDERER_SKIP_MESHES) != 0;
    for (Uint32 i = 0; i < d->gpu_run_count; i++) {
        Depth3GpuRun *run = &d->gpu_runs[i];
        run->passes = 0u;
        if (skip || run->instances == NULL || run->mesh->buffer == NULL) continue;   /* nothing on the GPU to draw */
        run->passes = depth3_cull_sphere(&d->cull, run->centre, run->radius, run->casts);
    }
}

void depth3_mesh_gpu_draw(const Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *lit_cmd, int p)
{
    const Uint32 bit = 1u << p;
    for (Uint32 i = 0; i < d->gpu_run_count; i++) {
        const Depth3GpuRun *run = &d->gpu_runs[i];
        if ((run->passes & bit) == 0) continue;
        const Depth3Mesh *mesh = run->mesh;
        const SDL_GPUBufferBinding bindings[2] = {
            { .buffer = mesh->buffer, .offset = 0 },
            { .buffer = run->instances, .offset = run->first * (Uint32)sizeof(Depth3GpuInstance) },
        };
        SDL_BindGPUVertexBuffers(pass, 0, bindings, 2);
        if (lit_cmd != NULL) {
            /* The block 'Mesh' (depth3d_mesh.c, Depth3MeshUniforms): one vec4, x 1 if anchored. */
            const float flags[4] = { mesh->anchored ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
            SDL_PushGPUVertexUniformData(lit_cmd, 1, flags, sizeof flags);
        }
        if (mesh->indices != NULL && mesh->indices->buffer != NULL) {
            const SDL_GPUBufferBinding numbers = { .buffer = mesh->indices->buffer, .offset = 0 };
            SDL_BindGPUIndexBuffer(pass, &numbers, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            SDL_DrawGPUIndexedPrimitives(pass, mesh->indices->count, run->count, 0, 0, 0);
        } else {
            SDL_DrawGPUPrimitives(pass, mesh->count, run->count, 0, 0);
        }
    }
}
