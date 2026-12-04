/* =============================================================================
 * render3d/depth3d_terrain_gpu.c: the ground's GPU side (see depth3d_terrain.h)
 *
 * What lives on the GPU: the height field as a float texture with a level
 * per ring size (the CPU copy's levels, sent as they change), an optional
 * albedo texture (its mipmaps made by the GPU), and ONE index buffer
 * holding the ring grid ten times over: without a hole (ring 0), and with
 * its hole in each of the nine places snapping can put it. There is no
 * vertex buffer: the vertex shader makes each vertex's column and row from
 * its number (engine_terrain3d.glsl).
 *
 * Each frame depth3_terrain_draw only queues the terrain and a copy of its
 * look; depth3_end works out the rings from the scene's eye
 * (depth3_terrain_rings) and draws each ring with its index list, a few
 * numbers pushed before each. Each list goes block by block (8 x 8 blocks
 * a ring), so the blocks the culling keeps (render3d/depth3d_cull.h) are
 * drawn as a few stretches of it: a draw for each run of neighbours. The pipelines (main and shadow)
 * belong to the pass, made by the first terrain.
 * ============================================================================= */
#include "render3d/depth3d_terrain.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/depth3d_terrain_internal.h"
#include "render3d/depth3d_internal.h"

enum {
    SIDE = DEPTH3_TERRAIN_GRID + 1,                     /* vertices a row of the grid */
    FULL_INDICES = DEPTH3_TERRAIN_GRID * DEPTH3_TERRAIN_GRID * 6,
    HOLE = DEPTH3_TERRAIN_GRID / 2,                     /* the hole's cells a side */
    HOLED_INDICES = FULL_INDICES - HOLE * HOLE * 6,
    ALL_INDICES = FULL_INDICES + 9 * HOLED_INDICES,
    BLOCK_COUNT = DEPTH3_TERRAIN_BLOCKS * DEPTH3_TERRAIN_BLOCKS,
};

/* The ring's numbers for the vertex shader (engine_terrain3d.glsl's Ring block). */
typedef struct RingUniforms {
    float ring[4];    /* corner x, z (lattice), metres a cell, cells a side */
    float lod[4];     /* level, step; coarse level, coarse step */
    float morph[4];   /* start (cells), width (cells), morphs (0/1), curve (1 / 2R) */
    float eye[4];     /* the eye, texels a side of level 0 */
    float tint[4];    /* rgb, metres a texel */
} RingUniforms;
/* std140 (the GLSL rules for a uniform block's bytes: depth3d_internal.h
 * explains them) checked when the code compiles: five vec4 rows, each at its
 * row times 16 bytes, so a member added on one side only stops the build. */
_Static_assert(sizeof(RingUniforms) == 80, "engine_terrain3d.glsl, block Ring: 80 bytes");
_Static_assert(offsetof(RingUniforms, lod) == 16, "engine_terrain3d.glsl, block Ring: lod");
_Static_assert(offsetof(RingUniforms, morph) == 32, "engine_terrain3d.glsl, block Ring: morph");
_Static_assert(offsetof(RingUniforms, eye) == 48, "engine_terrain3d.glsl, block Ring: eye");
_Static_assert(offsetof(RingUniforms, tint) == 64, "engine_terrain3d.glsl, block Ring: tint");

/* One terrain queued this frame. Private: depth3d.h only names the struct. */
struct Depth3TerrainItem {
    const Depth3Terrain *terrain;   /* BORROWED until depth3_end */
    Depth3TerrainLook    look;      /* a copy */
    bool                 casts;
};
typedef struct Depth3TerrainItem Depth3TerrainItem;

/* ---- The grid's index lists -------------------------------------------------------- */

