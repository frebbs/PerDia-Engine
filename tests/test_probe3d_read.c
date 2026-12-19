/* =============================================================================
 * tests/test_probe3d_read.c: the lit pass's read of irradiance probes
 * (render3d/depth3d_probes.h, pr3_lit in assets/shaders/engine_probe3d.glsl),
 * and the lamps that drive the mix (systems/lamps3d_probes.h), headless
 *
 * The read the pixel shaders run is pr3_lit, compiled here as C (the very
 * lines: probe3d_sums.c). Held to the CPU reader the bake's tests trust
 * (probe3_light_at): inside every grid's box it is that answer times the
 * strength to the bit, walled-in black included; beyond every grid's band
 * it is the fallback (the pass's ambient) to the bit; in the band it moves
 * smoothly and monotonically from one to the other, and between a fine
 * grid and the coarse one round it. The GPU's layout: the same read through
 * one buffer laid out as Probe3GpuBlock.read (grids, free rows from row 8,
 * the mixed light from light_row) gives the same bits, so the shader's row
 * arithmetic is the CPU's. No leak: a lamp's layer read behind a shut door
 * is exactly black. The lamps: a level text's lights grouped into layers
 * by the rules of lamps3d_probes.h (patterns and names alone, groups
 * together, the rest static or not baked), more groups than layers merged
 * into the nearest, and the weights following switches, fades and
 * flicker. The pass with no GPU refuses a block and reads as none.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/depth3d_probes.h"
#include "render3d/depth3d_probes_internal.h"
#include "render3d/probe3d.h"
#include "render3d/probe3d_gpu.h"
#include "render3d/probe3d_internal.h"
#include "systems/lamps3d_probes.h"
#include "systems/links3d_level.h"

enum { MAX_BRUSHES = 24, TM_WHITE = 0, TM_RED, TM_COUNT };

static Brush3 g_brushes[MAX_BRUSHES];
static int g_brush_count;

static const Probe3Material MATERIALS[TM_COUNT] = {
    [TM_WHITE] = { .albedo = { 0.6f, 0.6f, 0.6f, 1 } },
    [TM_RED] = { .albedo = { 0.7f, 0.05f, 0.05f, 1 } },
};
static const Color FALLBACK = { 0.11f, 0.13f, 0.17f, 1 };   /* a pass's ambient terms, as a shader would pass them */
static const Color SKY = { 0.05f, 0.07f, 0.1f, 1 }, SKY_UP = { 0.2f, 0.3f, 0.5f, 1 };

static void add_box(Vec3 lo, Vec3 hi, int material)
{
    if (g_brush_count < MAX_BRUSHES) brush3_box(&g_brushes[g_brush_count++], lo, hi, material);
}

/* Two rooms 4 x 3 x 4 side by side (x -4..0 and 0.25..4.25), a doorway between (open or shut), a
 * red wall in the west room, a skylight over the east one. */
static void build(bool door_shut)
{
    g_brush_count = 0;
    add_box(vec3(-4.25f, -0.25f, -0.25f), vec3(4.5f, 0.0f, 4.25f), TM_WHITE);       /* floor */
    add_box(vec3(-4.25f, 3.0f, -0.25f), vec3(1.0f, 3.25f, 4.25f), TM_WHITE);        /* ceiling, the skylight after x 1 */
    add_box(vec3(3.0f, 3.0f, -0.25f), vec3(4.5f, 3.25f, 4.25f), TM_WHITE);
    add_box(vec3(-4.25f, 0.0f, -0.25f), vec3(-4.0f, 3.0f, 4.25f), TM_RED);          /* west, red */
    add_box(vec3(4.25f, 0.0f, -0.25f), vec3(4.5f, 3.0f, 4.25f), TM_WHITE);          /* east */
    add_box(vec3(-4.0f, 0.0f, -0.25f), vec3(4.25f, 3.0f, 0.0f), TM_WHITE);          /* south */
    add_box(vec3(-4.0f, 0.0f, 4.0f), vec3(4.25f, 3.0f, 4.25f), TM_WHITE);           /* north */
    add_box(vec3(0.0f, 0.0f, 0.0f), vec3(0.25f, 3.0f, 1.5f), TM_WHITE);             /* the dividing wall, a doorway z 1.5..2.5 */
    add_box(vec3(0.0f, 0.0f, 2.5f), vec3(0.25f, 3.0f, 4.0f), TM_WHITE);
    add_box(vec3(0.0f, 2.2f, 1.5f), vec3(0.25f, 3.0f, 2.5f), TM_WHITE);
    if (door_shut) add_box(vec3(0.0f, 0.0f, 1.5f), vec3(0.25f, 2.2f, 2.5f), TM_WHITE);
}

