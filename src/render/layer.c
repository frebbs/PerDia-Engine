/* =============================================================================
 * render/layer.c: the layers of a frame (render/layer.h)
 *
 * Three jobs:
 *   - the layer, kind and clip in force, and the window's and capture's
 *     choice of layers: a few fields of the Renderer, set and read here;
 *   - drawing the batch's RUNS into a render pass, for the scene
 *     (renderer.c's first pass) and for the interface (the pass over the
 *     finished picture): one draw call a run, the pipeline changed only when
 *     a run needs another, the scissor only when a run is cut to another box;
 *   - renderer_round_rect.
 *
 * The interface's pass costs nothing when nothing was drawn into its
 * layers: no pass is begun.
 * ============================================================================= */

#include "render/layer.h"

#include <stddef.h>   /* offsetof */
#include <string.h>   /* memset */
#include "core/config.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/shader.h"

/* ui.frag's uniform block is two vec4s (std140: 32 bytes): the run's kind
 * and its clip's fades in pixels (top, bottom), then its clip's box in the
 * target's pixels (left, top, right, bottom). */
typedef struct UiUniforms {
    float mode[4];
    float clip[4];
} UiUniforms;
_Static_assert(sizeof(UiUniforms) == 32, "ui.frag, block UiUniforms: two vec4s");

/* ---- The layer and kind in force ------------------------------------------- */

RenderLayer renderer_set_layer(Renderer *r, RenderLayer layer)
{
    const RenderLayer before = (RenderLayer)r->layer;
    r->layer = (layer > RENDER_LAYER_SCENE && layer < RENDER_LAYER_COUNT) ? (Uint8)layer : (Uint8)RENDER_LAYER_SCENE;
    return before;
}

RenderLayer renderer_layer(const Renderer *r)
{
    return (RenderLayer)r->layer;
}

RenderKind renderer_set_kind(Renderer *r, RenderKind kind)
{
    const RenderKind before = (RenderKind)r->kind;
    r->kind = (kind > RENDER_KIND_PLAIN && kind < RENDER_KIND_COUNT) ? (Uint8)kind : (Uint8)RENDER_KIND_PLAIN;
    return before;
}

void renderer_set_window_layers(Renderer *r, Uint32 layers)
{
    /* Kept as the layers HIDDEN, so that a zeroed Renderer shows them all. */
    r->layers_hidden = (Uint32)RENDER_LAYERS_ALL & ~layers;
}

void renderer_set_capture_layers(Renderer *r, Uint32 layers)
{
    r->capture_layers = layers & (Uint32)RENDER_LAYERS_ALL;
}

Uint32 renderer_capture_layers(const Renderer *r)
{
    return r->capture_layers;
}

bool render_layers_parse(const char *word, Uint32 *layers)
{
    if (word == NULL) return false;
    if (SDL_strcmp(word, "none") == 0)      *layers = RENDER_LAYERS_NONE;
    else if (SDL_strcmp(word, "show") == 0) *layers = RENDER_LAYERS_SHOW;
    else if (SDL_strcmp(word, "ui") == 0)   *layers = RENDER_LAYERS_UI;
    else if (SDL_strcmp(word, "all") == 0)  *layers = RENDER_LAYERS_ALL;
    else return false;
    return true;
}

/* ---- The clip in force ---------------------------------------------------------- */

Uint8 renderer_set_clip(Renderer *r, RenderClip clip)
{
    const Uint8 before = r->clip;
    if (r->clip_count < 1) r->clip_count = 1;   /* a zeroed (collecting) renderer: number 0 is "none" */
    if (r->clip_count >= RENDERER_MAX_CLIPS) {
        r->clip = 0;   /* the table is full: nothing is cut (as before clips were) */
        return before;
    }
    /* Taken through the scale and the offset in force, as a vertex is
     * (render/renderer_scale.c), so the box and the shapes agree. */
    clip.x = clip.x * r->scale + r->scale_shift.x + r->offset.x;
    clip.y = clip.y * r->scale + r->scale_shift.y + r->offset.y;
    clip.w *= r->scale;
    clip.h *= r->scale;
    clip.fade_top *= r->scale;
    clip.fade_bottom *= r->scale;
    r->clips[r->clip_count] = clip;
    r->clip = r->clip_count++;
    return before;
}

