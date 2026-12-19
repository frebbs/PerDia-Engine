/* =============================================================================
 * render3d/depth3d.c: the depth-buffered 3D pass (see depth3d.h)
 *
 * It uses the renderer only through its functions for a game's own pass
 * (renderer_gpu, renderer_frame_commands, renderer_scene_width,
 * renderer_is_collecting), its PostFx HDR format and the shader loader.
 * ============================================================================= */
#include "render3d/depth3d.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/depth3d_shadow.h"   /* the sun's shadow pass */
#include "render3d/depth3d_detail.h"   /* the surface detail pictures */
#include "render3d/depth3d_surface.h"  /* depth3_material_surface: a polygon's textured surface */
#include "render3d/depth3d_internal.h"
#include "render3d/skin3d_internal.h"   /* skinned copies: their hooks (skin3d_gpu.c) */ /* the uniform blocks, the pipeline makers, the GPU geometry's hooks */
#include "render3d/depth3d_blend_internal.h"   /* the blended sub-pass's hooks (render3d/depth3d_blend.h) */
#include "render3d/depth3d_volume_internal.h"  /* the volumes' hooks (render3d/depth3d_volume.h) */
#include "render3d/depth3d_points_internal.h"  /* the point sets' hooks (render3d/depth3d_points.h) */
#include "render3d/depth3d_particles_internal.h"   /* the particles' hooks (render3d/depth3d_particles.h) */
#include "render3d/depth3d_field_internal.h"   /* the height fields' hooks (render3d/depth3d_field.h) */
#include "render3d/depth3d_sea_internal.h"     /* a planet's sea: its block of the lit shader (render3d/depth3d_sea.h) */
#include "render3d/depth3d_lamp_shadow_internal.h"   /* the lamps' shadows' hooks (render3d/depth3d_lamp_shadow.h) */
#include "render3d/depth3d_decals_internal.h"   /* the decals' hooks (render3d/depth3d_decals.h) */
#include "render3d/depth3d_probes_internal.h"   /* the irradiance probes' hooks (render3d/depth3d_probes.h) */
#include "render3d/depth3d_blocks_internal.h"   /* a block world's hooks (render3d/depth3d_blocks.h) */
#include "render3d/blackhole3d.h"      /* the black hole's distance and clock in its own units */

#include <stddef.h>          /* offsetof */

#include "core/config.h"     /* GAME_WIDTH, GAME_HEIGHT */
#include "render/postfx.h"   /* POSTFX_HDR_FORMAT: the 3D picture is HDR like the scene it goes into */
#include "render/shader.h"

/* ---- Pure helpers ----------------------------------------------------------- */

void depth3_view_projection(const Depth3Scene *scene, float aspect, float out[16])
{
    /* The camera's own axes, as the game gave them: rolled or not, the
     * matrix is the same three rows. Copies (Vec3 is a small value). */
    const Vec3 f = scene->view.forward, r = scene->view.right, u = scene->view.up;
    /* How far across the picture a point at distance 1 ahead is: the
     * horizontal field of view gives x; y is scaled by the picture's shape. */
    const float sx = 1.0f / SDL_tanf(scene->fov_x * 0.5f);
    const float sy = sx * aspect;
    const Vec3 e = scene->eye;
    /* Rows of the matrix: clip x, clip y, clip z, clip w. Stored column by
     * column: element [column * 4 + row]. */
    const float rows[4][4] = {
        { r.x * sx, r.y * sx, r.z * sx, -vec3_dot(r, e) * sx },
        { u.x * sy, u.y * sy, u.z * sy, -vec3_dot(u, e) * sy },
        { 0.0f, 0.0f, 0.0f, scene->near },                     /* reversed depth, no far plane */
        { f.x, f.y, f.z, -vec3_dot(f, e) },                   /* w = the distance ahead */
    };
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) out[col * 4 + row] = rows[row][col];
    }
}

bool depth3_project(const Depth3Scene *scene, Vec3 p, Vec2 *screen, float *depth)
{
    float m[16];
    depth3_view_projection(scene, (float)GAME_WIDTH / (float)GAME_HEIGHT, m);
    const float in[4] = { p.x, p.y, p.z, 1.0f };
    float clip[4] = { 0 };
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) clip[row] += m[col * 4 + row] * in[col];
    }
    if (clip[3] < scene->near) return false;
    if (screen != NULL) {
        /* Clip space: -1..1 with +y up; the screen: 0..1920 with y down. */
        screen->x = (clip[0] / clip[3] * 0.5f + 0.5f) * (float)GAME_WIDTH;
        screen->y = (0.5f - clip[1] / clip[3] * 0.5f) * (float)GAME_HEIGHT;
    }
    if (depth != NULL) *depth = clip[2] / clip[3];
    return true;
}

float depth3_material_code(Depth3Pattern pattern, int detail, float strength)
{
    detail = SDL_clamp(detail, 0, DEPTH3_MAX_DETAILS);
    if (detail == 0) return (float)pattern;   /* no detail: the pattern alone, as before details */
    const float step = SDL_clamp(strength, 0.0f, DEPTH3_STRENGTH_MAX) / DEPTH3_STRENGTH_MAX * (float)DEPTH3_STRENGTH_STEPS;
    const int steps = (int)(step + 0.5f);   /* to the nearest step */
    return (float)((int)pattern + DEPTH3_CODE_DETAIL * detail + DEPTH3_CODE_STRENGTH * steps);
}

/* ---- Vertices --------------------------------------------------------------- */

void depth3_begin_collect(Depth3 *d, Depth3Vertex *buffer, Uint32 capacity)
{
    SDL_memset(d, 0, sizeof *d);
    depth3_look_default(&d->look);
    d->collecting = true;
    d->vertices = buffer;
    d->capacity = buffer != NULL ? SDL_min(capacity, (Uint32)DEPTH3_MAX_VERTICES) : 0;
}

