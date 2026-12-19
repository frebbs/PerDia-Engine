/* =============================================================================
 * render3d/depth3d_volume_compute.c: the volumes' compute work (see depth3d_volume.h)
 *
 * Two jobs, each frame, before the blended sub-pass's render pass begins
 * (depth3_blend_pass calls depth3_volume_compute once the opaque picture
 * has been resolved into the scene copy):
 *   - a MEDIUM's LIGHT TEXTURE (engine_volume3d_light.comp): what is left of
 *     the sun and of each lamp at every texel of a small 3D texture over the
 *     box, so the march reads its shadow instead of walking towards each
 *     light from every step;
 *   - a volume of SCALE 2 or 4 MARCHED SMALL (engine_volume3d_march.comp):
 *     one pixel in 2 x 2 or 4 x 4, into a picture and a depth texture the
 *     upsample then draws full size (depth3d_volume_gpu.c).
 * The compute shaders are made by the first frame that needs them; each
 * place of the frame's list (0 .. DEPTH3_MAX_VOLUMES - 1) keeps its own
 * textures, made when first needed and made again when their size
 * changes (a new light_side, a new picture size). All OWNED by the pass
 * (struct Depth3VolumePass) and released by depth3_volume_compute_shutdown.
 * What could not be made is logged once: a medium is then unshadowed by
 * itself, a volume marched at full size: never a hole in the picture.
 *
 * Memory: a light texture of 48^3 is 0.9 MB; a 4K picture at scale 2 is
 * 1920 x 1080 x (8 + 4) bytes, 25 MB, at scale 4 a quarter of that.
 * ============================================================================= */
#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_volume_internal.h"

#include "render/gpu_compute.h"

enum {
    LIGHT_THREADS = 4,   /* engine_volume3d_light.comp's local_size_x/y/z */
    MARCH_THREADS = 8,   /* engine_volume3d_march.comp's local_size_x/y */
};

/* The two compute shaders, made once. False (logged once): none of this work this run. */
static bool ensure_shaders(Depth3 *d)
{
    struct Depth3VolumePass *p = d->volume;
    if (p->compute_failed) return false;
    if (p->light_shader.pipeline != NULL && p->march_shader.pipeline != NULL) return true;
    /* The light: samples the volume, writes its light texture; blocks Scene and Volume. */
    const GpuComputeDesc light = { .samplers = 1, .readwrite_textures = 1, .uniform_buffers = 2,
                                   .threads_x = LIGHT_THREADS, .threads_y = LIGHT_THREADS, .threads_z = LIGHT_THREADS };
    /* The march: samples the scene copy, the volume, its light, the shadow maps; writes the picture and its depth. */
    const GpuComputeDesc march = { .samplers = 4, .readwrite_textures = 2, .uniform_buffers = 2,
                                   .threads_x = MARCH_THREADS, .threads_y = MARCH_THREADS, .threads_z = 1 };
    if (!gpu_compute_load(&p->light_shader, d->gpu, "engine_volume3d_light.comp.spv", &light, "volume.light") ||
        !gpu_compute_load(&p->march_shader, d->gpu, "engine_volume3d_march.comp.spv", &march, "volume.march")) {
        SDL_Log("depth3: the volumes' compute shaders could not be made: media unshadowed, every volume full size");
        gpu_compute_release(&p->light_shader, d->gpu);
        gpu_compute_release(&p->march_shader, d->gpu);
        p->compute_failed = true;
        return false;
    }
    return true;
}

/* '*t' as a 'w' x 'h' x 'depth' texture of 'format' (a volume when 'volume'), made again if its size differs. */
static bool ensure_texture(Depth3 *d, GpuComputeTexture *t, Uint32 w, Uint32 h, Uint32 depth, bool volume,
                           SDL_GPUTextureFormat format, const char *tag)
{
    if (t->texture != NULL && t->width == w && t->height == h && t->depth == depth) return true;
    gpu_compute_texture_release(t, d->gpu);   /* safe on a zeroed one */
    return volume ? gpu_compute_texture_3d(t, d->gpu, w, h, depth, format, tag)
                  : gpu_compute_texture_2d(t, d->gpu, w, h, format, tag);
}

