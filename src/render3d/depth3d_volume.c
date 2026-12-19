/* =============================================================================
 * render3d/depth3d_volume.c: the volumes' CPU side (see depth3d_volume.h)
 *
 * The frame's list of volumes (copies, in the order they were added), the
 * volume textures (made, filled, released), and the pure pieces the tests
 * check: the ray's way through a box (the shader does the same sums), the
 * uniform block's packing, the order (far to near), a float as a half
 * float, and the upload's arithmetic. No drawing here:
 * depth3d_volume_gpu.c draws what this file keeps, and a collecting Depth3
 * (depth3_begin_collect) keeps the list all the same, so a game's drawing
 * can be checked headless.
 *
 * The list is allocated ONCE, by the first volume a pass is given (a game
 * with no volume never pays for it), and freed by depth3_shutdown.
 * ============================================================================= */
#include "render3d/depth3d_volume.h"
#include "render3d/depth3d_volume_internal.h"

#include "core/sort.h"            /* sort_array: sorted every frame without allocating */
#include "render/gpu_ledger.h"    /* gpu_create_texture / gpu_release_texture: every GPU object counted */
#include "render/gpu_staging.h"   /* the pass's kept transfer buffer, GPU_STAGING_KEEP_MAX */

/* ---- The list ------------------------------------------------------------------ */

void depth3_volume_begin_frame(Depth3 *d)
{
    d->volume_count = 0;
    d->volume_dropped = 0;
}

bool depth3_volume(Depth3 *d, const Depth3Volume *v)
{
    if (!d->in_frame) {
        d->volume_dropped++;
        return false;
    }
    /* A box with no size (or a NaN in it: every comparison with NaN is
     * false) has nothing inside to see: not an error, not counted. */
    if (!(v->half.x > 0.0f && v->half.y > 0.0f && v->half.z > 0.0f)) return false;
    if (d->volume == NULL) {
        /* The first volume of the pass: the list, once (SDL_calloc: zeroed,
         * so the GPU objects in it start as NULL). */
        d->volume = SDL_calloc(1, sizeof *d->volume);
        if (d->volume == NULL) {
            d->volume_dropped++;
            return false;
        }
    }
    if (d->volume_count >= DEPTH3_MAX_VOLUMES) {
        d->volume_dropped++;
        return false;
    }
    d->volume->list[d->volume_count++] = *v;   /* a copy: the caller's may go (its texture is borrowed) */
    return true;
}

const Depth3Volume *depth3_volumes(const Depth3 *d)
{
    return d->volume != NULL && d->volume_count > 0 ? d->volume->list : NULL;
}

/* ---- Pure: the block and the box ----------------------------------------------- */

static void set4(float row[4], Vec3 xyz, float w)
{
    row[0] = xyz.x; row[1] = xyz.y; row[2] = xyz.z; row[3] = w;
}

/* The rows of a block about the kind, the ramp and a medium's light. */
static void pack_light(const Depth3Volume *v, Depth3VolumeUniforms *out)
{
    const bool medium = v->kind == DEPTH3_VOLUME_MEDIUM;
    const int stops = v->ramp.count >= 2 ? SDL_min(v->ramp.count, DEPTH3_VOLUME_RAMP_STOPS) : 0;
    out->kind[0] = medium ? 1.0f : 0.0f;
    out->kind[1] = (float)stops;
    out->kind[2] = SDL_isinf(v->phase_g) || SDL_isnan(v->phase_g) ? 0.0f : SDL_clamp(v->phase_g, -0.95f, 0.95f);
    out->kind[3] = (float)depth3_volume_scale(v);
    for (int i = 0; i < stops; i++) {
        out->ramp_at[i / 4][i % 4] = v->ramp.at[i];
        const Color c = v->ramp.color[i];
        out->ramp_color[i][0] = c.r; out->ramp_color[i][1] = c.g; out->ramp_color[i][2] = c.b; out->ramp_color[i][3] = c.a;
    }
    if (!medium) return;   /* a glow is its own light: the rest stays 0 */
    out->lighting[0] = SDL_max(v->sun, 0.0f);
    out->lighting[1] = SDL_max(v->ambient, 0.0f);
    out->lighting[2] = v->no_shafts ? 0.0f : 1.0f;
    int lamps = 0;
    for (int i = 0; i < DEPTH3_VOLUME_MAX_LAMPS; i++) {
        const Depth3VolumeLamp *l = &v->lamps[i];   /* a pointer into the caller's copy: no copy made */
        if (!(l->color.r > 0.0f || l->color.g > 0.0f || l->color.b > 0.0f)) continue;   /* no light: no lamp */
        set4(out->lamp_at[lamps], l->at, l->radius > 0.0f ? l->radius : 0.05f);
        out->lamp_color[lamps][0] = SDL_max(l->color.r, 0.0f);
        out->lamp_color[lamps][1] = SDL_max(l->color.g, 0.0f);
        out->lamp_color[lamps][2] = SDL_max(l->color.b, 0.0f);
        lamps++;
    }
    out->lighting[3] = (float)lamps;   /* the lit lamps first: the light texture's g, b, a in that order */
}