void depth3_triangle(Depth3 *d, const Depth3Vertex *a, const Depth3Vertex *b, const Depth3Vertex *c)
{
    if (!d->in_frame || d->vertices == NULL || d->count + 3 > d->capacity) {
        d->dropped += 3;
        return;
    }
    d->vertices[d->count++] = *a;
    d->vertices[d->count++] = *b;
    d->vertices[d->count++] = *c;
    if (d->lamp_shadow != NULL) {   /* a lamp casts: its sums read the caller's corners, never the mapped buffer (slow to read) */
        const Depth3Vertex t[3] = { *a, *b, *c };
        depth3_lamp_shadow_note(d, t, 3);
    }
}

void depth3_vertices(Depth3 *d, const Depth3Vertex *vertices, Uint32 count)
{
    /* count % 3: half a triangle would shift every later vertex of the frame into the wrong triangle. */
    if (!d->in_frame || d->vertices == NULL || count % 3 != 0 || d->count + count > d->capacity) {
        d->dropped += count;
        return;
    }
    SDL_memcpy(&d->vertices[d->count], vertices, count * sizeof *vertices);   /* sizeof *vertices: one vertex's bytes */
    d->count += count;
    if (d->lamp_shadow != NULL) depth3_lamp_shadow_note(d, vertices, count);   /* a lamp casts: the caller's copy is read */
}

void depth3_polygon(Depth3 *d, const Vec3 *points, int count, Vec3 normal, Color albedo, float emissive,
                    Depth3Pattern pattern)
{
    if (count < 3) return;
    /* One template vertex; only the position changes round the fan. */
    Depth3Vertex v = {
        .nx = normal.x, .ny = normal.y, .nz = normal.z,
        .r = albedo.r, .g = albedo.g, .b = albedo.b,
        .emissive = emissive,   /* the code: the pattern and detail, the shine, then the surface in the shine's place if one is set */
        .pattern = depth3_material_surface(depth3_material_code(pattern, d->detail, d->detail_strength) + d->shine_code, d->surface),
        .see_through = d->see_through,
    };
    Depth3Vertex a = v, b = v, c = v;
    a.x = points[0].x; a.y = points[0].y; a.z = points[0].z;
    for (int i = 1; i + 1 < count; i++) {
        b.x = points[i].x;     b.y = points[i].y;     b.z = points[i].z;
        c.x = points[i + 1].x; c.y = points[i + 1].y; c.z = points[i + 1].z;
        depth3_triangle(d, &a, &b, &c);
    }
}

/* ---- GPU set-up --------------------------------------------------------------- */

/* The first depth format of the list the GPU can render to. */
static SDL_GPUTextureFormat pick_depth_format(SDL_GPUDevice *gpu)
{
    static const SDL_GPUTextureFormat FORMATS[] = {
        SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D16_UNORM,
    };
    for (size_t i = 0; i < SDL_arraysize(FORMATS); i++) {
        if (SDL_GPUTextureSupportsFormat(gpu, FORMATS[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
            return FORMATS[i];
        }
    }
    return SDL_GPU_TEXTUREFORMAT_INVALID;
}

SDL_GPUShader *depth3_load_lit_fragment(Depth3 *d)
{
    return shader_load_storage(d->gpu, "engine_depth3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, DEPTH3_LIT_FRAGMENT_SAMPLERS,
                               DEPTH3_LIT_FRAGMENT_STORAGE, DEPTH3_LIT_FRAGMENT_BLOCKS);
}

/* depth3_make_lit_pipeline's work; 'cube' true: for the sky's cube map
 * (depth3d_reflect.c), one sample and no depth target. */
static SDL_GPUGraphicsPipeline *make_lit(Depth3 *d, const char *vertex_shader, Uint32 vertex_samplers,
                                         Uint32 vertex_uniforms, const SDL_GPUVertexInputState *input, bool cube)
{
    SDL_GPUShader *vs = shader_load(d->gpu, vertex_shader, SDL_GPU_SHADERSTAGE_VERTEX, vertex_samplers, vertex_uniforms);
    SDL_GPUShader *fs = depth3_load_lit_fragment(d);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };   /* opaque: no blending */
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = *input,   /* a copy of the struct; the arrays it points to are the caller's, read now */
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            /* No culling: the depth test alone decides what shows, so a
             * face's winding never matters. */
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .multisample_state = { .sample_count = cube ? SDL_GPU_SAMPLECOUNT_1 : d->samples },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_GREATER,   /* reversed depth: nearer is LARGER */
                .enable_depth_test = !cube,
                .enable_depth_write = !cube,
            },
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = cube ? SDL_GPU_TEXTUREFORMAT_INVALID : d->depth_format,
                .has_depth_stencil_target = !cube,
            },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, "depth3.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: SDL_CreateGPUGraphicsPipeline (%s) failed: %s", vertex_shader, SDL_GetError());
    }
    /* The pipeline keeps what it needs: the shaders can go (NULL is safe). */
    if (vs != NULL) gpu_release_shader(d->gpu, vs);
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

SDL_GPUGraphicsPipeline *depth3_make_lit_pipeline(Depth3 *d, const char *vertex_shader, Uint32 vertex_samplers,
                                                  Uint32 vertex_uniforms, const SDL_GPUVertexInputState *input)
{
    return make_lit(d, vertex_shader, vertex_samplers, vertex_uniforms, input, false);
}

/* The streamed vertices' pipeline: one Depth3Vertex after another ('cube':
 * the sky cube's, make_lit). */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d, bool cube)
{
    const SDL_GPUVertexBufferDescription buffer = {
        .slot = 0, .pitch = sizeof(Depth3Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
    };
    /* Where each input of depth3d.vert sits in a Depth3Vertex (offsetof:
     * the byte offset of a field inside its struct). */
    const SDL_GPUVertexAttribute attributes[4] = {
        { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3Vertex, x) },
        { .location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3Vertex, nx) },
        { .location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Depth3Vertex, r) },
        /* emissive, pattern, see_through, water: four floats side by side */
        { .location = 3, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(Depth3Vertex, emissive) },
    };
    const SDL_GPUVertexInputState input = {
        .vertex_buffer_descriptions = &buffer, .num_vertex_buffers = 1,
        .vertex_attributes = attributes, .num_vertex_attributes = 4,
    };
    return make_lit(d, "engine_depth3d.vert.spv", 0, 2, &input, cube);   /* no sampler; blocks Uniforms and Space */
}

