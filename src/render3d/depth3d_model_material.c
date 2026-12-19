/* =============================================================================
 * render3d/depth3d_model_material.c: the textured models' materials (see
 * depth3d_model.h)
 *
 * A material's pictures go to textures once, each with every mipmap (the
 * GPU makes them: SDL_GenerateMipmapsForGPUTexture), on a command buffer of
 * the call's own. A picture the game did not give is not made: the pass
 * keeps two one-texel STAND-INS (a flat finish whose roughness and
 * metalness are 1, so the material's numbers alone count; a light picture
 * of glow 1 and no occlusion, so the glow number alone counts, 0 as made),
 * shared by every material, bound in its place. So a material of a colour
 * picture alone costs one texture.
 *
 * THE SAMPLERS: one for each way the pictures may go on past their edges,
 * across and down (Depth3Wrap: clamped, repeated, mirrored; nine), all
 * filtered between texels and mipmaps (trilinear) and anisotropic (8:
 * sharp on a surface seen at a slant); made with the pass's model objects.
 * A glTF file's own filters are not followed (render3d/depth3d_gltf.h).
 *
 * THE NUMBERS each draw is given (depth3_material_uniforms) are the
 * material's, held to their ranges here, on the CPU, once a copy: the
 * shader trusts them.
 * ============================================================================= */
#include "render3d/depth3d_model_internal.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

/* The stand-ins' texels: no lean, rough 1 and metal 1 (times the numbers); glow 1 (times the number), no occlusion. */
static const Uint8 FLAT_FINISH[4] = { 128, 128, 255, 255 };
static const Uint8 PLAIN_LIGHT[4] = { 255, 255, 255, 255 };

/* ---- Pure arithmetic --------------------------------------------------------- */

/* 'v' held to lo..hi; a NaN (which fails every comparison) becomes 'fallback'. */
static float held(float v, float lo, float hi, float fallback)
{
    if (!(v >= lo)) return v != v ? fallback : lo;   /* v != v: only a NaN */
    return v > hi ? hi : v;
}

void depth3_material_uniforms(const Depth3Material *mat, float glow, Depth3ModelMaterialUniforms *out)
{
    const float g = held(glow, 0.0f, 65504.0f, 1.0f);   /* the copy's own: at most a half float's largest */
    for (int k = 0; k < 4; k++) out->base[k] = held(mat->base[k], 0.0f, 64.0f, 1.0f);
    out->finish[0] = held(mat->metallic, 0.0f, 1.0f, 0.0f);
    out->finish[1] = held(mat->roughness, 0.0f, 1.0f, 1.0f);
    out->finish[2] = held(mat->relief, 0.0f, 8.0f, 1.0f);
    out->finish[3] = held(mat->occlusion, 0.0f, 1.0f, 1.0f);
    for (int k = 0; k < 3; k++) out->glow[k] = held(mat->glow[k], 0.0f, 65504.0f, 0.0f) * g;
    out->glow[3] = held(mat->cutoff, 0.0f, 1.0f, 0.5f);
    const Depth3Alpha a = mat->alpha == DEPTH3_ALPHA_MASK || mat->alpha == DEPTH3_ALPHA_BLEND ? mat->alpha : DEPTH3_ALPHA_OPAQUE;
    out->mode[0] = (float)a;   /* engine_pbr3d.glsl's PBR3_ALPHA_: the same numbers */
    out->mode[1] = mat->double_sided ? 1.0f : 0.0f;
    out->mode[2] = out->mode[3] = 0.0f;
}

bool depth3_material_cuts(const Depth3Material *mat)
{
    return mat->alpha == DEPTH3_ALPHA_MASK || mat->alpha == DEPTH3_ALPHA_BLEND;
}

/* ---- The pass's samplers and stand-ins ----------------------------------------- */

static SDL_GPUSamplerAddressMode address_mode(int wrap)
{
    return wrap == DEPTH3_WRAP_REPEAT ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT
         : wrap == DEPTH3_WRAP_MIRROR ? SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
}

/* A texture of 'size' a side with every mipmap level down to one texel. */
static SDL_GPUTexture *make_picture(SDL_GPUDevice *gpu, Uint32 size, const char *tag)
{
    Uint32 levels = 1;
    for (Uint32 s = size; s > 1u; s >>= 1) levels++;
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,   /* the bytes as numbers 0..1: no colour space (the header says why) */
        /* Making the mipmaps renders into the texture: a COLOR_TARGET too. */
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = size, .height = size, .layer_count_or_depth = 1, .num_levels = levels,
    };
    return gpu_create_texture(gpu, &info, tag);
}

/* The pictures to copy: up to three, each its texture and its bytes ('size' a side). */
typedef struct Upload {
    SDL_GPUTexture *texture[3];
    const Uint8    *bytes[3];
    Uint32          size[3];
    int             count;
} Upload;