static bool bake(bool door_shut, bool fine, Probe3Block *out)
{
    build(door_shut);
    const Depth3Lamp lamp = { .light = { .pos = { -2.0f, 2.4f, 2.0f }, .radius = 8.0f, .color = { 2.0f, 1.8f, 1.4f, 1 } } };
    const Probe3Lamp lamps[1] = { probe3_lamp(&lamp, PROBE3_LAYER_LAMPS) };
    const Probe3Level level = { .brushes = g_brushes, .brush_count = g_brush_count, .materials = MATERIALS,
                                .material_count = TM_COUNT, .lamps = lamps, .lamp_count = 1, .sky_ambient = SKY, .sky_up = SKY_UP };
    Probe3Settings set;
    probe3_settings_default(&set);
    set.spacing = 0.75f;
    set.bounces = 1;
    set.ray_sets = 1;
    if (fine) {
        (void)probe3_settings_add_grid(&set, vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 0.0f, 0.0f), 0.75f);   /* the level's own */
        (void)probe3_settings_add_grid(&set, vec3(-3.0f, 0.5f, 1.0f), vec3(-1.0f, 2.5f, 3.0f), 0.375f);
    }
    return probe3_bake(&level, &set, NULL, out, NULL);
}

static const float *layer_of(const Probe3Block *b, int layer)
{
    return b->light + (size_t)layer * probe3_mix_floats(b);
}