void depth3_volume_pack(const Depth3Volume *v, Depth3VolumeUniforms *out)
{
    SDL_memset(out, 0, sizeof *out);   /* sizeof *out: the struct's size, not the pointer's */
    /* A NaN half fails '> 0' and becomes the floor too: the shader never divides by it. */
    const float hx = v->half.x > 1e-6f ? v->half.x : 1e-6f;
    const float hy = v->half.y > 1e-6f ? v->half.y : 1e-6f;
    const float hz = v->half.z > 1e-6f ? v->half.z : 1e-6f;
    const int steps = v->steps <= 0 ? DEPTH3_VOLUME_STEPS_DEFAULT
                                    : SDL_clamp(v->steps, DEPTH3_VOLUME_STEPS_MIN, DEPTH3_VOLUME_STEPS_MAX);
    /* The longest way through the box is its diagonal: 'steps' steps cover it. */
    const float chord = 2.0f * SDL_sqrtf(hx * hx + hy * hy + hz * hz);
    set4(out->centre, v->centre, 0.0f);
    set4(out->axis_x, vec3_normalise(v->axes.right, vec3(1.0f, 0.0f, 0.0f)), hx);
    set4(out->axis_y, vec3_normalise(v->axes.up, vec3(0.0f, 1.0f, 0.0f)), hy);
    set4(out->axis_z, vec3_normalise(v->axes.forward, vec3(0.0f, 0.0f, 1.0f)), hz);
    out->march[0] = SDL_max(v->brightness, 0.0f);
    out->march[1] = SDL_max(v->density, 0.0f);
    out->march[2] = chord / (float)steps;
    out->march[3] = (float)(steps + 1);   /* one more: the jittered start can leave a part step at the end */
    /* A surface: its level above 0 (a NaN fails '> 0': a haze), its shine and gloss within 0..1. */
    out->surface[0] = v->surface > 0.0f ? v->surface : 0.0f;
    out->surface[1] = SDL_clamp(v->surface_shine, 0.0f, 1.0f);
    out->surface[2] = SDL_clamp(v->surface_gloss, 0.0f, 1.0f);
    pack_light(v, out);
}

int depth3_volume_scale(const Depth3Volume *v)
{
    if (v->surface > 0.0f) return 1;   /* a surface is always marched at full size */
    return v->scale >= 4 ? 4 : v->scale >= 2 ? 2 : 1;
}

Uint32 depth3_volume_light_side(const Depth3Volume *v)
{
    const int side = v->light_side <= 0 ? DEPTH3_VOLUME_LIGHT_SIDE_DEFAULT
                                        : SDL_clamp(v->light_side, 4, DEPTH3_VOLUME_LIGHT_SIDE_MAX);
    return (Uint32)side;
}

void depth3_volume_grid(Uint32 w, Uint32 h, int scale, Uint32 *gw, Uint32 *gh)
{
    const Uint32 s = scale >= 4 ? 4u : scale >= 2 ? 2u : 1u;
    *gw = SDL_max((w + s - 1) / s, 1u);   /* rounded up: the last column of pixels has its marched one too */
    *gh = SDL_max((h + s - 1) / s, 1u);
}

