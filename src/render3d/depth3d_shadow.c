/* =============================================================================
 * render3d/depth3d_shadow.c: the sun's shadows (see depth3d.h and
 * depth3d_shadow.h)
 *
 * THE IDEA (a "shadow map"). Before the frame is drawn, the scene is drawn
 * once more as the SUN sees it, keeping only depth: for every texel of a
 * square texture, how near to the sun the nearest surface is. Drawing the
 * frame, each pixel asks: am I farther from the sun than what the sun saw
 * here? Then something stands between me and the sun: I am in shadow, and
 * the sun's light is left out (the ambient and the lamps stay).
 *
 * THE SUN'S VIEW is ORTHOGRAPHIC (parallel rays: the sun is very far), a
 * square 2 x shadow_range metres wide round the eye, a little ahead of it
 * (where the player looks matters most). A second, FAR square round it
 * (shadow_far_range) has the same texels spread wider: softer shadows for
 * the towers and buildings farther off. The two are drawn side by side in
 * one texture (two "cascades"). Beyond the far one there is no shadow; its
 * edge fades out so it never shows as a line.
 *
 * NO SHIMMER: if the square slid smoothly with the eye, every shadow's edge
 * would land on texels differently each frame and crawl. So its centre
 * moves in WHOLE texels only (depth3_shadow_matrix rounds it). The texels
 * are counted from the WORLD's zero (Depth3Scene.origin, in doubles), not
 * the floats': a world drawn round a floating origin that moves keeps every
 * shadow's edge on the same texel across the move.
 *
 * NO "ACNE": a lit face tested against its own depth would shadow itself in
 * stripes (the depth's rounding). Two biases: the shadow pass pushes depth
 * away by the face's slope to the sun (the pipeline's slope bias), and
 * engine_depth3d.vert moves each point out along its normal before the test.
 *
 * SOFT EDGES: the sampler is a COMPARE sampler: the GPU compares four
 * texels with the pixel's depth and blends the answers (0 shadow .. 1 lit);
 * engine_depth3d.frag takes nine such samples round the point (PCF).
 *
 * OWNERSHIP: every object here belongs to the Depth3 (released by
 * depth3_shadow_release, called by depth3_shutdown).
 * ============================================================================= */
#include "render3d/depth3d_shadow.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/depth3d_internal.h"   /* the pipeline makers; the meshes' shadow draws */
#include "render3d/skin3d_internal.h"    /* the skinned copies' shadow hooks */
#include "render3d/depth3d_blocks_internal.h"   /* a block world's shadow hooks */

#include <stddef.h>          /* offsetof */

#include "render/shader.h"

/* The sun's directions: 'l' towards the sun, 'x' and 'y' across the map. */
static void sun_axes(Vec3 sun_dir, Vec3 *l, Vec3 *x, Vec3 *y)
{
    *l = vec3_normalise(sun_dir, vec3(0.0f, 1.0f, 0.0f));
    /* Any direction not along the sun's gives a right angle to it. */
    const Vec3 ref = SDL_fabsf(l->y) < 0.99f ? vec3(0.0f, 1.0f, 0.0f) : vec3(0.0f, 0.0f, 1.0f);
    *x = vec3_normalise(vec3_cross(ref, *l), vec3(1.0f, 0.0f, 0.0f));
    *y = vec3_cross(*l, *x);   /* both length 1 and at right angles: so is their cross product */
}

Uint32 depth3_shadow_texels(const Depth3Scene *scene)
{
    if (scene->shadow_map_size <= 0) return 0u;
    return (Uint32)SDL_clamp(scene->shadow_map_size, DEPTH3_SHADOW_MIN_TEXELS, DEPTH3_SHADOW_MAX_TEXELS);
}

/* How far the world place 'origin' lies along 'axis' past a whole number of texels: 0 .. texel. */
static float texel_rest(DVec3 origin, Vec3 axis, float texel)
{
    const double along = origin.x * (double)axis.x + origin.y * (double)axis.y + origin.z * (double)axis.z;
    const double t = (double)texel;
    return (float)(along - SDL_floor(along / t) * t);
}

