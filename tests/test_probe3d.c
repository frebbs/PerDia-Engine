/* =============================================================================
 * tests/test_probe3d.c: the irradiance probes and their bake
 * (render3d/probe3d.h), headless
 *
 * The shared sums: the rays' sets average to 0 with d d^T = I / 3, and the
 * bounce gain stays under its bound. Closed forms: a probe in the open
 * holds the lit pass's own ambient + sky_up (0.5 + 0.5 n.y); a probe in a
 * closed glowing box of albedo r holds glow (1 - r^(k+1)) / (1 - r) after
 * k bounces. Energy: each pass adds less than the one before, by the
 * header's factor. Colour: a red wall tints the side of a probe facing it.
 * Leaks: a lamp on one side of a wall leaves the probes of the room beyond
 * exactly dark, and the sampling rule reads nothing there 0.1 m from the
 * wall though lit probes are corners of the cell. The same bytes: twice,
 * with 0 and 4 workers, from a copied level. The file: read back the same,
 * refused when stale (a brush moved), old, damaged or missing. The mix:
 * layers times weights.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/paths.h"
#include "render3d/probe3d.h"
#include "render3d/probe3d_internal.h"

enum { MAX_BRUSHES = 32 };
enum { TMAT_WHITE, TMAT_RED, TMAT_GLOW, TMAT_COUNT };

static Brush3 g_brushes[MAX_BRUSHES];
static int g_brush_count;

static const Probe3Material MATERIALS[TMAT_COUNT] = {
    [TMAT_WHITE] = { .albedo = { 0.6f, 0.6f, 0.6f, 1 } },
    [TMAT_RED] = { .albedo = { 0.7f, 0.05f, 0.05f, 1 } },
    [TMAT_GLOW] = { .albedo = { 0.5f, 0.5f, 0.5f, 1 }, .glow = { 1.0f, 1.0f, 1.0f, 1 } },
};

static bool near(float a, float b, float tol)
{
    return SDL_fabsf(a - b) <= tol;
}

static void add_box(Vec3 lo, Vec3 hi, int material)
{
    brush3_box(&g_brushes[g_brush_count++], lo, hi, material);
}

/* A closed room round lo..hi, walls 'th' thick; the wall at -x made of 'west'. */
static void add_room(Vec3 lo, Vec3 hi, float th, int material, int west)
{
    add_box(vec3(lo.x - th, lo.y - th, lo.z - th), vec3(hi.x + th, lo.y, hi.z + th), material);   /* floor */
    add_box(vec3(lo.x - th, hi.y, lo.z - th), vec3(hi.x + th, hi.y + th, hi.z + th), material);   /* ceiling */
    add_box(vec3(lo.x - th, lo.y, lo.z - th), vec3(lo.x, hi.y, hi.z + th), west);                  /* -x */
    add_box(vec3(hi.x, lo.y, lo.z - th), vec3(hi.x + th, hi.y, hi.z + th), material);              /* +x */
    add_box(vec3(lo.x, lo.y, lo.z - th), vec3(hi.x, hi.y, lo.z), material);                       /* -z */
    add_box(vec3(lo.x, lo.y, hi.z), vec3(hi.x, hi.y, hi.z + th), material);                       /* +z */
}

static Probe3Level level_of(const Probe3Lamp *lamps, int lamp_count)
{
    return (Probe3Level){ .brushes = g_brushes, .brush_count = g_brush_count, .materials = MATERIALS,
                          .material_count = TMAT_COUNT, .lamps = lamps, .lamp_count = lamp_count };
}

static const float *layer_of(const Probe3Block *b, int layer)
{
    return b->light + (size_t)layer * probe3_mix_floats(b);
}

/* ---- The shared sums -------------------------------------------------------------- */