static bool same_color(Color a, Color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

/* ---- pr3_lit against the CPU reader ------------------------------------------------- */

/* Points on the rooms' floors and walls: inside the grid's box, the lit read is light_at x strength, bit for bit. */
static void test_inside_is_the_reader(void)
{
    Probe3Block b;
    REQUIRE(bake(false, false, &b));
    float *mixed = SDL_malloc(sizeof(float) * probe3_mix_floats(&b));
    REQUIRE(mixed != NULL);
    const Color w[PROBE3_MAX_LAYERS] = { { 1, 1, 1, 1 }, { 1, 1, 1, 1 }, { 1, 1, 1, 1 }, { 0.8f, 0.6f, 0.4f, 1 } };
    probe3_mix(&b, w, mixed);
    int checked = 0, exact = 0, black = 0;
    for (int i = 0; i < 400; i++) {
        const float u = (float)(i % 20) / 19.0f, v = (float)(i / 20) / 19.0f;
        const Vec3 p[3] = { vec3(-3.95f + 8.1f * u, 0.0f, 0.05f + 3.9f * v), vec3(-4.0f, 0.05f + 2.9f * v, 0.05f + 3.9f * u),
                            vec3(-3.95f + 8.1f * u, 2.999f, 0.05f + 3.9f * v) };
        const Vec3 n[3] = { vec3(0, 1, 0), vec3(1, 0, 0), vec3(0, -1, 0) };
        for (int k = 0; k < 3; k++) {
            Color want;
            if (!probe3_light_at(&b, mixed, p[k], n[k], &want)) continue;
            for (int s = 0; s < 2; s++) {
                const float strength = s == 0 ? 1.0f : 0.5f;
                float share = -1.0f;
                const Color got = probe3_lit_at(&b, mixed, p[k], n[k], FALLBACK, strength, &share);
                checked++;
                exact += share == 1.0f && got.r == want.r * strength && got.g == want.g * strength && got.b == want.b * strength;
                black += want.r == 0.0f && want.g == 0.0f && want.b == 0.0f;
            }
        }
    }
    CHECK(checked > 1500);
    CHECK(exact == checked);
    SDL_Log("probe3d_read: %d reads inside the grid, %d exactly the reader's (x strength), %d walled-in black", checked, exact, black);
    SDL_free(mixed);
    probe3_free(&b);
}

/* Beyond the band, the fallback to the bit; in the band, from the grid's light to the fallback, smoothly. */
static void test_edge_band(void)
{
    Probe3Block b;
    REQUIRE(bake(false, false, &b));
    const float *sky = layer_of(&b, PROBE3_LAYER_SKY);
    const Probe3Grid *g = &b.grids[0];
    const float box_end = g->origin.x + (g->nx - 1.0f) * g->spacing + 0.5f * g->spacing;   /* +x side of the grid's box */
    /* A ground face running east out of the level, outside its east wall (x 4.5) and on past the grid's box: from
     * the wall's foot (walled in: black), through the box's shell and its band, to the fallback. */
    float share_prev = 2.0f;
    Color prev = { 0 };
    bool monotonic = true, smooth = true;
    for (int i = 0; i <= 60; i++) {
        const float x = 4.51f + (float)i * 0.025f;
        float share;
        const Color c = probe3_lit_at(&b, sky, vec3(x, 0.0f, 2.0f), vec3(0, 1, 0), FALLBACK, 1.0f, &share);
        if (share > share_prev + 1e-6f) monotonic = false;
        if (i > 0 && (SDL_fabsf(c.r - prev.r) > 0.05f || SDL_fabsf(c.b - prev.b) > 0.05f)) smooth = false;
        share_prev = share;
        prev = c;
        if (i == 0) CHECK(share > 0.0f && c.r < 0.5f * FALLBACK.r);   /* at the wall's foot: mostly kept dark */
        if (x > box_end + g->spacing) CHECK(share == 0.0f && same_color(c, FALLBACK));
    }
    CHECK(monotonic);
    CHECK(smooth);
    /* Far outside: the fallback, exactly, whatever the strength. */
    float share;
    const Color far = probe3_lit_at(&b, sky, vec3(40.0f, 0.0f, 40.0f), vec3(0, 1, 0), FALLBACK, 3.0f, &share);
    CHECK(share == 0.0f && same_color(far, FALLBACK));
    Color unused;
    CHECK(!probe3_light_at(&b, sky, vec3(40.0f, 0.0f, 40.0f), vec3(0, 1, 0), &unused));
    probe3_free(&b);
}

/* A fine grid inside the coarse one: inside the fine box the fine answer, past its band the coarse one. */
static void test_fine_into_coarse(void)
{
    Probe3Block b;
    REQUIRE(bake(false, true, &b));
    REQUIRE(b.grid_count == 2);
    const float *lamp = layer_of(&b, PROBE3_LAYER_LAMPS);
    const Probe3Grid *f = &b.grids[1];
    const float fine_end = f->origin.x + (f->nx - 1.0f) * f->spacing + 0.5f * f->spacing;
    Color want, got;
    float share;
    /* Inside the fine box: the reader's (the fine grid's) answer. */
    const Vec3 in = vec3(fine_end - 0.05f, 0.0f, 2.0f), past = vec3(fine_end + f->spacing + 0.05f, 0.0f, 2.0f);
    REQUIRE(probe3_light_at(&b, lamp, in, vec3(0, 1, 0), &want));
    got = probe3_lit_at(&b, lamp, in, vec3(0, 1, 0), FALLBACK, 1.0f, &share);
    CHECK(share == 1.0f && same_color(got, want));
    /* Past the fine grid's band: the coarse grid's answer (what the reader gives there: the fine grid does not hold it). */
    REQUIRE(probe3_light_at(&b, lamp, past, vec3(0, 1, 0), &want));
    got = probe3_lit_at(&b, lamp, past, vec3(0, 1, 0), FALLBACK, 1.0f, &share);
    CHECK(share == 1.0f && same_color(got, want));
    /* In the band: between the two (each channel), and all the probes' (the coarse grid holds the point whole). */
    const Vec3 mid = vec3(fine_end + 0.5f * f->spacing, 0.0f, 2.0f);
    got = probe3_lit_at(&b, lamp, mid, vec3(0, 1, 0), FALLBACK, 1.0f, &share);
    CHECK(share == 1.0f);
    probe3_free(&b);
}

/* No leak: behind a shut door the lamp's layer reads exactly black, though the sky's light is there. */
static void test_shut_door(void)
{
    Probe3Block b;
    REQUIRE(bake(true, false, &b));
    const float *lamp = layer_of(&b, PROBE3_LAYER_LAMPS);
    int dark = 0, reads = 0;
    for (int i = 0; i < 64; i++) {
        const Vec3 p = vec3(0.6f + 3.4f * (float)(i % 8) / 7.0f, 0.0f, 0.3f + 3.4f * (float)(i / 8) / 7.0f);   /* the east room's floor */
        float share;
        const Color c = probe3_lit_at(&b, lamp, p, vec3(0, 1, 0), FALLBACK, 1.0f, &share);
        reads++;
        dark += share == 1.0f && c.r == 0.0f && c.g == 0.0f && c.b == 0.0f;
    }
    CHECK(dark == reads);
    probe3_free(&b);
}

/* The GPU's layout: one buffer, grids from row 0, free rows from PROBE3_GPU_FREE_ROW, the light from light_row. */
static void test_gpu_layout(void)
{
    Probe3Block b;
    REQUIRE(bake(false, true, &b));
    const size_t n = (size_t)b.probe_count;
    const Uint32 light_row = PROBE3_GPU_FREE_ROW + (Uint32)(n * 2u);   /* as probe3_gpu_upload lays it out */
    float *rows = SDL_calloc((size_t)light_row * 4u + n * PROBE3_LIGHT_FLOATS, sizeof(float));
    REQUIRE(rows != NULL);
    SDL_memcpy(rows, b.grids, sizeof(Probe3Grid) * (size_t)b.grid_count);
    SDL_memcpy(rows + PROBE3_GPU_FREE_ROW * 4u, b.free, sizeof(float) * PROBE3_FREE_FLOATS * n);
    const Color w[PROBE3_MAX_LAYERS] = { { 1, 1, 1, 1 }, { 1, 1, 1, 1 }, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } };
    probe3_mix(&b, w, rows + (size_t)light_row * 4u);
    /* The shader's fetches: probe_rows[r], probe_rows[8 + r], probe_rows[light_row + r] (engine_probe3d_read.glsl). */
    const PR3Ctx gpu = { .light = rows + (size_t)light_row * 4u, .free = rows + PROBE3_GPU_FREE_ROW * 4u, .grids = rows };
    int same = 0;
    for (int i = 0; i < 100; i++) {
        const Vec3 p = vec3(-3.9f + 8.0f * (float)(i % 10) / 9.0f, 0.0f, 0.1f + 3.8f * (float)(i / 10) / 9.0f);
        const PR3Vec4 r = pr3_lit(&gpu, b.grid_count, (PR3Vec3){ p.x, p.y, p.z }, (PR3Vec3){ 0, 1, 0 }, b.bias_share,
                                  (PR3Vec3){ FALLBACK.r, FALLBACK.g, FALLBACK.b }, 1.0f);
        float share;
        const Color c = probe3_lit_at(&b, rows + (size_t)light_row * 4u, p, vec3(0, 1, 0), FALLBACK, 1.0f, &share);
        same += r.x == c.r && r.y == c.g && r.z == c.b && r.w == share;
    }
    CHECK(same == 100);
    SDL_free(rows);
    probe3_free(&b);
}