SDL_GPUGraphicsPipeline *depth3_make_sky_cube_pipeline(Depth3 *d)
{
    return make_pipeline(d, true);
}

bool depth3_upload_buffer(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 offset, const void *data, Uint32 bytes, bool cycle)
{
    /* Through the pass's kept transfer buffer (render/gpu_staging.h), on a
     * command buffer of its own submitted now: it runs before any frame
     * submitted after it. */
    return gpu_staging_upload_buffer(&d->staging, buffer, offset, data, bytes, cycle);
}

bool depth3_init(Depth3 *d, SDL_GPUDevice *gpu)
{
    SDL_memset(d, 0, sizeof *d);
    if (gpu == NULL) return false;
    d->gpu = gpu;
    depth3_look_default(&d->look);
    d->depth_format = pick_depth_format(gpu);
    if (d->depth_format == SDL_GPU_TEXTUREFORMAT_INVALID) {
        SDL_Log("depth3: the GPU has no depth format to render to");
        SDL_memset(d, 0, sizeof *d);
        return false;
    }
    /* 4x multisampling (smooth edges) if both targets can have it. */
    d->samples = SDL_GPU_SAMPLECOUNT_1;
    if (SDL_GPUTextureSupportsSampleCount(gpu, POSTFX_HDR_FORMAT, SDL_GPU_SAMPLECOUNT_4) &&
        SDL_GPUTextureSupportsSampleCount(gpu, d->depth_format, SDL_GPU_SAMPLECOUNT_4)) {
        d->samples = SDL_GPU_SAMPLECOUNT_4;
    }
    d->pipeline = make_pipeline(d, false);
    const Uint32 bytes = (Uint32)(DEPTH3_MAX_VERTICES * sizeof(Depth3Vertex));
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
    const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
    gpu_staging_init(&d->staging, gpu, "depth3.upload");   /* nothing made until the first upload */
    d->vertex_buffer = gpu_create_buffer(gpu, &vb, "depth3.vertices");   /* render/gpu_ledger.h: counted */
    d->transfer = gpu_create_transfer(gpu, &tb, "depth3.vertices");
    const bool detail_ok = depth3_detail_init(d);   /* flat until depth3_load_details */
    const bool lights_ok = depth3_lights_init(d);   /* the light lists (depth3d_lights.c) */
    const bool reflect_ok = depth3_reflect_init(d) && depth3_surface_init(d);   /* the sky cube's and the surfaces' stand-ins */
    if (d->pipeline == NULL || d->vertex_buffer == NULL || d->transfer == NULL || !detail_ok || !lights_ok || !reflect_ok) {
        SDL_Log("depth3: set-up failed: %s", SDL_GetError());
        depth3_shutdown(d);
        return false;
    }
    d->capacity = DEPTH3_MAX_VERTICES;
    return true;
}

static void release_targets(Depth3 *d)
{
    if (d->color != NULL) gpu_release_texture(d->gpu, d->color);
    if (d->color_msaa != NULL) gpu_release_texture(d->gpu, d->color_msaa);
    if (d->depth != NULL) gpu_release_texture(d->gpu, d->depth);
    d->color = d->color_msaa = d->depth = NULL;
    d->width = d->height = 0;
}

void depth3_shutdown(Depth3 *d)
{
    skin3_pass_shutdown(d);     /* the skinned copies' lists (a collecting pass may have them too) and GPU objects */
    depth3_blend_shutdown(d);   /* the blended quads' list (a collecting pass may have one too) and GPU objects */
    depth3_volume_shutdown(d);  /* the volumes' list (the same) and their pipeline (depth3d_volume_gpu.c) */
    depth3_points_shutdown(d);  /* the point sets' list (the same) and their pipeline (depth3d_points_gpu.c) */
    depth3_particles_shutdown(d);   /* the particles' calls (the same) and their GPU objects (depth3d_particles_gpu.c) */
    depth3_decals_shutdown(d);      /* the decals' pool (the same; their rows ride in the lights' buffers) */
    depth3_probes_shutdown(d);      /* the bound probes' GPU copy and the mix's pipeline (depth3d_probes.c) */
    depth3_lens_shutdown(d);        /* the lens's metering (depth3d_lens.c) */
    depth3_field_shutdown(d);   /* the height fields' list (the same) and their pipeline (depth3d_field_gpu.c) */
    depth3_space_shutdown(d);   /* the pattern spaces' runs (depth3d_space.c) */
    if (d->collecting || d->gpu == NULL) {
        SDL_memset(d, 0, sizeof *d);
        return;
    }
    release_targets(d);
    depth3_shadow_release(d);
    depth3_lamp_shadow_release(d);   /* the lamps' atlas and records, if a lamp ever cast */
    depth3_blocks_release(d);        /* a block world's meshes and pipelines, if one was drawn */
    depth3_detail_release(d);
    depth3_surface_release(d);
    depth3_mesh_shutdown(d);
    depth3_terrain_shutdown(d);
    depth3_water_shutdown(d);
    depth3_sea_shutdown(d);
    depth3_model_shutdown(d);
    depth3_lights_shutdown(d);
    depth3_reflect_release(d);
    if (d->pipeline != NULL) gpu_release_pipeline(d->gpu, d->pipeline);
    if (d->vertex_buffer != NULL) gpu_release_buffer(d->gpu, d->vertex_buffer);
    if (d->transfer != NULL) gpu_release_transfer(d->gpu, d->transfer);
    gpu_staging_release(&d->staging);
    SDL_memset(d, 0, sizeof *d);
}

static SDL_GPUTexture *make_texture(SDL_GPUDevice *gpu, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                    SDL_GPUSampleCount samples, Uint32 w, Uint32 h)
{
    const SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = format, .usage = usage,
        .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = samples,
    };
    return gpu_create_texture(gpu, &info, "depth3.target");
}