void renderer_put_clip(Renderer *r, Uint8 number)
{
    r->clip = number < r->clip_count ? number : 0;
}

Uint8 renderer_clip(const Renderer *r)
{
    return r->clip;
}

/* The clip of 'run' if it cuts anything, else NULL. A pointer into the
 * Renderer's own table: valid until the next frame starts. */
static const RenderClip *run_cut(const Renderer *r, const DrawRun *run)
{
    if (run->clip == 0 || run->clip >= r->clip_count || !r->clips[run->clip].on) return NULL;
    return &r->clips[run->clip];
}

bool renderer_run_clip(const Renderer *r, Uint32 run, RenderClip *out)
{
    const RenderClip *c = run < r->run_count ? run_cut(r, &r->runs[run]) : NULL;
    if (c != NULL && out != NULL) *out = *c;
    return c != NULL;
}

RenderLayer renderer_run_layer(const Renderer *r, Uint32 run)
{
    return run < r->run_count ? (RenderLayer)r->runs[run].layer : RENDER_LAYER_SCENE;
}

RenderKind renderer_run_kind(const Renderer *r, Uint32 run)
{
    return run < r->run_count ? (RenderKind)r->runs[run].kind : RENDER_KIND_PLAIN;
}

/* Where run 'i' ends: where the next begins, or at the end of the batch. */
static Uint32 run_end(const Renderer *r, Uint32 i)
{
    return (i + 1 < r->run_count) ? r->runs[i + 1].first : r->vertex_count;
}

Uint32 renderer_layer_vertices(const Renderer *r, RenderLayer layer)
{
    Uint32 sum = 0;
    for (Uint32 i = 0; i < r->run_count; i++) {
        const Uint32 end = run_end(r, i);
        if ((RenderLayer)r->runs[i].layer == layer && end > r->runs[i].first) sum += end - r->runs[i].first;
    }
    return sum;
}

/* ---- The pipelines ------------------------------------------------------------ */

/* How a Vertex is laid out, as renderer.c tells its own pipelines (the
 * three attributes of shape.vert: position, texture coordinate, colour). */
static const SDL_GPUVertexBufferDescription VERTEX_BUFFER_DESC = {
    .slot = 0, .pitch = sizeof(Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX,
};
static const SDL_GPUVertexAttribute VERTEX_ATTRIBUTES[3] = {
    { .location = 0, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(Vertex, x) },
    { .location = 1, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(Vertex, u) },
    { .location = 2, .buffer_slot = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(Vertex, r) },
};

/* PREMULTIPLIED alpha blending, as renderer.c's pipeline: result = src + dst x (1 - src.a), alpha alike. */
static const SDL_GPUColorTargetBlendState BLEND_OVER = {
    .enable_blend          = true,
    .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
    .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    .color_blend_op        = SDL_GPU_BLENDOP_ADD,
    .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
    .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    .alpha_blend_op        = SDL_GPU_BLENDOP_ADD,
};
/* RENDER_KIND_OWN_GLOW's: the colour REPLACES what is under it (src x 1 +
 * dst x 0) and the alpha becomes 0 (src x 0 + dst x 0), the mark the
 * renderer's glow reads (bloom_down.frag takes each pixel's light times its
 * alpha). 2D blended over it afterwards puts its own coverage back. */
static const SDL_GPUColorTargetBlendState BLEND_OWN_GLOW = {
    .enable_blend          = true,
    .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
    .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
    .color_blend_op        = SDL_GPU_BLENDOP_ADD,
    .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
    .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
    .alpha_blend_op        = SDL_GPU_BLENDOP_ADD,
};

/* shape.vert with 'fs', drawing into 'format' with 'samples' a pixel,
 * blended by 'blend'. NULL (SDL's reason logged by the caller) if it could
 * not be made. */
static SDL_GPUGraphicsPipeline *make_pipeline(SDL_GPUDevice *gpu, SDL_GPUShader *vs, SDL_GPUShader *fs,
                                              SDL_GPUTextureFormat format, SDL_GPUSampleCount samples,
                                              const SDL_GPUColorTargetBlendState *blend)
{
    const SDL_GPUColorTargetDescription color_target = { .format = format, .blend_state = *blend };
    const SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader   = vs,
        .fragment_shader = fs,
        .vertex_input_state = {
            .vertex_buffer_descriptions = &VERTEX_BUFFER_DESC,
            .num_vertex_buffers         = 1,
            .vertex_attributes          = VERTEX_ATTRIBUTES,
            .num_vertex_attributes      = 3,
        },
        .primitive_type    = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .multisample_state = { .sample_count = samples },   /* must match the texture drawn into */
        .target_info       = { .color_target_descriptions = &color_target, .num_color_targets = 1 },
    };
    return gpu_create_pipeline(gpu, &info, "renderer.layer");
}