void depth3_volume_pack_frame(Depth3VolumeUniforms *u, const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu,
                              const Basis3 *camera, float fov_x, float near, Uint32 w, Uint32 h)
{
    /* The way to the sun, made length 1 (the scene's may be any length; a zero one: straight up). */
    const Vec3 sun = vec3_normalise(vec3(fu->sun_dir[0], fu->sun_dir[1], fu->sun_dir[2]), vec3(0.0f, 1.0f, 0.0f));
    set4(u->sun_way, sun, u->sun_way[3]);
    /* A pixel's ray is forward + x right / sx + y up / sy, x and y from -1 to 1 across the picture
     * (depth3_view_projection's sx, sy): its part along forward is 1, so a point 'ahead' in front of
     * the eye is the ray times 'ahead', and the depth near / ahead gives it back. */
    const float sx = 1.0f / SDL_tanf(SDL_clamp(fov_x, 1e-3f, 3.1f) * 0.5f);
    const float sy = sx * ((float)SDL_max(w, 1u) / (float)SDL_max(h, 1u));
    set4(u->cam_right, vec3_scale(camera->right, 1.0f / sx), near);
    set4(u->cam_up, vec3_scale(camera->up, 1.0f / sy), 0.0f);
    set4(u->cam_forward, camera->forward, 0.0f);
    Uint32 gw = 0, gh = 0;
    depth3_volume_grid(w, h, (int)u->kind[3], &gw, &gh);
    u->grid[0] = (float)w;
    u->grid[1] = (float)h;
    u->grid[2] = (float)gw;
    u->grid[3] = (float)gh;
    SDL_memcpy(u->shadow_matrix, vu->sun_matrix, sizeof u->shadow_matrix);   /* both blocks hold DEPTH3_SHADOW_CASCADES mat4s */
}

bool depth3_volume_hit(const Depth3Volume *v, Vec3 eye, Vec3 dir, float *t0, float *t1)
{
    *t0 = *t1 = 0.0f;
    if (!(vec3_dot(dir, dir) > 0.0f)) return false;
    Depth3VolumeUniforms u;
    depth3_volume_pack(v, &u);
    const float *axes[3] = { u.axis_x, u.axis_y, u.axis_z };   /* pointers to the rows, not copies */
    const Vec3 rel = vec3_sub(eye, v->centre);
    float lo = -1e30f, hi = 1e30f;   /* "for ever", either way */
    /* THE SLAB TEST. In the box's own units (each axis divided by its half
     * size) the box is the cube -1..1 on all three axes. Along each axis
     * the ray is between the cube's two faces for one stretch of t; the
     * ray is in the box where the three stretches overlap. */
    for (int k = 0; k < 3; k++) {
        const Vec3 a = vec3(axes[k][0], axes[k][1], axes[k][2]);
        const float o = vec3_dot(rel, a) / axes[k][3];   /* where the eye is, -1..1 inside */
        const float s = vec3_dot(dir, a) / axes[k][3];   /* how fast the ray moves along this axis */
        if (SDL_fabsf(s) < 1e-12f) {
            if (SDL_fabsf(o) > 1.0f) return false;      /* running beside the box, outside it */
            continue;                                    /* inside this slab all the way */
        }
        float near_t = (-1.0f - o) / s, far_t = (1.0f - o) / s;
        if (near_t > far_t) {
            const float swap = near_t;
            near_t = far_t;
            far_t = swap;
        }
        lo = SDL_max(lo, near_t);
        hi = SDL_min(hi, far_t);
    }
    if (!(hi > 0.0f) || lo > hi) return false;   /* behind the eye, or the stretches do not overlap */
    *t0 = SDL_max(lo, 0.0f);                     /* an eye inside starts where it is */
    *t1 = hi;
    return true;
}

/* ---- Pure: the order --------------------------------------------------------------- */