/* The render targets at w x h, made again only when the size changes. */
static bool ensure_targets(Depth3 *d, Uint32 w, Uint32 h)
{
    if (d->color != NULL && d->width == w && d->height == h) return true;
    release_targets(d);
    d->color = make_texture(d->gpu, POSTFX_HDR_FORMAT,
                            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, SDL_GPU_SAMPLECOUNT_1, w, h);
    if (d->samples != SDL_GPU_SAMPLECOUNT_1) {
        d->color_msaa = make_texture(d->gpu, POSTFX_HDR_FORMAT, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, d->samples, w, h);
    }
    d->depth = make_texture(d->gpu, d->depth_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, d->samples, w, h);
    if (d->color == NULL || d->depth == NULL || (d->samples != SDL_GPU_SAMPLECOUNT_1 && d->color_msaa == NULL)) {
        static bool told;   /* logged once: asked again every frame (a refusal by the GPU budget) it would fill the log */
        if (!told) SDL_Log("depth3: render targets %u x %u failed: %s", (unsigned)w, (unsigned)h, SDL_GetError());
        told = true;
        release_targets(d);
        return false;
    }
    d->width = w;
    d->height = h;
    return true;
}

/* ---- The frame --------------------------------------------------------------- */

bool depth3_begin(Depth3 *d, Renderer *r)
{
    d->count = 0;
    d->dropped = 0;
    d->cast_end = UINT32_MAX;   /* everything casts until depth3_end_casters */
    d->see_through = 0.0f;      /* solid until depth3_set_see_through */
    d->detail = 0;              /* no detail until depth3_set_detail */
    d->detail_strength = 0.0f;
    d->shine_code = 0.0f;       /* no shine until depth3_set_shine */
    d->surface = 0;             /* no textured surface until depth3_set_surface */
    d->instance_count = 0;      /* the GPU geometry drawn this frame (depth3d_mesh.h, depth3d_terrain.h) */
    d->instances_dropped = 0;
    d->instances_anchored = 0;
    d->gpu_run_count = 0;       /* the runs of GPU-written instances (depth3d_mesh.h) */
    d->lamp_instance_count = 0; /* ... and the copies the lamps' tiles draw (depth3d_lamp_shadow_internal.h) */
    d->terrain_count = 0;
    d->water_count = 0;
    d->sea_count = 0;
    d->model_count = 0;
    skin3_pass_begin(d);        /* no skinned copies, poses or palettes yet (render3d/skin3d.h) */
    depth3_lights_begin(d);     /* no lights added yet (depth3d_lights.h) */
    depth3_lamp_shadow_begin(d);   /* the lamps' streamed sums from 0 (depth3d_lamp_shadow_gpu.c) */
    depth3_blend_begin_frame(d);   /* no blended quads, their state back to its defaults (depth3d_blend.h) */
    depth3_blocks_begin(d);        /* no block world until depth3_blocks_draw (depth3d_blocks.h) */
    depth3_volume_begin_frame(d);  /* no volumes (depth3d_volume.h) */
    depth3_points_begin_frame(d);  /* no point sets (depth3d_points.h) */
    depth3_particles_begin_frame(d);   /* no emitters, no clock yet (depth3d_particles.h) */
    depth3_decals_begin_frame(d);      /* no decals given, no clock yet (depth3d_decals.h) */
    depth3_field_begin_frame(d);   /* no height fields (depth3d_field.h) */
    depth3_space_begin_frame(d);   /* faces placed by the world until depth3_set_space (depth3d_space.h) */
    d->in_frame = false;
    if (d->collecting) {
        d->in_frame = d->vertices != NULL;
        return d->in_frame;
    }
    if (d->gpu == NULL || r == NULL || renderer_is_collecting(r) || renderer_frame_commands(r) == NULL) return false;
    depth3_surface_poll(d);   /* surfaces decoded on worker threads go to the GPU once all are ready (depth3d_surface.c) */
    /* The size the renderer drew its scene at last frame: the 3D picture
     * matches it pixel for pixel (sharp at 4K, smaller with RENDER 1080P). */
    const Uint32 scene_w = renderer_scene_width(r);
    const Uint32 w = scene_w > 0 ? scene_w : (Uint32)GAME_WIDTH;
    const Uint32 h = (Uint32)((float)w * (float)GAME_HEIGHT / (float)GAME_WIDTH + 0.5f);
    if (!ensure_targets(d, w, h)) return false;
    /* cycle = true: if the GPU still reads last frame's vertices, SDL gives
     * fresh memory rather than let us overwrite them. */
    d->vertices = SDL_MapGPUTransferBuffer(d->gpu, d->transfer, true);
    if (d->vertices == NULL) {
        SDL_Log("depth3: SDL_MapGPUTransferBuffer failed: %s", SDL_GetError());
        return false;
    }
    d->capacity = DEPTH3_MAX_VERTICES;
    d->in_frame = true;
    return true;
}