bool renderer_layer_init(Renderer *r)
{
    SDL_GPUShader *vs = shader_load(r->gpu, "shape.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);   /* block Uniforms */
    SDL_GPUShader *fs = shader_load(r->gpu, "ui.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);    /* sampler tex, block UiUniforms */
    SDL_GPUShader *plain = shader_load(r->gpu, "shape.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);   /* sampler tex */
    if (vs != NULL && fs != NULL) {
        /* Into the scene: the HDR format, the scene's samples. Into the
         * window: its own format, one sample a pixel (the shader makes its
         * own soft edges for glyphs and corners). */
        r->kind_pipeline = make_pipeline(r->gpu, vs, fs, POSTFX_HDR_FORMAT, r->postfx.sample_count, &BLEND_OVER);
        r->ui_pipeline   = make_pipeline(r->gpu, vs, fs, r->output_format, SDL_GPU_SAMPLECOUNT_1, &BLEND_OVER);
    }
    if (vs != NULL && plain != NULL) {
        r->own_glow_pipeline = make_pipeline(r->gpu, vs, plain, POSTFX_HDR_FORMAT, r->postfx.sample_count, &BLEND_OWN_GLOW);
    }
    if (vs != NULL) gpu_release_shader(r->gpu, vs);   /* the pipelines keep what they need */
    if (fs != NULL) gpu_release_shader(r->gpu, fs);
    if (plain != NULL) gpu_release_shader(r->gpu, plain);
    if (r->kind_pipeline == NULL || r->ui_pipeline == NULL) {
        SDL_Log("Renderer: the interface's pipelines could not be made (%s): its layers are not drawn", SDL_GetError());
    }
    if (r->own_glow_pipeline == NULL) {
        SDL_Log("Renderer: the own-glow pipeline could not be made (%s): such runs are drawn plain", SDL_GetError());
    }
    return true;
}

void renderer_layer_shutdown(Renderer *r)
{
    if (r->kind_pipeline != NULL) gpu_release_pipeline(r->gpu, r->kind_pipeline);
    if (r->ui_pipeline != NULL)   gpu_release_pipeline(r->gpu, r->ui_pipeline);
    if (r->own_glow_pipeline != NULL) gpu_release_pipeline(r->gpu, r->own_glow_pipeline);
    r->kind_pipeline     = NULL;
    r->ui_pipeline       = NULL;
    r->own_glow_pipeline = NULL;
}

/* ---- Drawing the runs --------------------------------------------------------- */

/* Builds a matrix that converts logical game coordinates (0..1920 across,
 * 0..1080 down) into the GPU's "clip space", which runs -1..+1 on both axes
 * with +y pointing UP. 'out' must point to 16 floats. GLSL expects matrices
 * column by column, so element [12] is column 3, row 0 (the x offset). */
static void make_projection(float out[16])
{
    memset(out, 0, 16 * sizeof(float));
    out[0]  =  2.0f / (float)GAME_WIDTH;    /* scale x: 0..W  ->  0..2   */
    out[5]  = -2.0f / (float)GAME_HEIGHT;   /* scale y and flip it        */
    out[10] =  1.0f;
    out[12] = -1.0f;                        /* shift x:  0..2  -> -1..+1 */
    out[13] =  1.0f;                        /* shift y:  0..-2 -> +1..-1 */
    out[15] =  1.0f;
}

/* The pipeline run 'run' is drawn with. In the overlay there is one. In
 * the scene: the flow one for a flow run, the own-glow one for an OWN_GLOW
 * run (shape.frag, no fades: plain if it could not be made), ui.frag's for
 * another kind than PLAIN or a run that is cut (its fade is ui.frag's; when
 * it could be made), else the plain one. */
static SDL_GPUGraphicsPipeline *run_pipeline(const Renderer *r, const DrawRun *run, bool overlay, bool cut)
{
    if (overlay) return r->ui_pipeline;
    if (run->flow) return r->flow_pipeline;
    if (run->kind == RENDER_KIND_OWN_GLOW) return r->own_glow_pipeline != NULL ? r->own_glow_pipeline : r->pipeline;
    if ((run->kind != RENDER_KIND_PLAIN || cut) && r->kind_pipeline != NULL) return r->kind_pipeline;
    return r->pipeline;
}

/* Where the picture's box 'c' lies in the target, pixels: left, top,
 * right, bottom ('vp' says where the 1920 x 1080 picture is in it). */
static void clip_pixels(const RenderClip *c, const SDL_GPUViewport *vp, float out[4])
{
    const float sx = vp->w / (float)GAME_WIDTH, sy = vp->h / (float)GAME_HEIGHT;
    out[0] = vp->x + c->x * sx;
    out[1] = vp->y + c->y * sy;
    out[2] = vp->x + (c->x + c->w) * sx;
    out[3] = vp->y + (c->y + c->h) * sy;
}

/* The scissor for those pixels: whole pixels that cover the box, kept
 * inside the target (w or h 0: nothing of it is in the target). */
static SDL_Rect scissor_of(const float px[4], Uint32 tw, Uint32 th)
{
    const int x0 = SDL_clamp((int)SDL_floorf(px[0]), 0, (int)tw), y0 = SDL_clamp((int)SDL_floorf(px[1]), 0, (int)th);
    const int x1 = SDL_clamp((int)SDL_ceilf(px[2]), x0, (int)tw), y1 = SDL_clamp((int)SDL_ceilf(px[3]), y0, (int)th);
    return (SDL_Rect){ x0, y0, x1 - x0, y1 - y0 };
}

void renderer_draw_runs(Renderer *r, SDL_GPURenderPass *pass, Uint32 layer_bits, bool overlay, const SDL_GPUViewport *viewport,
                        Uint32 target_w, Uint32 target_h)
{
    if (r->vertex_count == 0 || (overlay && r->ui_pipeline == NULL)) return;
    float projection[16];
    make_projection(projection);   /* the array decays to a pointer; the function fills it in */
    const SDL_GPUBufferBinding binding = { .buffer = r->vertex_buffer, .offset = 0 };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_PushGPUVertexUniformData(r->cmd, 0, projection, sizeof projection);

    /* One draw call per run. The pipeline is bound again only when a run
     * needs another than the one before it, and the scissor is set only
     * when a run is cut to another box than the one before it ('scissor':
     * the clip number it is set for; 0, the whole target, as a pass starts). */
    SDL_GPUGraphicsPipeline *bound = NULL;
    Uint8 scissor = 0;
    for (Uint32 i = 0; i < r->run_count; i++) {
        const DrawRun *run = &r->runs[i];
        const Uint32 end = run_end(r, i);
        if (end <= run->first || ((1u << run->layer) & layer_bits) == 0) continue;   /* empty, or another layer's */
        const RenderClip *cut = run_cut(r, run);
        float px[4] = { 0.0f, 0.0f, 0.0f, 0.0f };   /* the clip's box in the target's pixels */
        if (cut != NULL) clip_pixels(cut, viewport, px);
        const Uint8 want_scissor = cut != NULL ? run->clip : 0;
        if (want_scissor != scissor) {
            const SDL_Rect whole = { 0, 0, (int)target_w, (int)target_h };
            const SDL_Rect box = cut != NULL ? scissor_of(px, target_w, target_h) : whole;
            if (box.w <= 0 || box.h <= 0) continue;   /* cut to nothing: no pixel of it shows */
            SDL_SetGPUScissor(pass, &box);
            scissor = want_scissor;
        }
        SDL_GPUGraphicsPipeline *want = run_pipeline(r, run, overlay, cut != NULL);
        if (want != bound) {
            SDL_BindGPUGraphicsPipeline(pass, want);
            bound = want;
        }
        if (want == r->flow_pipeline && run->flow) {
            SDL_PushGPUFragmentUniformData(r->cmd, 0, run->params, sizeof run->params);
        } else if (want != r->pipeline && want != r->own_glow_pipeline) {   /* ui.frag: the run's kind, its clip's fades */
            const float sy = viewport->h / (float)GAME_HEIGHT;
            const UiUniforms u = {
                .mode = { (float)run->kind, cut != NULL ? cut->fade_top * sy : 0.0f, cut != NULL ? cut->fade_bottom * sy : 0.0f, 0.0f },
                .clip = { px[0], px[1], px[2], px[3] },
            };
            SDL_PushGPUFragmentUniformData(r->cmd, 0, &u, sizeof u);
        }
        const SDL_GPUTextureSamplerBinding tex_binding = { .texture = run->texture, .sampler = r->sampler };
        SDL_BindGPUFragmentSamplers(pass, 0, &tex_binding, 1);
        SDL_DrawGPUPrimitives(pass, end - run->first, 1, run->first, 0);
    }
    /* The scissor back to the whole target: the overlay's pass draws its
     * next layer with another call of this function, which starts from
     * "no scissor" (a clipped last run of the UI layer would otherwise cut
     * the SHOW layer to its box too). */
    if (scissor != 0) {
        const SDL_Rect whole = { 0, 0, (int)target_w, (int)target_h };
        SDL_SetGPUScissor(pass, &whole);
    }
}

void renderer_draw_overlay(Renderer *r, SDL_GPUTexture *target, const SDL_GPUViewport *viewport, Uint32 target_w, Uint32 target_h,
                           Uint32 layers)
{
    layers &= (Uint32)RENDER_LAYERS_ALL;
    if (layers == 0 || r->ui_pipeline == NULL || target == NULL) return;
    bool any = false;   /* is there a run to draw at all? */
    for (Uint32 i = 0; i < r->run_count && !any; i++) {
        any = ((1u << r->runs[i].layer) & layers) != 0 && run_end(r, i) > r->runs[i].first;
    }
    if (!any) return;
    /* LOAD keeps the finished picture; the interface is blended over it. */
    const SDL_GPUColorTargetInfo info = { .texture = target, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(r->cmd, &info, 1, NULL);
    SDL_SetGPUViewport(pass, viewport);   /* the picture's part of the window (no bars) */
    /* The layers in their order, whatever the order of the calls: UI, then SHOW. */
    for (int layer = RENDER_LAYER_UI; layer < RENDER_LAYER_COUNT; layer++) {
        if ((layers & (1u << layer)) != 0) renderer_draw_runs(r, pass, 1u << layer, true, viewport, target_w, target_h);
    }
    SDL_EndGPURenderPass(pass);
}

/* ---- A rectangle with round corners -------------------------------------------- */

/* One axis-aligned box as two triangles into pos / uv (6 entries each),
 * with a texture coordinate at each corner: 'ta' at (x0, y0), 'tb' at
 * (x1, y0), 'tc' at (x1, y1), 'td' at (x0, y1). */
static void box_uv(Vec2 *pos, Vec2 *uv, float x0, float y0, float x1, float y1, Vec2 ta, Vec2 tb, Vec2 tc, Vec2 td)
{
    pos[0] = vec2(x0, y0); pos[1] = vec2(x1, y0); pos[2] = vec2(x1, y1);
    pos[3] = vec2(x0, y0); pos[4] = vec2(x1, y1); pos[5] = vec2(x0, y1);
    uv[0] = ta; uv[1] = tb; uv[2] = tc;
    uv[3] = ta; uv[4] = tc; uv[5] = td;
}

void renderer_round_rect_points(Vec2 center, float w, float h, float radius, Vec2 pos[RENDERER_ROUND_RECT_VERTICES],
                                Vec2 uv[RENDERER_ROUND_RECT_VERTICES])
{
    radius = SDL_clamp(radius, 0.0f, SDL_max(SDL_min(w, h) * 0.5f, 0.0f));
    const float x0 = center.x - w * 0.5f, x3 = center.x + w * 0.5f, x1 = x0 + radius, x2 = x3 - radius;
    const float y0 = center.y - h * 0.5f, y3 = center.y + h * 0.5f, y1 = y0 + radius, y2 = y3 - radius;
    const Vec2 o = vec2(0.0f, 0.0f);   /* a flat part: (0, 0) all over, opaque */
    box_uv(pos, uv, x1, y0, x2, y3, o, o, o, o);             /* the middle, full height */
    box_uv(pos + 6, uv + 6, x0, y1, x1, y2, o, o, o, o);     /* the left and right strips between the corners */
    box_uv(pos + 12, uv + 12, x2, y1, x3, y2, o, o, o, o);
    /* The corners: (0, 0) at the corner's INNER point (the circle's centre),
     * 1 along each side at the outer edge, so length(u, v) is 1 on the arc. */
    box_uv(pos + 18, uv + 18, x0, y0, x1, y1, vec2(1, 1), vec2(0, 1), vec2(0, 0), vec2(1, 0));   /* top-left */
    box_uv(pos + 24, uv + 24, x2, y0, x3, y1, vec2(0, 1), vec2(1, 1), vec2(1, 0), vec2(0, 0));   /* top-right */
    box_uv(pos + 30, uv + 30, x2, y2, x3, y3, vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1));   /* bottom-right */
    box_uv(pos + 36, uv + 36, x0, y2, x1, y3, vec2(1, 0), vec2(0, 0), vec2(0, 1), vec2(1, 1));   /* bottom-left */
}

void renderer_round_rect(Renderer *r, Vec2 center, float w, float h, float radius, Color color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    if (SDL_min(radius, SDL_min(w, h) * 0.5f) <= 0.0f) {
        renderer_rect(r, center, w, h, color);
        return;
    }
    Vec2 pos[RENDERER_ROUND_RECT_VERTICES], uv[RENDERER_ROUND_RECT_VERTICES];   /* on the stack: gone at the return */
    renderer_round_rect_points(center, w, h, radius, pos, uv);
    const RenderKind before = renderer_set_kind(r, RENDER_KIND_CORNER);
    for (int i = 0; i < RENDERER_ROUND_RECT_VERTICES; i += 3) {
        renderer_triangle_uv(r, pos[i], pos[i + 1], pos[i + 2], uv[i], uv[i + 1], uv[i + 2], color);
    }
    renderer_set_kind(r, before);
}

/* ---- A line with round ends ---------------------------------------------------- */

/* One quad of a capsule: corners p0..p3 in order round it, with the texture
 * coordinates t0..t3. */
static void quad_uv(Renderer *r, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, Vec2 t0, Vec2 t1, Vec2 t2, Vec2 t3, Color c)
{
    renderer_triangle_uv(r, p0, p1, p2, t0, t1, t2, c);
    renderer_triangle_uv(r, p0, p2, p3, t0, t2, t3, c);
}

void renderer_capsule(Renderer *r, Vec2 a, Vec2 b, float thickness, Color color)
{
    const float half = thickness * 0.5f;
    if (half <= 0.0f) return;
    const Vec2 d = vec2_sub(b, a);
    const float len = vec2_length(d);
    const Vec2 dir = len > 0.0001f ? vec2_scale(d, 1.0f / len) : vec2(1.0f, 0.0f);   /* a dot: any direction does */
    /* The shape is drawn RENDERER_EDGE_PAD wider all round, with (u, v)
     * running past 1 there, so the shader has room for the rim's outer half
     * (ui.frag, CORNER: opaque where length(u, v) is under 1). Across the
     * line v runs -s..s; along it u is 0 over the body and 0..s over each
     * end, so an end is a half disc and the body's sides are straight. */
    const float out = half + RENDERER_EDGE_PAD, s = out / half;
    const Vec2 n = vec2(-dir.y * out, dir.x * out), e = vec2_scale(dir, out);
    const Vec2 a0 = vec2_add(a, n), a1 = vec2_sub(a, n), b0 = vec2_add(b, n), b1 = vec2_sub(b, n);
    const RenderKind before = renderer_set_kind(r, RENDER_KIND_CORNER);
    if (len > 0.0001f) quad_uv(r, a0, b0, b1, a1, vec2(0, s), vec2(0, s), vec2(0, -s), vec2(0, -s), color);            /* the body */
    quad_uv(r, b0, vec2_add(b0, e), vec2_add(b1, e), b1, vec2(0, s), vec2(s, s), vec2(s, -s), vec2(0, -s), color);    /* the end at b */
    quad_uv(r, a0, a1, vec2_sub(a1, e), vec2_sub(a0, e), vec2(0, s), vec2(0, -s), vec2(s, -s), vec2(s, s), color);    /* the end at a */
    renderer_set_kind(r, before);
}
