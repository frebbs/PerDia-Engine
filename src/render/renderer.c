/* =============================================================================
 * render/renderer.c: SDL_GPU setup and the shape batcher
 *
 * Shapes are drawn into an off-screen HDR texture owned by the PostFx
 * module, which then adds bloom and writes the final image to the window.
 * ============================================================================= */

#include "render/renderer.h"
#include "render/layer.h"        /* the layers of a frame: the runs are drawn there */
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

#include <stddef.h>   /* offsetof */
#include <string.h>   /* memset   */
#include "core/config.h"
#include "render/sdffont.h"      /* the renderer's own real font */
#include "render/shader.h"

/* A flow run's params are pushed as flow.frag's uniform block, one vec4 (std140:
 * 16 bytes; a different size gives wrong pixels, no error, so the build checks it). */
_Static_assert(sizeof(((DrawRun *)0)->params) == 16, "flow.frag, block FlowUniforms: one vec4");

/* ---------------------------------------------------------------------------
 * Init / shutdown
 * --------------------------------------------------------------------------- */

/* Tell the GPU how a Vertex is laid out in memory. 'offsetof(Vertex, r)'
 * is the byte distance from the start of the struct to field 'r' (16 here,
 * after the four 4-byte floats x, y, u and v). File-level 'static const':
 * the values never change, so they're built once, at compile time. */
static const SDL_GPUVertexBufferDescription VERTEX_BUFFER_DESC = {
    .slot       = 0,
    .pitch      = sizeof(Vertex),   /* bytes from one vertex to the next */
    .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
};
static const SDL_GPUVertexAttribute VERTEX_ATTRIBUTES[3] = {
    { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
      .offset = offsetof(Vertex, x) },
    { .location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
      .offset = offsetof(Vertex, u) },
    { .location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
      .offset = offsetof(Vertex, r) },
};

/* Steps 1-2 of renderer_init: the shaders and the two pipelines built
 * from them (shapes and sprites; M12's flowing images). False (logged) if
 * the main one can't be made. */
