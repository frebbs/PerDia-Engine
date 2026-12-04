/* =============================================================================
 * render3d/depth3d_detail.c: surface detail pictures (see depth3d.h)
 *
 * THE IDEA. A flat colour with a pattern looks clean but new; real surfaces
 * have fine wear: grime, scratches, grain, pores. Those come from a few
 * GREYSCALE pictures (a game's own, e.g. assets/textures/), each made to
 * repeat with no seam. The shader (engine_depth3d.frag) reads one where a face asks for it and shades
 * the colour a little lighter or darker round 1.0, and tilts the normal a
 * little by the picture's slope (a faint relief the light picks out). The
 * pictures are only DETAIL over the material: they never replace its colour.
 *
 * WHAT LOADING DOES to each picture, once, so the shader's work is a single
 * read per projection:
 *   1. Read it (texture_decode: RGBA bytes) and take its grey (luminance).
 *   2. Scale it to DEPTH3_DETAIL_SIZE square, wrapping round its edges, so it
 *      still repeats with no seam (every layer of an array texture has one size).
 *   3. EVEN IT OUT: its average to the middle (0.5) and its spread (standard
 *      deviation) to SPREAD. A dark or a washed-out picture then shades as
 *      much as any other: one tuned strength means the same on all.
 *   4. Its SLOPE: how fast the grey changes across and down (the next texel
 *      minus the one before, wrapping). Red = the grey, green and blue = the
 *      two slopes (0.5 = flat), alpha unused.
 *   5. Its MIPMAPS: copies each half the size (each texel the average of four),
 *      for faces seen far off or at a slant.
 * Steps 1 and 5, the flat layers and the upload are the engine's array
 * texture loader (texture_array_load, render/texture_array.h); steps 2 to 4
 * are this file's PREPARE function for it (depth3_detail_prepare).
 *
 * MISSING PICTURES are never an error: the layer is left flat (the middle
 * grey: no shade, no slope) and its bit in detail_map.loaded stays clear, which
 * the pass turns into "skip this detail" for the shader.
 *
 * MEMORY. Loading allocates (the decoded picture, the layers' texels, the
 * grey scratch, the transfer buffer) and frees it all before returning: a
 * game calls it once, at the start, never in the game loop. The texture
 * itself (about 5.6 MB a layer with its mipmaps) is OWNED by the Depth3
 * until depth3_shutdown.
 * ============================================================================= */
#include "render3d/depth3d_detail.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

#include "render/texture_array.h"   /* texture_array_load: files -> one array texture with mipmaps */

/* Step 3's target spread: four standard deviations either side of the middle
 * fit in 0..1, so only rare texels are clipped. */
#define SPREAD 0.125f
/* Step 4: a slope of 1 grey step per texel would be 0.5 + SLOPE_GAIN; the
 * shader's 'detail_bump' scales the relief, this only fits it in a byte. */
#define SLOPE_GAIN 2.0f

enum { FLAT = 128 };   /* the middle grey and "no slope" as a byte */
static const Uint8 FLAT_TEXEL[4] = { FLAT, FLAT, FLAT, FLAT };   /* a missing picture's layer (alpha unused) */