/* Variant 0: every cell; 1..9: all but a HOLE x HOLE square starting at
 * cell (HOLE/2 + dx, HOLE/2 + dz), dx and dz -1..1 (variant 1 + (dx + 1) + 3 (dz + 1)).
 * Each cell is two triangles split along its (0,0)-(1,1) diagonal. The
 * cells go BLOCK BY BLOCK (DEPTH3_TERRAIN_BLOCKS x DEPTH3_TERRAIN_BLOCKS of
 * them, row by row; a block's cells row by row), so each block is one
 * stretch of the list and neighbouring blocks of a row are one stretch
 * together: 'starts' (room for BLOCK_COUNT + 1) gets where each block
 * begins in the variant's list, and where the last one ends. 'out' NULL:
 * only counted. */
static Uint32 fill_variant(Uint16 *out, int variant, Uint32 *starts)
{
    const int dx = variant > 0 ? (variant - 1) % 3 - 1 : 0, dz = variant > 0 ? (variant - 1) / 3 - 1 : 0;
    const int hx = HOLE / 2 + dx, hz = HOLE / 2 + dz;
    Uint32 n = 0;
    for (int b = 0; b < BLOCK_COUNT; b++) {
        starts[b] = n;
        const int i0 = (b % DEPTH3_TERRAIN_BLOCKS) * DEPTH3_TERRAIN_BLOCK_CELLS, j0 = (b / DEPTH3_TERRAIN_BLOCKS) * DEPTH3_TERRAIN_BLOCK_CELLS;
        for (int j = j0; j < j0 + DEPTH3_TERRAIN_BLOCK_CELLS; j++) {
            for (int i = i0; i < i0 + DEPTH3_TERRAIN_BLOCK_CELLS; i++) {
                if (variant > 0 && i >= hx && i < hx + HOLE && j >= hz && j < hz + HOLE) continue;
                if (out != NULL) {
                    const Uint16 v00 = (Uint16)(j * SIDE + i), v10 = (Uint16)(v00 + 1);
                    const Uint16 v01 = (Uint16)(v00 + SIDE), v11 = (Uint16)(v01 + 1);
                    const Uint16 tri[6] = { v00, v10, v11, v00, v11, v01 };
                    for (int k = 0; k < 6; k++) out[n + (Uint32)k] = tri[k];
                }
                n += 6;
            }
        }
    }
    starts[BLOCK_COUNT] = n;
    return n;
}

/* Where each block of each variant begins in its list (fill_variant's
 * 'starts'): the same for every terrain (and the water), worked out once. */
static Uint32 s_block_start[10][BLOCK_COUNT + 1];
static bool   s_blocks_known;

const Uint32 *depth3_terrain_block_starts(int variant)
{
    if (!s_blocks_known) {
        for (int v = 0; v < 10; v++) (void)fill_variant(NULL, v, s_block_start[v]);
        s_blocks_known = true;
    }
    return s_block_start[variant];
}

Uint32 depth3_terrain_first_index(int variant)
{
    return variant == 0 ? 0u : (Uint32)FULL_INDICES + (Uint32)(variant - 1) * (Uint32)HOLED_INDICES;
}

SDL_GPUBuffer *depth3_terrain_make_indices(Depth3 *d, const char *tag)
{
    SDL_GPUDevice *gpu = d->gpu;
    const Uint32 bytes = (Uint32)ALL_INDICES * (Uint32)sizeof(Uint16);
    Uint16 *list = SDL_malloc(bytes);   /* 1.5 MB, once: freed below */
    if (list == NULL) return NULL;
    Uint32 starts[BLOCK_COUNT + 1];
    for (int v = 0; v < 10; v++) (void)fill_variant(list + depth3_terrain_first_index(v), v, starts);
    const SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = bytes };
    SDL_GPUBuffer *buffer = gpu_create_buffer(gpu, &info, tag);   /* render/gpu_ledger.h: counted */
    if (buffer != NULL && !depth3_upload_buffer(d, buffer, 0, list, bytes, false)) {
        gpu_release_buffer(gpu, buffer);
        buffer = NULL;
    }
    SDL_free(list);
    return buffer;
}

/* ---- Textures ------------------------------------------------------------------------- */