static void set4(float out[4], float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

/* The look's numbers into the uniform block (Depth3FragmentUniforms' look_ rows). */
static void fill_look(const Depth3Look *k, Depth3FragmentUniforms *u)
{
    set4(u->look_panel, k->panel_width, k->panel_height, k->rib_width, k->rib_height);
    set4(u->look_plate, k->plate_size, k->grating_size, k->glass_frame, k->stripe_repeat);
    set4(u->look_hull, k->hull_width, k->hull_height, k->hull_band_low, k->hull_band_high);
    set4(u->look_band, k->hull_band.r, k->hull_band.g, k->hull_band.b, 0.0f);
    set4(u->look_stripe, k->stripe_dark.r, k->stripe_dark.g, k->stripe_dark.b, 0.0f);
    set4(u->look_space, k->space.r, k->space.g, k->space.b, k->star_share);
    set4(u->look_stars, k->stars.r, k->stars.g, k->stars.b, k->star_brightness);
    set4(u->look_nebula, k->nebula.r, k->nebula.g, k->nebula.b, SDL_clamp(k->nebula_amount, 0.0f, 1.0f));
    /* The galaxy: its pole, and the way to its core made square to it (the
     * shader takes both as given). Copies, so the game's look is unchanged. */
    const Vec3 axis = vec3_normalise(k->galaxy_axis, vec3(0.0f, 1.0f, 0.0f));
    const Vec3 core = vec3_normalise(vec3_sub(k->galaxy_core, vec3_scale(axis, vec3_dot(k->galaxy_core, axis))),
                                     vec3_cross(axis, vec3(1.0f, 0.0f, 0.0f)));
    set4(u->look_galaxy, k->galaxy.r, k->galaxy.g, k->galaxy.b, SDL_max(k->galaxy_width, 1e-3f));
    set4(u->look_galaxy_axis, axis.x, axis.y, axis.z, SDL_clamp(k->galaxy_dust, 0.0f, 1.0f));
    set4(u->look_galaxy_core, core.x, core.y, core.z, SDL_clamp(k->star_colour, 0.0f, 1.0f));
    set4(u->look_nebula2, k->nebula2.r, k->nebula2.g, k->nebula2.b, 0.0f);
    set4(u->look_sun, SDL_max(k->sun_radius, 0.0f), SDL_max(k->sun_glare, 0.0f), SDL_max(k->sun_disc, 0.0f), 0.0f);
    set4(u->look_ring, k->ring_axis.x, k->ring_axis.y, k->ring_axis.z, k->ring_gap);
    set4(u->look_ring2, k->ring_inner, k->ring_outer, 0.0f, 0.0f);
    set4(u->look_cloud, k->cloud_height, k->cloud_scale, k->wind_x, k->wind_z);
    set4(u->look_cloud2, k->cloud_shadow, 0.0f, 0.0f, 0.0f);
}

/* The black hole's rows (engine_blackhole3d.glsl), in the hole's units:
 * the observer's distance from the shadow's size, the clock in M / c, the
 * disc kept between the ISCO and its limits. All zero: no hole. */
static void fill_hole(const Depth3BlackHole *h, Depth3FragmentUniforms *u)
{
    if (!(h->radius > 0.0f)) return;   /* also a NaN: no hole */
    const float radius = SDL_min(h->radius, BLACKHOLE3_MAX_ANGLE);
    const float distance = blackhole3_distance(radius);   /* D, in M, for a shadow 'radius' rad wide */
    const float clock = blackhole3_clock_m(h->clock, h->mass);
    const Vec3 dir = vec3_normalise(h->dir, vec3(0.0f, 0.0f, 1.0f));
    const Vec3 axis = vec3_normalise(h->disc_normal, vec3(0.0f, 1.0f, 0.0f));
    const float outer = SDL_min(h->disc_outer, SDL_min(BLACKHOLE3_MAX_OUTER, 0.5f * distance));
    set4(u->hole, dir.x, dir.y, dir.z, radius);
    set4(u->hole_disc, axis.x, axis.y, axis.z, outer > BLACKHOLE3_ISCO ? outer : 0.0f);
    set4(u->hole_frame, distance, clock, SDL_max(h->brightness, 0.0f), h->temperature > 0.0f ? h->temperature : 9000.0f);
}

/* The wormhole's tables at every size, made again only when its lens has
 * changed (wormhole3_rows: a third of a second or so). */
static void update_worm_table(Depth3 *d, const Depth3Wormhole *w)
{
    if (!(w->radius > 0.0f)) return;   /* also a NaN: no wormhole */
    const float lens = SDL_clamp(w->lens, WORMHOLE3_MIN_LENS, WORMHOLE3_MAX_LENS);
    if (lens == d->worm_lens) return;
    wormhole3_rows(lens, d->worm_rows);
    d->worm_lens = lens;
}

/* The wormhole's rows (engine_wormhole3d.glsl). The far galaxy's pole, if
 * none is given, is square to this sky's; its core is square to its pole.
 * All zero: no wormhole (and none before its table is made). */
static void fill_wormhole(const Depth3 *d, const Depth3Wormhole *w, Depth3FragmentUniforms *u)
{
    if (!(w->radius > 0.0f) || d->worm_lens <= 0.0f) return;
    const float edge = SDL_clamp(w->radius, WORMHOLE3_ROW_MIN, WORMHOLE3_MAX_ANGLE);
    const Vec3 dir = vec3_normalise(w->dir, vec3(0.0f, 0.0f, 1.0f));
    const Vec3 near_axis = vec3(u->look_galaxy_axis[0], u->look_galaxy_axis[1], u->look_galaxy_axis[2]);
    const Vec3 square = vec3_normalise(vec3_cross(near_axis, vec3(0.3f, 0.2f, 0.93f)), vec3(1.0f, 0.0f, 0.0f));
    const Vec3 axis = vec3_normalise(w->far_axis, square);
    const Vec3 core = vec3_normalise(vec3_cross(axis, vec3(0.6f, 0.5f, -0.62f)), vec3_cross(axis, vec3(1.0f, 0.0f, 0.0f)));
    const float width = w->glow_width > 0.0f ? w->glow_width : 0.1f * edge;
    set4(u->worm, dir.x, dir.y, dir.z, edge);
    set4(u->worm_glow, SDL_max(w->glow.r, 0.0f), SDL_max(w->glow.g, 0.0f), SDL_max(w->glow.b, 0.0f), width);
    set4(u->worm_far, w->far_galaxy.r, w->far_galaxy.g, w->far_galaxy.b, w->far_width > 0.0f ? w->far_width : u->look_galaxy[3]);
    set4(u->worm_far_axis, axis.x, axis.y, axis.z, w->far_stars > 0.0f ? w->far_stars : 1.0f);
    set4(u->worm_far_core, core.x, core.y, core.z, 0.0f);
    set4(u->worm_nebula, w->far_nebula.r, w->far_nebula.g, w->far_nebula.b, SDL_clamp(w->far_nebula.a, 0.0f, 1.0f));
    wormhole3_table_at(d->worm_rows, edge, &u->worm_bend[0][0]);   /* the rows are packed four to a row: one run of floats */
}

static void fill_uniforms(const Depth3 *d, const Depth3Scene *s, Depth3FragmentUniforms *u)
{
    SDL_memset(u, 0, sizeof *u);
    const Vec3 sun = vec3_normalise(s->sun_dir, vec3(0.0f, 1.0f, 0.0f));
    const Vec3 planet = vec3_normalise(s->planet_dir, vec3(0.0f, 0.0f, 1.0f));
    set4(u->eye_time, s->eye.x, s->eye.y, s->eye.z, s->time);
    set4(u->fog, s->fog.r, s->fog.g, s->fog.b, s->fog_density);
    set4(u->sun_dir, sun.x, sun.y, sun.z, 0.0f);
    set4(u->sun_color, s->sun.r, s->sun.g, s->sun.b, 0.0f);
    set4(u->ambient, s->ambient.r, s->ambient.g, s->ambient.b, 0.0f);
    set4(u->sky_up, s->sky_up.r, s->sky_up.g, s->sky_up.b, 0.0f);
    set4(u->planet, planet.x, planet.y, planet.z, s->planet_radius);
    set4(u->planet_color, s->planet_color.r, s->planet_color.g, s->planet_color.b, 0.0f);
    set4(u->sky, s->sky_zenith.r, s->sky_zenith.g, s->sky_zenith.b, (float)s->sky);
    const Uint32 texels = depth3_shadow_texels(s);   /* the size the map is made with, not the tuned number as it is */
    const bool shadows = texels > 0u;
    set4(u->shadow, shadows ? 1.0f / (float)texels : 0.0f,
         shadows ? SDL_clamp(s->shadow_strength, 0.0f, 1.0f) : 0.0f, 0.0f, 0.0f);
    set4(u->air, s->cloud_speed, SDL_clamp(s->cloud_cover, 0.0f, 1.0f), SDL_max(s->fog_falloff, 0.0f),
         SDL_max(s->sun_scatter, 0.0f));
    set4(u->detail, SDL_max(s->detail_strength, 0.0f), SDL_max(s->detail_bump, 0.0f), SDL_max(s->specular_aa, 0.0f), SDL_max(s->highlight_max, 0.0f));
    u->reflect_info[3] = SDL_max(s->reflect_studio, 0.0f);   /* the studio needs no cube map (depth3d_reflect.c fills x, y, z) */
    for (int i = 0; i < DEPTH3_MAX_DETAILS; i++) {
        const bool on = i < d->detail_map.layers && (d->detail_map.loaded & (1u << i)) != 0;
        const float tile = s->detail_tile[i] > 0.0f ? s->detail_tile[i] : 2.0f;
        u->detail_scale[i / 4][i % 4] = on ? 1.0f / tile : -1.0f;
    }
    fill_look(&d->look, u);
    fill_hole(&s->hole, u);
    fill_wormhole(d, &s->wormhole, u);   /* after the look: it reads this sky's galaxy */
    depth3_air_uniforms(s, u);           /* a planet's air (depth3d_air.c) */
    depth3_clouds_uniforms(s, u);        /* its cloud deck (depth3d_clouds.c) */
    depth3_lights_uniforms(d, u);   /* the lights themselves are in storage buffers (depth3d_lights.c) */
    depth3_decals_uniforms(d, u);   /* ... and the decals, after them (depth3d_decals.c) */
    depth3_probes_uniforms(d, u);   /* the irradiance probes' row: zeros with none bound (depth3d_probes.c) */
}

void depth3_set_look(Depth3 *d, const Depth3Look *look)
{
    d->look = *look;   /* a copy: the caller's may go */
}

void depth3_set_see_through(Depth3 *d, float see_through)
{
    d->see_through = SDL_clamp(see_through, 0.0f, 1.0f);
}

void depth3_set_detail(Depth3 *d, int detail, float strength)
{
    d->detail = SDL_clamp(detail, 0, DEPTH3_MAX_DETAILS);
    d->detail_strength = SDL_clamp(strength, 0.0f, DEPTH3_STRENGTH_MAX);
}

void depth3_end_casters(Depth3 *d)
{
    if (d->in_frame) d->cast_end = d->count;
}

void depth3_bind_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                     const Depth3FragmentUniforms *fu)
{
    SDL_GPUTextureSamplerBinding samplers[DEPTH3_LIT_FRAGMENT_SAMPLERS - 1] = {
        { .texture = d->shadow_map, .sampler = d->shadow_sampler },
        { .texture = d->detail_map.gpu_texture, .sampler = d->detail_sampler },
        { .texture = depth3_reflect_bound(d), .sampler = d->sky_cube_sampler },
    };
    depth3_surface_bind(d, &samplers[3], cmd);   /* samplers 3 and 4, and the block Surfaces (depth3d_surface.c) */
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, DEPTH3_LIT_FRAGMENT_SAMPLERS - 1);
    depth3_lights_bind(d, pass);
    depth3_lamp_shadow_bind(d, pass, DEPTH3_LIT_FRAGMENT_SAMPLERS - 1);   /* sampler 5 and storage buffer 2: the lamps' shadows */
    depth3_probes_bind_buffer(d, pass, 3);   /* storage buffer 3: the irradiance probes (depth3d_probes.c) */
    SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
    SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
    depth3_sea_bind(d, cmd);   /* the block Sea (slot 2): this frame's sea, or zeros (depth3d_sea.c) */
    depth3_ground_push(d, cmd);   /* the block Ground (slot 3): natural ground's detail (depth3d_ground.c) */
}

