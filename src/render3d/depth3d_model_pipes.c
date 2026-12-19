/* =============================================================================
 * render3d/depth3d_model_pipes.c: every pipeline the textured models are
 * drawn with (see depth3d_model_internal.h)
 *
 * A PIPELINE is the GPU's whole recipe for a draw: its shaders, the layout
 * of the vertices it reads, how depth is tested, what it draws into. The
 * models need twelve, made by ONE function (make_pipeline) from three
 * choices:
 *   - the KIND of copy: still (engine_depth3d_model.vert), bending
 *     (..._skin.vert: a second vertex buffer of joints and weights, the
 *     frame's rows in a storage buffer) or morphing (..._morph.vert: the
 *     rows and the model's deltas in two storage buffers);
 *   - the MAIN pass (lit: the HDR colour target, multisampled, reversed
 *     depth) or the SHADOW maps (depth only, plain depth, the map's slope
 *     bias; the sun's and the lamps' alike);
 *   - OPAQUE or CUT-OUT: a cut-out copy (its material masks or blends)
 *     runs a fragment shader that may DISCARD a pixel
 *     (engine_depth3d_model_cut.frag; into the shadow maps
 *     engine_shadow3d_model_cut.frag, which reads the colour picture's
 *     coverage). A shader that may discard turns off the GPU's EARLY depth
 *     test (the depth is known only once the shader has run), so the opaque
 *     copies keep pipelines without it: they are most of a scene.
 *
 * WHEN THEY ARE MADE. A pipeline is WANTED once its kind is in use (the
 * still opaque one with the first model or material, the bending and
 * morphing ones with the first skin or morph, a cut-out one when a copy of
 * a cut-out material is first drawn) and made at the next chance: at once
 * for the enables, before the frame's passes for the cut-out ones
 * (depth3_model_prepare), and with the shadow maps for the shadow ones (a
 * shadow pipeline for every main-pass one made). Each is tried once: a
 * failure is logged and remembered (that kind is then not drawn, or a
 * cut-out copy drawn whole by the opaque pipeline: never fatal); the shadow
 * ones are tried again when the maps are made again.
 * ============================================================================= */

#include "render3d/depth3d_model_internal.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"
#include "render3d/skin3d_internal.h"   /* skin3_pass_enable_gpu: the frame's rows */

#include <stddef.h>   /* offsetof */

/* The vertex inputs of a pipeline of 'kind': a Depth3ModelVertex in slot 0
 * (the main pass's: all of it; the shadow maps': the point, the u, v and
 * the colour, all a cut-out shadow needs), and for a bending or morphing
 * copy a Depth3ModelSkinVertex in slot 1 (locations 4 and 5). 'a' holds 7. */