/* Sends level rectangles of the CPU copy to the height texture, in one transfer. */
static bool send_levels(Depth3Terrain *t, const Depth3TerrainRect *rects, int count)
{
    if (t->gpu == NULL || t->heights == NULL) return true;   /* CPU only */
    Uint32 total = 0;
    for (int l = 0; l < count; l++) total += (Uint32)(rects[l].w * rects[l].h) * (Uint32)sizeof(float);
    /* The terrain's kept transfer buffer for a rectangle (a frame's patch:
     * no GPU object made); one of its own for the whole field. */
    SDL_GPUTransferBuffer *tb = NULL;
    float *mapped = gpu_staging_begin(&t->staging, total, &tb);
    SDL_GPUCommandBuffer *cmd = mapped != NULL ? SDL_AcquireGPUCommandBuffer(t->gpu) : NULL;
    if (cmd == NULL) {
        SDL_Log("depth3: the ground's heights could not be sent: %s", SDL_GetError());
        gpu_staging_unmap(&t->staging, tb);
        gpu_staging_end(&t->staging, tb);
        return false;
    }
    size_t at = 0;   /* floats written so far */
    for (int l = 0; l < count; l++) {
        const Depth3TerrainRect *r = &rects[l];
        const int size = t->texels >> l;
        const float *level = &t->levels[depth3_terrain_level_offset(t->texels, l)];
        for (int z = 0; z < r->h; z++) {
            SDL_memcpy(&mapped[at], &level[(size_t)(r->z0 + z) * (size_t)size + (size_t)r->x0], (size_t)r->w * sizeof(float));
            at += (size_t)r->w;
        }
    }
    gpu_staging_unmap(&t->staging, tb);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    Uint32 offset = 0;
    for (int l = 0; l < count; l++) {
        const Depth3TerrainRect *r = &rects[l];
        const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = offset, .pixels_per_row = (Uint32)r->w,
                                                 .rows_per_layer = (Uint32)r->h };
        const SDL_GPUTextureRegion dst = { .texture = t->heights, .mip_level = (Uint32)l, .x = (Uint32)r->x0, .y = (Uint32)r->z0,
                                           .w = (Uint32)r->w, .h = (Uint32)r->h, .d = 1 };
        SDL_UploadToGPUTexture(copy, &src, &dst, false);   /* false: the rest of the texture is kept */
        offset += (Uint32)(r->w * r->h) * (Uint32)sizeof(float);
    }
    SDL_EndGPUCopyPass(copy);
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    gpu_staging_end(&t->staging, tb);   /* a big upload's own is released (kept by SDL until the copy is done) */
    return ok;
}