static void test_ray_sets(void)
{
    for (Uint32 probe = 0; probe < 20; probe++) {
        double mean[3] = { 0 }, dd[3][3] = { { 0 } };
        const int n = 2 * PROBE3_SYMMETRIES;
        PR3Vec3 dirs[2 * PROBE3_SYMMETRIES];
        for (int i = 0; i < n; i++) {
            const PR3Vec3 d = pr3_ray_dir(7u, probe, (Uint32)i);
            dirs[i] = d;
            const double v[3] = { d.x, d.y, d.z };
            CHECK(near(d.x * d.x + d.y * d.y + d.z * d.z, 1.0f, 1e-5f));
            for (int a = 0; a < 3; a++) {
                mean[a] += v[a] / n;
                for (int c = 0; c < 3; c++) dd[a][c] += v[a] * v[c] / n;
            }
        }
        for (int a = 0; a < 3; a++) {
            CHECK(SDL_fabs(mean[a]) < 1e-6);
            for (int c = 0; c < 3; c++) CHECK(SDL_fabs(dd[a][c] - (a == c ? 1.0 / 3.0 : 0.0)) < 1e-6);
        }
        /* The bounce gain: sum |1 + 2 d.n| / N over many normals stays under the bound. */
        float gain = 0.0f;
        for (Uint32 k = 0; k < 2000; k++) {
            const PR3Vec3 m = pr3_ray_dir(99u, k, 0u);
            float g = 0.0f;
            for (int i = 0; i < n; i++) g += SDL_fabsf(1.0f + 2.0f * (dirs[i].x * m.x + dirs[i].y * m.y + dirs[i].z * m.z));
            gain = SDL_max(gain, g / (float)n);
        }
        CHECK(gain > 1.0f && gain < PROBE3_BOUNCE_GAIN);
        CHECK(PROBE3_BOUNCE_GAIN * PROBE3_MAX_ALBEDO < 1.0f);
    }
}

static void test_sums(void)
{
    /* a + b.n, clamped at 0 */
    CHECK(near(pr3_eval((PR3Vec4){ 0.5f, 0.0f, 0.0f, 1.0f }, (PR3Vec3){ 1, 0, 0 }), 1.5f, 1e-6f));
    CHECK(pr3_eval((PR3Vec4){ -3.0f, 0.0f, 0.0f, 1.0f }, (PR3Vec3){ 1, 0, 0 }) == 0.0f);
    /* A point lamp 2 m above, radius 4, straight down onto an upward face: (1 - 0.5)^2 = 0.25. */
    const PR3Vec4 place = { 0, 2, 0, 4 }, cone = { 0, -1, 0, -2.0f };
    CHECK(near(pr3_lamp_amount(place, cone, -1.5f, (PR3Vec3){ 0, 0, 0 }, (PR3Vec3){ 0, 1, 0 }), 0.25f, 1e-6f));
    CHECK(pr3_lamp_amount(place, cone, -1.5f, (PR3Vec3){ 0, 0, 0 }, (PR3Vec3){ 0, -1, 0 }) == 0.0f);
    /* A spot straight down, cone cos 0.9 .. 0.95: a point off to the side is outside it. */
    const PR3Vec4 spot = { 0, -1, 0, 0.9f };
    CHECK(pr3_lamp_amount(place, spot, 0.95f, (PR3Vec3){ 1.5f, 0, 0 }, (PR3Vec3){ 0, 1, 0 }) == 0.0f);
    /* The sky's light: ambient + sky_up (0.5 + 0.75 dy). */
    CHECK(near(pr3_sky(0.2f, 0.4f, 1.0f), 0.2f + 0.4f * 1.25f, 1e-6f));
}

/* ---- Closed forms ------------------------------------------------------------------ */

/* No brushes: the sky alone, read back as the lit pass's own ambient terms. */
static void test_sky_open(void)
{
    g_brush_count = 0;
    Probe3Level level = level_of(NULL, 0);
    level.sky_ambient = (Color){ 0.10f, 0.12f, 0.15f, 1 };
    level.sky_up = (Color){ 0.30f, 0.35f, 0.50f, 1 };
    Probe3Settings set;
    probe3_settings_default(&set);
    set.bounces = 2;
    REQUIRE(probe3_settings_add_grid(&set, vec3(-2, 0, -2), vec3(2, 3, 2), 1.0f));
    Probe3Block b;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, NULL));
    CHECK(b.layer_count == PROBE3_LAYER_STATIC + 1 && b.probe_count == 4 * 3 * 4);
    const Vec3 normals[] = { { 0, 1, 0 }, { 0, -1, 0 }, { 1, 0, 0 }, { 0.6f, 0.8f, 0 }, { 0, -0.6f, 0.8f } };
    for (int i = 0; i < (int)SDL_arraysize(normals); i++) {
        Color c;
        REQUIRE(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_SKY), vec3(0.3f, 1.2f, -0.4f), normals[i], &c));
        const float up = 0.5f + 0.5f * normals[i].y;
        CHECK(near(c.r, 0.10f + 0.30f * up, 1e-5f) && near(c.g, 0.12f + 0.35f * up, 1e-5f) && near(c.b, 0.15f + 0.50f * up, 1e-5f));
    }
    probe3_free(&b);
}