/* Copies each of 'up''s pictures into its texture and makes its mipmaps, on
 * a command buffer of its own submitted now. 'cycle': the textures may
 * still be read by a frame on the GPU. False (logged) if the GPU refused. */
static bool upload(SDL_GPUDevice *gpu, const Upload *up, bool cycle)
{
    Uint32 total = 0, at[3] = { 0, 0, 0 };
    for (int i = 0; i < up->count; i++) {
        at[i] = total;
        total += up->size[i] * up->size[i] * 4u;
    }
    if (total == 0u) return true;
    const SDL_GPUTransferBufferCreateInfo tb_info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = total };
    SDL_GPUTransferBuffer *tb = gpu_create_transfer(gpu, &tb_info, "model.upload");
    Uint8 *mapped = tb != NULL ? SDL_MapGPUTransferBuffer(gpu, tb, false) : NULL;
    SDL_GPUCommandBuffer *cmd = mapped != NULL ? SDL_AcquireGPUCommandBuffer(gpu) : NULL;
    if (mapped != NULL) {
        for (int i = 0; i < up->count; i++) SDL_memcpy(mapped + at[i], up->bytes[i], (size_t)up->size[i] * up->size[i] * 4u);
        SDL_UnmapGPUTransferBuffer(gpu, tb);
    }
    bool sent = false;
    if (cmd != NULL) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        for (int i = 0; i < up->count; i++) {
            const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = at[i] };
            const SDL_GPUTextureRegion dst = { .texture = up->texture[i], .w = up->size[i], .h = up->size[i], .d = 1 };
            SDL_UploadToGPUTexture(copy, &src, &dst, cycle);
        }
        SDL_EndGPUCopyPass(copy);
        for (int i = 0; i < up->count; i++) {
            if (up->size[i] > 1u) SDL_GenerateMipmapsForGPUTexture(cmd, up->texture[i]);
        }
        sent = SDL_SubmitGPUCommandBuffer(cmd);
    }
    /* Released at once: SDL keeps it until the GPU has finished the copy. */
    if (tb != NULL) gpu_release_transfer(gpu, tb);
    if (!sent) SDL_Log("depth3: a material's pictures could not go to the GPU: %s", SDL_GetError());
    return sent;
}

bool depth3_model_material_enable(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    for (int u = 0; u < DEPTH3_WRAPS; u++) {
        for (int v = 0; v < DEPTH3_WRAPS; v++) {
            const SDL_GPUSamplerCreateInfo info = {
                .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
                .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
                .address_mode_u = address_mode(u), .address_mode_v = address_mode(v),
                .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                .max_lod = 1000.0f,
                .enable_anisotropy = true, .max_anisotropy = 8.0f,   /* sharp on a surface seen at a slant */
            };
            p->samplers[u][v] = gpu_create_sampler(d->gpu, &info, "model.sampler");
            if (p->samplers[u][v] == NULL) return false;
        }
    }
    p->flat_finish = make_picture(d->gpu, 1, "model.flat_finish");
    p->plain_light = make_picture(d->gpu, 1, "model.plain_light");
    if (p->flat_finish == NULL || p->plain_light == NULL) return false;
    const Upload up = { { p->flat_finish, p->plain_light, NULL }, { FLAT_FINISH, PLAIN_LIGHT, NULL }, { 1, 1, 0 }, 2 };
    return upload(d->gpu, &up, false);
}

void depth3_model_material_shutdown(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->gpu == NULL) return;
    for (int u = 0; u < DEPTH3_WRAPS; u++) {
        for (int v = 0; v < DEPTH3_WRAPS; v++) {
            if (p->samplers[u][v] != NULL) gpu_release_sampler(d->gpu, p->samplers[u][v]);
            p->samplers[u][v] = NULL;
        }
    }
    if (p->flat_finish != NULL) gpu_release_texture(d->gpu, p->flat_finish);
    if (p->plain_light != NULL) gpu_release_texture(d->gpu, p->plain_light);
    p->flat_finish = p->plain_light = NULL;
}

void depth3_material_bind(const Depth3 *d, SDL_GPURenderPass *pass, const Depth3Material *mat, Uint32 first, bool colour_only)
{
    const struct Depth3ModelPass *p = d->model;
    const int u = mat->wrap_u >= 0 && mat->wrap_u < DEPTH3_WRAPS ? (int)mat->wrap_u : 0;
    const int v = mat->wrap_v >= 0 && mat->wrap_v < DEPTH3_WRAPS ? (int)mat->wrap_v : 0;
    SDL_GPUSampler *sampler = p->samplers[u][v];
    const SDL_GPUTextureSamplerBinding pictures[3] = {
        { .texture = mat->colour, .sampler = sampler },
        { .texture = mat->finish != NULL ? mat->finish : p->flat_finish, .sampler = sampler },
        { .texture = mat->light != NULL ? mat->light : p->plain_light, .sampler = sampler },
    };
    SDL_BindGPUFragmentSamplers(pass, first, pictures, colour_only ? 1u : 3u);
}