/* RGBA texels 'w' x 'h' (row by row) into level 0 of 'tex' at (x0, z0); then its mipmaps. */
static bool send_albedo(Depth3Terrain *t, SDL_GPUTexture *tex, bool mipmaps, const Uint8 *rgba, int x0, int z0, int w, int h)
{
    const Uint32 bytes = (Uint32)(w * h * 4);
    SDL_GPUTransferBuffer *tb = NULL;   /* the terrain's kept one, or for a big upload its own */
    void *mapped = gpu_staging_begin(&t->staging, bytes, &tb);
    SDL_GPUCommandBuffer *cmd = mapped != NULL ? SDL_AcquireGPUCommandBuffer(t->gpu) : NULL;
    if (cmd == NULL) {
        SDL_Log("depth3: the ground's colours could not be sent: %s", SDL_GetError());
        gpu_staging_unmap(&t->staging, tb);
        gpu_staging_end(&t->staging, tb);
        return false;
    }
    SDL_memcpy(mapped, rgba, bytes);
    gpu_staging_unmap(&t->staging, tb);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTextureTransferInfo src = { .transfer_buffer = tb, .offset = 0, .pixels_per_row = (Uint32)w, .rows_per_layer = (Uint32)h };
    const SDL_GPUTextureRegion dst = { .texture = tex, .mip_level = 0, .x = (Uint32)x0, .y = (Uint32)z0, .w = (Uint32)w, .h = (Uint32)h, .d = 1 };
    SDL_UploadToGPUTexture(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    if (mipmaps) SDL_GenerateMipmapsForGPUTexture(cmd, tex);   /* outside any pass: each level a blur of the one above */
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    gpu_staging_end(&t->staging, tb);
    return ok;
}

static SDL_GPUTexture *make_texture(SDL_GPUDevice *gpu, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, int size,
                                    int levels, const char *tag)
{
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = format, .usage = usage, .width = (Uint32)size, .height = (Uint32)size,
        .layer_count_or_depth = 1, .num_levels = (Uint32)levels, .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    return gpu_create_texture(gpu, &info, tag);
}

/* ---- The pass's terrain objects -------------------------------------------------------------- */

/* The pipelines read no vertex buffer (the shader makes the grid). */
static const SDL_GPUVertexInputState NO_INPUT = { 0 };

void depth3_terrain_shutdown(Depth3 *d)
{
    if (d->gpu != NULL) {
        if (d->terrain_pipeline != NULL) gpu_release_pipeline(d->gpu, d->terrain_pipeline);
    }
    SDL_free(d->terrains);
    d->terrain_pipeline = NULL;
    d->terrains = NULL;
    d->terrain_count = 0;
}

static bool enable_terrain(Depth3 *d)
{
    if (d->terrain_pipeline != NULL) return true;
    d->terrains = SDL_malloc(DEPTH3_MAX_TERRAINS * sizeof *d->terrains);
    /* 2 vertex samplers (heights, albedo), 2 uniform blocks (the camera's, the ring's) */
    d->terrain_pipeline = depth3_make_lit_pipeline(d, "engine_depth3d_terrain.vert.spv", 2, 2, &NO_INPUT);
    if (d->terrains == NULL || d->terrain_pipeline == NULL) {
        depth3_terrain_shutdown(d);
        return false;
    }
    return true;
}

void depth3_terrain_shadow_init(Depth3 *d, float slope_bias)
{
    if (d->terrain_pipeline == NULL || d->terrain_shadow_pipeline != NULL || d->terrain_shadow_failed) return;   /* none in use, made, or tried */
    /* engine_shadow3d_terrain.vert: the same 2 samplers (engine_terrain3d.glsl), blocks Uniforms and Ring */
    d->terrain_shadow_pipeline = depth3_make_shadow_pipeline(d, "engine_shadow3d_terrain.vert.spv", 2, 2, &NO_INPUT, slope_bias);
    if (d->terrain_shadow_pipeline == NULL) {
        d->terrain_shadow_failed = true;   /* remembered: not tried (and not logged) again every frame */
        SDL_Log("depth3: the ground's shadow pipeline could not be made: the ground casts no shadows");
    }
}

/* ---- A terrain ------------------------------------------------------------------------------- */

static bool make_gpu_side(Depth3Terrain *t, Depth3 *d)
{
    t->gpu = d->gpu;
    gpu_staging_init(&t->staging, d->gpu, "terrain.upload");   /* nothing made until the first upload */
    t->heights = make_texture(d->gpu, SDL_GPU_TEXTUREFORMAT_R32_FLOAT, SDL_GPU_TEXTUREUSAGE_SAMPLER, t->texels, t->level_count, "terrain.height");
    t->albedo = make_texture(d->gpu, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, 1, 1, "terrain.albedo");
    const SDL_GPUSamplerCreateInfo nearest = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .max_lod = 1000.0f,
    };
    const SDL_GPUSamplerCreateInfo filtered = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .max_lod = 1000.0f,
    };
    t->height_sampler = gpu_create_sampler(d->gpu, &nearest, "terrain.sampler");
    t->albedo_sampler = gpu_create_sampler(d->gpu, &filtered, "terrain.sampler");
    t->indices = depth3_terrain_make_indices(d, "terrain.indices");
    if (t->heights == NULL || t->albedo == NULL || t->height_sampler == NULL || t->albedo_sampler == NULL || t->indices == NULL) {
        return false;
    }
    static const Uint8 WHITE[4] = { 255, 255, 255, 255 };
    if (!send_albedo(t, t->albedo, false, WHITE, 0, 0, 1, 1)) return false;
    /* Every level, all heights 0: a texture's first contents are undefined. */
    Depth3TerrainRect rects[16];
    for (int l = 0; l < t->level_count; l++) rects[l] = (Depth3TerrainRect){ 0, 0, t->texels >> l, t->texels >> l };
    return send_levels(t, rects, t->level_count);
}