/* A closed box whose walls glow 1 with albedo 0.5: glow (1 - r^(k+1)) / (1 - r) after k bounces. */
static void test_glow_box(void)
{
    g_brush_count = 0;
    add_room(vec3(0, 0, 0), vec3(4, 3, 5), 0.5f, TMAT_GLOW, TMAT_GLOW);
    const Probe3Level level = level_of(NULL, 0);
    float last_change = 0.0f;
    for (int k = 0; k <= 4; k++) {
        Probe3Settings set;
        probe3_settings_default(&set);
        set.bounces = k;
        REQUIRE(probe3_settings_add_grid(&set, vec3(0, 0, 0), vec3(4, 3, 5), 1.0f));
        Probe3Block b;
        Probe3Stats st;
        REQUIRE(probe3_bake(&level, &set, NULL, &b, &st));
        CHECK(st.invalid == 0 && st.passes == k + 1);
        const float r = 0.5f;
        const float want = (1.0f - SDL_powf(r, (float)(k + 1))) / (1.0f - r);
        int checked = 0;
        for (int p = 0; p < b.probe_count; p++) {
            const Color c = probe3_probe_light(layer_of(&b, PROBE3_LAYER_STATIC), p, vec3(0.6f, 0.0f, 0.8f));
            checked += near(c.r, want, 2e-4f * want) && near(c.g, want, 2e-4f * want) ? 1 : 0;
        }
        CHECK(checked == b.probe_count);
        Color at;
        CHECK(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_STATIC), vec3(0.0f, 1.3f, 2.2f), vec3(1, 0, 0), &at) &&
              near(at.b, want, 2e-4f * want));
        /* Each pass adds what the pass before did times r here (the field stays even). */
        if (k > 0) CHECK(near(st.pass_change[k], last_change * r, 1e-4f));
        last_change = st.pass_change[k];
        probe3_free(&b);
    }
}

/* One room lit by one lamp: each pass adds less than the one before, by the header's factor. */
static void test_energy(void)
{
    g_brush_count = 0;
    add_room(vec3(0, 0, 0), vec3(6, 3, 4), 0.3f, TMAT_WHITE, TMAT_RED);
    const Probe3Lamp lamp = { .pos = { 1.5f, 2.5f, 1.0f }, .radius = 8.0f, .color = { 2, 2, 2, 1 }, .dir = { 0, -1, 0 },
                              .cos_inner = -1.5f, .cos_outer = -2.0f, .layer = PROBE3_LAYER_STATIC };
    const Probe3Level level = level_of(&lamp, 1);
    Probe3Settings set;
    probe3_settings_default(&set);
    set.bounces = 6;
    set.spacing = 0.75f;
    Probe3Block b;
    Probe3Stats st;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, &st));
    const float factor = PROBE3_BOUNCE_GAIN * PROBE3_MAX_ALBEDO;
    CHECK(st.pass_change[0] > 0.0f);
    for (int k = 1; k < st.passes; k++) CHECK(st.pass_change[k] <= factor * st.pass_change[k - 1] + 1e-6f);
    /* And in practice a good deal less: these walls send back at most 0.7. */
    CHECK(st.pass_change[2] < 0.7f * st.pass_change[1]);
    probe3_free(&b);
}