/* This frame's vertices and instances to the GPU, in one copy pass. */
/* The engine's own sky (scene->sky_box): a box of that size round the eye,
 * every face with the sky pattern and its normal towards the eye, written
 * after the frame's streamed vertices (the caller checked the room). The
 * pattern paints by direction only, so the box's size does not show. */
static void write_sky_box(Depth3 *d, const Depth3Scene *scene)
{
    const float s = scene->sky_box;
    const Vec3 e = scene->eye;
    Depth3Vertex *out = d->vertices + d->count;
    int n = 0;
    for (int axis = 0; axis < 3; axis++) {
        for (int k = -1; k <= 1; k += 2) {
            Vec3 p[4];
            for (int c = 0; c < 4; c++) {
                const float u = (c == 1 || c == 2) ? s : -s, v = c >= 2 ? s : -s, w = (float)k * s;
                const Vec3 q = axis == 0 ? vec3(w, u, v) : axis == 1 ? vec3(u, w, v) : vec3(u, v, w);
                p[c] = vec3_add(e, q);
            }
            const Vec3 nrm = axis == 0 ? vec3((float)-k, 0, 0) : axis == 1 ? vec3(0, (float)-k, 0) : vec3(0, 0, (float)-k);
            const int order[6] = { 0, 1, 2, 0, 2, 3 };
            for (int i = 0; i < 6; i++) {
                Depth3Vertex v;
                SDL_memset(&v, 0, sizeof v);
                v.x = p[order[i]].x; v.y = p[order[i]].y; v.z = p[order[i]].z;
                v.nx = nrm.x; v.ny = nrm.y; v.nz = nrm.z;
                v.pattern = (float)DEPTH3_PATTERN_SKY;
                out[n++] = v;
            }
        }
    }
    d->sky_count = (Uint32)n;
}

