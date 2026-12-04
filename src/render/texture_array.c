/* =============================================================================
 * render/texture_array.c: pictures as the layers of one array texture
 * (see texture_array.h)
 * ============================================================================= */
#include "render/texture_array.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

Uint32 texture_array_levels(Uint32 size)
{
    Uint32 levels = 1;
    while ((size >> levels) > 0) levels++;
    return levels;
}

size_t texture_array_layer_bytes(Uint32 size)
{
    size_t bytes = 0;
    for (Uint32 s = size; s > 0; s >>= 1) bytes += (size_t)s * s * 4u;
    return bytes;
}

Uint32 texture_array_total_bytes(Uint32 size, int layers)
{
    /* Level 0 of a layer 32768 texels a side is 4 GB by itself: past a
     * Uint32 whatever the count (and far past what the sums below hold). */
    if (size == 0 || size >= 32768u || layers < 1) return 0;
    /* In 64 bits, where the product cannot wrap round to a small number. */
    const Uint64 total = (Uint64)texture_array_layer_bytes(size) * (Uint64)layers;
    return total <= SDL_MAX_UINT32 ? (Uint32)total : 0;
}

void texture_array_mipmaps(Uint8 *layer, Uint32 size)
{
    const Uint8 *above = layer;   /* the level being shrunk ... */
    for (Uint32 s = size >> 1; s > 0; s >>= 1) {
        Uint8 *below = layer + (size_t)(above - layer) + (size_t)(s * 2) * (s * 2) * 4u;   /* ... and the next one after it */
        const Uint32 w = s * 2;
        for (Uint32 y = 0; y < s; y++) {
            for (Uint32 x = 0; x < s; x++) {
                for (Uint32 c = 0; c < 4; c++) {
                    const unsigned total = above[((y * 2) * w + x * 2) * 4u + c] + above[((y * 2) * w + x * 2 + 1) * 4u + c] +
                                           above[((y * 2 + 1) * w + x * 2) * 4u + c] +
                                           above[((y * 2 + 1) * w + x * 2 + 1) * 4u + c];
                    below[(y * s + x) * 4u + c] = (Uint8)((total + 2u) / 4u);   /* + 2: rounded, not cut */
                }
            }
        }
        above = below;
    }
}

bool texture_array_scale_nearest(const TexturePixels *px, Uint8 *out, Uint32 size, void *user)
{
    (void)user;
    if (px->pixels == NULL || px->width <= 0 || px->height <= 0) return false;
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const size_t sx = (size_t)((Uint64)x * (Uint64)px->width / size);
            const size_t sy = (size_t)((Uint64)y * (Uint64)px->height / size);
            SDL_memcpy(&out[((size_t)y * size + x) * 4u], &px->pixels[(sy * (size_t)px->width + sx) * 4u], 4);
        }
    }
    return true;
}

static SDL_GPUTexture *make_array(SDL_GPUDevice *gpu, Uint32 size, Uint32 layers)
{
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D_ARRAY, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = size, .height = size,
        .layer_count_or_depth = layers, .num_levels = texture_array_levels(size), .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    return gpu_create_texture(gpu, &info, "texture_array");   /* render/gpu_ledger.h: counted */
}

/* Copies 'bytes' (every layer, each with all its levels, one after the
 * other) into 'texture' on a command buffer of its own, and waits for
 * nothing: SDL keeps the transfer buffer alive until the GPU has copied it.
 * False if a step fails (the submit too: the texture then holds nothing)
 * or the bytes do not fit a transfer buffer; the caller releases 'texture'. */
static bool upload(SDL_GPUDevice *gpu, SDL_GPUTexture *texture, const Uint8 *bytes, Uint32 size, Uint32 layers)
{
    /* One number for the buffer's size AND the copy into it: a size cut to
     * 32 bits beside a copy counted in 64 would write past the buffer. */
    const Uint32 total = texture_array_total_bytes(size, (int)layers);
    if (total == 0) return false;
    const SDL_GPUTransferBufferCreateInfo tb_info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = total };
    SDL_GPUTransferBuffer *tb = gpu_create_transfer(gpu, &tb_info, "texture_array.upload");
    if (tb == NULL) return false;
    void *mapped = SDL_MapGPUTransferBuffer(gpu, tb, false);
    SDL_GPUCommandBuffer *cmd = mapped != NULL ? SDL_AcquireGPUCommandBuffer(gpu) : NULL;
    if (cmd == NULL) {
        if (mapped != NULL) SDL_UnmapGPUTransferBuffer(gpu, tb);
        gpu_release_transfer(gpu, tb);
        return false;
    }
    SDL_memcpy(mapped, bytes, total);
    SDL_UnmapGPUTransferBuffer(gpu, tb);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    Uint32 offset = 0;
    for (Uint32 layer = 0; layer < layers; layer++) {
        Uint32 level = 0;
        for (Uint32 s = size; s > 0; s >>= 1, level++) {
            const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = offset };
            const SDL_GPUTextureRegion dst = { .texture = texture, .mip_level = level, .layer = layer, .w = s, .h = s, .d = 1 };
            SDL_UploadToGPUTexture(copy, &src, &dst, false);
            offset += s * s * 4u;
        }
    }
    SDL_EndGPUCopyPass(copy);
    const bool sent = SDL_SubmitGPUCommandBuffer(cmd);
    gpu_release_transfer(gpu, tb);
    return sent;
}