/* A red wall at -x: the side of a probe facing it is redder than the side facing away. */
static void test_red_wall(void)
{
    g_brush_count = 0;
    add_room(vec3(0, 0, 0), vec3(6, 3, 4), 0.3f, TMAT_WHITE, TMAT_RED);
    const Probe3Lamp lamp = { .pos = { 2.0f, 2.0f, 2.0f }, .radius = 9.0f, .color = { 2, 2, 2, 1 }, .dir = { 0, -1, 0 },
                              .cos_inner = -1.5f, .cos_outer = -2.0f, .layer = PROBE3_LAYER_LAMPS };
    const Probe3Level level = level_of(&lamp, 1);
    Probe3Settings set;
    probe3_settings_default(&set);
    Probe3Block b;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, NULL));
    CHECK(b.layer_count == PROBE3_LAYER_LAMPS + 1);
    Color towards, away;
    REQUIRE(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_LAMPS), vec3(0.9f, 1.4f, 2.1f), vec3(-1, 0, 0), &towards));
    REQUIRE(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_LAMPS), vec3(0.9f, 1.4f, 2.1f), vec3(1, 0, 0), &away));
    CHECK(towards.r > away.r);
    CHECK(towards.r / towards.g > 1.5f * (away.r / away.g));
    probe3_free(&b);
}

/* ---- Leaks ------------------------------------------------------------------------- */

/* Two sealed rooms side by side, sharing a wall at x 0 .. 0.25; the lamp in the west one. */
static Probe3Level two_rooms(Probe3Lamp *lamp)
{
    g_brush_count = 0;
    add_room(vec3(-4, 0, 0), vec3(0, 3, 4), 0.25f, TMAT_WHITE, TMAT_RED);
    add_room(vec3(0.25f, 0, 0), vec3(4.25f, 3, 4), 0.25f, TMAT_WHITE, TMAT_WHITE);
    *lamp = (Probe3Lamp){ .pos = { -1.0f, 2.0f, 2.0f }, .radius = 12.0f, .color = { 3, 3, 3, 1 }, .dir = { 0, -1, 0 },
                          .cos_inner = -1.5f, .cos_outer = -2.0f, .layer = PROBE3_LAYER_LAMPS };
    return level_of(lamp, 1);
}

static void test_wall_leak(void)
{
    Probe3Lamp lamp;
    const Probe3Level level = two_rooms(&lamp);
    Probe3Settings set;
    probe3_settings_default(&set);
    /* Probes at x -0.6 (lit) and 0.4 (dark): the wall runs through their cells. */
    REQUIRE(probe3_settings_add_grid(&set, vec3(-4.1f, 0, 0), vec3(4.25f, 3, 4), 1.0f));
    Probe3Block b;
    Probe3Stats st;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, &st));
    CHECK(st.invalid > 0);   /* the probes in the walls */
    const float *lit = layer_of(&b, PROBE3_LAYER_LAMPS);
    int dark = 0, east = 0;
    for (int p = 0; p < b.probe_count; p++) {
        Vec3 pos;
        bool valid;
        REQUIRE(probe3_probe(&b, p, &pos, &valid));
        if (pos.x <= 0.25f) continue;
        east++;
        bool zero = true;
        for (int k = 0; k < PROBE3_LIGHT_FLOATS; k++) zero = zero && lit[(size_t)p * PROBE3_LIGHT_FLOATS + (size_t)k] == 0.0f;
        dark += zero ? 1 : 0;
    }
    CHECK(east > 0 && dark == east);
    /* 0.1 m from the wall on the dark side, facing away from it, on the floor, sideways: nothing. */
    const Vec3 normals[] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    for (int i = 0; i < (int)SDL_arraysize(normals); i++) {
        for (float y = 0.05f; y < 3.0f; y += 0.7f) {
            Color c = { -1, -1, -1, 1 };
            const bool answered = probe3_light_at(&b, lit, vec3(0.35f, y, 1.7f), normals[i], &c);
            CHECK(answered && c.r == 0.0f && c.g == 0.0f && c.b == 0.0f);   /* held by the grid: never the ambient's fallback */
        }
    }
    /* Outside every grid there is no answer (the lit pass keeps its ambient there). */
    Color outside;
    CHECK(!probe3_light_at(&b, lit, vec3(40.0f, 1.0f, 2.0f), vec3(0, 1, 0), &outside));
    /* The same place mirrored into the lit room is lit. */
    Color west;
    CHECK(probe3_light_at(&b, lit, vec3(-0.1f, 1.4f, 1.7f), vec3(-1, 0, 0), &west) && west.r > 0.05f);
    probe3_free(&b);
}

/* ---- The same bytes ---------------------------------------------------------------- */

