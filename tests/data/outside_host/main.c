/* =============================================================================
 * tests/data/outside_host/main.c: a host outside the engine that runs a
 * compute shader of its own every frame and shows what it wrote
 *
 * The whole of a host that uses render/gpu_compute.h: a window from
 * core/host.h, a 2D texture a compute shader writes (outside_waves.comp,
 * compiled by this project's perdia_add_host SHADER_SOURCES), one dispatch
 * a frame on the frame's command buffer, and the texture drawn as a sprite
 * through the 2D batch. Its GPU objects are released in the host's GPU
 * shutdown callback, before the device goes.
 *
 *     perdia_outside [--frames N] [--snap FILE.bmp]
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "core/host.h"
#include "render/gpu_compute.h"
#include "render/renderer.h"

enum { PICTURE = 512, THREADS = 16 };   /* the texture's side, texels; a group's side, threads */

/* The host's state: its clock and its GPU objects (all OWNED). */
typedef struct Outside {
    double            time;      /* seconds of ticks */
    bool              made, failed;
    GpuCompute        waves;     /* the compute pipeline */
    GpuComputeTexture picture;   /* what it writes, then drawn */
} Outside;

static void outside_update(void *ctx, Host *h, float dt)
{
    Outside *o = ctx;
    o->time += dt;
    if (host_pressed(&h->input, SDL_SCANCODE_ESCAPE)) host_quit(h);
}

/* Makes the pipeline and the texture the first time a frame has a GPU. */
static bool outside_make(Outside *o, SDL_GPUDevice *gpu)
{
    if (o->made || o->failed) return o->made;
    const GpuComputeDesc desc = { .readwrite_textures = 1, .uniform_buffers = 1,
                                  .threads_x = THREADS, .threads_y = THREADS, .threads_z = 1 };
    o->made = gpu_compute_load(&o->waves, gpu, "outside_waves.comp.spv", &desc, "outside.waves") &&
              gpu_compute_texture_2d(&o->picture, gpu, PICTURE, PICTURE, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                     "outside.picture");
    o->failed = !o->made;
    return o->made;
}

static void outside_draw(void *ctx, Host *h, float alpha)
{
    (void)alpha;
    Outside *o = ctx;
    Renderer *r = &h->renderer;
    if (renderer_gpu(r) == NULL || !outside_make(o, renderer_gpu(r))) return;
    /* The compute work first, on the frame's command buffer: the 2D batch
     * records its passes at renderer_end_frame, after it. */
    const float params[4] = { (float)o->time, 0.0f, 0.0f, 0.0f };   /* a vec4: std140's unit */
    SDL_GPUTexture *written[1] = { o->picture.texture };
    const GpuComputeBinds binds = { .readwrite_textures = written, .uniforms = { params },
                                    .uniform_sizes = { sizeof params } };
    const Uint32 groups = gpu_compute_groups(PICTURE, THREADS);
    gpu_compute_dispatch(renderer_frame_commands(r), &o->waves, &binds, groups, groups, 1);
    const Texture sprite = gpu_compute_texture_sprite(&o->picture);   /* borrowed */
    renderer_sprite(r, &sprite, vec2(960.0f, 540.0f), 900.0f, 900.0f, 0.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
}

static void outside_gpu_shutdown(void *ctx, Host *h)
{
    Outside *o = ctx;
    gpu_compute_release(&o->waves, h->gpu);
    gpu_compute_texture_release(&o->picture, h->gpu);
    o->made = false;
}

int main(int argc, char **argv)
{
    HostDesc desc = { .title = "PerDia outside host" };
    for (int i = 1; i + 1 < argc; i += 2) {
        if (SDL_strcmp(argv[i], "--frames") == 0) desc.frames = SDL_atoi(argv[i + 1]);
        if (SDL_strcmp(argv[i], "--snap") == 0) desc.snap_path = argv[i + 1];
    }
    static Host host;   /* static: the Renderer in it is big */
    static Outside outside;
    if (!host_init(&host, &desc)) return 1;
    const HostCallbacks callbacks = { .update = outside_update, .draw = outside_draw,
                                      .gpu_shutdown = outside_gpu_shutdown };
    host_run(&host, &callbacks, &outside);
    const bool ok = !host.snap_failed && !outside.failed;
    host_shutdown(&host, &callbacks, &outside);
    return ok ? 0 : 1;
}