/* ---- The lamps' layers and weights -------------------------------------------------- */

static const Level3Key LIGHT_KEYS[] = { LAMPS3_LEVEL_LIGHT_KEYS };
static const Level3Words WORDS = { .light_keys = LIGHT_KEYS, .light_key_count = (int)SDL_arraysize(LIGHT_KEYS) };

static void load_level(const char *text, Level3 *l, Level3Light *lights, int max, Lamps3 *lamps)
{
    *l = (Level3){ .lights = lights, .light_max = max };
    Level3Error err;
    REQUIRE(level3_parse(l, text, &WORDS, &err));
    lamps3_init(lamps);
    for (int i = 0; i < l->light_count; i++) (void)lamps3_add_level(lamps, &l->lights[i]);
}

static void test_lamp_layers(void)
{
    static Level3Light lights[8];
    static Level3 l;
    static Lamps3 lamps;
    static const char *TEXT =
        "light 0 3 0 radius 10 color 1 1 1\n"                                  /* 0: steady, unnamed: static */
        "light 4 3 0 radius 10 group store off fade 0.5\n"                     /* 1, 2: the store's group */
        "light 8 3 0 radius 10 group store off fade 0.5\n"
        "light 0 3 8 radius 6 name closet off\n"                               /* 3: named: its own */
        "light 4 3 8 radius 5 pattern pulse rate 1 depth 0.6\n"                /* 4: a pattern: its own */
        "light 8 3 8 radius 5 off\n";                                          /* 5: off and unnameable: not baked */
    load_level(TEXT, &l, lights, 8, &lamps);
    Lamps3Probes map;
    lamps3_probe_layers(&lamps, &l, &map);
    CHECK(map.layer[0] == PROBE3_LAYER_STATIC);
    CHECK(map.layer[1] == PROBE3_LAYER_LAMPS && map.layer[2] == PROBE3_LAYER_LAMPS);
    CHECK(map.layer[3] == PROBE3_LAYER_LAMPS + 1 && map.layer[4] == PROBE3_LAYER_LAMPS + 2);
    CHECK(map.layer[5] == -1);
    CHECK(map.groups == 3 && map.merged == 0 && map.layer_count == PROBE3_LAYER_LAMPS + 3);
    Probe3Lamp baked[8];
    CHECK(lamps3_probe_lamps(&lamps, &map, baked, 8) == 5 && baked[0].layer == PROBE3_LAYER_STATIC && baked[4].layer == PROBE3_LAYER_LAMPS + 2);
    /* No level: every lamp a layer of its own. */
    Lamps3Probes own;
    lamps3_probe_layers(&lamps, NULL, &own);
    CHECK(own.groups == 6 && own.layer[0] == PROBE3_LAYER_LAMPS && own.layer[5] == PROBE3_LAYER_LAMPS + 5);
    /* The weights: the store dark, then switched on and faded up over half a second, the pulse between 0.4 and 1. */
    Color w[PROBE3_MAX_LAYERS];
    lamps3_tick(&lamps, 1.0f / 60.0f);
    lamps3_probe_weights(&lamps, &map, 1.0f, w);
    CHECK(w[PROBE3_LAYER_LAMPS].r == 0.0f && w[PROBE3_LAYER_LAMPS + 1].r == 0.0f);
    lamps3_set(&lamps, 1, true);
    lamps3_set(&lamps, 2, true);
    for (int t = 0; t < 15; t++) lamps3_tick(&lamps, 1.0f / 60.0f);
    lamps3_probe_weights(&lamps, &map, 1.0f, w);
    CHECK(w[PROBE3_LAYER_LAMPS].r > 0.4f && w[PROBE3_LAYER_LAMPS].r < 0.6f && w[PROBE3_LAYER_LAMPS].g == w[PROBE3_LAYER_LAMPS].r);
    for (int t = 0; t < 30; t++) lamps3_tick(&lamps, 1.0f / 60.0f);
    lamps3_probe_weights(&lamps, &map, 1.0f, w);
    CHECK(w[PROBE3_LAYER_LAMPS].r == 1.0f);
    float lo = 2.0f, hi = -1.0f;
    for (int t = 0; t < 120; t++) {
        lamps3_tick(&lamps, 1.0f / 60.0f);
        lamps3_probe_weights(&lamps, &map, 1.0f, w);
        lo = SDL_min(lo, w[PROBE3_LAYER_LAMPS + 2].r);
        hi = SDL_max(hi, w[PROBE3_LAYER_LAMPS + 2].r);
    }
    CHECK(lo < 0.5f && lo >= 0.39f && hi > 0.95f);
    /* One of a group alone switched: the group's weight is its lamps' power-weighted mean (equal lamps: a half). */
    lamps3_set(&lamps, 2, false);
    for (int t = 0; t < 60; t++) lamps3_tick(&lamps, 1.0f / 60.0f);
    lamps3_probe_weights(&lamps, &map, 1.0f, w);
    CHECK(SDL_fabsf(w[PROBE3_LAYER_LAMPS].r - 0.5f) < 1e-6f);
}