static bool same_block(const Probe3Block *a, const Probe3Block *b)
{
    return a->probe_count == b->probe_count && a->layer_count == b->layer_count && a->hash == b->hash &&
           same_bytes(a->grids, b->grids, sizeof a->grids) &&
           same_bytes(a->free, b->free, sizeof(float) * PROBE3_FREE_FLOATS * (size_t)a->probe_count) &&
           same_bytes(a->light, b->light, sizeof(float) * probe3_mix_floats(a) * (size_t)a->layer_count);
}

static void test_same_bytes(void)
{
    Probe3Lamp lamp;
    const Probe3Level level = two_rooms(&lamp);
    Probe3Settings set;
    probe3_settings_default(&set);
    set.spacing = 0.8f;
    Probe3Block one, two, threaded, copied;
    REQUIRE(probe3_bake(&level, &set, NULL, &one, NULL));
    REQUIRE(probe3_bake(&level, &set, NULL, &two, NULL));
    CHECK(same_block(&one, &two));
    static Jobs jobs;
    REQUIRE(jobs_init(&jobs, 4, "probe3 test"));
    const bool ok = probe3_bake(&level, &set, &jobs, &threaded, NULL);
    jobs_shutdown(&jobs);
    REQUIRE(ok);
    CHECK(same_block(&one, &threaded));
    /* A copy of the level elsewhere in memory, with rubbish in its unused plane slots. */
    static Brush3 copy[MAX_BRUSHES];
    SDL_memset(copy, 0x5a, sizeof copy);
    for (int i = 0; i < g_brush_count; i++) {
        copy[i].plane_count = g_brushes[i].plane_count;
        SDL_memcpy(copy[i].planes, g_brushes[i].planes, sizeof(Plane3) * (size_t)g_brushes[i].plane_count);
        copy[i].mins = g_brushes[i].mins;
        copy[i].maxs = g_brushes[i].maxs;
        copy[i].material = g_brushes[i].material;
    }
    Probe3Level moved = level;
    moved.brushes = copy;
    CHECK(probe3_hash(&moved, &set) == probe3_hash(&level, &set));
    REQUIRE(probe3_bake(&moved, &set, NULL, &copied, NULL));
    CHECK(same_block(&one, &copied));
    Probe3Block dup;
    REQUIRE(probe3_copy(&dup, &one));
    CHECK(same_block(&one, &dup));
    probe3_free(&one);
    probe3_free(&two);
    probe3_free(&threaded);
    probe3_free(&copied);
    probe3_free(&dup);
}

/* ---- The file ------------------------------------------------------------------------ */

static void test_file(void)
{
    Probe3Lamp lamp;
    const Probe3Level level = two_rooms(&lamp);
    Probe3Settings set;
    probe3_settings_default(&set);
    set.bounces = 1;
    Probe3Block b, back;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, NULL));
    char path[1024];   /* beside the test program, in the build folder */
    REQUIRE(asset_path(path, sizeof path, "test_probe3.probes"));
    REQUIRE(probe3_save(&b, path));
    CHECK(probe3_load(&back, path, probe3_hash(&level, &set)) == PROBE3_LOADED && same_block(&b, &back));
    probe3_free(&back);
    /* One brush moved: the level's hash changes and the cache is stale. */
    brush3_box(&g_brushes[3], vec3(-0.05f, 0, -0.25f), vec3(0.25f, 3, 4.25f), TMAT_WHITE);
    CHECK(probe3_hash(&level, &set) != b.hash);
    CHECK(probe3_load(&back, path, probe3_hash(&level, &set)) == PROBE3_STALE && back.light == NULL);
    /* A lamp's colour, a material or a setting changes the hash too. */
    Probe3Lamp brighter = lamp;
    brighter.color.r += 0.01f;
    Probe3Level other = level;
    other.lamps = &brighter;
    CHECK(probe3_hash(&other, &set) != probe3_hash(&level, &set));
    Probe3Settings finer = set;
    finer.spacing = 0.9f;
    CHECK(probe3_hash(&level, &finer) != probe3_hash(&level, &set));
    /* Damaged: cut short; another version; not a probe file; missing. */
    size_t size = 0;
    void *bytes = SDL_LoadFile(path, &size);
    REQUIRE(bytes != NULL && size > 64);
    REQUIRE(SDL_SaveFile(path, bytes, size - 4));
    CHECK(probe3_load(&back, path, b.hash) == PROBE3_DAMAGED);
    ((Uint8 *)bytes)[4] = 99;
    REQUIRE(SDL_SaveFile(path, bytes, size));
    CHECK(probe3_load(&back, path, b.hash) == PROBE3_OLD);
    ((Uint8 *)bytes)[0] = 'X';
    REQUIRE(SDL_SaveFile(path, bytes, size));
    CHECK(probe3_load(&back, path, b.hash) == PROBE3_DAMAGED);
    SDL_free(bytes);
    REQUIRE(SDL_RemovePath(path));
    CHECK(probe3_load(&back, path, b.hash) == PROBE3_MISSING);
    probe3_free(&b);
}

