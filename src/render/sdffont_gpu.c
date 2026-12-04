/* =============================================================================
 * render/sdffont_gpu.c: the real font's atlases as GPU textures
 *
 * The baked atlas is one byte a texel (a distance, render/sdffont_baked.h).
 * The renderer's pictures are RGBA8 with premultiplied alpha
 * (render/texture.h), so each byte d becomes the texel (d, d, d, d): white
 * at opacity d, premultiplied. Drawn by the batch as a picture, the field's
 * ramp is then a soft-edged white letter times the text's colour; a pass
 * that reads the field as a distance takes it from the alpha channel (or
 * any other: all four are the same).
 *
 * The textures get mipmaps (texture_upload): text drawn smaller than the
 * atlas's 48-texel em (a 12-unit label is a third of it) blends the
 * smaller levels instead of skipping texels. Each glyph's box has the
 * field's spread of "far outside" round it, so the levels a label needs do
 * not mix neighbouring glyphs.
 *
 * Memory: the RGBA copy (about 1.7 MB a face) is SDL_malloc'd, handed to
 * the GPU, which takes its own copy, and freed before init returns. The
 * textures are counted by render/gpu_ledger.h through texture_upload.
 * ============================================================================= */

#include "render/sdffont.h"

#include "render/sdffont_baked.h"

static const SdfBakedFace *const FACES[SDFFONT_FACE_COUNT] = {
    [SDFFONT_REGULAR] = &sdffont_baked_regular, [SDFFONT_SEMIBOLD] = &sdffont_baked_semibold,
};

/* One face's atlas as a texture. False if memory or the GPU refuses. */
static bool make_atlas(Texture *out, SDL_GPUDevice *gpu, const SdfBakedFace *b)
{
    const size_t count = (size_t)b->atlas_width * (size_t)b->atlas_height;
    Uint8 *rgba = SDL_malloc(count * 4);   /* 4 bytes a texel: R, G, B, A */
    if (rgba == NULL) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const Uint8 d = b->atlas[i];
        rgba[i * 4 + 0] = d;
        rgba[i * 4 + 1] = d;
        rgba[i * 4 + 2] = d;
        rgba[i * 4 + 3] = d;
    }
    /* TexturePixels is how texture_upload takes pixels; it only reads them
     * here, so the block stays ours to free (NOT with texture_pixels_free,
     * which is for stb_image's blocks). */
    const TexturePixels px = { .pixels = rgba, .width = b->atlas_width, .height = b->atlas_height };
    const bool ok = texture_upload(out, gpu, &px);
    SDL_free(rgba);
    return ok;
}

bool sdffont_gpu_init(SdfFont *f, SDL_GPUDevice *gpu)
{
    SDL_zerop(f);   /* every byte of *f to 0: no texture made yet */
    if (gpu == NULL) {
        return false;
    }
    for (int face = 0; face < SDFFONT_FACE_COUNT; face++) {
        if (!make_atlas(&f->atlas[face], gpu, FACES[face])) {
            SDL_Log("sdffont: the atlas of face %d could not be made: %s", face, SDL_GetError());
            sdffont_gpu_shutdown(f, gpu);   /* lets go of the faces made before this one */
            return false;
        }
    }
    return true;
}

void sdffont_gpu_shutdown(SdfFont *f, SDL_GPUDevice *gpu)
{
    for (int face = 0; face < SDFFONT_FACE_COUNT; face++) {
        texture_release(&f->atlas[face], gpu);
    }
    SDL_zerop(f);
}

void sdffont_test_init(SdfFont *f)
{
    for (int face = 0; face < SDFFONT_FACE_COUNT; face++) {
        const Uint32 index = (Uint32)(RENDERER_TEST_TEXTURES - SDFFONT_FACE_COUNT + face);
        f->atlas[face] = renderer_test_texture(index, FACES[face]->atlas_width, FACES[face]->atlas_height);
    }
}

/* ---- The renderer's own font ---------------------------------------------------- */

/* An SdfFont is exactly the two textures the Renderer keeps. */
_Static_assert(SDFFONT_FACE_COUNT == 2, "Renderer.font_atlas holds two faces");
_Static_assert(sizeof(SdfFont) == sizeof(((Renderer *)0)->font_atlas), "Renderer.font_atlas is an SdfFont's textures");

/* The renderer's two textures as an SdfFont, BY VALUE (a copy of two small
 * structs: the textures themselves stay the renderer's). */
static SdfFont renderer_font(const Renderer *r)
{
    SdfFont f;
    SDL_memcpy(f.atlas, r->font_atlas, sizeof f.atlas);
    return f;
}

bool sdffont_renderer_init(Renderer *r)
{
    SdfFont f;
    bool ok = true;
    if (r->collecting) sdffont_test_init(&f);
    else ok = sdffont_gpu_init(&f, r->gpu);   /* zeroes f on failure */
    SDL_memcpy(r->font_atlas, f.atlas, sizeof f.atlas);
    r->font_state = ok ? 1u : 2u;   /* made, or failed for good */
    return ok;
}

bool sdffont_renderer_use(Renderer *r, SdfFace face)
{
    if (r == NULL) return false;
    /* The first call makes the atlases. Without a GPU device and not
     * collecting (a zeroed Renderer) there is nothing to make them on. */
    if (r->font_state == 0u && (r->collecting || r->gpu != NULL)) (void)sdffont_renderer_init(r);
    return sdffont_renderer_ready(r, face);
}

void sdffont_renderer_shutdown(Renderer *r)
{
    if (r->gpu == NULL) return;   /* a collecting renderer's test textures: nothing to release */
    SdfFont f = renderer_font(r);
    sdffont_gpu_shutdown(&f, r->gpu);
    SDL_zeroa(r->font_atlas);
    r->font_state = 0u;
}

bool sdffont_renderer_ready(const Renderer *r, SdfFace face)
{
    return r != NULL && face >= 0 && face < SDFFONT_FACE_COUNT && r->font_atlas[face].gpu_texture != NULL;
}

void sdffont_draw(Renderer *r, SdfFace face, const char *text, Vec2 pos, float size, FontAlign align, int flags, Color color)
{
    if (!sdffont_renderer_use(r, face)) return;
    const SdfFont f = renderer_font(r);
    sdffont_draw_text(r, &f, face, text, pos, size, align, flags, color);
}