/* Far before near; the same distance: the one added first (qsort's compare). */
static int compare_keys(const void *pa, const void *pb)
{
    const Depth3BlendKey *a = pa, *b = pb;
    if (a->distance2 != b->distance2) return a->distance2 > b->distance2 ? -1 : 1;
    return a->index < b->index ? -1 : a->index > b->index ? 1 : 0;
}

void depth3_volume_order(const Depth3 *d, Vec3 eye, Depth3BlendKey *keys)
{
    const Depth3Volume *list = depth3_volumes(d);
    if (list == NULL) return;
    for (Uint32 i = 0; i < d->volume_count; i++) {
        const Vec3 to = vec3_sub(list[i].centre, eye);
        keys[i] = (Depth3BlendKey){ .distance2 = vec3_dot(to, to), .index = i };
    }
    sort_array(keys, d->volume_count, sizeof *keys, compare_keys);
}

/* ---- Pure: half floats and the upload's arithmetic ---------------------------------- */

Uint16 depth3_volume_half(float f)
{
    if (f != f) return 0;                        /* NaN: the only value not equal to itself */
    f = SDL_clamp(f, -65504.0f, 65504.0f);       /* the largest half: no infinity in a volume */
    /* A FLOAT'S BITS: 1 sign, 8 exponent (biased by 127), 23 mantissa. A
     * half has 1, 5 (biased by 15) and 10. memcpy reads the bits without
     * breaking C's rule against reading a float through a Uint32 pointer. */
    Uint32 bits;
    SDL_memcpy(&bits, &f, sizeof bits);
    const Uint16 sign = (Uint16)((bits >> 16) & 0x8000u);
    bits &= 0x7FFFFFFFu;
    if (bits < 0x38800000u) {
        /* Below 2^-14, the smallest normal half: a SUBNORMAL half, a whole
         * number of 2^-24. Rounded to the nearest (1024 is the smallest
         * normal half, and its bit pattern is that number too). */
        return (Uint16)(sign | (Uint16)SDL_roundf(SDL_fabsf(f) * 16777216.0f));
    }
    const Uint32 exponent = (bits >> 23) - 127u + 15u;
    const Uint32 mantissa = bits & 0x7FFFFFu;
    Uint32 h = (exponent << 10) | (mantissa >> 13);
    /* The 13 bits dropped: round to the nearest, a tie to the even one. A
     * carry out of the mantissa steps the exponent up: still right. */
    const Uint32 rest = mantissa & 0x1FFFu;
    if (rest > 0x1000u || (rest == 0x1000u && (h & 1u) != 0u)) h++;
    return (Uint16)(sign | h);
}

Uint64 depth3_volume_bytes(Uint32 w, Uint32 h, Uint32 depth)
{
    return (Uint64)w * (Uint64)h * (Uint64)depth * (Uint64)DEPTH3_VOLUME_TEXEL_BYTES;   /* widened before multiplying */
}

Uint32 depth3_volume_slab(Uint32 w, Uint32 h, Uint32 depth)
{
    if (w == 0 || h == 0 || depth == 0) return 0;
    const Uint64 slice = depth3_volume_bytes(w, h, 1);
    const Uint64 fit = (Uint64)GPU_STAGING_KEEP_MAX / slice;   /* 0 when one slice is bigger: then one a slab */
    return (Uint32)SDL_clamp(fit, (Uint64)1, (Uint64)depth);
}

/* ---- The textures ----------------------------------------------------------------- */

static bool side_ok(Uint32 n)
{
    return n >= 1 && n <= DEPTH3_VOLUME_MAX_SIDE;
}