/* ---- The mix ------------------------------------------------------------------------- */

static void test_mix(void)
{
    Probe3Lamp lamp;
    Probe3Level level = two_rooms(&lamp);
    level.sky_ambient = (Color){ 0.2f, 0.2f, 0.3f, 1 };
    Probe3Settings set;
    probe3_settings_default(&set);
    set.bounces = 1;
    Probe3Block b;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, NULL));
    float *mixed = SDL_malloc(sizeof(float) * probe3_mix_floats(&b));
    REQUIRE(mixed != NULL);
    Color weights[PROBE3_MAX_LAYERS] = { { 0 } };
    weights[PROBE3_LAYER_SKY] = (Color){ 1, 1, 1, 1 };
    weights[PROBE3_LAYER_LAMPS] = (Color){ 0.5f, 0.25f, 1, 1 };
    probe3_mix(&b, weights, mixed);
    int right = 0;
    const size_t n = probe3_mix_floats(&b);
    for (size_t i = 0; i < n; i++) {
        const float channel = (i % 12) < 4 ? 0.5f : ((i % 12) < 8 ? 0.25f : 1.0f);
        const float want = layer_of(&b, PROBE3_LAYER_SKY)[i] + channel * layer_of(&b, PROBE3_LAYER_LAMPS)[i];
        right += near(mixed[i], want, 1e-6f) ? 1 : 0;
    }
    CHECK(right == (int)n);
    SDL_free(mixed);
    probe3_free(&b);
}

/* A level's area named "probes" becomes a finer grid inside the level's own; a point in it reads the fine one. */
static void test_fine_grid(void)
{
    g_brush_count = 0;
    add_room(vec3(0, 0, 0), vec3(8, 3, 6), 0.25f, TMAT_GLOW, TMAT_GLOW);
    Level3Area areas[2] = { { .name = "probes", .lo = { 1, 0, 1 }, .hi = { 3, 2, 3 } }, { .name = "other", .lo = { 5, 0, 1 }, .hi = { 7, 2, 3 } } };
    Level3 l = { .areas = areas, .area_max = 2, .area_count = 2 };
    Probe3Settings set;
    probe3_settings_default(&set);
    set.bounces = 1;
    CHECK(probe3_settings_add_areas(&set, &l, "probes", 0.5f) == 1 && set.grid_count == 2);
    const Probe3Level level = level_of(NULL, 0);
    Probe3Block b;
    REQUIRE(probe3_bake(&level, &set, NULL, &b, NULL));
    REQUIRE(b.grid_count == 2);
    CHECK(b.grids[0].spacing == 1.0f && b.grids[1].spacing == 0.5f && b.grids[1].first == b.grids[0].nx * b.grids[0].ny * b.grids[0].nz);
    CHECK(b.grids[1].nx == 4.0f && b.grids[1].ny == 4.0f && b.grids[1].nz == 4.0f);
    /* The closed glowing box: both grids hold 1 + 0.5 after one bounce. */
    Color fine, coarse;
    CHECK(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_STATIC), vec3(2.0f, 1.0f, 2.0f), vec3(0, 1, 0), &fine) && near(fine.r, 1.5f, 1e-3f));
    CHECK(probe3_light_at(&b, layer_of(&b, PROBE3_LAYER_STATIC), vec3(6.0f, 1.0f, 2.0f), vec3(0, 1, 0), &coarse) && near(coarse.r, 1.5f, 1e-3f));
    probe3_free(&b);
}

int main(void)
{
    test_ray_sets();
    test_sums();
    test_sky_open();
    test_glow_box();
    test_energy();
    test_red_wall();
    test_wall_leak();
    test_same_bytes();
    test_file();
    test_mix();
    test_fine_grid();
    return test_finish();
}