bool depth3_detail_init(Depth3 *d)
{
    const SDL_GPUSamplerCreateInfo info = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .max_lod = 1000.0f,
        .enable_anisotropy = true, .max_anisotropy = 8.0f,   /* sharp on floors seen at a slant */
    };
    d->detail_sampler = gpu_create_sampler(d->gpu, &info, "depth3.detail");   /* render/gpu_ledger.h: counted */
    const Uint8 flat[4] = { FLAT, FLAT, FLAT, 255 };
    if (d->detail_sampler == NULL || !texture_array_flat(&d->detail_map, d->gpu, flat)) {
        SDL_Log("depth3: the flat detail texture failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

void depth3_detail_release(Depth3 *d)
{
    texture_array_release(&d->detail_map, d->gpu);
    if (d->detail_sampler != NULL) gpu_release_sampler(d->gpu, d->detail_sampler);
    d->detail_sampler = NULL;
}

static Uint8 to_byte(float v)
{
    return (Uint8)(SDL_clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

bool depth3_detail_prepare(const TexturePixels *px, Uint8 *out, Uint32 size, float *grey)
{
    const int w = px->width, h = px->height;
    if (px->pixels == NULL || w <= 0 || h <= 0) return false;
    /* Step 2: the grey at each texel of the square, from the nearest texel
     * of the picture (a picture made at the size, as they are, maps 1 to 1). */
    double sum = 0.0, sum_sq = 0.0;
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const int sx = (int)((Uint64)x * (Uint64)w / size), sy = (int)((Uint64)y * (Uint64)h / size);
            const Uint8 *p = &px->pixels[((size_t)sy * (size_t)w + (size_t)sx) * 4u];
            const float g = (0.299f * (float)p[0] + 0.587f * (float)p[1] + 0.114f * (float)p[2]) / 255.0f;
            grey[y * size + x] = g;
            sum += g;
            sum_sq += (double)g * g;
        }
    }
    /* Step 3: even out. */
    const double n = (double)size * size;
    const float mean = (float)(sum / n);
    const float deviation = (float)SDL_sqrt(SDL_max(sum_sq / n - (sum / n) * (sum / n), 1e-8));
    const float gain = SPREAD / deviation;
    for (Uint32 i = 0; i < size * size; i++) grey[i] = SDL_clamp(0.5f + (grey[i] - mean) * gain, 0.0f, 1.0f);
    /* Step 4: the slopes, wrapping round the edges (the picture repeats). */
    for (Uint32 y = 0; y < size; y++) {
        for (Uint32 x = 0; x < size; x++) {
            const Uint32 l = (x + size - 1) % size, r = (x + 1) % size;
            const Uint32 u = (y + size - 1) % size, dn = (y + 1) % size;
            const float across = (grey[y * size + r] - grey[y * size + l]) * 0.5f;
            const float down = (grey[dn * size + x] - grey[u * size + x]) * 0.5f;
            Uint8 *t = &out[(y * size + x) * 4u];
            t[0] = to_byte(grey[y * size + x]);
            t[1] = to_byte(0.5f + across * SLOPE_GAIN);
            t[2] = to_byte(0.5f + down * SLOPE_GAIN);
            t[3] = 255;
        }
    }
    return true;
}

/* texture_array_load's prepare: 'user' is the grey scratch. */
static bool prepare_layer(const TexturePixels *px, Uint8 *out, Uint32 size, void *user)
{
    return depth3_detail_prepare(px, out, size, user);
}

int depth3_load_details(Depth3 *d, const char *const *paths, int count)
{
    if (d->gpu == NULL || d->collecting || paths == NULL) return 0;
    count = SDL_clamp(count, 0, DEPTH3_MAX_DETAILS);
    if (count == 0) return 0;
    const Uint64 start = SDL_GetTicksNS();   /* for the log: what loading cost */
    const Uint32 size = DEPTH3_DETAIL_SIZE;
    float *grey = SDL_malloc((size_t)size * size * sizeof *grey);   /* scratch, OWNED here: freed below */
    if (grey == NULL) return 0;
    TextureArray loaded;
    const int found = texture_array_load(&loaded, d->gpu, paths, count, size, FLAT_TEXEL, prepare_layer, grey);
    SDL_free(grey);
    if (found > 0) {
        /* The new pictures replace the flat one. */
        texture_array_release(&d->detail_map, d->gpu);
        d->detail_map = loaded;
    }
    SDL_Log("depth3: %d of %d detail pictures loaded in %.0f ms (the rest are drawn flat)", found, count,
            (double)(SDL_GetTicksNS() - start) / 1e6);
    return found;
}