SDL_GPUTexture *depth3_volume_texture_create(Depth3 *d, Uint32 w, Uint32 h, Uint32 depth)
{
    if (d == NULL || d->gpu == NULL || d->collecting) {
        SDL_Log("depth3: a volume texture needs a pass with a GPU");
        return NULL;
    }
    if (!side_ok(w) || !side_ok(h) || !side_ok(depth)) {
        SDL_Log("depth3: a volume texture of %u x %u x %u texels: each side 1 to %d", (unsigned)w, (unsigned)h,
                (unsigned)depth, DEPTH3_VOLUME_MAX_SIDE);
        return NULL;
    }
    /* Read by the volume shader; written by a compute shader where the GPU
     * can (most can: four half floats is a format every desktop GPU stores). */
    SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
    if (!SDL_GPUTextureSupportsFormat(d->gpu, DEPTH3_VOLUME_FORMAT, SDL_GPU_TEXTURETYPE_3D, usage)) {
        SDL_Log("depth3: this GPU cannot write volume textures from a compute shader; made for reading only");
        usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    }
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_3D, .format = DEPTH3_VOLUME_FORMAT, .usage = usage,
        .width = w, .height = h, .layer_count_or_depth = depth, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    SDL_GPUTexture *t = gpu_create_texture(d->gpu, &info, "volume.texture");
    if (t == NULL) SDL_Log("depth3: a volume texture could not be made: %s", SDL_GetError());
    return t;
}

void depth3_volume_texture_release(Depth3 *d, SDL_GPUTexture *texture)
{
    if (d != NULL && d->gpu != NULL && texture != NULL) gpu_release_texture(d->gpu, texture);
}

/* One slab: slices z0 .. z0 + n - 1 converted into the kept transfer buffer
 * and copied into the texture on a command buffer of its own. */
static bool upload_slab(Depth3 *d, SDL_GPUTexture *texture, Uint32 w, Uint32 h, Uint32 z0, Uint32 n, const float *rgba)
{
    const Uint32 bytes = (Uint32)depth3_volume_bytes(w, h, n);   /* one slab fits 32 bits: at most 2048 x 2048 x 8 */
    SDL_GPUTransferBuffer *tb = NULL;
    Uint16 *dst = gpu_staging_begin(&d->staging, bytes, &tb);
    if (dst == NULL) return false;
    const size_t count = (size_t)bytes / sizeof(Uint16);                  /* halves in the slab */
    const float *src = rgba + (size_t)4 * (size_t)w * (size_t)h * (size_t)z0;   /* pointer arithmetic: in floats */
    for (size_t i = 0; i < count; i++) dst[i] = depth3_volume_half(src[i]);
    gpu_staging_unmap(&d->staging, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(d->gpu);
    if (cmd == NULL) {
        SDL_Log("depth3: no command buffer for a volume upload: %s", SDL_GetError());
        gpu_staging_end(&d->staging, tb);
        return false;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTextureTransferInfo from = { .transfer_buffer = tb, .offset = 0, .pixels_per_row = w, .rows_per_layer = h };
    const SDL_GPUTextureRegion to = { .texture = texture, .x = 0, .y = 0, .z = z0, .w = w, .h = h, .d = n };
    /* cycle false: the slabs before this one must stay in the texture. */
    SDL_UploadToGPUTexture(copy, &from, &to, false);
    SDL_EndGPUCopyPass(copy);
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    if (!ok) SDL_Log("depth3: a volume upload's submit failed: %s", SDL_GetError());
    gpu_staging_end(&d->staging, tb);
    return ok;
}

bool depth3_volume_upload(Depth3 *d, SDL_GPUTexture *texture, Uint32 w, Uint32 h, Uint32 depth, const float *rgba)
{
    if (d == NULL || d->gpu == NULL || d->collecting || texture == NULL || rgba == NULL) {
        SDL_Log("depth3: a volume upload needs a pass with a GPU, a texture and its texels");
        return false;
    }
    if (!side_ok(w) || !side_ok(h) || !side_ok(depth)) {
        SDL_Log("depth3: a volume upload of %u x %u x %u texels: each side 1 to %d", (unsigned)w, (unsigned)h,
                (unsigned)depth, DEPTH3_VOLUME_MAX_SIDE);
        return false;
    }
    const Uint32 slab = depth3_volume_slab(w, h, depth);
    for (Uint32 z0 = 0; z0 < depth; z0 += slab) {
        if (!upload_slab(d, texture, w, h, z0, SDL_min(slab, depth - z0), rgba)) return false;
    }
    return true;
}
