/* =============================================================================
 * systems/gltf_read_material.c: a glTF file's materials (see gltf_read.h)
 *
 * Each cgltf material is COPIED into a GltfModelMaterial: glTF's numbers as
 * the file gives them (cgltf fills glTF's defaults for what the file leaves
 * out: a base colour of 1, metallic and roughness 1, no glow, scales of 1,
 * opaque, a cutoff of 0.5), and the picture of each of the five slots
 * DECODED to RGBA bytes by stb_image (four bytes a texel whatever the file
 * stores: a grey picture's grey in r, g and b, an alpha of 255 where it has
 * none), with its sampler's wrap. Nothing here knows what the lit pass does
 * with them (render3d/depth3d_gltf.c); the bytes are the file's, no colour
 * space applied.
 *
 * A PICTURE comes from inside the file (a buffer view of a .glb), from a
 * data: address (base64) or from a file beside the .gltf. One that cannot be
 * found or decoded, or is past GLTF_MODEL_MAX_PICTURE a side, leaves its
 * slot empty, logged: the material's numbers alone are then used, as for a
 * slot the file left empty (the engine's rule: a picture is optional).
 * ============================================================================= */

#include "systems/gltf_read_internal.h"

#include <SDL3/SDL.h>

/* stb_image's declarations only: its code is compiled into render/texture.c
 * with these same settings (PNG, JPEG, BMP, TGA; SDL's allocator). */
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "third_party/stb_image.h"

/* glTF's sampler wrap as GltfWrap. */
static GltfWrap wrap_of(cgltf_wrap_mode mode)
{
    return mode == cgltf_wrap_mode_clamp_to_edge ? GLTF_WRAP_CLAMP : mode == cgltf_wrap_mode_mirrored_repeat ? GLTF_WRAP_MIRROR
                                                                                                         : GLTF_WRAP_REPEAT;
}

/* A picture's encoded bytes, from inside the file or a data: address (in
 * 'data' then: BORROWED) or a file beside it ('*owned': SDL_free it). */
static const void *image_bytes(const cgltf_image *img, const char *path, size_t *size, void **owned)
{
    *owned = NULL;
    if (img->buffer_view != NULL) {
        *size = img->buffer_view->size;
        return cgltf_buffer_view_data(img->buffer_view);
    }
    if (img->uri == NULL) return NULL;
    if (SDL_strncmp(img->uri, "data:", 5) == 0) {
        const char *comma = SDL_strchr(img->uri, ',');
        if (comma == NULL || SDL_strstr(img->uri, ";base64,") == NULL) return NULL;
        const char *text = comma + 1;
        size_t chars = SDL_strlen(text);
        while (chars > 0 && text[chars - 1] == '=') chars--;   /* the padding carries no bytes */
        const size_t bytes = chars * 3u / 4u;                    /* four characters a three bytes */
        const cgltf_options o = gltf_read_options(false);
        if (cgltf_load_buffer_base64(&o, bytes, text, owned) != cgltf_result_success) return NULL;
        *size = bytes;
        return *owned;
    }
    if (path == NULL) return NULL;   /* read from memory: no folder to look in */
    char full[1024];
    const char *slash = SDL_strrchr(path, '/');
    const int dir = slash != NULL ? (int)(slash - path) + 1 : 0;
    if (SDL_snprintf(full, sizeof full, "%.*s%s", dir, path, img->uri) >= (int)sizeof full) return NULL;
    cgltf_decode_uri(full + dir);   /* "%20" and the like, in the file's name */
    *owned = SDL_LoadFile(full, size);
    return *owned;
}

/* The picture of 'view' (a slot's texture reference) into 'out', decoded,
 * its sampler's wrap with it; left empty (logged) when it cannot be. */