bool depth3_terrain_init(Depth3Terrain *t, Depth3 *d, int texels, float metres_per_texel)
{
    SDL_memset(t, 0, sizeof *t);
    const bool power_of_two = texels > 0 && (texels & (texels - 1)) == 0;
    if (d == NULL || !power_of_two || texels < DEPTH3_TERRAIN_MIN_TEXELS || texels > DEPTH3_TERRAIN_MAX_TEXELS ||
        !(metres_per_texel > 0.0f)) {
        SDL_Log("depth3: a terrain needs a power of two of texels (%d .. %d) and metres a texel above 0",
                DEPTH3_TERRAIN_MIN_TEXELS, DEPTH3_TERRAIN_MAX_TEXELS);
        return false;
    }
    t->texels = texels;
    t->metres_per_texel = metres_per_texel;
    while ((texels >> t->level_count) > 0) t->level_count++;   /* N, N/2 ... 1: log2(N) + 1 levels */
    const size_t floats = depth3_terrain_level_offset(texels, t->level_count);
    t->levels = SDL_calloc(floats, sizeof(float));   /* calloc: every height 0 */
    if (t->levels == NULL || !depth3_terrain_bounds_init(t)) {
        depth3_terrain_release(t);
        return false;
    }
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copy is the terrain */
    if (!enable_terrain(d) || !make_gpu_side(t, d)) {
        SDL_Log("depth3: the terrain's GPU side failed: %s", SDL_GetError());
        depth3_terrain_release(t);
        return false;
    }
    return true;
}

static bool rect_ok(const Depth3Terrain *t, const void *data, int x0, int z0, int w, int h)
{
    return t->levels != NULL && data != NULL && w > 0 && h > 0 && x0 >= 0 && z0 >= 0 && x0 + w <= t->texels &&
           z0 + h <= t->texels;
}

bool depth3_terrain_upload(Depth3Terrain *t, const float *heights, int x0, int z0, int w, int h)
{
    if (!rect_ok(t, heights, x0, z0, w, h)) {
        SDL_Log("depth3: a terrain upload outside the field (%d, %d, %d x %d)", x0, z0, w, h);
        return false;
    }
    for (int z = 0; z < h; z++) {
        SDL_memcpy(&t->levels[(size_t)(z0 + z) * (size_t)t->texels + (size_t)x0], &heights[(size_t)z * (size_t)w],
                   (size_t)w * sizeof(float));
    }
    Depth3TerrainRect rects[16] = { { x0, z0, w, h } };   /* 16 levels: room for 2^15 texels */
    depth3_terrain_rebuild_levels(t, rects);
    depth3_terrain_rebuild_bounds(t, &rects[0]);   /* the culling's lowest and highest heights */
    return send_levels(t, rects, t->level_count);
}

bool depth3_terrain_upload_albedo(Depth3Terrain *t, const Uint8 *rgba, int x0, int z0, int w, int h)
{
    if (!rect_ok(t, rgba, x0, z0, w, h)) {
        SDL_Log("depth3: a terrain colour upload outside the field (%d, %d, %d x %d)", x0, z0, w, h);
        return false;
    }
    if (t->gpu == NULL) return true;   /* CPU only: no colours kept */
    if (!t->has_albedo) {
        /* The first: a texture the field's size, white, with the rectangle in it. */
        const size_t n = (size_t)t->texels;
        Uint8 *white = SDL_malloc(n * n * 4);
        SDL_GPUTexture *tex = make_texture(t->gpu, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                           SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, t->texels, t->level_count, "terrain.albedo");
        bool ok = white != NULL && tex != NULL;
        if (ok) {
            SDL_memset(white, 255, n * n * 4);
            for (int z = 0; z < h; z++) SDL_memcpy(&white[((size_t)(z0 + z) * n + (size_t)x0) * 4], &rgba[(size_t)z * (size_t)w * 4], (size_t)w * 4);
            ok = send_albedo(t, tex, true, white, 0, 0, t->texels, t->texels);
        }
        SDL_free(white);
        if (!ok) {
            if (tex != NULL) gpu_release_texture(t->gpu, tex);
            return false;
        }
        gpu_release_texture(t->gpu, t->albedo);   /* the 1 x 1 white one */
        t->albedo = tex;
        t->has_albedo = true;
        return true;
    }
    return send_albedo(t, t->albedo, true, rgba, x0, z0, w, h);
}

