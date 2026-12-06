/* =============================================================================
 * render3d/depth3d_reflect.c: REFLECTIONS of the lit pass: the sky's cube map
 * and the shine of a material
 *
 * A shiny face (depth3_material_shine) mirrors what is round it. What is
 * round it, here, is the SKY: drawn into a CUBE MAP (six square pictures,
 * the faces of a cube round the eye, one for each of +x, -x, +y, -y, +z,
 * -z) that the face's shader reads along the reflected ray
 * (engine_depth3d.frag: shiny). Smaller copies of each face (MIPMAPS, each
 * half the size of the one before, made by the GPU from the first) give the
 * blurred mirror of a satin surface: the lower the gloss, the smaller the
 * copy read. The way games of the late 2000s made metal read as metal.
 *
 * THE BAKE draws the engine's own sky box (Depth3Scene.sky_box) six times,
 * through the lit pass's own pipeline and shader, from the eye, a 90-degree
 * view along each axis into one face: the cube holds exactly the sky the
 * frame shows, from the same lines of shader. It runs before the main pass
 * of the frame that asks, and again only when the sky CHANGES: a hash of the
 * scene's uniform rows that the sky reads (its colours, the sun, the planet,
 * the look, a black hole, a wormhole) is kept, and a frame whose hash is the
 * same draws nothing. The sky is a function of direction alone, so the
 * eye's moving never calls for a new one (but with a planet's air,
 * render3d/depth3d_air.h, its height does: in steps of 9 %). On purpose: a black hole's disc
 * turning (its clock) and a planet sky's clouds drifting (the time) are left
 * out of the hash: the reflection keeps the moment it was drawn.
 *
 * The faces' orientation is the GPU's cube convention (the same in Vulkan,
 * Metal and Direct3D): face +x is seen looking along +x with +y up and -z to
 * the right; +y looking up with -z up; -y looking down with +z up; and so
 * on (FACES below). A picture's top row is its first, as a render target's.
 *
 * While the cube is drawn, a 1-texel STAND-IN is bound where the shader
 * reads the cube (a texture is never read and drawn into at once); the
 * stand-in is also bound while no cube is made (no scene has asked), and
 * the shader reads neither then (reflect_info.x is 0).
 *
 * Ownership: the cube, its stand-in, sampler and pipeline are the Depth3's,
 * made here (depth3_reflect_init, depth3_reflect_bake) and released by
 * depth3_reflect_release (depth3_shutdown).
 * ============================================================================= */

#include "render3d/depth3d.h"

#include <SDL3/SDL.h>
#include "render/gpu_ledger.h"
#include "render/postfx.h"   /* POSTFX_HDR_FORMAT: the pass's colour format */
#include "render3d/depth3d_internal.h"

/* The way each face looks and its up, in the GPU's order (+x, -x, +y, -y,
 * +z, -z). The right is up x forward (the engine's basis: right, up,
 * forward), which gives the convention in the header. */
static const float FACES[6][2][3] = {
    { { 1, 0, 0 },  { 0, 1, 0 } },
    { { -1, 0, 0 }, { 0, 1, 0 } },
    { { 0, 1, 0 },  { 0, 0, -1 } },
    { { 0, -1, 0 }, { 0, 0, 1 } },
    { { 0, 0, 1 },  { 0, 1, 0 } },
    { { 0, 0, -1 }, { 0, 1, 0 } },
};

/* ---- The shine of a material ------------------------------------------------- */

/* A 0..1 value to the nearest of DEPTH3_SHINE_STEPS steps. */
static int shine_step(float value)
{
    return (int)(SDL_clamp(value, 0.0f, 1.0f) * (float)DEPTH3_SHINE_STEPS + 0.5f);
}

float depth3_material_shine(float code, float shine, float gloss)
{
    const int s = shine_step(shine);
    if (s == 0) return code;   /* no shine: the code as it was */
    return code + (float)(DEPTH3_CODE_SHINE * (s + (DEPTH3_SHINE_STEPS + 1) * shine_step(gloss)));
}

void depth3_set_shine(Depth3 *d, float shine, float gloss)
{
    d->shine_code = depth3_material_shine(0.0f, shine, gloss);
}

/* ---- The cube map -------------------------------------------------------------- */