static void read_picture(GltfModelPicture *out, const cgltf_texture_view *view, const char *material, const char *slot,
                         const char *path)
{
    const cgltf_texture *tex = view->texture;
    if (tex == NULL || tex->image == NULL) return;   /* the slot is empty */
    if (view->has_transform) SDL_Log("glTF: material '%s': its %s picture's transform is not read", material, slot);
    if (view->texcoord != 0) {
        SDL_Log("glTF: material '%s': its %s picture names texture coordinates %d; read with set 0", material, slot,
                (int)view->texcoord);
    }
    size_t size = 0;
    void *owned = NULL;
    const void *bytes = image_bytes(tex->image, path, &size, &owned);
    int w = 0, h = 0, channels = 0;
    Uint8 *px = bytes != NULL && size <= 0x7FFFFFFFu ? stbi_load_from_memory(bytes, (int)size, &w, &h, &channels, 4) : NULL;
    SDL_free(owned);
    if (px == NULL || w < 1 || h < 1 || w > GLTF_MODEL_MAX_PICTURE || h > GLTF_MODEL_MAX_PICTURE) {
        SDL_Log("glTF: material '%s': its %s picture could not be read; its numbers alone are used", material, slot);
        SDL_free(px);   /* stb_image allocates with SDL_malloc (render/texture.c) */
        return;
    }
    out->pixels = px;
    out->width = (Uint32)w;
    out->height = (Uint32)h;
    out->wrap_u = tex->sampler != NULL ? wrap_of(tex->sampler->wrap_s) : GLTF_WRAP_REPEAT;
    out->wrap_v = tex->sampler != NULL ? wrap_of(tex->sampler->wrap_t) : GLTF_WRAP_REPEAT;
}

/* Material 'mat''s numbers into 'out' (glTF's defaults where the file has none). */
static void read_numbers(GltfModelMaterial *out, const cgltf_material *mat)
{
    const cgltf_pbr_metallic_roughness *pbr = &mat->pbr_metallic_roughness;
    const bool has = mat->has_pbr_metallic_roughness;   /* none: glTF's defaults */
    for (int k = 0; k < 4; k++) out->base_color[k] = has ? pbr->base_color_factor[k] : 1.0f;
    out->metallic = has ? pbr->metallic_factor : 1.0f;
    out->roughness = has ? pbr->roughness_factor : 1.0f;
    for (int k = 0; k < 3; k++) out->emissive[k] = mat->emissive_factor[k];
    out->emissive_strength = mat->has_emissive_strength ? mat->emissive_strength.emissive_strength : 1.0f;
    out->normal_scale = mat->normal_texture.texture != NULL ? mat->normal_texture.scale : 1.0f;
    out->occlusion_strength = mat->occlusion_texture.texture != NULL ? mat->occlusion_texture.scale : 1.0f;
    out->alpha = mat->alpha_mode == cgltf_alpha_mode_mask ? GLTF_ALPHA_MASK
               : mat->alpha_mode == cgltf_alpha_mode_blend ? GLTF_ALPHA_BLEND : GLTF_ALPHA_OPAQUE;
    out->alpha_cutoff = mat->alpha_cutoff;
    out->double_sided = mat->double_sided != 0;
}

bool gltf_read_materials(GltfModel *m, const cgltf_data *data, const char *path)
{
    if (data->materials_count == 0) return true;
    if (data->materials_count > GLTF_MODEL_MAX_MATERIALS) {
        SDL_Log("glTF: %u materials (at most %d are read)", (unsigned)data->materials_count, GLTF_MODEL_MAX_MATERIALS);
        return false;
    }
    m->materials = SDL_calloc(data->materials_count, sizeof *m->materials);
    if (m->materials == NULL) return false;
    m->material_count = (int)data->materials_count;
    for (cgltf_size i = 0; i < data->materials_count; i++) {
        const cgltf_material *mat = &data->materials[i];
        GltfModelMaterial *out = &m->materials[i];
        gltf_read_name(out->name, mat->name);
        read_numbers(out, mat);
        const cgltf_texture_view *views[GLTF_SLOTS] = {
            [GLTF_SLOT_BASE] = &mat->pbr_metallic_roughness.base_color_texture,
            [GLTF_SLOT_METAL_ROUGH] = &mat->pbr_metallic_roughness.metallic_roughness_texture,
            [GLTF_SLOT_NORMAL] = &mat->normal_texture,
            [GLTF_SLOT_OCCLUSION] = &mat->occlusion_texture,
            [GLTF_SLOT_EMISSIVE] = &mat->emissive_texture,
        };
        static const char *const NAMES[GLTF_SLOTS] = { "base colour", "metallic-roughness", "normal", "occlusion", "emissive" };
        for (int k = 0; k < GLTF_SLOTS; k++) {
            read_picture(&out->picture[k], views[k], out->name, NAMES[k], path);
        }
    }
    return true;
}