void depth3_terrain_release(Depth3Terrain *t)
{
    if (t->gpu != NULL) {
        if (t->heights != NULL) gpu_release_texture(t->gpu, t->heights);
        if (t->albedo != NULL) gpu_release_texture(t->gpu, t->albedo);
        if (t->height_sampler != NULL) gpu_release_sampler(t->gpu, t->height_sampler);
        if (t->albedo_sampler != NULL) gpu_release_sampler(t->gpu, t->albedo_sampler);
        if (t->indices != NULL) gpu_release_buffer(t->gpu, t->indices);
        gpu_staging_release(&t->staging);
    }
    SDL_free(t->levels);
    SDL_free(t->bounds);
    SDL_memset(t, 0, sizeof *t);
}

/* ---- Each frame --------------------------------------------------------------------------- */

void depth3_terrain_draw(Depth3 *d, const Depth3Terrain *t, const Depth3TerrainLook *look)
{
    if (!d->in_frame || t->levels == NULL || d->terrain_count >= DEPTH3_MAX_TERRAINS) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        d->terrain_count++;   /* counted, not expanded */
        return;
    }
    if (t->indices == NULL || d->terrains == NULL) {
        d->instances_dropped++;
        return;
    }
    d->terrains[d->terrain_count++] = (Depth3TerrainItem){ t, *look, d->cast_end == UINT32_MAX };
}