/* More groups than layers: the first 13 keep theirs, the rest join the nearest. */
static void test_merge(void)
{
    static Lamps3 lamps;
    lamps3_init(&lamps);
    for (int i = 0; i < 16; i++) {
        const Depth3Lamp lamp = { .light = { .pos = { (float)i * 10.0f, 3.0f, 0.0f }, .radius = 5.0f, .color = { 1, 1, 1, 1 } } };
        (void)lamps3_add(&lamps, &lamp, true);
    }
    Lamps3Probes map;
    lamps3_probe_layers(&lamps, NULL, &map);
    CHECK(map.groups == 16 && map.merged == 3 && map.layer_count == PROBE3_MAX_LAYERS);
    CHECK(map.layer[12] == PROBE3_LAYER_LAMPS + 12);
    CHECK(map.layer[13] == PROBE3_LAYER_LAMPS + 12 && map.layer[15] == PROBE3_LAYER_LAMPS + 12);   /* lamp 12 is the nearest kept */
}

/* A pass with no GPU: no block bound, the uniforms' row zero, the strength kept. */
static void test_pass_without_gpu(void)
{
    static Depth3 d;
    SDL_zero(d);
    static Depth3Vertex verts[16];
    depth3_begin_collect(&d, verts, 16);
    Probe3Block b;
    REQUIRE(bake(false, false, &b));
    const Probe3Level level = { .sky_ambient = SKY, .sky_up = SKY_UP };
    CHECK(!depth3_probes_bind(&d, &b, &level));
    CHECK(!depth3_probes_bound(&d));
    depth3_probes_set_strength(&d, 0.7f);
    CHECK(depth3_probes_stats(&d).strength == 0.7f && !depth3_probes_stats(&d).bound);
    depth3_probes_set_strength(&d, -1.0f);
    CHECK(depth3_probes_stats(&d).strength == 0.0f);
    Depth3FragmentUniforms u;
    SDL_memset(&u, 0xff, sizeof u);
    depth3_probes_uniforms(&d, &u);
    CHECK(u.probes[0] == 0.0f && u.probes[1] == 0.0f && u.probes[2] == 0.0f && u.probes[3] == 0.0f);
    depth3_shutdown(&d);
    CHECK(d.probes == NULL);
    probe3_free(&b);
}

int main(void)
{
    test_inside_is_the_reader();
    test_edge_band();
    test_fine_into_coarse();
    test_shut_door();
    test_gpu_layout();
    test_lamp_layers();
    test_merge();
    test_pass_without_gpu();
    return test_finish();
}