bool depth3_reflect_init(Depth3 *d)
{
    const SDL_GPUSamplerCreateInfo sampler = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_lod = 16.0f,
    };
    d->sky_cube_sampler = gpu_create_sampler(d->gpu, &sampler, "depth3.sky_cube");
    const SDL_GPUTextureCreateInfo none = {
        .type = SDL_GPU_TEXTURETYPE_CUBE, .format = POSTFX_HDR_FORMAT,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = 1, .height = 1, .layer_count_or_depth = 6, .num_levels = 1,
    };
    d->sky_cube_none = gpu_create_texture(d->gpu, &none, "depth3.sky_cube_none");
    return d->sky_cube_sampler != NULL && d->sky_cube_none != NULL;
}

static void release_cube(Depth3 *d)
{
    if (d->sky_cube != NULL) gpu_release_texture(d->gpu, d->sky_cube);
    d->sky_cube = NULL;
    d->sky_cube_size = d->sky_cube_levels = 0;
    d->sky_cube_key = 0;
}

void depth3_reflect_release(Depth3 *d)
{
    release_cube(d);
    if (d->sky_cube_none != NULL) gpu_release_texture(d->gpu, d->sky_cube_none);
    if (d->sky_cube_sampler != NULL) gpu_release_sampler(d->gpu, d->sky_cube_sampler);
    if (d->sky_cube_pipeline != NULL) gpu_release_pipeline(d->gpu, d->sky_cube_pipeline);
    d->sky_cube_none = NULL;
    d->sky_cube_sampler = NULL;
    d->sky_cube_pipeline = NULL;
}

SDL_GPUTexture *depth3_reflect_bound(const Depth3 *d)
{
    return d->sky_cube != NULL && !d->sky_cube_baking && d->sky_cube_key != 0 ? d->sky_cube : d->sky_cube_none;
}

/* The cube at 'size' texels a side, made again only when the size changes. */
static bool ensure_cube(Depth3 *d, Uint32 size)
{
    if (d->sky_cube != NULL && d->sky_cube_size == size) return true;
    release_cube(d);
    Uint32 levels = 1;
    while ((size >> levels) > 0u) levels++;   /* down to 1 x 1: log2(size) + 1 */
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_CUBE, .format = POSTFX_HDR_FORMAT,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = size, .height = size, .layer_count_or_depth = 6, .num_levels = levels,
    };
    d->sky_cube = gpu_create_texture(d->gpu, &info, "depth3.sky_cube");
    if (d->sky_cube == NULL) {
        SDL_Log("depth3: the sky's cube map (%u texels) failed: %s", (unsigned)size, SDL_GetError());
        return false;
    }
    d->sky_cube_size = size;
    d->sky_cube_levels = levels;
    return true;
}

/* FNV-1a over the uniform rows the sky reads: those that do not are
 * zeroed in a copy first (see the header: the eye, the light on faces, the
 * shadow, the details, the lights' grid, the ground, a black hole's clock,
 * this row). 'size' is in it too. Never 0 (0 is "nothing drawn"). */
static Uint64 sky_key(const Depth3FragmentUniforms *u, Uint32 size)
{
    Depth3FragmentUniforms k = *u;   /* a copy: the frame's own is not touched */
    SDL_memset(k.eye_time, 0, sizeof k.eye_time);
    SDL_memset(k.ambient, 0, sizeof k.ambient);
    SDL_memset(k.sky_up, 0, sizeof k.sky_up);
    SDL_memset(k.shadow, 0, sizeof k.shadow);
    SDL_memset(k.detail, 0, sizeof k.detail);
    SDL_memset(k.detail_scale, 0, sizeof k.detail_scale);
    SDL_memset(k.light_grid, 0, sizeof k.light_grid);
    SDL_memset(k.light_depth, 0, sizeof k.light_depth);
    SDL_memset(k.terrain, 0, sizeof k.terrain);
    SDL_memset(k.reflect_info, 0, sizeof k.reflect_info);
    k.hole_frame[1] = 0.0f;
    /* A planet's air (depth3d_air.h) is seen differently from each height:
     * the eye's height counts, in steps of an eighth of a doubling (the sky
     * drawn again every 9 % of height climbed, not every frame). */
    if (u->air_centre[3] > 0.0f) {
        const float dx = u->eye_time[0] - u->air_centre[0], dy = u->eye_time[1] - u->air_centre[1];
        const float dz = u->eye_time[2] - u->air_centre[2];
        const float height = SDL_max(SDL_sqrtf(dx * dx + dy * dy + dz * dz) - u->air_centre[3], 0.0f);
        k.eye_time[0] = SDL_floorf(SDL_logf(height + 1.0f) * (8.0f / 0.6931472f));   /* log2 = ln / ln 2 */
    }
    const Uint8 *bytes = (const Uint8 *)&k;
    Uint64 h = 1469598103934665603ull ^ size;
    for (size_t i = 0; i < sizeof k; i++) h = (h ^ bytes[i]) * 1099511628211ull;
    return h != 0 ? h : 1;
}

