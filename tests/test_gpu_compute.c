/* =============================================================================
 * tests/test_gpu_compute.c: compute pipelines' checks, with no window and no GPU
 *
 * render/gpu_compute.h: what a pipeline may bind (gpu_compute_desc_ok), a
 * dispatch's bindings against it (gpu_compute_binds_ok), the groups that
 * cover a size, the sizes a compute texture may have, and that every call
 * given no device or no command buffer refuses without touching anything.
 * render/gpu_ledger.h: compute pipelines are a kind of their own, counted
 * and named. The GPU half (the pipelines running) is the COMPUTE lab's
 * (labs/game/lab_compute.c) and tests/data/outside_host's.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"

/* A pipeline that samples one texture and writes one, as the lab's grid step. */
static GpuComputeDesc one_in_one_out(void)
{
    return (GpuComputeDesc){ .samplers = 1, .readwrite_textures = 1, .uniform_buffers = 1,
                             .threads_x = 16, .threads_y = 16, .threads_z = 1 };
}

/* The counts and the group size a pipeline may have. */
static void test_desc(void)
{
    GpuComputeDesc d = one_in_one_out();
    CHECK(gpu_compute_desc_ok(&d));
    CHECK(!gpu_compute_desc_ok(NULL));
    d.readwrite_textures = 0;                                   /* nothing written */
    CHECK(!gpu_compute_desc_ok(&d));
    d.readwrite_buffers = 1;                                    /* a buffer written will do */
    CHECK(gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.threads_z = 0;                      /* a group needs a thread in each direction */
    CHECK(!gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.threads_x = 32; d.threads_y = 32;   /* 1024 threads: the most */
    CHECK(gpu_compute_desc_ok(&d));
    d.threads_z = 2;                                            /* 2048: too many */
    CHECK(!gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.threads_x = 0x10000; d.threads_y = 0x10000;   /* a product that would wrap round to 0 */
    CHECK(!gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.samplers = GPU_COMPUTE_MAX_SAMPLERS + 1;
    CHECK(!gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.readonly_buffers = GPU_COMPUTE_MAX_STORAGE + 1;
    CHECK(!gpu_compute_desc_ok(&d));
    d = one_in_one_out(); d.uniform_buffers = GPU_COMPUTE_MAX_UNIFORMS + 1;
    CHECK(!gpu_compute_desc_ok(&d));
}

/* A dispatch's bindings against the pipeline's counts (made-up addresses:
 * only compared with NULL, never used). */
static void test_binds(void)
{
    const GpuComputeDesc d = one_in_one_out();
    int fake[4];
    SDL_GPUTexture *tex = (SDL_GPUTexture *)&fake[0];
    SDL_GPUSampler *sampler = (SDL_GPUSampler *)&fake[1];
    const float params[4] = { 0 };
    SDL_GPUTextureSamplerBinding read = { tex, sampler };
    SDL_GPUTexture *written[1] = { (SDL_GPUTexture *)&fake[2] };
    GpuComputeBinds b = { .samplers = &read, .readwrite_textures = written,
                          .uniforms = { params }, .uniform_sizes = { sizeof params } };
    CHECK(gpu_compute_binds_ok(&d, &b));
    CHECK(!gpu_compute_binds_ok(&d, NULL) && !gpu_compute_binds_ok(NULL, &b));
    GpuComputeBinds miss = b;
    miss.uniforms[0] = NULL;                       /* the uniform block not given */
    CHECK(!gpu_compute_binds_ok(&d, &miss));
    miss = b; miss.uniform_sizes[0] = 0;
    CHECK(!gpu_compute_binds_ok(&d, &miss));
    miss = b; miss.readwrite_textures = NULL;      /* the written texture not given */
    CHECK(!gpu_compute_binds_ok(&d, &miss));
    SDL_GPUTexture *none[1] = { NULL };
    miss = b; miss.readwrite_textures = none;      /* given, but NULL */
    CHECK(!gpu_compute_binds_ok(&d, &miss));
    SDL_GPUTextureSamplerBinding no_sampler = { tex, NULL };
    miss = b; miss.samplers = &no_sampler;
    CHECK(!gpu_compute_binds_ok(&d, &miss));
    /* Arrays the pipeline does not count are not looked at (NULL is fine). */
    GpuComputeDesc buffers = { .readonly_buffers = 1, .readwrite_buffers = 1, .threads_x = 64, .threads_y = 1, .threads_z = 1 };
    SDL_GPUBuffer *buf[1] = { (SDL_GPUBuffer *)&fake[3] };
    GpuComputeBinds bb = { .readonly_buffers = buf, .readwrite_buffers = buf };
    CHECK(gpu_compute_binds_ok(&buffers, &bb));
    bb.readonly_buffers = NULL;
    CHECK(!gpu_compute_binds_ok(&buffers, &bb));
}

/* Groups that cover a size, and the sizes a compute texture may have. */
static void test_sizes(void)
{
    CHECK(gpu_compute_groups(512, 16) == 32 && gpu_compute_groups(513, 16) == 33 && gpu_compute_groups(1, 64) == 1);
    CHECK(gpu_compute_groups(0, 16) == 0 && gpu_compute_groups(16, 0) == 0);
    CHECK(gpu_compute_groups(0xffffffffu, 1) == 0xffffffffu);   /* no overflow at the top */
    Uint32 gx = 9, gy = 9;
    gpu_compute_split_groups(0, &gx, &gy);
    CHECK(gx == 0 && gy == 0);
    gpu_compute_split_groups(100, &gx, &gy);
    CHECK(gx == 100 && gy == 1);
    gpu_compute_split_groups(GPU_COMPUTE_ROW_GROUPS, &gx, &gy);
    CHECK(gx == GPU_COMPUTE_ROW_GROUPS && gy == 1);
    gpu_compute_split_groups(GPU_COMPUTE_ROW_GROUPS * 3 + 1, &gx, &gy);   /* a short last row */
    CHECK(gx == GPU_COMPUTE_ROW_GROUPS && gy == 4);
    gpu_compute_split_groups(0xffffffffu, &gx, &gy);
    CHECK(gx == GPU_COMPUTE_ROW_GROUPS && gy == 131072);   /* no overflow; keeping y within a GPU's limit is the caller's */
    CHECK(gpu_compute_texture_size_ok(512, 512, 1, false) && gpu_compute_texture_size_ok(64, 64, 64, true));
    CHECK(!gpu_compute_texture_size_ok(512, 512, 2, false));    /* a 2D texture is one deep */
    CHECK(!gpu_compute_texture_size_ok(0, 512, 1, false) && !gpu_compute_texture_size_ok(64, 64, 0, true));
    CHECK(gpu_compute_texture_size_ok(GPU_COMPUTE_MAX_SIZE_3D, 1, 1, true));
    CHECK(!gpu_compute_texture_size_ok(GPU_COMPUTE_MAX_SIZE_3D + 1, 1, 1, true));
    CHECK(!gpu_compute_texture_size_ok(GPU_COMPUTE_MAX_SIZE_2D + 1, 1, 1, false));
}

/* With no device or no command buffer every call refuses, zeroes what it
 * fills in, and touches no GPU; the releases are safe on zeroed values. */
static void test_no_gpu(void)
{
    const GpuComputeDesc d = one_in_one_out();
    GpuCompute c;
    SDL_memset(&c, 0xab, sizeof c);   /* garbage first: the load must zero it */
    CHECK(!gpu_compute_load(&c, NULL, "lab_gray_scott.comp.spv", &d, "test") && c.pipeline == NULL);
    GpuComputeTexture t;
    SDL_memset(&t, 0xab, sizeof t);
    CHECK(!gpu_compute_texture_2d(&t, NULL, 64, 64, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, "test") && t.texture == NULL);
    CHECK(!gpu_compute_texture_3d(&t, NULL, 8, 8, 8, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, "test") && t.texture == NULL);
    CHECK(gpu_compute_buffer(NULL, 256, "test") == NULL);
    CHECK(!gpu_compute_dispatch(NULL, &c, NULL, 1, 1, 1));   /* no command buffer: quietly nothing */
    const Texture view = gpu_compute_texture_sprite(&t);
    CHECK(view.gpu_texture == NULL && view.width == 0);
    GpuComputeTexture volume = { .texture = (SDL_GPUTexture *)&c, .width = 8, .height = 8, .depth = 8, .volume = true };
    CHECK(gpu_compute_texture_sprite(&volume).gpu_texture == NULL);   /* a volume is no sprite */
    gpu_compute_release(&c, NULL);
    gpu_compute_texture_release(&t, NULL);
    CHECK(c.pipeline == NULL && t.texture == NULL);
}

/* Compute pipelines in the ledger: a kind of their own, counted by number,
 * named, and in the log line. */
static void test_ledger_kind(void)
{
    gpu_ledger_reset();
    int fake[3];
    CHECK(gpu_ledger_note_create(GPU_KIND_COMPUTE, "test.compute", 0, &fake[0]));
    CHECK(gpu_ledger_note_create(GPU_KIND_COMPUTE, "test.compute", 0, &fake[1]));
    CHECK(gpu_ledger_note_create(GPU_KIND_PIPELINE, "test.compute", 0, &fake[2]));
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    CHECK(t.live[GPU_KIND_COMPUTE] == 2 && t.live[GPU_KIND_PIPELINE] == 1 && t.bytes == 0);
    CHECK(!gpu_ledger_note_release(GPU_KIND_PIPELINE, &fake[0]));   /* a compute pipeline is not a graphics one */
    CHECK(SDL_strcmp(gpu_kind_name(GPU_KIND_COMPUTE), "compute pipeline") == 0);
    char line[GPU_LEDGER_LINE_LEN];
    gpu_ledger_format(line, sizeof line);
    CHECK(SDL_strstr(line, "1 pipelines, 2 compute,") != NULL);
    CHECK(gpu_ledger_note_release(GPU_KIND_COMPUTE, &fake[0]) && gpu_ledger_note_release(GPU_KIND_COMPUTE, &fake[1]));
    CHECK(gpu_ledger_note_release(GPU_KIND_PIPELINE, &fake[2]));
    gpu_ledger_totals(&t);
    CHECK(t.count == 0 && t.live[GPU_KIND_COMPUTE] == 0);
    gpu_ledger_reset();
}

int main(void)
{
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);   /* the refusals log; the test needs only its checks */
    printf("test_gpu_compute\n");
    test_desc();
    test_binds();
    test_sizes();
    test_no_gpu();
    test_ledger_kind();
    return test_finish();
}