static void set4(float *out, float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

static RingUniforms ring_uniforms(const Depth3TerrainItem *item, const Depth3TerrainRing *r, Vec3 eye)
{
    const Depth3TerrainLook *k = &item->look;
    RingUniforms u;
    set4(u.ring, (float)r->corner_x, (float)r->corner_z, r->spacing, (float)DEPTH3_TERRAIN_GRID);
    set4(u.lod, (float)r->level, (float)r->step, (float)r->coarse_level, (float)r->coarse_step);
    set4(u.morph, (float)DEPTH3_TERRAIN_MORPH_START, (float)DEPTH3_TERRAIN_MORPH_CELLS, r->morphs ? 1.0f : 0.0f,
         k->curve_radius > 0.0f ? 0.5f / k->curve_radius : 0.0f);
    set4(u.eye, eye.x, eye.y, eye.z, (float)item->terrain->texels);
    set4(u.tint, k->tint.r, k->tint.g, k->tint.b, item->terrain->metres_per_texel);
    return u;
}

/* Ring 'r''s blocks that may be drawn in pass 'p' (d->cull: bit 0 the
 * main pass, 1 + c shadow map c), each run of neighbouring ones in one draw. */
static void draw_blocks(Depth3 *d, SDL_GPURenderPass *pass, const Depth3TerrainItem *item, const Depth3TerrainRing *r,
                        Vec3 eye, int p)
{
    const Uint32 *starts = depth3_terrain_block_starts(r->hole);
    const Uint32 base = depth3_terrain_first_index(r->hole);
    Uint32 run_start = 0, run_end = 0;   /* the stretch of the list waiting to be drawn (empty: equal) */
    for (int b = 0; b < BLOCK_COUNT; b++) {
        if (starts[b + 1] == starts[b]) continue;   /* all hole */
        Vec3 lo, hi;
        depth3_terrain_block_box(item->terrain, &item->look, eye, r, b % DEPTH3_TERRAIN_BLOCKS, b / DEPTH3_TERRAIN_BLOCKS, &lo, &hi);
        const bool shown = (depth3_cull_box(&d->cull, lo, hi, p > 0) & (1u << p)) != 0;
        if (p == 0) d->cull.counts.blocks++;
        if (!shown) continue;
        if (p == 0) d->cull.counts.blocks_main++; else d->cull.counts.blocks_shadow++;
        if (run_end != starts[b]) {   /* not next to the waiting stretch: draw that first */
            if (run_end > run_start) SDL_DrawGPUIndexedPrimitives(pass, run_end - run_start, 1, base + run_start, 0, 0);
            run_start = starts[b];
        }
        run_end = starts[b + 1];
    }
    if (run_end > run_start) SDL_DrawGPUIndexedPrimitives(pass, run_end - run_start, 1, base + run_start, 0, 0);
}

/* The rings of one terrain, the pipeline already bound and its block 0
 * pushed, into pass 'p' (as draw_blocks). 'reach' > 0: rings wholly
 * farther than that from the eye are left out. */
static void draw_rings(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3TerrainItem *item, Vec3 eye,
                       float reach, int p)
{
    const Depth3Terrain *t = item->terrain;
    const SDL_GPUTextureSamplerBinding samplers[2] = {
        { .texture = t->heights, .sampler = t->height_sampler },
        { .texture = t->albedo, .sampler = t->albedo_sampler },
    };
    SDL_BindGPUVertexSamplers(pass, 0, samplers, 2);
    const SDL_GPUBufferBinding indices = { .buffer = t->indices, .offset = 0 };
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
    const int n = depth3_terrain_rings(t, &item->look, eye, rings);
    for (int k = 0; k < n; k++) {
        /* Ring k begins where ring k - 1 ends: at least (cells / 2 - 1) of its cells from the eye. */
        const float nearest = k == 0 ? 0.0f : (float)(DEPTH3_TERRAIN_HALF - 1) * rings[k - 1].spacing;
        if (reach > 0.0f && nearest > reach) break;
        const RingUniforms u = ring_uniforms(item, &rings[k], eye);
        SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
        draw_blocks(d, pass, item, &rings[k], eye, p);
    }
}

void depth3_terrain_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                                const float *sun_matrix, int cascade)
{
    if (d->terrain_count == 0 || d->terrain_shadow_pipeline == NULL || d->terrains == NULL) return;
    if ((d->cull.skip & RENDERER_SKIP_TERRAIN) != 0) return;
    /* What can reach the shadow maps: the far map's middle is 0.4 of its range
     * ahead, its corners sqrt(2) ranges out, and it looks shadow_depth along the sun. */
    const float far = SDL_max(scene->shadow_far_range, scene->shadow_range);
    const float reach = far * (0.4f + 1.4143f) + SDL_max(scene->shadow_depth, 1.0f);
    SDL_BindGPUGraphicsPipeline(pass, d->terrain_shadow_pipeline);
    SDL_PushGPUVertexUniformData(cmd, 0, sun_matrix, 16 * sizeof(float));
    for (int i = 0; i < d->terrain_count; i++) {
        if (d->terrains[i].casts) draw_rings(d, pass, cmd, &d->terrains[i], scene->eye, reach, 1 + cascade);
    }
}

void depth3_terrain_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                             const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    if (d->terrain_count == 0 || d->terrain_pipeline == NULL || d->terrains == NULL) return;
    if ((d->cull.skip & RENDERER_SKIP_TERRAIN) != 0) return;
    SDL_BindGPUGraphicsPipeline(pass, d->terrain_pipeline);
    for (int i = 0; i < d->terrain_count; i++) {
        const Depth3TerrainLook *k = &d->terrains[i].look;
        Depth3FragmentUniforms own = *fu;   /* a copy (about 1 KB on the stack) with this ground's materials */
        set4(own.terrain, k->flat_material, k->steep_material, k->steep_below, SDL_max(k->blend, 0.0f));
        depth3_bind_lit(d, pass, cmd, vu, &own);
        draw_rings(d, pass, cmd, &d->terrains[i], scene->eye, 0.0f, 0);
    }
}