/* Clears the stand-in to black once, so it never holds what the GPU left there. */
static void clear_none(Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    if (d->sky_cube_none_clear) return;
    for (Uint32 face = 0; face < 6; face++) {
        const SDL_GPUColorTargetInfo target = {
            .texture = d->sky_cube_none, .layer_or_depth_plane = face,
            .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f }, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        };
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
        if (pass != NULL) SDL_EndGPURenderPass(pass);
    }
    d->sky_cube_none_clear = true;
}

/* Draws the sky box into face 'face' of the cube, from the scene's eye. */
static void bake_face(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, const Depth3FragmentUniforms *u,
                      Uint32 face)
{
    Depth3Scene view = *scene;   /* a copy: only its camera changes */
    const Vec3 forward = vec3(FACES[face][0][0], FACES[face][0][1], FACES[face][0][2]);
    const Vec3 up = vec3(FACES[face][1][0], FACES[face][1][1], FACES[face][1][2]);
    view.view = (Basis3){ .right = vec3_cross(up, forward), .up = up, .forward = forward };
    view.fov_x = 0.5f * SDL_PI_F;   /* 90 degrees: the face's edges meet the next faces' */
    Depth3VertexUniforms vu;
    SDL_memset(&vu, 0, sizeof vu);
    depth3_view_projection(&view, 1.0f, vu.view_projection);
    const SDL_GPUColorTargetInfo target = {
        .texture = d->sky_cube, .layer_or_depth_plane = face, .mip_level = 0,
        .clear_color = { 0.0f, 0.0f, 0.0f, 1.0f }, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        .cycle = face == 0,   /* the first face may take a fresh texture while last frame's is still read */
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    if (pass == NULL) {
        SDL_Log("depth3: the sky's cube face %u: SDL_BeginGPURenderPass failed: %s", (unsigned)face, SDL_GetError());
        return;
    }
    SDL_BindGPUGraphicsPipeline(pass, d->sky_cube_pipeline);
    const SDL_GPUBufferBinding binding = { .buffer = d->vertex_buffer, .offset = 0 };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    depth3_bind_lit(d, pass, cmd, &vu, u);
    depth3_space_push_world(cmd);   /* the block Space: the sky is placed by the world */
    SDL_DrawGPUPrimitives(pass, d->sky_count, 1, d->count, 0);   /* the sky box: after the frame's vertices */
    SDL_EndGPURenderPass(pass);
}

void depth3_reflect_bake(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, Depth3FragmentUniforms *u)
{
    clear_none(d, cmd);
    if (scene->sky_cube <= 0) return;   /* no reflections asked for: reflect_info stays 0 */
    const Uint32 size = (Uint32)SDL_clamp(scene->sky_cube, 16, 1024);
    if (!ensure_cube(d, size)) return;
    if (d->sky_cube_pipeline == NULL) d->sky_cube_pipeline = depth3_make_sky_cube_pipeline(d);
    const Uint64 key = sky_key(u, size);
    if (key != d->sky_cube_key && d->sky_count > 0 && d->sky_cube_pipeline != NULL) {
        d->sky_cube_baking = true;   /* depth3_bind_lit binds the stand-in meanwhile */
        for (Uint32 face = 0; face < 6; face++) bake_face(d, cmd, scene, u, face);
        d->sky_cube_baking = false;
        if (d->sky_cube_levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, d->sky_cube);
        d->sky_cube_key = key;
    }
    if (d->sky_cube_key != 0) {
        u->reflect_info[0] = 1.0f;
        u->reflect_info[1] = (float)(d->sky_cube_levels - 1);
        u->reflect_info[2] = SDL_max(scene->reflect_strength, 0.0f);
    }
}
