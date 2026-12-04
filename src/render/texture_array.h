/* =============================================================================
 * render/texture_array.h: several pictures as the layers of ONE GPU texture
 *
 * WHAT AN ARRAY TEXTURE IS. A 2D texture holds one picture. An ARRAY texture
 * holds several of the same size, one per LAYER, and a shader picks the
 * layer by a number (a sampler2DArray in GLSL, read with vec3(u, v, layer)).
 * A 3D pass with many materials binds the one texture and lets every vertex
 * say which layer it wants: no texture switches, no atlas to pack.
 *
 * WHAT texture_array_load DOES. For each path: read the file (texture_decode,
 * render/texture.h), turn it into a square layer of 'size' x 'size' RGBA
 * texels (the caller's PREPARE function may do its own thing here: take the
 * grey, even it out, work out slopes...; with none, the picture is scaled to
 * the square by nearest texel), then make its MIPMAPS on the CPU (each level
 * half the size, each texel the average of four). Every layer and level goes
 * up to the GPU in one copy. The mipmaps are made here, not by the GPU,
 * because SDL_GenerateMipmapsForGPUTexture needs a texture that can be drawn
 * into, which an array of pictures for reading need not be.
 *
 * A MISSING FILE IS NEVER AN ERROR: its layer is filled with the caller's
 * FLAT texel (a colour that means "nothing here" to its shader) and its bit
 * in 'loaded' stays clear, so the caller can tell its shader to skip it. If
 * no file loads at all, no texture is made (the caller keeps whatever stand-
 * in it has: texture_array_flat makes a 1 x 1 one).
 *
 * MEMORY. Loading allocates (the layers' texels, the transfer buffer) and
 * frees it all before returning: call it at start-up or a level's start,
 * never every frame. The GPU texture is OWNED by the TextureArray until
 * texture_array_release, which must come before the device goes.
 *
 * The pure helpers (sizes, mipmaps, the nearest scale) touch no GPU: the
 * tests check them headless (tests/test_depth3d.c; the upload's size in
 * tests/test_perf.c).
 *
 * Used by the 3D pass's detail pictures (render3d/depth3d_detail.c), which
 * a 3D game loads through depth3_load_details (none of the example games
 * does yet: the layers stay flat), and by its textured surfaces
 * (render3d/depth3d_surface.c), which pack their layers themselves and hand
 * them over with texture_array_from_texels. The
 * pattern: an out-parameter struct the caller owns, a load / release pair,
 * and a callback with a 'void *user' passed through untouched.
 *
 * Example (from render3d/depth3d_detail.c):
 *     TextureArray loaded;
 *     const int found = texture_array_load(&loaded, d->gpu, paths, count, size, FLAT_TEXEL,
 *                                          prepare_layer, grey);
 *     if (found > 0) {
 *         texture_array_release(&d->detail_map, d->gpu);   // the old one (a flat stand-in)
 *         d->detail_map = loaded;                           // the struct is copied; the texture moves with it
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL.h>
#include "render/texture.h"   /* TexturePixels, texture_decode */

/* Layers at most: 'loaded' has one bit for each. */
enum { TEXTURE_ARRAY_MAX_LAYERS = 32 };

/* The array texture and what is in it: a plain value the caller holds;
 * only gpu_texture is owned (texture_array_release gives it back). */
typedef struct TextureArray {
    SDL_GPUTexture *gpu_texture;   /* OWNED; NULL if none was made */
    Uint32          size;          /* texels a side of every layer (level 0) */
    int             layers;        /* how many layers it has */
    Uint32          loaded;        /* bit i set: layer i has its picture (clear: it is flat) */
} TextureArray;

/* Turns one decoded picture 'px' into level 0 of a layer: 'out' holds
 * size x size RGBA texels (4 bytes each, row by row). 'user' is the
 * caller's (scratch memory, settings), passed through. False: treat the
 * picture as missing (the layer is made flat). */
typedef bool (*TextureLayerPrepare)(const TexturePixels *px, Uint8 *out, Uint32 size, void *user);

/* Loads 'count' pictures (1..TEXTURE_ARRAY_MAX_LAYERS; a NULL path counts
 * as missing) as the layers of one array texture 'size' texels square
 * (a power of two), RGBA8, with every mipmap level. 'prepare' may be NULL
 * (nearest-texel scaling, texture_array_scale_nearest). 'flat' is the texel
 * a missing picture's layer is filled with. Returns how many pictures
 * loaded; 0 leaves 'out' zeroed (nothing made): no file loaded, the GPU
 * refused, or the layers together are more than one upload holds
 * (texture_array_total_bytes gives 0; logged). Paths are relative to the
 * executable, as texture_load's. */
int texture_array_load(TextureArray *out, SDL_GPUDevice *gpu, const char *const *paths, int count, Uint32 size,
                       const Uint8 flat[4], TextureLayerPrepare prepare, void *user);

/* Makes the array texture from texels ALREADY laid out in memory: 'layers'
 * layers (1..TEXTURE_ARRAY_MAX_LAYERS) of 'size' texels square (a power of
 * two), one after the other, each with all its levels, level 0 first
 * (texture_array_layer_bytes each; texture_array_mipmaps fills the levels
 * after the first). For pictures a caller builds itself: several files
 * packed into one layer, or bytes baked in code (render3d/depth3d_surface.c).
 * 'texels' is BORROWED for the call (copied to the GPU); 'loaded' is kept
 * as the caller's word on which layers hold a picture. False (logged, 'out'
 * zeroed): bad arguments, more than one upload holds, or the GPU refused. */
bool texture_array_from_texels(TextureArray *out, SDL_GPUDevice *gpu, const Uint8 *texels, Uint32 size, int layers,
                               Uint32 loaded);

/* A 1 x 1 array texture of one layer holding 'flat': a stand-in a shader
 * can always bind (its 'loaded' is 0). False if the GPU refused (logged). */
bool texture_array_flat(TextureArray *out, SDL_GPUDevice *gpu, const Uint8 flat[4]);

/* Releases the GPU texture and zeroes 'a'. Safe on a zeroed one. */
void texture_array_release(TextureArray *a, SDL_GPUDevice *gpu);

/* ---- Pure helpers (no GPU) ------------------------------------------------ */

/* Mipmap levels of a square 'size' wide: size, size / 2 ... 1 (1024: 11). */
Uint32 texture_array_levels(Uint32 size);

/* Bytes of one layer with all its levels (4 bytes a texel), level 0 first. */
size_t texture_array_layer_bytes(Uint32 size);

/* Bytes of 'layers' such layers, as one upload carries them; 0 if there is
 * nothing to carry (size 0, no layers) or it is more than a Uint32 holds
 * (4 GB: a transfer buffer's size is a Uint32). 2048 texels a side: 32
 * layers fit; 8192: 12 fit, 13 do not. */
Uint32 texture_array_total_bytes(Uint32 size, int layers);

/* Fills every level after the first of 'layer' (laid out as above) from the
 * one before it: each texel the rounded average of the four above it. */
void texture_array_mipmaps(Uint8 *layer, Uint32 size);

/* The default prepare: 'px' scaled to size x size by the nearest texel into
 * 'out' (a picture made at the size maps one to one). 'user' is unused. */
bool texture_array_scale_nearest(const TexturePixels *px, Uint8 *out, Uint32 size, void *user);