static void upload_frame(Depth3 *d, SDL_GPUCommandBuffer *cmd)
{
    const Uint32 total = d->count + d->sky_count;   /* the sky box rides after the game's vertices */
    if (total == 0 && d->instance_count == 0 && d->gpu_run_count == 0 && d->blend_count == 0 && !depth3_lights_pending(d) && !depth3_points_chunks_pending(d) &&
        !depth3_blocks_pending(d)) {
        return;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (total > 0) {
        const SDL_GPUTransferBufferLocation src = { .transfer_buffer = d->transfer, .offset = 0 };
        const SDL_GPUBufferRegion dst = { .buffer = d->vertex_buffer, .offset = 0, .size = total * (Uint32)sizeof(Depth3Vertex) };
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    }
    depth3_mesh_upload(d, copy);
    depth3_mesh_upload_lamps(d, copy);   /* the copies the lamps' tiles draw, folded into their signatures */
    depth3_lights_upload(d, copy);
    depth3_blend_upload(d, copy);   /* nothing unless depth3_blend_prepare wrote instances */
    depth3_points_upload_chunks(d, copy);   /* the point sets' chunk table, if any (depth3d_points_gpu.c) */
    depth3_blocks_upload(d, copy);          /* a block world's new meshes and this frame's lists, if any */
    SDL_EndGPUCopyPass(copy);
}

/* The main pass: everything, lit, into the HDR picture. False if it could
 * not begin. 'blend': blended quads follow in a pass of their own
 * (depth3d_blend_gpu.c), so this one keeps its colour and depth, leaves
 * each pixel's depth in the picture's alpha and resolves into their copy. */
static bool main_pass(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, Depth3VertexUniforms *vu, bool shadow_ok,
                      bool blend)
{
    /* The frame's uniforms first: the sky's cube map is drawn from them,
     * in passes of its own before this one (depth3d_reflect.c). */
    Depth3FragmentUniforms uniforms;
    update_worm_table(d, &scene->wormhole);
    fill_uniforms(d, scene, &uniforms);
    depth3_air_vertex_uniforms(&uniforms, vu);   /* each vertex walks a planet's air too (depth3d_air.c) */
    if (shadow_ok) depth3_reflect_bake(d, cmd, scene, &uniforms);
    const bool msaa = d->color_msaa != NULL;
    uniforms.shadow[2] = blend ? 1.0f : 0.0f;   /* after the cube's bake: only this pass writes depth into alpha */
    SDL_GPUColorTargetInfo color = {
        .texture = msaa ? d->color_msaa : d->color,
        .clear_color = { scene->fog.r, scene->fog.g, scene->fog.b, blend ? 0.0f : 1.0f },   /* depth 0: nothing there */
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = !msaa ? SDL_GPU_STOREOP_STORE : blend ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE,
        .resolve_texture = !msaa ? NULL : blend ? depth3_blend_scene(d) : d->color,
        .cycle = true,
    };
    const SDL_GPUDepthStencilTargetInfo depth = {
        .texture = d->depth,
        .clear_depth = 0.0f,   /* reversed depth: 0 is "infinitely far" */
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = blend ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,   /* the quads are tested against it */
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle = true,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
    if (pass == NULL) {
        SDL_Log("depth3: SDL_BeginGPURenderPass failed: %s", SDL_GetError());
        return false;
    }
    depth3_view_projection(scene, (float)d->width / (float)d->height, vu->view_projection);
    if ((d->count > 0 || d->sky_count > 0 || d->instance_count > 0 || d->gpu_run_count > 0 || d->terrain_count > 0 || d->water_count > 0 ||
         d->model_count > 0 || d->skin_count > 0 || d->field_count > 0 || depth3_blocks_any(d)) && shadow_ok) {
        if (d->count > 0 && (d->cull.skip & RENDERER_SKIP_STREAM) == 0) {
            SDL_BindGPUGraphicsPipeline(pass, d->pipeline);
            const SDL_GPUBufferBinding binding = { .buffer = d->vertex_buffer, .offset = 0 };
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            depth3_bind_lit(d, pass, cmd, vu, &uniforms);
            depth3_space_draw(d, pass, cmd);   /* all of them: each pattern space's run after its block (depth3d_space.c) */
        }
        depth3_mesh_draw_lit(d, pass, cmd, vu, &uniforms);   /* the retained meshes' instances (depth3d_mesh.c) */
        depth3_model_draw_lit(d, pass, cmd, vu, &uniforms);   /* the textured models' copies (depth3d_model.c) */
        skin3_pass_draw_lit(d, pass, cmd, vu, &uniforms);     /* the skinned copies (skin3d_gpu.c) */
        depth3_field_draw_lit(d, pass, cmd, vu, &uniforms);   /* the height fields, opaque (depth3d_field_gpu.c) */
        depth3_terrain_draw_lit(d, pass, cmd, scene, vu, &uniforms);   /* the ground (depth3d_terrain_gpu.c) */
        depth3_blocks_draw_lit(d, pass, cmd, vu, &uniforms);   /* a block world's opaque and cut-out sections */
        if (d->sky_count > 0) {
            /* The sky LAST of the opaque: the depth test leaves out, before
             * the shader runs, every pixel something nearer already covers. */
            SDL_BindGPUGraphicsPipeline(pass, d->pipeline);
            const SDL_GPUBufferBinding binding = { .buffer = d->vertex_buffer, .offset = 0 };
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            depth3_bind_lit(d, pass, cmd, vu, &uniforms);
            depth3_space_push_world(cmd);
            SDL_DrawGPUPrimitives(pass, d->sky_count, 1, d->count, 0);
        }
        depth3_water_draw_lit(d, pass, cmd, scene, vu, &uniforms);   /* water, blended over all of it, last (depth3d_water_gpu.c) */
    }
    SDL_EndGPURenderPass(pass);
    if (blend) depth3_blend_pass(d, cmd, vu, &uniforms);   /* the blended quads and the volumes, over all of it (depth3d_blend_gpu.c) */
    return true;
}

void depth3_end(Depth3 *d, Renderer *r, const Depth3Scene *scene)
{
    if (!d->in_frame) return;
    depth3_space_end_frame(d);   /* the open pattern space's run ends with the frame */
    d->in_frame = false;
    d->failed = false;
    renderer_report_pass(r, d->count, d->capacity, d->dropped);   /* how full: for the benchmark (core/bench.h) */
    renderer_report_pass_counts(r, d->instance_count + d->model_count);   /* the performance overlay's */
    d->sky_count = 0;
    depth3_decals_advance(d);   /* the frame's decals into the pool, on every pass (depth3d_decals.c) */
    if (d->collecting) {
        (void)depth3_particles_advance(d);   /* the particles' plan, as a pass with a GPU makes it (depth3d_particles.c) */
        return;
    }
    /* A pass with a GPU always has its scene (only a collecting pass, returned above, may be given none).
     * With a planet's air, the scene fitted to the eye's height (no shadows high up, the sky box
     * beyond the planet): a copy, so the game's stays as it gave it (depth3d_air.c). */
    Depth3Scene fitted;
    scene = depth3_air_fit(scene, &fitted);
    depth3_ground_prepare(d, scene);   /* natural ground's block for this eye (depth3d_ground.c) */
    if (scene->sky_box > 0.0f && d->vertices != NULL && d->count + 36u <= d->capacity) write_sky_box(d, scene);
    SDL_UnmapGPUTransferBuffer(d->gpu, d->transfer);
    d->vertices = NULL;   /* no longer valid: unmapped */
    SDL_GPUCommandBuffer *cmd = renderer_frame_commands(r);   /* BORROWED: the frame's */
    if (cmd == NULL) return;
    depth3_lights_prepare(d, scene);   /* cull, pick and cluster the lights (depth3d_lights.c) */
    renderer_report_lights(r, d->lights_shaded, d->lights_dropped);

    /* The sun's view first: the culling and the main pass read it. */
    Depth3VertexUniforms vu;
    SDL_memset(&vu, 0, sizeof vu);
    for (int c = 0; c < DEPTH3_SHADOW_CASCADES; c++) depth3_shadow_matrix(scene, c, vu.sun_matrix[c]);
    /* The far map's texels are wider: its push out along the normal grows with them. */
    vu.shadow_bias[0] = scene->shadow_normal_bias;
    vu.shadow_bias[1] = scene->shadow_normal_bias * SDL_max(scene->shadow_far_range / SDL_max(scene->shadow_range, 1.0f), 1.0f);
    depth3_cull_prepare(d, r, scene, &vu.sun_matrix[0][0]);   /* what each pass can leave out (depth3d_cull.c) */
    depth3_blocks_prepare(d);   /* a block world's sections culled into this frame's lists (depth3d_blocks_draw.c) */
    if ((d->cull.skip & RENDERER_SKIP_DEPTH) != 0) return;   /* the benchmark measuring the frame without it */
    const bool blend = depth3_blend_prepare(d, scene);   /* the blended quads sorted and written, the volumes readied (depth3d_blend_gpu.c) */
    upload_frame(d, cmd);
    depth3_probes_prepare(d, cmd, scene);   /* the probes' layers mixed, in a frame a weight changed (depth3d_probes.c) */
    depth3_model_prepare(d);   /* which passes each model copy is drawn in (depth3d_model.c) */
    skin3_pass_prepare(d, cmd);   /* the skinned copies culled, sorted and copied with their poses (skin3d_gpu.c) */
    const bool shadow_ok = depth3_shadow_pass(d, cmd, scene, &vu.sun_matrix[0][0]);
    if (shadow_ok) depth3_lamp_shadow_pass(d, cmd);   /* the lamps' tiles that changed, drawn by the sun's pipelines */
    d->failed = !shadow_ok;   /* the scene is not drawn without its shadow map: the fog colour only */
    if (!main_pass(d, cmd, scene, &vu, shadow_ok, blend && shadow_ok)) {
        d->failed = true;
        return;
    }

    renderer_report_cull(r, &d->cull.counts);   /* for the benchmark */
    /* THE LENS, and the picture into the 2D batch over the whole game area (depth3d_lens.c): an AUTO one
     * meters the picture and multiplies it on the GPU (not a frame without its shadow map: the fog colour
     * alone), a set exposure rides on the sprite's tint, the lens's own glow is laid on the picture. Only the
     * 3D picture: what is drawn in 2D after it keeps its colours. */
    Depth3Lens lens = scene->lens;
    if (d->failed) lens.exposure = DEPTH3_EXPOSURE_MANUAL;
    depth3_lens_hand_over(d, r, cmd, &lens);
}