bool texture_array_flat(TextureArray *out, SDL_GPUDevice *gpu, const Uint8 flat[4])
{
    SDL_memset(out, 0, sizeof *out);
    if (gpu == NULL) return false;
    SDL_GPUTexture *texture = make_array(gpu, 1, 1);
    if (texture == NULL || !upload(gpu, texture, flat, 1, 1)) {
        SDL_Log("texture_array: the flat stand-in failed: %s", SDL_GetError());
        if (texture != NULL) gpu_release_texture(gpu, texture);
        return false;
    }
    out->gpu_texture = texture;
    out->size = 1;
    out->layers = 1;
    return true;
}

bool texture_array_from_texels(TextureArray *out, SDL_GPUDevice *gpu, const Uint8 *texels, Uint32 size, int layers,
                               Uint32 loaded)
{
    SDL_memset(out, 0, sizeof *out);
    if (gpu == NULL || texels == NULL || size == 0 || (size & (size - 1)) != 0) return false;
    if (layers < 1 || layers > TEXTURE_ARRAY_MAX_LAYERS || texture_array_total_bytes(size, layers) == 0) return false;
    SDL_GPUTexture *texture = make_array(gpu, size, (Uint32)layers);
    if (texture == NULL || !upload(gpu, texture, texels, size, (Uint32)layers)) {
        SDL_Log("texture_array: the texture failed: %s", SDL_GetError());
        if (texture != NULL) gpu_release_texture(gpu, texture);
        return false;
    }
    out->gpu_texture = texture;
    out->size = size;
    out->layers = layers;
    out->loaded = loaded;
    return true;
}

/* Every layer's level 0 from its file (or flat), then its mipmaps, into
 * 'texels'. Returns the bits of the layers that loaded. */
static Uint32 fill_layers(Uint8 *texels, const char *const *paths, int count, Uint32 size, const Uint8 flat[4],
                          TextureLayerPrepare prepare, void *user)
{
    const size_t per_layer = texture_array_layer_bytes(size);
    Uint32 loaded = 0;
    for (int i = 0; i < count; i++) {
        Uint8 *layer = texels + per_layer * (size_t)i;
        TexturePixels px = { 0 };
        bool ok = paths[i] != NULL && texture_decode(&px, paths[i]);   /* logs a missing file itself */
        if (ok) ok = prepare(&px, layer, size, user);
        texture_pixels_free(&px);
        if (ok) {
            loaded |= 1u << i;
            texture_array_mipmaps(layer, size);
        } else {
            for (size_t t = 0; t < per_layer; t += 4) SDL_memcpy(&layer[t], flat, 4);   /* every level flat */
        }
    }
    return loaded;
}

int texture_array_load(TextureArray *out, SDL_GPUDevice *gpu, const char *const *paths, int count, Uint32 size,
                       const Uint8 flat[4], TextureLayerPrepare prepare, void *user)
{
    SDL_memset(out, 0, sizeof *out);
    if (gpu == NULL || paths == NULL || size == 0 || (size & (size - 1)) != 0) return 0;
    count = SDL_clamp(count, 0, TEXTURE_ARRAY_MAX_LAYERS);
    if (count == 0) return 0;
    if (prepare == NULL) prepare = texture_array_scale_nearest;
    /* Refused before anything is allocated: more than a transfer buffer can be (4 GB). */
    const Uint32 total = texture_array_total_bytes(size, count);
    if (total == 0) {
        SDL_Log("texture_array: %d layers of %u texels a side are more than one upload holds (4 GB)", count, size);
        return 0;
    }
    Uint8 *texels = SDL_malloc(total);   /* OWNED here: freed below */
    if (texels == NULL) return 0;
    const Uint32 loaded = fill_layers(texels, paths, count, size, flat, prepare, user);
    int found = 0;
    for (int i = 0; i < count; i++) found += (loaded >> i) & 1u ? 1 : 0;
    if (found > 0) {
        SDL_GPUTexture *texture = make_array(gpu, size, (Uint32)count);
        if (texture != NULL && upload(gpu, texture, texels, size, (Uint32)count)) {
            out->gpu_texture = texture;
            out->size = size;
            out->layers = count;
            out->loaded = loaded;
        } else {
            SDL_Log("texture_array: the texture failed: %s", SDL_GetError());
            if (texture != NULL) gpu_release_texture(gpu, texture);
            found = 0;
        }
    }
    SDL_free(texels);
    return found;
}

void texture_array_release(TextureArray *a, SDL_GPUDevice *gpu)
{
    if (a->gpu_texture != NULL && gpu != NULL) gpu_release_texture(gpu, a->gpu_texture);
    SDL_memset(a, 0, sizeof *a);
}