/* ---- Materials --------------------------------------------------------------------- */

static bool size_ok(Uint32 size)
{
    /* A power of two has one bit set: size & (size - 1) clears the lowest set bit, leaving 0. */
    return size >= DEPTH3_MATERIAL_MIN_SIZE && size <= DEPTH3_MATERIAL_MAX_SIZE && (size & (size - 1u)) == 0u;
}

/* The numbers a material is made with (the header's "as made"), from which pictures it was given. */
static void numbers_as_made(Depth3Material *mat, const Depth3ModelPictures *px)
{
    for (int k = 0; k < 4; k++) mat->base[k] = 1.0f;
    mat->metallic = px->finish != NULL ? 1.0f : 0.0f;   /* a picture given: its numbers as they are */
    mat->roughness = 1.0f;   /* with a finish picture: its numbers as they are; without: matt, as a model drew before */
    mat->relief = 1.0f;
    mat->occlusion = 1.0f;
    for (int k = 0; k < 3; k++) mat->glow[k] = px->light != NULL ? 1.0f : 0.0f;
    mat->alpha = DEPTH3_ALPHA_OPAQUE;
    mat->cutoff = 0.5f;
    mat->double_sided = false;
    mat->wrap_u = mat->wrap_v = DEPTH3_WRAP_CLAMP;
}

/* The pictures of 'px' that are given into 'up', each with its texture in
 * 'mat' (made here where the material has none yet). False when a texture
 * could not be made. */
static bool gather(Depth3Material *mat, const Depth3ModelPictures *px, Upload *up)
{
    SDL_GPUTexture **slot[3] = { &mat->colour, &mat->finish, &mat->light };
    const Uint8 *bytes[3] = { px->colour, px->finish, px->light };
    static const char *const TAGS[3] = { "model.colour", "model.finish", "model.light" };
    up->count = 0;
    for (int i = 0; i < 3; i++) {
        if (bytes[i] == NULL) continue;
        if (*slot[i] == NULL) *slot[i] = make_picture(mat->gpu, mat->size, TAGS[i]);
        if (*slot[i] == NULL) return false;
        up->texture[up->count] = *slot[i];
        up->bytes[up->count] = bytes[i];
        up->size[up->count] = mat->size;
        up->count++;
    }
    return true;
}

bool depth3_material_init(Depth3Material *mat, Depth3 *d, const Depth3ModelPictures *px)
{
    SDL_memset(mat, 0, sizeof *mat);
    if (d == NULL || px == NULL || px->colour == NULL || !size_ok(px->size)) {
        SDL_Log("depth3: a material needs a colour picture, a power of two from %d to %d texels a side",
                DEPTH3_MATERIAL_MIN_SIZE, DEPTH3_MATERIAL_MAX_SIZE);
        return false;
    }
    mat->size = px->size;
    numbers_as_made(mat, px);
    if (d->collecting || d->gpu == NULL) return true;   /* headless: its numbers only */
    if (!depth3_model_enable(d)) {
        SDL_memset(mat, 0, sizeof *mat);
        return false;
    }
    mat->gpu = d->gpu;
    Upload up;
    if (!gather(mat, px, &up) || !upload(d->gpu, &up, false)) {
        SDL_Log("depth3: a material of %u texels a side could not be made: %s", (unsigned)px->size, SDL_GetError());
        depth3_material_release(mat);
        return false;
    }
    return true;
}

bool depth3_material_refill(Depth3Material *mat, Depth3 *d, const Depth3ModelPictures *px)
{
    if (mat == NULL || d == NULL || px == NULL || mat->size == 0 || px->size != mat->size) {
        SDL_Log("depth3: a material's refill needs pictures of its own size");
        return false;
    }
    if (mat->gpu == NULL) return true;   /* headless: nothing to paint */
    if (mat->gpu != d->gpu) {
        SDL_Log("depth3: a material is refilled through the pass it was made on");
        return false;
    }
    Upload up;
    /* Cycled: a frame still on the GPU may be reading the old pictures (a new texture needs no cycling, and is not
     * read by any frame yet either way). */
    return gather(mat, px, &up) && upload(d->gpu, &up, true);
}

void depth3_material_release(Depth3Material *mat)
{
    if (mat->gpu != NULL) {
        if (mat->colour != NULL) gpu_release_texture(mat->gpu, mat->colour);
        if (mat->finish != NULL) gpu_release_texture(mat->gpu, mat->finish);
        if (mat->light != NULL) gpu_release_texture(mat->gpu, mat->light);
    }
    SDL_memset(mat, 0, sizeof *mat);
}