void depth3_shadow_matrix(const Depth3Scene *scene, int cascade, float out[16])
{
    Vec3 l, ax, ay;
    sun_axes(scene->sun_dir, &l, &ax, &ay);
    const Vec3 fwd = scene->view.forward;   /* roll does not move it: the map fits round where the eye looks */
    const float near_range = SDL_max(scene->shadow_range, 1.0f);
    const float range = cascade > 0 ? SDL_max(scene->shadow_far_range, near_range) : near_range;
    const float depth = SDL_max(scene->shadow_depth, 1.0f);
    const Uint32 texels = depth3_shadow_texels(scene);   /* the size the map is MADE with, so the snap matches its texels */
    const float size = texels > 0u ? (float)texels : 1024.0f;
    /* The middle: 40% of the range ahead of the eye, flattened to the
     * ground's plane (looking down must not move it under the feet). */
    Vec3 ahead = vec3_normalise(vec3(fwd.x, 0.0f, fwd.z), vec3(0.0f, 0.0f, 1.0f));
    const Vec3 c = vec3_add(scene->eye, vec3_scale(ahead, range * 0.4f));
    /* Snapped to whole texels across the map, counted from the world's zero: 'off' is how far the origin's own
     * place along the axis is past a whole texel (in doubles: it may be millions of metres; 0 when it is the
     * floats' zero, and then x + 0 is x to the bit). */
    const float texel = 2.0f * range / size;
    const float offx = texel_rest(scene->origin, ax, texel), offy = texel_rest(scene->origin, ay, texel);
    const float cx = SDL_floorf((vec3_dot(ax, c) + offx) / texel + 0.5f) * texel - offx;
    const float cy = SDL_floorf((vec3_dot(ay, c) + offy) / texel + 0.5f) * texel - offy;
    const float cz = vec3_dot(l, c);
    /* Rows: clip x, y, z, w (see depth3_view_projection for the storing). */
    const float rows[4][4] = {
        { ax.x / range, ax.y / range, ax.z / range, -cx / range },
        { ay.x / range, ay.y / range, ay.z / range, -cy / range },
        { -l.x / (2.0f * depth), -l.y / (2.0f * depth), -l.z / (2.0f * depth), (cz + depth) / (2.0f * depth) },
        { 0.0f, 0.0f, 0.0f, 1.0f },
    };
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) out[col * 4 + row] = rows[row][col];
    }
}

/* ---- GPU objects ---------------------------------------------------------- */

void depth3_shadow_release(Depth3 *d)
{
    if (d->gpu == NULL) return;
    if (d->shadow_pipeline != NULL) gpu_release_pipeline(d->gpu, d->shadow_pipeline);
    if (d->mesh_shadow_pipeline != NULL) gpu_release_pipeline(d->gpu, d->mesh_shadow_pipeline);
    if (d->terrain_shadow_pipeline != NULL) gpu_release_pipeline(d->gpu, d->terrain_shadow_pipeline);
    depth3_model_shadow_release(d);   /* the models' own (depth3d_model.c) */
    skin3_pass_shadow_release(d);     /* the skinned copies' own (skin3d_gpu.c) */
    if (d->shadow_map != NULL) gpu_release_texture(d->gpu, d->shadow_map);
    if (d->shadow_sampler != NULL) gpu_release_sampler(d->gpu, d->shadow_sampler);
    d->shadow_pipeline = NULL;
    d->mesh_shadow_pipeline = NULL;
    d->terrain_shadow_pipeline = NULL;
    d->shadow_map = NULL;
    d->shadow_sampler = NULL;
    d->shadow_size = 0;
    /* A new map gives the meshes' and the ground's shadow pipelines one new try. */
    d->mesh_shadow_failed = false;
    d->terrain_shadow_failed = false;
}

/* The first depth format the GPU can both draw into and sample. */
static SDL_GPUTextureFormat shadow_format(SDL_GPUDevice *gpu)
{
    static const SDL_GPUTextureFormat FORMATS[] = { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D16_UNORM };
    const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    for (size_t i = 0; i < SDL_arraysize(FORMATS); i++) {
        if (SDL_GPUTextureSupportsFormat(gpu, FORMATS[i], SDL_GPU_TEXTURETYPE_2D, usage)) return FORMATS[i];
    }
    return SDL_GPU_TEXTUREFORMAT_INVALID;
}

