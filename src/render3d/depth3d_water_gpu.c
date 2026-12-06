/* =============================================================================
 * render3d/depth3d_water_gpu.c: the water's GPU side (see depth3d_water.h)
 *
 * What the pass keeps for water (struct Depth3WaterPass, made once by
 * depth3_water_init, every GPU object through the ledger's wrappers,
 * render/gpu_ledger.h, tagged "water.*"): one pipeline
 * (engine_depth3d_water.vert and .frag, BLENDED over what is already drawn,
 * so the ground shows through shallows), the ring grid's index lists (the
 * ground's: depth3_terrain_make_indices, block by block), a nearest
 * sampler for the shore's height field, and this frame's queued waters
 * (copies). There is no vertex buffer: the vertex shader makes each vertex
 * from its number.
 *
 * Each frame depth3_water_draw only copies the water and its time into the
 * queue; depth3_end, at the end of its main pass (after everything opaque),
 * works out each water's numbers once (its waves' phases in double, the
 * scene's light and air, the live ripples' ages), and draws each ring
 * BLOCK BY BLOCK as the ground does: a block whose box (the waves' reach
 * up, down and sideways round it) is out of the camera's view is left out
 * (render3d/depth3d_cull.h), and each run of neighbouring blocks kept is
 * one draw. The many lights (render3d/depth3d_lights.h) are the main
 * pass's own: the same storage buffers bound, the same rows of numbers.
 * Nothing goes into the shadow pass: the water casts no shadow.
 * ============================================================================= */
#include "render3d/depth3d_water.h"
#include "render3d/depth3d_water_internal.h"
#include "render3d/depth3d_terrain_internal.h"   /* the ring grid's index lists, the morph's numbers */
#include "render3d/depth3d_internal.h"           /* the vertex uniforms, the pass's hooks */

#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render/postfx.h"       /* POSTFX_HDR_FORMAT */
#include "render/shader.h"

/* The water block of engine_water3d.glsl, member for member (std140: all vec4). */
typedef struct WaterUniforms {
    float eye[4];
    float origin[4];
    float counts[4];
    float wave_a[DEPTH3_WATER_MAX_WAVES][4];
    float wave_b[DEPTH3_WATER_MAX_WAVES][4];
    float deep[4];
    float shallow[4];
    float foam[4];
    float shore[4];
    float fog[4];
    float sun_dir[4];
    float sun_color[4];
    float ambient[4];
    float sky_up[4];
    float zenith[4];
    float air[4];
    float ripples[DEPTH3_WATER_MAX_RIPPLES][4];
    float light_grid[4];    /* the main pass's own rows (Depth3FragmentUniforms): the lights' clusters */
    float light_depth[4];
    float curve_top[4];     /* xy: the world (x, z) the curve drops from (depth3_water_curve_top) */
} WaterUniforms;
/* std140 (the GLSL rules for a uniform block's bytes: depth3d_internal.h
 * explains them) checked when the code compiles: offsetof gives a member's
 * byte offset, which must be its vec4 row in the block times 16. The same
 * struct feeds the vertex shader (slot 1) and the fragment shader (slot 0). */