static SDL_GPUVertexInputState vertex_input(Depth3ModelKind kind, bool lit, SDL_GPUVertexBufferDescription *buffers,
                                            SDL_GPUVertexAttribute *a)
{
    buffers[0] = (SDL_GPUVertexBufferDescription){ .slot = 0, .pitch = sizeof(Depth3ModelVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    buffers[1] = (SDL_GPUVertexBufferDescription){ .slot = 1, .pitch = sizeof(Depth3ModelSkinVertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    const SDL_GPUVertexElementFormat f2 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, f3 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                                     f4 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    Uint32 n = 0;
    a[n++] = (SDL_GPUVertexAttribute){ 0, 0, f3, offsetof(Depth3ModelVertex, x) };
    if (lit) {
        a[n++] = (SDL_GPUVertexAttribute){ 1, 0, f3, offsetof(Depth3ModelVertex, nx) };
        a[n++] = (SDL_GPUVertexAttribute){ 2, 0, f4, offsetof(Depth3ModelVertex, tx) };
    }
    a[n++] = (SDL_GPUVertexAttribute){ 3, 0, f2, offsetof(Depth3ModelVertex, u) };
    /* Four bytes read as 0..1 (UBYTE4_NORM): the vertex's colour. */
    a[n++] = (SDL_GPUVertexAttribute){ 6, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(Depth3ModelVertex, colour) };
    const bool bends = kind != DEPTH3_MODEL_STILL;
    if (bends) {
        /* Whole numbers (uvec4 in the shader), then 0..255 read as 0..1. */
        a[n++] = (SDL_GPUVertexAttribute){ 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, offsetof(Depth3ModelSkinVertex, joint) };
        a[n++] = (SDL_GPUVertexAttribute){ 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(Depth3ModelSkinVertex, weight) };
    }
    return (SDL_GPUVertexInputState){ .vertex_buffer_descriptions = buffers, .num_vertex_buffers = bends ? 2u : 1u,
                                      .vertex_attributes = a, .num_vertex_attributes = n };
}

/* The two shaders of a pipeline (NULL, logged by the loader, on failure).
 * Vertex: no sampler, the storage buffers of its kind (the rows; and the
 * deltas, morphing), two blocks (Uniforms, Model). Fragment, main pass: six
 * samplers (the shadow map, the colour, finish and light pictures, the sky's
 * cube, the lamps' atlas), four storage buffers (the light lists, the
 * lamps' shadow records, the irradiance probes), two blocks (Scene, Material); shadow maps: none,
 * or the cut-out one's colour picture and its Material block. */
static void load_shaders(Depth3 *d, Depth3ModelKind kind, bool lit, bool cut, SDL_GPUShader **vs, SDL_GPUShader **fs)
{
    static const char *const VERTEX[DEPTH3_MODEL_KINDS][2] = {
        { "engine_shadow3d_model.vert.spv", "engine_depth3d_model.vert.spv" },
        { "engine_shadow3d_model_skin.vert.spv", "engine_depth3d_model_skin.vert.spv" },
        { "engine_shadow3d_model_morph.vert.spv", "engine_depth3d_model_morph.vert.spv" },
    };
    const Uint32 storage = kind == DEPTH3_MODEL_MORPHED ? 2u : kind == DEPTH3_MODEL_BENT ? 1u : 0u;
    *vs = shader_load_storage(d->gpu, VERTEX[kind][lit ? 1 : 0], SDL_GPU_SHADERSTAGE_VERTEX, 0, storage, 2);
    if (lit) {
        *fs = shader_load_storage(d->gpu, cut ? "engine_depth3d_model_cut.frag.spv" : "engine_depth3d_model.frag.spv",
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 6, 4, 2);
    } else {
        *fs = cut ? shader_load(d->gpu, "engine_shadow3d_model_cut.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1)
                  : shader_load(d->gpu, "engine_shadow3d.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);
    }
}

/* One of the twelve: kind 'kind', the main pass's ('lit') or the shadow
 * maps' (with 'slope_bias'), cut-out or not. NULL (logged) on failure. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d, Depth3ModelKind kind, bool lit, bool cut, float slope_bias)
{
    SDL_GPUVertexBufferDescription buffers[2];
    SDL_GPUVertexAttribute attributes[7];
    SDL_GPUShader *vs = NULL, *fs = NULL;
    load_shaders(d, kind, lit, cut, &vs, &fs);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = { .format = POSTFX_HDR_FORMAT };   /* opaque: no blending */
        SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .vertex_input_state = vertex_input(kind, lit, buffers, attributes),
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            /* Both sides drawn: a mirrored copy turns its triangles round, and a double-sided material shows its back. */
            .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
            .multisample_state = { .sample_count = d->samples },
            .depth_stencil_state = {
                .compare_op = SDL_GPU_COMPAREOP_GREATER,   /* reversed depth, as the rest of the pass */
                .enable_depth_test = true,
                .enable_depth_write = true,
            },
            .target_info = {
                .color_target_descriptions = &target, .num_color_targets = 1,
                .depth_stencil_format = d->depth_format, .has_depth_stencil_target = true,
            },
        };
        if (!lit) {   /* the shadow maps': depth only, plain depth, the map's slope bias (as the rest of the casters) */
            info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
            info.rasterizer_state.enable_depth_bias = true;
            info.rasterizer_state.depth_bias_slope_factor = slope_bias;
            info.rasterizer_state.depth_bias_constant_factor = slope_bias * 0.5f;
            info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            info.target_info.color_target_descriptions = NULL;
            info.target_info.num_color_targets = 0;
            info.target_info.depth_stencil_format = d->shadow_format;
        }
        static const char *const TAGS[DEPTH3_MODEL_KINDS][2][2] = {
            { { "model.shadow", "model.shadow_cut" }, { "model.pipeline", "model.pipeline_cut" } },
            { { "model_skin.shadow", "model_skin.shadow_cut" }, { "model_skin.pipeline", "model_skin.pipeline_cut" } },
            { { "model_morph.shadow", "model_morph.shadow_cut" }, { "model_morph.pipeline", "model_morph.pipeline_cut" } },
        };
        pipeline = gpu_create_pipeline(d->gpu, &info, TAGS[kind][lit ? 1 : 0][cut ? 1 : 0]);
    }
    if (pipeline == NULL) {
        static const char *const KINDS[DEPTH3_MODEL_KINDS] = { "still", "bending", "morphing" };
        SDL_Log("depth3: the %s%s models' %s pipeline could not be made: %s", cut ? "cut-out " : "", KINDS[kind],
                lit ? "lit" : "shadow", SDL_GetError());
    }
    if (vs != NULL) gpu_release_shader(d->gpu, vs);   /* the pipeline keeps what it needs */
    if (fs != NULL) gpu_release_shader(d->gpu, fs);
    return pipeline;
}

Depth3ModelKind depth3_model_kind(const Depth3ModelItem *it)
{
    return it->morph != NULL ? DEPTH3_MODEL_MORPHED : it->skin != NULL ? DEPTH3_MODEL_BENT : DEPTH3_MODEL_STILL;
}

void depth3_model_pipes_lit(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->gpu == NULL) return;
    for (int k = 0; k < DEPTH3_MODEL_KINDS; k++) {
        for (int c = 0; c < 2; c++) {
            if (!p->wanted[k][c] || p->lit[k][c] != NULL || p->lit_failed[k][c]) continue;
            p->lit[k][c] = make_pipeline(d, (Depth3ModelKind)k, true, c != 0, 0.0f);
            p->lit_failed[k][c] = p->lit[k][c] == NULL;   /* remembered: not tried (and logged) again */
        }
    }
}

void depth3_model_shadow_init(Depth3 *d, float slope_bias)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->gpu == NULL) return;
    for (int k = 0; k < DEPTH3_MODEL_KINDS; k++) {
        for (int c = 0; c < 2; c++) {
            if (p->lit[k][c] == NULL || p->shadow[k][c] != NULL || p->shadow_failed[k][c]) continue;
            p->shadow[k][c] = make_pipeline(d, (Depth3ModelKind)k, false, c != 0, slope_bias);
            p->shadow_failed[k][c] = p->shadow[k][c] == NULL;   /* that kind casts no shadow until the maps are made again */
        }
    }
}

