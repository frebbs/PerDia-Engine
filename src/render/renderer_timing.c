/* =============================================================================
 * render/renderer_timing.c: the benchmark's GPU timing (see RendererTiming
 * in renderer.h)
 *
 * SDL3's GPU API has no timestamp queries: nothing reports how long the GPU
 * spent on a command buffer. What it does have is a FENCE, a flag a submitted
 * command buffer raises when the GPU has finished it, which the CPU can poll
 * (SDL_QueryGPUFence) or wait on (SDL_WaitForGPUFences). This file uses it
 * two ways, only in a benchmark run (core/bench.h):
 *   - pipelined (PERDIA_BENCH=1): every frame's fence is kept; when the CPU
 *     has the next frame ready (renderer_end_frame, before it waits for a
 *     swapchain image) the fences are polled. One still unsignalled means
 *     the GPU is BEHIND the CPU (it still works on an earlier frame). Together
 *     with the time the CPU waits for a swapchain image (wait_ms), that says
 *     whether a frame is held up by the GPU, without changing how it runs.
 *   - serial (PERDIA_BENCH_GPU=1): after each submit the CPU waits on the
 *     fence. The time from the submit call to the signal is the GPU's own
 *     time for that frame (plus the driver's submit, a few microseconds),
 *     since nothing else is queued before it. The price: CPU and GPU no
 *     longer overlap, so the frame time is their SUM.
 *
 * Also here: renderer_report_pass_counts, what a pass of its own drew (for
 * the performance overlay; renderer_report_pass, in renderer.c, its sizes).
 * renderer_report_cull is here too: what a 3D pass's culling kept, for the
 * same benchmark report.
 *
 * Also here, in EVERY run with an offscreen renderer (a hidden run): the cap
 * on frames in flight. A window's swapchain makes the CPU wait when it is
 * frames ahead (SDL's frames-in-flight limit); an offscreen renderer has no
 * swapchain, so without the cap a hidden run submits frames as fast as the
 * CPU makes them, and each frame the GPU has not reached keeps its upload
 * memory alive: the card fills. Decided 2026-12-08, after a hidden run did.
 *
 * OWNERSHIP: the fences are the Renderer's (RendererTiming.fences,
 * Renderer.offscreen_fences), released as soon as they are seen signalled
 * or waited for, and all of them by renderer_timing_stop.
 * ============================================================================= */

#include "render/renderer.h"

/* Releases the fence at index 0 (the oldest) and moves the rest down. */
static void drop_oldest(Renderer *r)
{
    RendererTiming *t = &r->timing;
    SDL_ReleaseGPUFence(r->gpu, t->fences[0]);
    for (int i = 1; i < t->fence_count; i++) t->fences[i - 1] = t->fences[i];
    t->fence_count--;
    t->fences[t->fence_count] = NULL;
}

void renderer_timing_start(Renderer *r, bool serial)
{
    if (r == NULL || r->collecting || r->gpu == NULL) return;
    renderer_timing_stop(r);
    r->timing.on = true;
    r->timing.serial = serial;
    r->timing.gpu_ms = -1.0;
}

/* Releases the oldest offscreen fence and moves the rest down. */
static void drop_oldest_offscreen(Renderer *r)
{
    SDL_ReleaseGPUFence(r->gpu, r->offscreen_fences[0]);
    for (int i = 1; i < r->offscreen_in_flight; i++) r->offscreen_fences[i - 1] = r->offscreen_fences[i];
    r->offscreen_in_flight--;
    r->offscreen_fences[r->offscreen_in_flight] = NULL;
}

/* An offscreen renderer's submit: waits for the oldest frame when
 * RENDERER_OFFSCREEN_IN_FLIGHT are still on the GPU, then submits this one
 * and keeps its fence. */
static void submit_offscreen(Renderer *r)
{
    if (r->offscreen_in_flight == RENDERER_OFFSCREEN_IN_FLIGHT) {
        SDL_WaitForGPUFences(r->gpu, true, &r->offscreen_fences[0], 1);
        drop_oldest_offscreen(r);
    }
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(r->cmd);
    if (fence != NULL) r->offscreen_fences[r->offscreen_in_flight++] = fence;
}

void renderer_timing_stop(Renderer *r)
{
    if (r == NULL || r->gpu == NULL) return;
    while (r->timing.fence_count > 0) drop_oldest(r);
    while (r->offscreen_in_flight > 0) drop_oldest_offscreen(r);
    r->timing.on = false;
}

/* Polls the fences of the frames before (called once this frame is ready). They finish in the order they were
 * submitted (one queue), so the oldest goes first and the first unfinished
 * one ends the walk. */
void renderer_timing_poll(Renderer *r)
{
    RendererTiming *t = &r->timing;
    if (!t->on) return;
    while (t->fence_count > 0 && SDL_QueryGPUFence(r->gpu, t->fences[0])) drop_oldest(r);
    t->gpu_behind = t->fence_count > 0;
    t->wait_ms = 0.0;
    t->gpu_ms = -1.0;
}

void renderer_timing_submit(Renderer *r)
{
    RendererTiming *t = &r->timing;
    if (!t->on) {
        if (r->offscreen) {
            submit_offscreen(r);   /* a hidden run: at most RENDERER_OFFSCREEN_IN_FLIGHT frames ahead */
        } else {
            SDL_SubmitGPUCommandBuffer(r->cmd);   /* a window: its swapchain paces it */
        }
        return;
    }
    if (t->fence_count == RENDERER_TIMING_FENCES) {   /* never with SDL's frames-in-flight limit; to be safe */
        SDL_WaitForGPUFences(r->gpu, true, &t->fences[0], 1);
        drop_oldest(r);
    }
    const Uint64 start = SDL_GetTicksNS();
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(r->cmd);
    if (fence == NULL) return;   /* the submit failed: nothing to time */
    if (t->serial) {
        SDL_WaitForGPUFences(r->gpu, true, &fence, 1);
        t->gpu_ms = (double)(SDL_GetTicksNS() - start) / 1e6;
        SDL_ReleaseGPUFence(r->gpu, fence);
        return;
    }
    t->fences[t->fence_count++] = fence;
}

void renderer_report_pass_counts(Renderer *r, Uint32 instances)
{
    if (r == NULL) return;
    r->pass_instances += instances;
}

void renderer_report_cull(Renderer *r, const RendererCull *c)
{
    if (r == NULL) return;
    r->cull.instances += c->instances;
    r->cull.instances_main += c->instances_main;
    r->cull.instances_shadow += c->instances_shadow;
    r->cull.blocks += c->blocks;
    r->cull.blocks_main += c->blocks_main;
    r->cull.blocks_shadow += c->blocks_shadow;
}