static bool create_pipelines(Renderer *r, SDL_GPUDevice *gpu)
{
    /* 1. Shaders: small programs that run on the GPU. The vertex shader
     *    positions each vertex; the fragment shader colours each pixel. */
    SDL_GPUShader *vs = shader_load(gpu, "shape.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);     /* block Uniforms */
    SDL_GPUShader *fs = shader_load(gpu, "shape.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);   /* sampler tex */
    if (vs == NULL || fs == NULL) {
        if (vs) gpu_release_shader(gpu, vs);
        if (fs) gpu_release_shader(gpu, fs);
        return false;
    }

    /* 2. The pipeline: shaders plus every fixed setting needed to draw:
     *    vertex layout, blending, and the format of the image we draw into. */

    /* PREMULTIPLIED alpha blending: result = src + dst * (1 - src.a).
     * The fragment shader outputs colour already multiplied by its opacity
     * (and textures are premultiplied when loaded, see texture.h), so
     * 'src' is added as it is. For a flat shape this is exactly the usual
     * "src * a + dst * (1 - a)". It also lets a sprite pixel be bright but
     * transparent (glow that ADDS light without darkening what's behind).
     * We draw into the HDR scene texture, not the window, so the format is
     * the post-processing one. */
    SDL_GPUColorTargetDescription color_target = {
        .format = POSTFX_HDR_FORMAT,
        .blend_state = {
            .enable_blend          = true,
            .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op        = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .alpha_blend_op        = SDL_GPU_BLENDOP_ADD,
        },
    };

    SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {
        .vertex_shader   = vs,
        .fragment_shader = fs,
        .vertex_input_state = {
            .vertex_buffer_descriptions = &VERTEX_BUFFER_DESC,
            .num_vertex_buffers         = 1,
            .vertex_attributes          = VERTEX_ATTRIBUTES,   /* an array "decays" to a pointer to its first element */
            .num_vertex_attributes      = 3,
        },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        /* Must match the sample count of the texture we draw into. */
        .multisample_state = { .sample_count = r->postfx.sample_count },
        .target_info = {
            .color_target_descriptions = &color_target,
            .num_color_targets         = 1,
        },
    };
    r->pipeline = gpu_create_pipeline(gpu, &pipeline_info, "renderer.pipeline");

    /* M12: a second pipeline, identical but for its fragment shader:
     * flow.frag (one sampler, one uniform buffer). Optional: if it can't be
     * made, flowing images are simply drawn still. */
    SDL_GPUShader *flow_fs = shader_load(gpu, "flow.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (flow_fs != NULL) {
        pipeline_info.fragment_shader = flow_fs;
        r->flow_pipeline = gpu_create_pipeline(gpu, &pipeline_info, "renderer.pipeline");
        gpu_release_shader(gpu, flow_fs);
    }
    if (r->flow_pipeline == NULL) SDL_Log("Flow shader unavailable: the nebula is drawn still");

    /* The pipeline keeps what it needs from the shaders, so we release ours
     * straight away, whether or not the pipeline was created. */
    gpu_release_shader(gpu, vs);
    gpu_release_shader(gpu, fs);

    if (r->pipeline == NULL) {
        SDL_Log("SDL_CreateGPUGraphicsPipeline failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

/* Steps 3-5 of renderer_init: the vertex and transfer buffers, the
 * texture sampler and the white texture. False (logged) on failure. */
static bool create_buffers(Renderer *r, SDL_GPUDevice *gpu)
{
    /* 3. Buffers. The GPU can't read our normal memory directly, so each
     *    frame we:
     *      write vertices into a TRANSFER buffer (memory both sides can see),
     *      then copy it into the VERTEX buffer (fast GPU-only memory). */
    const Uint32 buffer_bytes = (Uint32)(sizeof(Vertex) * RENDERER_MAX_VERTICES);

    SDL_GPUBufferCreateInfo vb_info = {
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX,
        .size  = buffer_bytes,
    };
    r->vertex_buffer = gpu_create_buffer(gpu, &vb_info, "renderer.vertices");   /* render/gpu_ledger.h: counted */

    SDL_GPUTransferBufferCreateInfo tb_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size  = buffer_bytes,
    };
    r->transfer_buffer = gpu_create_transfer(gpu, &tb_info, "renderer.vertices");

    if (r->vertex_buffer == NULL || r->transfer_buffer == NULL) {
        SDL_Log("Creating GPU buffers failed: %s", SDL_GetError());
        return false;
    }

    /* 4. Texture sampling. LINEAR filtering blends neighbouring texels
     *    (smooth when scaled), the LINEAR mipmap mode blends between mip
     *    levels, and CLAMP stops the edges of a sprite from picking up
     *    pixels from the opposite edge. */
    SDL_GPUSamplerCreateInfo sampler_info = {
        .min_filter     = SDL_GPU_FILTER_LINEAR,
        .mag_filter     = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_lod        = 1000.0f,   /* allow every mip level */
    };
    r->sampler = gpu_create_sampler(gpu, &sampler_info, "renderer.sampler");

    /* 5. The 1x1 white texture that flat shapes "sample". An array of 4
     *    bytes: R, G, B, A, all at full (255). */
    static const Uint8 WHITE_PIXEL[4] = { 255, 255, 255, 255 };
    if (r->sampler == NULL || !texture_create_rgba(&r->white, gpu, 1, 1, WHITE_PIXEL)) {
        SDL_Log("Creating the sampler / white texture failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

/* renderer_init and renderer_init_offscreen: 'offscreen' true draws into a
 * texture of RENDERER_OFFSCREEN_FORMAT, false into the window's swapchain. */
static bool renderer_init_to(Renderer *r, SDL_GPUDevice *gpu, SDL_Window *window, bool offscreen)
{
    memset(r, 0, sizeof *r);
    r->gpu    = gpu;
    r->window = window;
    r->offscreen = offscreen;

    /* 0. Post-processing first: it decides the anti-aliasing sample count,
     *    which the shape pipeline below must match. The picture's format is
     *    the window's, or the offscreen one (no window was claimed). */
    r->output_format = offscreen ? RENDERER_OFFSCREEN_FORMAT : SDL_GetGPUSwapchainTextureFormat(gpu, window);
    if (!postfx_init(&r->postfx, gpu, r->output_format)) {
        return false;
    }
    /* renderer_shutdown is safe on a half-made renderer (it checks each
     * object for NULL), so one cleanup covers every failure below. */
    if (!create_pipelines(r, gpu) || !create_buffers(r, gpu) || !renderer_layer_init(r)) {
        renderer_shutdown(r);
        return false;
    }
    /* The real font's atlases are NOT made here: a game that never draws
     * real text never pays for them (render/sdffont.h: sdffont_renderer_use). */
    return true;
}

bool renderer_init(Renderer *r, SDL_GPUDevice *gpu, SDL_Window *window)
{
    return renderer_init_to(r, gpu, window, false);
}

bool renderer_init_offscreen(Renderer *r, SDL_GPUDevice *gpu, SDL_Window *window)
{
    return renderer_init_to(r, gpu, window, true);
}

void renderer_shutdown(Renderer *r)
{
    /* Each release is guarded by a NULL check, so this is safe to call on a
     * half-initialised renderer (see the error paths in renderer_init). */
    if (r->gpu == NULL) {
        /* A collecting renderer (renderer_begin_collect) owns nothing: it
         * only lets go of the caller's buffer. For any other renderer this
         * changes nothing ('vertices' is NULL outside a frame anyway). */
        if (r->collecting) {
            r->vertices     = NULL;
            r->vertex_count = 0;
            r->run_count    = 0;
        }
        return;
    }
    renderer_timing_stop(r);   /* a benchmark's fences, if any */
    if (r->capture_fence)   SDL_ReleaseGPUFence(r->gpu, r->capture_fence);
    if (r->capture_buffer)  gpu_release_transfer(r->gpu, r->capture_buffer);
    if (r->capture_texture) gpu_release_texture(r->gpu, r->capture_texture);
    r->capture_fence   = NULL;
    r->capture_buffer  = NULL;
    r->capture_texture = NULL;
    if (r->offscreen_texture) gpu_release_texture(r->gpu, r->offscreen_texture);
    r->offscreen_texture = NULL;
    texture_release(&r->white, r->gpu);
    sdffont_renderer_shutdown(r);
    if (r->sampler)         gpu_release_sampler(r->gpu, r->sampler);
    r->sampler = NULL;
    if (r->transfer_buffer) gpu_release_transfer(r->gpu, r->transfer_buffer);
    if (r->vertex_buffer)   gpu_release_buffer(r->gpu, r->vertex_buffer);
    if (r->pipeline)        gpu_release_pipeline(r->gpu, r->pipeline);
    if (r->flow_pipeline)   gpu_release_pipeline(r->gpu, r->flow_pipeline);
    renderer_layer_shutdown(r);   /* the interface's two pipelines (render/layer.c) */
    r->flow_pipeline = NULL;
    r->transfer_buffer = NULL;
    r->vertex_buffer   = NULL;
    r->pipeline        = NULL;
    postfx_shutdown(&r->postfx);   /* created first, so released last */
}

/* ---------------------------------------------------------------------------
 * Per frame
 * --------------------------------------------------------------------------- */

/* The start of a frame, for the batch: empty, and drawn as given. */
static void reset_batch(Renderer *r)
{
    r->vertex_count = 0; r->run_count = 0; r->dropped_vertices = 0; SDL_zero(r->cull);   /* cull: renderer_report_cull */
    r->pass_vertices = r->pass_capacity = r->pass_dropped = r->pass_instances = r->pass_lights = r->pass_lights_dropped = 0;   /* renderer_report_pass, _counts, _lights */
    r->offset       = vec2(0.0f, 0.0f);
    r->shape_texture = NULL;   /* the atlas mode lasts one frame at most */
    r->layer = RENDER_LAYER_SCENE; r->kind = RENDER_KIND_PLAIN;   /* render/layer.h */
    r->clip = 0; r->clip_count = 1;   /* no clip in force; number 0 is "none" and is never written */
    renderer_reset_scale(r);
}

bool renderer_begin_frame(Renderer *r)
{
    if (r->collecting) {   /* no GPU: the batch is the caller's array (renderer_begin_collect) */
        reset_batch(r);
        return r->vertices != NULL;
    }
    r->cmd = SDL_AcquireGPUCommandBuffer(r->gpu);
    if (r->cmd == NULL) {
        SDL_Log("SDL_AcquireGPUCommandBuffer failed: %s", SDL_GetError());
        return false;
    }

    /* "Mapping" gives us a CPU pointer straight into the transfer buffer's
     * memory. Whatever we write through r->vertices lands in memory the GPU
     * can copy from. 'cycle = true' asks SDL for a fresh buffer if the GPU
     * is still busy reading last frame's data, so we never overwrite data
     * that's in use.
     *
     * SDL returns 'void *' (a pointer to "anything"). Assigning it to a
     * 'Vertex *' tells C to treat that memory as an array of Vertex. */
    r->vertices = SDL_MapGPUTransferBuffer(r->gpu, r->transfer_buffer, true);
    if (r->vertices == NULL) {
        SDL_Log("SDL_MapGPUTransferBuffer failed: %s", SDL_GetError());
        SDL_CancelGPUCommandBuffer(r->cmd);
        r->cmd = NULL;
        return false;
    }
    reset_batch(r);
    return true;
}

/* Copy pass: transfer buffer -> vertex buffer (only the bytes we used). */
static void upload_vertices(Renderer *r)
{
    if (r->vertex_count > 0) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(r->cmd);
        SDL_GPUTransferBufferLocation src = { .transfer_buffer = r->transfer_buffer, .offset = 0 };
        SDL_GPUBufferRegion dst = {
            .buffer = r->vertex_buffer,
            .offset = 0,
            .size   = (Uint32)(r->vertex_count * sizeof(Vertex)),
        };
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);
        SDL_EndGPUCopyPass(copy);
    }
}

/* Pass 1: draw the scene's runs into the HDR scene texture (through the 4x
 * MSAA texture, resolved at the end of the pass). Without a
 * SDL_SetGPUViewport call, the viewport is the whole texture, which is
 * exactly the game area. The runs themselves: render/layer.c. */
static void draw_scene(Renderer *r)
{
    SDL_GPUColorTargetInfo target;
    postfx_scene_target(&r->postfx, &target);   /* fills 'target' in */
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(r->cmd, &target, 1, NULL);
    const SDL_GPUViewport whole = { 0.0f, 0.0f, (float)r->postfx.width, (float)r->postfx.height, 0.0f, 1.0f };
    renderer_draw_runs(r, pass, 1u << RENDER_LAYER_SCENE, false, &whole, r->postfx.width, r->postfx.height);
    SDL_EndGPURenderPass(pass);
}

/* Letterboxing: scale the 16:9 game area as large as fits in a window of
 * sw x sh pixels, keeping its shape, and centre it. The viewport is the
 * window area we draw into. (Declared in render/layer.h: the capture fits
 * the picture into its own size the same way.) */
SDL_GPUViewport renderer_letterbox(Uint32 sw, Uint32 sh)
{
    float scale = SDL_min((float)sw / (float)GAME_WIDTH, (float)sh / (float)GAME_HEIGHT);
    SDL_GPUViewport viewport = {
        .w = (float)GAME_WIDTH * scale,
        .h = (float)GAME_HEIGHT * scale,
        .min_depth = 0.0f,
        .max_depth = 1.0f,
    };
    viewport.x = ((float)sw - viewport.w) * 0.5f;
    viewport.y = ((float)sh - viewport.h) * 0.5f;
    return viewport;
}

void renderer_end_frame(Renderer *r)
{
    if (r->collecting) return;   /* nothing to send anywhere: the collected vertices stay readable */
    /* We're done writing vertices. Unmap, and forget the pointer: it's no
     * longer valid, and using it now would be a bug ("dangling pointer"). */
    SDL_UnmapGPUTransferBuffer(r->gpu, r->transfer_buffer);
    r->vertices = NULL;
    upload_vertices(r);
    renderer_timing_poll(r);   /* a benchmark run: is the GPU still on an earlier frame? (renderer_timing.c) */

    /* Wait for the window's next image. This is where vsync paces us. An
     * offscreen renderer (a hidden run) waits for nothing: its picture is a
     * texture of its own (render/renderer_capture.c). */
    SDL_GPUTexture *swapchain = NULL;
    Uint32 sw = 0, sh = 0;
    const Uint64 wait_start = SDL_GetTicksNS();   /* every frame: the benchmark and the performance overlay read it */
    if (r->offscreen) {
        swapchain = renderer_offscreen_target(r, &sw, &sh);
    } else if (!SDL_WaitAndAcquireGPUSwapchainTexture(r->cmd, r->window, &swapchain, &sw, &sh)) {
        SDL_Log("SDL_WaitAndAcquireGPUSwapchainTexture failed: %s", SDL_GetError());
    }
    r->timing.wait_ms = (double)(SDL_GetTicksNS() - wait_start) / 1e6;

    if (swapchain != NULL) {   /* NULL when minimised: nothing to draw into */
        SDL_GPUViewport viewport = renderer_letterbox(sw, sh);
        /* The scene texture gets exactly as many pixels as the game area
         * covers on screen, so lines stay sharp at any window size. Adding
         * 0.5 before the cast rounds to the nearest whole pixel instead of
         * always rounding down. */
        Uint32 scene_w = (Uint32)(viewport.w + 0.5f);
        Uint32 scene_h = (Uint32)(viewport.h + 0.5f);
        /* RENDER 1080P: never draw the scene bigger than the game's own
         * 1920x1080; the composite pass samples it with linear filtering, so
         * it's scaled up smoothly to the window. Bloom and MSAA then work on
         * a quarter of the pixels a 4K screen has. Frame capture always draws
         * at the size the picture has in the capture (1920x1080 unless
         * renderer_capture_set_size said another), so its copy is the same
         * at any window size. */
        if (r->capture_texture != NULL) {
            Uint32 cw, ch;
            renderer_capture_size(r, &cw, &ch);
            const SDL_GPUViewport in_capture = renderer_letterbox(cw, ch);
            scene_w = (Uint32)(in_capture.w + 0.5f);
            scene_h = (Uint32)(in_capture.h + 0.5f);
        } else if (r->cap_1080 && scene_w > (Uint32)GAME_WIDTH) {
            scene_w = (Uint32)GAME_WIDTH;
            scene_h = (Uint32)GAME_HEIGHT;
        }
        r->scene_width = scene_w;
        if (postfx_resize(&r->postfx, scene_w, scene_h)) {
            draw_scene(r);
            /* Passes 2+: bloom, tone mapping, and out to the window. */
            postfx_apply(&r->postfx, r->cmd, swapchain, &viewport);
            /* Pass 3: the interface's layers, over the finished picture
             * (render/layer.c). A hidden run that captures drew straight
             * into the capture: it takes the capture's layers only. */
            const bool into_capture = swapchain == r->capture_texture;
            renderer_draw_overlay(r, swapchain, &viewport, sw, sh, into_capture ? r->capture_layers : RENDER_LAYERS_ALL & ~r->layers_hidden);
            if (r->capture_texture != NULL) {
                if (into_capture) renderer_capture_download(r); else renderer_capture_record(r);   /* render/renderer_capture.c */
                return;   /* it submitted the command buffer */
            }
        }
    }

    renderer_timing_submit(r);   /* SDL_SubmitGPUCommandBuffer, with a fence in a benchmark run */
    r->cmd = NULL;
}

/* ---------------------------------------------------------------------------
 * Shapes
 * --------------------------------------------------------------------------- */

Vec2 renderer_window_to_game(const Renderer *r, float window_x, float window_y)
{
    int w = 0, h = 0;
    if (r->window == NULL || !SDL_GetWindowSize(r->window, &w, &h) || w <= 0 || h <= 0) return vec2(window_x, window_y);
    /* The same fit as letterbox() above, in window units: the picture is
     * scaled by the smaller of the two ratios and centred. */
    const float scale = SDL_min((float)w / (float)GAME_WIDTH, (float)h / (float)GAME_HEIGHT);
    const float left = ((float)w - (float)GAME_WIDTH * scale) * 0.5f, top = ((float)h - (float)GAME_HEIGHT * scale) * 0.5f;
    return vec2((window_x - left) / scale, (window_y - top) / scale);
}

RendererStats renderer_stats(const Renderer *r)
{
    return (RendererStats){ .vertices = r->vertex_count, .runs = r->run_count, .dropped = r->dropped_vertices,
                            .pass_vertices = r->pass_vertices, .pass_capacity = r->pass_capacity, .pass_dropped = r->pass_dropped,
                            .pass_instances = r->pass_instances, .pass_lights = r->pass_lights,
                            .pass_lights_dropped = r->pass_lights_dropped, .cull = r->cull };
}

void renderer_report_pass(Renderer *r, Uint32 used, Uint32 capacity, Uint32 dropped)
{
    if (r == NULL) return;
    if (used >= r->pass_vertices) {   /* the fullest pass of the frame (>=: also a first, empty one) */
        r->pass_vertices = used;
        r->pass_capacity = capacity;
    }
    r->pass_dropped += dropped;
}

void renderer_report_lights(Renderer *r, Uint32 shaded, Uint32 dropped)
{
    if (r == NULL) return;
    r->pass_lights = SDL_max(r->pass_lights, shaded);
    r->pass_lights_dropped += dropped;
}

/* renderer_set_offset and the scales: render/renderer_scale.c. */

/* How many vertices the batch holds: the GPU buffers' size, or the size of
 * the caller's array for a collecting renderer (0 means "not set"). */
static Uint32 vertex_limit(const Renderer *r)
{
    return r->vertex_capacity != 0 ? r->vertex_capacity : (Uint32)RENDERER_MAX_VERTICES;
}

/* Makes room for 'count' more vertices drawn with 'texture'. Returns false
 * (and the caller draws nothing) if they don't fit this frame. If the
 * texture differs from the current run's, a new run starts here. */
static bool reserve(Renderer *r, SDL_GPUTexture *texture, Uint32 count)
{
    if (r->vertices == NULL) {
        return false;   /* called outside begin/end frame */
    }
    if (r->vertex_count + count > vertex_limit(r)) {
        r->dropped_vertices += count;
        if (!r->overflow_warned) {
            SDL_Log("Renderer: vertex buffer full (%d); extra shapes are dropped",
                    (int)vertex_limit(r));
            r->overflow_warned = true;
        }
        return false;
    }
    /* Same texture, layer and kind as the run we're in (and not a flow run): just keep appending. */
    const DrawRun *last = r->run_count > 0 ? &r->runs[r->run_count - 1] : NULL;
    if (last != NULL && last->texture == texture && !last->flow && last->layer == r->layer && last->kind == r->kind &&
        last->clip == r->clip) {
        return true;
    }
    if (r->run_count == RENDERER_MAX_RUNS) {
        r->dropped_vertices += count;
        if (!r->runs_warned) {
            SDL_Log("Renderer: too many texture changes (%d); extra sprites are dropped",
                    RENDERER_MAX_RUNS);
            r->runs_warned = true;
        }
        return false;
    }
    r->runs[r->run_count] = (DrawRun){ .texture = texture, .first = r->vertex_count, .layer = r->layer, .kind = r->kind,
                                       .clip = r->clip };
    r->run_count++;
    return true;
}

/* M12: starts a run of its own for a flow image (it needs its own pipeline
 * and uniforms, so it never shares a run). */
static bool reserve_flow(Renderer *r, SDL_GPUTexture *texture, Uint32 count, const float params[4])
{
    if (r->vertices == NULL) return false;
    if (r->vertex_count + count > vertex_limit(r) || r->run_count == RENDERER_MAX_RUNS) {
        r->dropped_vertices += count;
        return false;
    }
    DrawRun *run = &r->runs[r->run_count++];
    *run = (DrawRun){ .texture = texture, .first = r->vertex_count, .flow = (r->flow_pipeline != NULL), .layer = r->layer,
                      .clip = r->clip };
    SDL_memcpy(run->params, params, sizeof run->params);
    return true;
}

/* Shapes use the white texture, so their colour comes out unchanged. */
static bool has_room(Renderer *r, Uint32 count)
{
    /* Flat shapes use the white texture, or the atlas's white area in the atlas mode.
     * In an interface layer a plain flat shape goes into a run of the EDGE
     * kind (render/layer.h): there is no MSAA over the window, so a line
     * brings its own soft rim (renderer_line); a shape without one has the
     * same (u, v) all over and comes out as it always did. */
    const Uint8 kind = r->kind;
    if (r->layer != RENDER_LAYER_SCENE && kind == RENDER_KIND_PLAIN) r->kind = RENDER_KIND_EDGE;
    const bool ok = reserve(r, r->shape_texture != NULL ? r->shape_texture : r->white.gpu_texture, count);
    r->kind = kind;
    return ok;
}

static void push_vertex_uv(Renderer *r, Vec2 p, float u, float v, Color c)
{
    /* '&r->vertices[i]' is the ADDRESS of element i in the mapped array.
     * Writing through 'vx' writes straight into GPU-visible memory.
     * 'r->vertex_count++' uses the current value, THEN adds one. */
    Vertex *vx = &r->vertices[r->vertex_count++];
    /* The scale in force first (renderer_scale.c), then the shake offset.
     * With scale 1 and shift 0 the first step changes nothing. */
    float x = p.x * r->scale + r->scale_shift.x;
    float y = p.y * r->scale + r->scale_shift.y;
    vx->x = x + r->offset.x;  vx->y = y + r->offset.y;
    vx->u = u;                  vx->v = v;
    vx->r = c.r;  vx->g = c.g;  vx->b = c.b;  vx->a = c.a;
}

/* Flat shapes all sample the white texel at (0.5, 0.5), its centre. */
static void push_vertex(Renderer *r, Vec2 p, Color c)
{
    /* The middle of the 1x1 white texture, or of the atlas's white area. */
    if (r->shape_texture != NULL) push_vertex_uv(r, p, r->shape_u, r->shape_v, c);
    else push_vertex_uv(r, p, 0.5f, 0.5f, c);
}

void renderer_triangle(Renderer *r, Vec2 a, Vec2 b, Vec2 c, Color color)
{
    if (!has_room(r, 3)) return;
    push_vertex(r, a, color);
    push_vertex(r, b, color);
    push_vertex(r, c, color);
}

void renderer_triangle_uv(Renderer *r, Vec2 a, Vec2 b, Vec2 c, Vec2 ta, Vec2 tb, Vec2 tc, Color color)
{
    if (!has_room(r, 3)) return;
    push_vertex_uv(r, a, ta.x, ta.y, color);
    push_vertex_uv(r, b, tb.x, tb.y, color);
    push_vertex_uv(r, c, tc.x, tc.y, color);
}

void renderer_glow(Renderer *r, Vec2 center, float radius, Color color)
{
    enum { SEGMENTS = 24 };
    if (!has_room(r, SEGMENTS * 3)) return;
    /* The rim has the same colour but alpha 0. Colours are interpolated
     * across each triangle, so it fades smoothly from centre to edge. */
    Color rim = color;
    rim.a = 0.0f;
    for (int i = 0; i < SEGMENTS; i++) {
        float a0 = (float)i       * (SDL_PI_F * 2.0f / (float)SEGMENTS);
        float a1 = (float)(i + 1) * (SDL_PI_F * 2.0f / (float)SEGMENTS);
        push_vertex(r, center, color);
        push_vertex(r, vec2(center.x + SDL_cosf(a0) * radius, center.y + SDL_sinf(a0) * radius), rim);
        push_vertex(r, vec2(center.x + SDL_cosf(a1) * radius, center.y + SDL_sinf(a1) * radius), rim);
    }
}

void renderer_rect(Renderer *r, Vec2 center, float w, float h, Color color)
{
    if (!has_room(r, 6)) return;
    float hw = w * 0.5f, hh = h * 0.5f;
    Vec2 tl = { center.x - hw, center.y - hh };
    Vec2 tr = { center.x + hw, center.y - hh };
    Vec2 bl = { center.x - hw, center.y + hh };
    Vec2 br = { center.x + hw, center.y + hh };
    /* A rectangle is two triangles sharing a diagonal. */
    push_vertex(r, tl, color); push_vertex(r, tr, color); push_vertex(r, br, color);
    push_vertex(r, tl, color); push_vertex(r, br, color); push_vertex(r, bl, color);
}

void renderer_rect_gradient(Renderer *r, Vec2 top_left, Vec2 bottom_right, const Color corners[4])
{
    if (!has_room(r, 6)) return;
    Vec2 tl = top_left, br = bottom_right;
    Vec2 tr = { br.x, tl.y }, bl = { tl.x, br.y };
    /* The same two triangles as renderer_rect, but every corner brings its
     * own colour: the GPU blends between them across the rectangle. */
    push_vertex(r, tl, corners[0]); push_vertex(r, tr, corners[1]); push_vertex(r, br, corners[2]);
    push_vertex(r, tl, corners[0]); push_vertex(r, br, corners[2]); push_vertex(r, bl, corners[3]);
}

void renderer_line(Renderer *r, Vec2 a, Vec2 b, float thickness, Color color)
{
    Vec2 d = vec2_sub(b, a);
    float len = vec2_length(d);
    if (len < 0.0001f) {
        return;   /* zero-length line: avoid dividing by zero below */
    }
    if (!has_room(r, 6)) return;

    /* 'dir' is the unit-length direction from a to b. Rotating it 90 degrees,
     * (x, y) -> (-y, x), gives the sideways 'normal'. Offsetting both ends by
     * +/- half the thickness along the normal gives the 4 corners of a thin
     * rectangle along the line. */
    Vec2 dir    = vec2_scale(d, 1.0f / len);
    float half  = thickness * 0.5f;
    Vec2 normal = vec2(-dir.y * half, dir.x * half);
    Vec2 a2 = vec2_sub(a, vec2_scale(dir, half));   /* square end caps */
    Vec2 b2 = vec2_add(b, vec2_scale(dir, half));

    if (r->layer != RENDER_LAYER_SCENE && r->kind == RENDER_KIND_PLAIN) {
        /* An interface layer: the same rectangle made RENDERER_EDGE_PAD wider
         * all round, with (u, v) running -1..1 across and along the line
         * itself, so beyond 1 in the padding. ui.frag fades each pixel by how
         * far inside |u| = 1 and |v| = 1 it lies: a rim one pixel wide. */
        const float len2 = len * 0.5f + half, pad = RENDERER_EDGE_PAD;
        const float eu = (len2 + pad) / len2, ev = (half + pad) / half;
        const Vec2 along = vec2_scale(dir, len2 + pad), across = vec2(-dir.y * (half + pad), dir.x * (half + pad));
        const Vec2 mid = vec2_scale(vec2_add(a, b), 0.5f);
        const Vec2 q0 = vec2_add(vec2_sub(mid, along), across), q1 = vec2_add(vec2_add(mid, along), across);
        const Vec2 q2 = vec2_sub(vec2_add(mid, along), across), q3 = vec2_sub(vec2_sub(mid, along), across);
        push_vertex_uv(r, q0, -eu, ev, color); push_vertex_uv(r, q1, eu, ev, color);  push_vertex_uv(r, q2, eu, -ev, color);
        push_vertex_uv(r, q0, -eu, ev, color); push_vertex_uv(r, q2, eu, -ev, color); push_vertex_uv(r, q3, -eu, -ev, color);
        return;
    }
    Vec2 p0 = vec2_add(a2, normal), p1 = vec2_add(b2, normal);
    Vec2 p2 = vec2_sub(b2, normal), p3 = vec2_sub(a2, normal);
    push_vertex(r, p0, color); push_vertex(r, p1, color); push_vertex(r, p2, color);
    push_vertex(r, p0, color); push_vertex(r, p2, color); push_vertex(r, p3, color);
}

void renderer_flow_sprite(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                          Color tint, float time, float drift, float breathe)
{
    if (tex == NULL || tex->gpu_texture == NULL) return;
    const float params[4] = { time, drift, breathe, 0.0f };
    if (!reserve_flow(r, tex->gpu_texture, 6, params)) return;
    float hw = w * 0.5f, hh = h * 0.5f;
    Vec2 tl = vec2(center.x - hw, center.y - hh), tr = vec2(center.x + hw, center.y - hh);
    Vec2 br = vec2(center.x + hw, center.y + hh), bl = vec2(center.x - hw, center.y + hh);
    push_vertex_uv(r, tl, 0.0f, 0.0f, tint);
    push_vertex_uv(r, tr, 1.0f, 0.0f, tint);
    push_vertex_uv(r, br, 1.0f, 1.0f, tint);
    push_vertex_uv(r, tl, 0.0f, 0.0f, tint);
    push_vertex_uv(r, br, 1.0f, 1.0f, tint);
    push_vertex_uv(r, bl, 0.0f, 1.0f, tint);
}

void renderer_sprite_region(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                            float u0, float v0, float u1, float v1, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return;
    if (!reserve(r, tex->gpu_texture, 6)) return;
    float hw = w * 0.5f, hh = h * 0.5f;
    Vec2 tl = vec2(center.x - hw, center.y - hh), tr = vec2(center.x + hw, center.y - hh);
    Vec2 br = vec2(center.x + hw, center.y + hh), bl = vec2(center.x - hw, center.y + hh);
    push_vertex_uv(r, tl, u0, v0, tint);
    push_vertex_uv(r, tr, u1, v0, tint);
    push_vertex_uv(r, br, u1, v1, tint);
    push_vertex_uv(r, tl, u0, v0, tint);
    push_vertex_uv(r, br, u1, v1, tint);
    push_vertex_uv(r, bl, u0, v1, tint);
}

void renderer_textured_triangle(Renderer *r, const Texture *tex, Vec2 a, Vec2 b, Vec2 c,
                                Vec2 ta, Vec2 tb, Vec2 tc, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return;
    if (!reserve(r, tex->gpu_texture, 3)) return;
    push_vertex_uv(r, a, ta.x, ta.y, tint);
    push_vertex_uv(r, b, tb.x, tb.y, tint);
    push_vertex_uv(r, c, tc.x, tc.y, tint);
}

void renderer_set_bloom(Renderer *r, bool on)
{
    r->postfx.bloom_enabled = on;   /* read by postfx_apply at the frame's end */
}

void renderer_set_look(Renderer *r, const PostLook *look)
{
    postfx_set_look(&r->postfx, look);   /* read by postfx_apply at the frame's end */
}

PostLook renderer_look(const Renderer *r)
{
    return r->postfx.look;
}

void renderer_set_cap_1080(Renderer *r, bool on)
{
    r->cap_1080 = on;   /* read by renderer_end_frame when it sizes the scene */
}

void renderer_set_atlas(Renderer *r, const Texture *atlas, float white_u, float white_v)
{
    const bool usable = atlas != NULL && atlas->gpu_texture != NULL;
    r->shape_texture = usable ? atlas->gpu_texture : NULL;
    r->shape_u = usable ? white_u : 0.5f;
    r->shape_v = usable ? white_v : 0.5f;
}

void renderer_sprite(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                     float angle, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return;
    if (!reserve(r, tex->gpu_texture, 6)) return;

    /* The 4 corners relative to the centre, rotated by 'angle':
     *   x' = x cos - y sin,  y' = x sin + y cos   (the standard 2D rotation). */
    float c = SDL_cosf(angle), s = SDL_sinf(angle);
    float hw = w * 0.5f, hh = h * 0.5f;
    Vec2 ax = vec2(c * hw, s * hw);     /* half the width, rotated  */
    Vec2 ay = vec2(-s * hh, c * hh);    /* half the height, rotated */

    Vec2 tl = vec2_sub(vec2_sub(center, ax), ay);
    Vec2 tr = vec2_sub(vec2_add(center, ax), ay);
    Vec2 br = vec2_add(vec2_add(center, ax), ay);
    Vec2 bl = vec2_add(vec2_sub(center, ax), ay);

    push_vertex_uv(r, tl, 0.0f, 0.0f, tint);
    push_vertex_uv(r, tr, 1.0f, 0.0f, tint);
    push_vertex_uv(r, br, 1.0f, 1.0f, tint);
    push_vertex_uv(r, tl, 0.0f, 0.0f, tint);
    push_vertex_uv(r, br, 1.0f, 1.0f, tint);
    push_vertex_uv(r, bl, 0.0f, 1.0f, tint);
}