#define WATER_ROW(member, row) \
    _Static_assert(offsetof(WaterUniforms, member) == (row) * 16, "engine_water3d.glsl, block Water: " #member)
_Static_assert(sizeof(WaterUniforms) == 49 * 16, "engine_water3d.glsl, block Water: 784 bytes");
WATER_ROW(eye, 0);       WATER_ROW(origin, 1);      WATER_ROW(counts, 2);   WATER_ROW(wave_a, 3);
WATER_ROW(wave_b, 11);   WATER_ROW(deep, 19);       WATER_ROW(shallow, 20); WATER_ROW(foam, 21);
WATER_ROW(shore, 22);    WATER_ROW(fog, 23);        WATER_ROW(sun_dir, 24); WATER_ROW(sun_color, 25);
WATER_ROW(ambient, 26);  WATER_ROW(sky_up, 27);     WATER_ROW(zenith, 28);  WATER_ROW(air, 29);
WATER_ROW(ripples, 30);  WATER_ROW(light_grid, 46); WATER_ROW(light_depth, 47);
WATER_ROW(curve_top, 48);
#undef WATER_ROW

/* The ring block of engine_depth3d_water.vert. */
typedef struct WaterRingUniforms {
    float ring[4];    /* corner x, z (lattice), metres a cell, cells a side */
    float morph[4];   /* start (cells), width (cells), morphs (0/1), unused */
} WaterRingUniforms;
_Static_assert(sizeof(WaterRingUniforms) == 32, "engine_depth3d_water.vert, block Ring: 32 bytes");
_Static_assert(offsetof(WaterRingUniforms, morph) == 16, "engine_depth3d_water.vert, block Ring: morph");

/* One water queued this frame: a copy, and its time. */
typedef struct Depth3WaterItem {
    Depth3Water water;
    double      time;
} Depth3WaterItem;

/* The pass's water objects. Private: depth3d.h only names the struct. */
struct Depth3WaterPass {
    SDL_GPUGraphicsPipeline *pipeline;   /* OWNED */
    SDL_GPUBuffer           *indices;    /* OWNED: the ring grid's ten index lists */
    SDL_GPUSampler          *nearest;    /* OWNED: the shore's heights, texel by texel */
    Depth3WaterItem          items[DEPTH3_MAX_WATERS];
};

static void set4(float *out, float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

/* ---- Set-up --------------------------------------------------------------------------- */

/* The water's pipeline: the lit pass's targets and depth test, blended
 * (the colour over what is there by its alpha), no vertex input. */
static SDL_GPUGraphicsPipeline *make_pipeline(Depth3 *d)
{
    /* Vertex: 0 samplers, 3 uniform blocks (the camera's, the water's, the ring's).
     * Fragment: 2 samplers (the shadow map, the shore), 2 storage buffers
     * (the lights and their clusters, depth3d_lights.c), 1 block (the water's). */
    SDL_GPUShader *vs = shader_load(d->gpu, "engine_depth3d_water.vert.spv", SDL_GPU_SHADERSTAGE_VERTEX, 0, 3);
    SDL_GPUShader *fs = shader_load_storage(d->gpu, "engine_depth3d_water.frag.spv", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 2, 1);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (vs != NULL && fs != NULL) {
        const SDL_GPUColorTargetDescription target = {
            .format = POSTFX_HDR_FORMAT,
            .blend_state = {
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                /* The picture's alpha is left as it is: 1, or in a frame with blended quads
                 * (depth3d_blend.h) the depth of what lies under the water, which they fade against. */
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            },
        };
        const SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs,
            .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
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
        pipeline = gpu_create_pipeline(d->gpu, &info, "water.pipeline");
        if (pipeline == NULL) SDL_Log("depth3: the water's pipeline failed: %s", SDL_GetError());
    }
    gpu_release_shader(d->gpu, vs);   /* safe on NULL; the pipeline keeps what it needs */
    gpu_release_shader(d->gpu, fs);
    return pipeline;
}

void depth3_water_shutdown(Depth3 *d)
{
    struct Depth3WaterPass *p = d->water;
    if (p != NULL && d->gpu != NULL) {
        gpu_release_pipeline(d->gpu, p->pipeline);   /* each safe on NULL */
        gpu_release_buffer(d->gpu, p->indices);
        gpu_release_sampler(d->gpu, p->nearest);
    }
    SDL_free(p);
    d->water = NULL;
    d->water_count = 0;
}

bool depth3_water_init(Depth3 *d)
{
    if (d->collecting) return true;   /* headless: draws are only counted */
    if (d->water != NULL) return true;
    if (d->gpu == NULL) return false;
    d->water = SDL_calloc(1, sizeof *d->water);   /* once: freed by depth3_water_shutdown */
    if (d->water == NULL) return false;
    const SDL_GPUSamplerCreateInfo nearest = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
    };
    d->water->pipeline = make_pipeline(d);
    d->water->indices = depth3_terrain_make_indices(d, "water.indices");
    d->water->nearest = gpu_create_sampler(d->gpu, &nearest, "water.sampler");
    if (d->water->pipeline == NULL || d->water->indices == NULL || d->water->nearest == NULL) {
        SDL_Log("depth3: the water's GPU side failed: %s", SDL_GetError());
        depth3_water_shutdown(d);
        return false;
    }
    return true;
}

/* ---- Each frame ----------------------------------------------------------------------- */

void depth3_water_draw(Depth3 *d, const Depth3Water *w, double time)
{
    if (!d->in_frame || d->water_count >= DEPTH3_MAX_WATERS || (!d->collecting && d->water == NULL)) {
        d->instances_dropped++;
        return;
    }
    if (!d->collecting) d->water->items[d->water_count] = (Depth3WaterItem){ *w, time };   /* a copy: about 1 KB */
    d->water_count++;
}

/* The scene's light and air, as engine_depth3d.frag is given them; the
 * lights' clusters are the main pass's own rows ('fu'). */
static void fill_scene(WaterUniforms *u, const Depth3Scene *s, const Depth3FragmentUniforms *fu)
{
    SDL_memcpy(u->light_grid, fu->light_grid, sizeof u->light_grid);   /* sizeof an array member: its 16 bytes */
    SDL_memcpy(u->light_depth, fu->light_depth, sizeof u->light_depth);
    const Vec3 sun = vec3_normalise(s->sun_dir, vec3(0.0f, 1.0f, 0.0f));
    const Uint32 texels = depth3_shadow_texels(s);   /* the size the map is made with (depth3d_internal.h) */
    const bool shadows = texels > 0u;
    set4(u->fog, s->fog.r, s->fog.g, s->fog.b, s->fog_density);
    set4(u->sun_dir, sun.x, sun.y, sun.z, (float)s->sky);
    set4(u->sun_color, s->sun.r, s->sun.g, s->sun.b, shadows ? SDL_clamp(s->shadow_strength, 0.0f, 1.0f) : 0.0f);
    set4(u->ambient, s->ambient.r, s->ambient.g, s->ambient.b, 0.0f);
    set4(u->sky_up, s->sky_up.r, s->sky_up.g, s->sky_up.b, shadows ? 1.0f / (float)texels : 0.0f);
    set4(u->zenith, s->sky_zenith.r, s->sky_zenith.g, s->sky_zenith.b, 0.0f);
    set4(u->air, SDL_max(s->fog_falloff, 0.0f), SDL_max(s->sun_scatter, 0.0f), 0.0f, 0.0f);
}

/* One water's numbers this frame (about 1.4 KB, on the stack). */
static void fill_water(WaterUniforms *u, const Depth3WaterItem *item, const Depth3Scene *s, const Depth3FragmentUniforms *fu)
{
    const Depth3Water *w = &item->water;
    SDL_memset(u, 0, sizeof *u);
    const float ox = depth3_water_origin(s->eye.x), oz = depth3_water_origin(s->eye.z);
    Depth3WaterWaveNow now[DEPTH3_WATER_MAX_WAVES];
    const int waves = depth3_water_waves_now(w, item->time, ox, oz, now);
    for (int i = 0; i < waves; i++) {
        set4(u->wave_a[i], now[i].dir_x, now[i].dir_z, now[i].k, now[i].phase);
        set4(u->wave_b[i], now[i].amplitude, now[i].horizontal, now[i].length, 0.0f);
    }
    int ripples = 0;   /* only the live ones, packed */
    for (int i = 0; i < DEPTH3_WATER_MAX_RIPPLES; i++) {
        const Depth3WaterRipple *r = &w->ripples[i];
        const double age = item->time - r->start;
        if (r->strength > 0.0f && age >= 0.0 && age < (double)DEPTH3_WATER_RIPPLE_LIFE) {
            set4(u->ripples[ripples++], r->x, r->z, (float)age, r->strength);
        }
    }
    set4(u->eye, s->eye.x, s->eye.y, s->eye.z, w->level);
    set4(u->origin, ox, oz, w->curve_radius > 0.0f ? 0.5f / w->curve_radius : 0.0f, SDL_max(w->cell, 1e-3f));
    const Vec2 top = depth3_water_curve_top(w, s->eye);
    set4(u->curve_top, top.x, top.y, 0.0f, 0.0f);
    set4(u->counts, (float)waves, (float)ripples, SDL_clamp(w->storm, 0.0f, 1.0f), (float)SDL_fmod(item->time, 3600.0));
    set4(u->deep, w->deep.r, w->deep.g, w->deep.b, SDL_max(w->clarity, 0.01f));
    set4(u->shallow, w->shallow.r, w->shallow.g, w->shallow.b, SDL_max(w->shore_foam, 0.0f));
    set4(u->foam, w->foam.r, w->foam.g, w->foam.b, SDL_clamp(w->gloss, 1.0f, 4000.0f));
    const Depth3Terrain *t = w->shore;
    const bool shore = t != NULL && t->heights != NULL;
    set4(u->shore, shore ? 1.0f : 0.0f, shore ? (float)t->texels : 1.0f, shore ? t->metres_per_texel : 1.0f, 0.0f);
    fill_scene(u, s, fu);
    /* SURFACE ONLY (render3d/depth3d_sea.h), in lanes the block had spare:
     * zenith.a 1, air.z and air.w the fade's two distances. */
    u->zenith[3] = w->surface_only ? 1.0f : 0.0f;
    u->air[2] = w->surface_only ? SDL_max(w->fade_from, 0.0f) : 0.0f;
    u->air[3] = w->surface_only ? SDL_max(w->fade_to, 0.0f) : 0.0f;
}

/* Ring 'r''s blocks the camera may see, each run of neighbours in one draw
 * (as the ground's draw_blocks). */
static void draw_blocks(const Depth3 *d, SDL_GPURenderPass *pass, const Depth3Water *w, Vec3 eye, const Depth3TerrainRing *r)
{
    const Uint32 *starts = depth3_terrain_block_starts(r->hole);
    const Uint32 base = depth3_terrain_first_index(r->hole);
    Uint32 run_start = 0, run_end = 0;   /* the stretch waiting to be drawn (empty: equal) */
    for (int b = 0; b < DEPTH3_TERRAIN_BLOCKS * DEPTH3_TERRAIN_BLOCKS; b++) {
        if (starts[b + 1] == starts[b]) continue;   /* all hole */
        Vec3 lo, hi;
        depth3_water_block_box(w, eye, r, b % DEPTH3_TERRAIN_BLOCKS, b / DEPTH3_TERRAIN_BLOCKS, &lo, &hi);
        if ((depth3_cull_box(&d->cull, lo, hi, false) & 1u) == 0) continue;   /* bit 0: the main pass */
        if (run_end != starts[b]) {
            if (run_end > run_start) SDL_DrawGPUIndexedPrimitives(pass, run_end - run_start, 1, base + run_start, 0, 0);
            run_start = starts[b];
        }
        run_end = starts[b + 1];
    }
    if (run_end > run_start) SDL_DrawGPUIndexedPrimitives(pass, run_end - run_start, 1, base + run_start, 0, 0);
}

void depth3_water_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                           const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    const struct Depth3WaterPass *p = d->water;
    if (d->water_count == 0 || p == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, p->pipeline);
    const SDL_GPUBufferBinding indices = { .buffer = p->indices, .offset = 0 };
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_16BIT);
    depth3_lights_bind(d, pass);   /* the main pass's light lists (storage buffers after the two samplers) */
    SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
    for (int i = 0; i < d->water_count; i++) {
        const Depth3WaterItem *item = &p->items[i];
        WaterUniforms u;
        fill_water(&u, item, scene, fu);
        /* With no shore the shadow map stands in (never read: shore.x is 0). */
        const Depth3Terrain *t = item->water.shore;
        const bool shore = t != NULL && t->heights != NULL;
        const SDL_GPUTextureSamplerBinding samplers[2] = {
            { .texture = d->shadow_map, .sampler = d->shadow_sampler },
            { .texture = shore ? t->heights : d->shadow_map, .sampler = p->nearest },
        };
        SDL_BindGPUFragmentSamplers(pass, 0, samplers, 2);
        SDL_PushGPUVertexUniformData(cmd, 1, &u, sizeof u);
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
        Depth3TerrainRing rings[DEPTH3_TERRAIN_MAX_RINGS];
        const int n = depth3_water_rings(&item->water, scene->eye, rings);
        for (int k = 0; k < n; k++) {
            WaterRingUniforms ru;
            set4(ru.ring, (float)rings[k].corner_x, (float)rings[k].corner_z, rings[k].spacing, (float)DEPTH3_TERRAIN_GRID);
            set4(ru.morph, (float)DEPTH3_TERRAIN_MORPH_START, (float)DEPTH3_TERRAIN_MORPH_CELLS, rings[k].morphs ? 1.0f : 0.0f, 0.0f);
            SDL_PushGPUVertexUniformData(cmd, 2, &ru, sizeof ru);
            draw_blocks(d, pass, &item->water, scene->eye, &rings[k]);
        }
    }
}