SDL_GPUGraphicsPipeline *depth3_make_shadow_pipeline(Depth3 *d, const char *vertex_shader, Uint32 vertex_samplers,
                                                     Uint32 vertex_uniforms, const SDL_GPUVertexInputState *input,
                                                     float slope_bias)
{
    SDL_GPUShader *vs = shader_load(d->gpu, vertex_shader, SDL_GPU_SHADERSTAGE_VERTEX, vertex_samplers, vertex_uniforms);
    /* engine_shadow3d.frag declares nothing: no sampler, no block (depth only). */
    SDL_GPUShader *fs = shader_load(d->gpu, "engine_shadow3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = *input,   /* a copy of the struct; its arrays are the caller's, read now */
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            /* Depth clip off (the default): a caster nearer the sun than the
             * map's box is flattened onto its edge and still casts. */
            .rasterizer_state = {
                .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE,
                .enable_depth_bias = true, .depth_bias_slope_factor = slope_bias,
                .depth_bias_constant_factor = slope_bias * 0.5f,
            },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,   /* plain depth here: 0 nearest the sun */
                .enable_depth_test = true,
                .enable_depth_write = true,
            },
            .target_info = { .num_color_targets = 0, .depth_stencil_format = d->shadow_format, .has_depth_stencil_target = true },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "depth3.shadow");
        if (pipeline == NULL) SDL_Log("depth3: the shadow pipeline (%s) failed: %s", vertex_shader, SDL_GetError());
    }
    if (vs != NULL) gpu_release_shader(d->gpu, vs);
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

/* The streamed vertices' shadow pipeline. */
static SDL_GPUGraphicsPipeline *make_shadow_pipeline(Depth3 *d, float slope_bias)
{
    const SDL_GPUVertexBufferDescription buffer = {
        .slot = 0, .pitch = sizeof(Depth3Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
    };
    /* Only the position and the material (to leave out the sky, glowing and see-through things). */
    const SDL_GPUVertexAttribute attributes[2] = {
        { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3Vertex, x) },
        { .location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3Vertex, emissive) },
    };
    const SDL_GPUVertexInputState input = {
        .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1,
        .vertex_attributes = attributes, .num_vertex_attributes = 2,
    };
    /* engine_shadow3d.vert: no sampler, one block (Uniforms: mat4 sun_matrix, the 64 bytes pushed per cascade) */
    return depth3_make_shadow_pipeline(d, "engine_shadow3d.vert.spv", 0, 1, &input, slope_bias);
}

/* The shadow objects for this size and bias, made again only on a change.
 * False only when the map itself (or the streamed vertices' pipeline) could
 * not be made. The meshes' and the ground's own shadow pipelines are tried
 * too, but one that fails does not fail the map: that kind of thing then
 * casts no shadow (logged once, where it fails) and the scene is drawn. */
static bool ensure_shadow(Depth3 *d, Uint32 size, float slope_bias)
{
    if (d->shadow_map != NULL && d->shadow_size == size && SDL_fabsf(d->shadow_bias - slope_bias) < 1e-6f) {
        /* The same map; meshes or terrains may have come into use since it was made. */
        depth3_mesh_shadow_init(d, slope_bias);
        depth3_terrain_shadow_init(d, slope_bias);
        depth3_model_shadow_init(d, slope_bias);
        skin3_pass_shadow_init(d, slope_bias);
        depth3_blocks_shadow_init(d, slope_bias);
        return true;
    }
    depth3_shadow_release(d);
    d->shadow_format = shadow_format(d->gpu);
    if (d->shadow_format == SDL_GPU_TEXTUREFORMAT_INVALID) {
        SDL_Log("depth3: the GPU has no depth format it can sample");
        return false;
    }
    const SDL_GPUTextureCreateInfo tex = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = d->shadow_format,
        .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = size * DEPTH3_SHADOW_CASCADES, .height = size, .layer_count_or_depth = 1, .num_levels = 1,
        .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    /* LINEAR with a compare: four texels compared and blended (soft edges).
     * Outside the map: the edge texels (the shader fades out before). */
    const SDL_GPUSamplerCreateInfo samp = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,   /* lit when the pixel's depth <= what the sun saw */
        .enable_compare = true,
    };
    d->shadow_map = gpu_create_texture(d->gpu, &tex, "depth3.shadow");   /* render/gpu_ledger.h: counted */
    d->shadow_sampler = gpu_create_sampler(d->gpu, &samp, "depth3.shadow");
    d->shadow_pipeline = make_shadow_pipeline(d, slope_bias);
    if (d->shadow_map == NULL || d->shadow_sampler == NULL || d->shadow_pipeline == NULL) {
        SDL_Log("depth3: shadow set-up failed: %s", SDL_GetError());
        depth3_shadow_release(d);
        return false;
    }
    d->shadow_size = size;
    d->shadow_bias = slope_bias;
    /* the meshes' and the ground's own, if they are in use */
    depth3_mesh_shadow_init(d, slope_bias);
    depth3_terrain_shadow_init(d, slope_bias);
    depth3_model_shadow_init(d, slope_bias);
    skin3_pass_shadow_init(d, slope_bias);
    depth3_blocks_shadow_init(d, slope_bias);
    return true;
}