/* Place i's light texture filled for this frame. */
static void fill_light(Depth3 *d, SDL_GPUCommandBuffer *cmd, Uint32 i, const Depth3VolumeUniforms *u,
                       const Depth3FragmentUniforms *fu)
{
    struct Depth3VolumePass *p = d->volume;
    const Uint32 side = depth3_volume_light_side(&p->list[i]);
    if (!ensure_texture(d, &p->light[i], side, side, side, true, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, "volume.light")) return;
    const SDL_GPUTextureSamplerBinding samplers[1] = { { .texture = p->list[i].texture, .sampler = p->linear } };
    SDL_GPUTexture *written[1] = { p->light[i].texture };
    const GpuComputeBinds binds = { .samplers = samplers, .readwrite_textures = written,
                                    .uniforms = { fu, u }, .uniform_sizes = { sizeof *fu, sizeof *u } };
    const Uint32 groups = gpu_compute_groups(side, LIGHT_THREADS);
    p->ready_light[i] = gpu_compute_dispatch(cmd, &p->light_shader, &binds, groups, groups, groups);
}

/* Place i marched small for this frame. */
static void march_small(Depth3 *d, SDL_GPUCommandBuffer *cmd, Uint32 i, const Depth3VolumeUniforms *u,
                        const Depth3FragmentUniforms *fu, SDL_GPUTexture *scene, SDL_GPUSampler *nearest)
{
    struct Depth3VolumePass *p = d->volume;
    const Uint32 gw = (Uint32)u->grid[2], gh = (Uint32)u->grid[3];
    if (!ensure_texture(d, &p->low[i], gw, gh, 1, false, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, "volume.low") ||
        !ensure_texture(d, &p->low_depth[i], gw, gh, 1, false, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, "volume.low_depth")) return;
    SDL_GPUTexture *light = p->ready_light[i] ? p->light[i].texture : p->list[i].texture;   /* not read without one */
    const SDL_GPUTextureSamplerBinding samplers[4] = {
        { .texture = scene, .sampler = nearest },
        { .texture = p->list[i].texture, .sampler = p->linear },
        { .texture = light, .sampler = p->linear },
        { .texture = d->shadow_map, .sampler = d->shadow_sampler },
    };
    SDL_GPUTexture *written[2] = { p->low[i].texture, p->low_depth[i].texture };
    const GpuComputeBinds binds = { .samplers = samplers, .readwrite_textures = written,
                                    .uniforms = { fu, u }, .uniform_sizes = { sizeof *fu, sizeof *u } };
    p->ready_low[i] = gpu_compute_dispatch(cmd, &p->march_shader, &binds, gpu_compute_groups(gw, MARCH_THREADS),
                                           gpu_compute_groups(gh, MARCH_THREADS), 1);
}

void depth3_volume_compute(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu, SDL_GPUTexture *scene, SDL_GPUSampler *nearest)
{
    struct Depth3VolumePass *p = d->volume;
    if (p == NULL) return;
    SDL_memset(p->ready_light, 0, sizeof p->ready_light);   /* nothing made yet this frame */
    SDL_memset(p->ready_low, 0, sizeof p->ready_low);
    if (p->pipeline == NULL || cmd == NULL || d->volume_count == 0 || d->shadow_map == NULL) return;
    bool any = false;
    for (Uint32 i = 0; i < d->volume_count; i++) {
        const Depth3Volume *v = &p->list[i];
        if (v->texture != NULL && v->surface <= 0.0f && (v->kind == DEPTH3_VOLUME_MEDIUM || depth3_volume_scale(v) > 1)) any = true;
    }
    if (!any || !ensure_shaders(d)) return;
    for (Uint32 i = 0; i < d->volume_count; i++) {
        const Depth3Volume *v = &p->list[i];
        if (v->texture == NULL || v->surface > 0.0f) continue;   /* a surface is marched at full size, unlit by this */
        Depth3VolumeUniforms u;
        depth3_volume_block(d, i, vu, fu, &u);
        if (v->kind == DEPTH3_VOLUME_MEDIUM && u.lighting[0] + u.lighting[3] > 0.0f) {
            fill_light(d, cmd, i, &u, fu);
            u.sun_way[3] = p->ready_light[i] ? 1.0f : 0.0f;
        }
        if (depth3_volume_scale(v) > 1) march_small(d, cmd, i, &u, fu, scene, nearest);
    }
}

void depth3_volume_compute_shutdown(Depth3 *d)
{
    struct Depth3VolumePass *p = d->volume;
    if (p == NULL || d->gpu == NULL) return;
    gpu_compute_release(&p->light_shader, d->gpu);   /* each safe on a zeroed one */
    gpu_compute_release(&p->march_shader, d->gpu);
    for (int i = 0; i < DEPTH3_MAX_VOLUMES; i++) {
        gpu_compute_texture_release(&p->light[i], d->gpu);
        gpu_compute_texture_release(&p->low[i], d->gpu);
        gpu_compute_texture_release(&p->low_depth[i], d->gpu);
    }
}