SDL_GPUGraphicsPipeline *depth3_model_pipe(const Depth3 *d, Depth3ModelKind k, bool cut, bool shadow)
{
    const struct Depth3ModelPass *p = d->model;
    SDL_GPUGraphicsPipeline *const (*set)[2] = shadow ? p->shadow : p->lit;
    return cut && set[k][1] != NULL ? set[k][1] : set[k][0];
}

void depth3_model_pipes_release(Depth3 *d, bool shadow_only)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL) return;
    for (int k = 0; k < DEPTH3_MODEL_KINDS; k++) {
        for (int c = 0; c < 2; c++) {
            if (p->shadow[k][c] != NULL && d->gpu != NULL) gpu_release_pipeline(d->gpu, p->shadow[k][c]);
            p->shadow[k][c] = NULL;
            p->shadow_failed[k][c] = false;   /* a new map gives them one new try */
            if (shadow_only) continue;
            if (p->lit[k][c] != NULL && d->gpu != NULL) gpu_release_pipeline(d->gpu, p->lit[k][c]);
            p->lit[k][c] = NULL;
        }
    }
}

void depth3_model_shadow_release(Depth3 *d)
{
    depth3_model_pipes_release(d, true);
}

/* ---- The kinds' enables ------------------------------------------------------------ */

void depth3_model_skin_enable(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->collecting || d->gpu == NULL || p->wanted[DEPTH3_MODEL_BENT][0]) return;
    p->wanted[DEPTH3_MODEL_BENT][0] = true;
    if (skin3_pass_enable_gpu(d)) depth3_model_pipes_lit(d);   /* the poses are in the figures' rows */
    else p->lit_failed[DEPTH3_MODEL_BENT][0] = true;
    if (p->lit[DEPTH3_MODEL_BENT][0] == NULL) SDL_Log("depth3: textured models cannot bend on this pass");
}

void depth3_model_morph_enable(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->collecting || d->gpu == NULL || p->wanted[DEPTH3_MODEL_MORPHED][0]) return;
    p->wanted[DEPTH3_MODEL_MORPHED][0] = true;
    if (skin3_pass_enable_gpu(d)) depth3_model_pipes_lit(d);   /* the weights are in the rows */
    else p->lit_failed[DEPTH3_MODEL_MORPHED][0] = true;
    if (p->lit[DEPTH3_MODEL_MORPHED][0] == NULL) SDL_Log("depth3: textured models cannot morph on this pass");
}