bool depth3_shadow_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, const float *sun_matrices)
{
    /* Shadows off: a tiny map, cleared and unused (the main pass still binds one). */
    const bool on = scene->shadow_map_size > 0 && scene->shadow_strength > 0.0f;
    const bool skip = (d->cull.skip & RENDERER_SKIP_SHADOW) != 0;   /* the benchmark: an empty map, measured */
    const Uint32 size = on ? depth3_shadow_texels(scene) : 16u;
    if (!ensure_shadow(d, size, scene->shadow_slope_bias)) return false;
    const SDL_GPUDepthStencilTargetInfo target = {
        .texture = d->shadow_map,
        .clear_depth = 1.0f,   /* nothing: as far from the sun as can be */
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE,   /* kept: the main pass reads it */
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle = true,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &target);
    if (pass == NULL) {
        SDL_Log("depth3: the shadow pass failed: %s", SDL_GetError());
        return false;
    }
    const Uint32 casters = (d->cull.skip & RENDERER_SKIP_STREAM) != 0 ? 0u : SDL_min(d->cast_end, d->count);
    if (on && !skip && (casters > 0 || d->instance_count > 0 || d->gpu_run_count > 0 || d->terrain_count > 0 || d->model_count > 0 || d->skin_count > 0 ||
                       depth3_blocks_casts(d))) {
        /* Each cascade into its half of the texture: the viewport maps the
         * map's -1..1 there, the scissor keeps every pixel inside it. */
        for (int c = 0; c < DEPTH3_SHADOW_CASCADES; c++) {
            const SDL_GPUViewport view = { .x = (float)(size * (Uint32)c), .y = 0.0f, .w = (float)size, .h = (float)size,
                                           .min_depth = 0.0f, .max_depth = 1.0f };
            const SDL_Rect clip = { (int)(size * (Uint32)c), 0, (int)size, (int)size };
            SDL_SetGPUViewport(pass, &view);
            SDL_SetGPUScissor(pass, &clip);
            if (casters > 0) {
                SDL_BindGPUGraphicsPipeline(pass, d->shadow_pipeline);
                const SDL_GPUBufferBinding binding = { .buffer = d->vertex_buffer, .offset = 0 };
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                SDL_PushGPUVertexUniformData(cmd, 0, sun_matrices + 16 * c, 16 * sizeof(float));
                SDL_DrawGPUPrimitives(pass, casters, 1, 0, 0);
            }
            depth3_mesh_draw_shadow(d, pass, cmd, sun_matrices + 16 * c, c);   /* the casting instances (depth3d_mesh.c) */
            depth3_model_draw_shadow(d, pass, cmd, sun_matrices + 16 * c, c);   /* the casting model copies (depth3d_model.c) */
            skin3_pass_draw_shadow(d, pass, cmd, sun_matrices + 16 * c, c);     /* the casting skinned copies (skin3d_gpu.c) */
            depth3_terrain_draw_shadow(d, pass, cmd, scene, sun_matrices + 16 * c, c);   /* the ground (depth3d_terrain_gpu.c) */
            depth3_blocks_draw_shadow(d, pass, cmd, sun_matrices + 16 * c, c);   /* a block world's casting sections */
        }
    }
    SDL_EndGPURenderPass(pass);
    return true;
}
