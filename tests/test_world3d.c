/* =============================================================================
 * tests/test_world3d.c: the 3D world pieces, with no window
 *
 * physics/heightmap.h, physics/scatter.h, render3d/landdraw.h,
 * render3d/fog3d.h, ui/minimap.h, ui/radar.h and ui/reticle.h.
 *
 * These were MOVED into the engine from game code and the orbit example,
 * and must give exactly what that code gave: a land and its trees decide
 * where a craft can fly and what it hits. So the tests keep a copy of the
 * original code, word for word with its tuning values made parameters,
 * and check that the engine gives the same bits: every height and pad of
 * the land for several seeds and all five worlds' numbers, every tree,
 * every hit, every queued tile, every vertex drawn (memcmp of what a
 * collecting renderer gathered, render/renderer.h).
 *
 * The copies' names carry an o_ (or O_, O) prefix: this test is built with
 * every game, and test_common.h brings in that game's own headers, whose
 * names (a Land, land_corner, Tree...) must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "physics/heightmap.h"
#include "physics/scatter.h"
#include "render/color.h"
#include "render/neon.h"
#include "render/renderer.h"
#include "render3d/fog3d.h"
#include "render3d/landdraw.h"
#include "render3d/orient3d.h"
#include "render3d/painter3d.h"
#include "render3d/view3d.h"
#include "ui/minimap.h"
#include "ui/radar.h"
#include "ui/reticle.h"

/* ---- the original's numbers (five worlds, its tuning of 2026-11-29) ----------- */

enum { O_REALMS = 5 };

typedef struct OOrigTune {
    float land_tile_size;
    float land_height_max[O_REALMS], land_sea_level[O_REALMS], land_roughness[O_REALMS], land_shape[O_REALMS];
    int   land_base_period[O_REALMS], land_outposts[O_REALMS];
    int   land_octaves, land_pad_radius, land_pad_ramp, land_outpost_spacing;
    float land_pad_height;
    float tree_density[O_REALMS];
    int   tree_forest_period;
    float tree_forest_edge, tree_max_slope;
} OOrigTune;

static const OOrigTune O_WORLDS = {
    .land_tile_size = 120.0f,
    .land_height_max = { 1100.0f, 850.0f, 900.0f, 1900.0f, 800.0f },
    .land_sea_level = { 0.14f, 0.0f, 0.5f, 0.06f, 0.22f },
    .land_roughness = { 0.5f, 0.3f, 0.5f, 0.62f, 0.4f },
    .land_shape = { 1.6f, 1.0f, 1.3f, 2.2f, 1.2f },
    .land_base_period = { 32, 32, 16, 16, 64 },
    .land_outposts = { 8, 4, 12, 6, 8 },
    .land_octaves = 4, .land_pad_radius = 3, .land_pad_ramp = 3, .land_outpost_spacing = 32,
    .land_pad_height = 60.0f,
    .tree_density = { 0.55f, 0.08f, 0.7f, 0.25f, 0.35f },
    .tree_forest_period = 16, .tree_forest_edge = 0.55f, .tree_max_slope = 1.0f,
};

static OOrigTune tune_o;   /* what the copies read, as the original code read 'tune' */

/* ---- a copy of the original land.c ---------------------------------------------- */

enum { O_LAND_CELLS = 256, O_LAND_PADS_MAX = 16 };

typedef struct OLand {
    float height[O_LAND_CELLS][O_LAND_CELLS];
    int   realm;
    float height_max, sea_level;
    int   pad_i, pad_j, pad_count;
    int   pads_i[O_LAND_PADS_MAX], pads_j[O_LAND_PADS_MAX];
} OLand;

static int o_land_wrap(int i) { return i & (O_LAND_CELLS - 1); }
static int o_land_delta(int a, int b) { return o_land_wrap(b - a + O_LAND_CELLS / 2) - O_LAND_CELLS / 2; }

static float o_lattice(Uint64 seed, int octave, int i, int j)
{
    Uint64 h = seed ^ 0x9E3779B97F4A7C15ull;
    h ^= (Uint64)(Uint32)octave * 0xBF58476D1CE4E5B9ull;
    h ^= (Uint64)(Uint32)i * 0x94D049BB133111EBull;
    h ^= (Uint64)(Uint32)j * 0xD6E8FEB86659FD93ull;
    h ^= h >> 31; h *= 0x7FB5D329728EA185ull;
    h ^= h >> 27; h *= 0x81DADEF4BC2DD44Dull;
    h ^= h >> 33;
    return (float)(h >> 40) / (float)(1ull << 24);
}

static float o_smooth(float t) { return t * t * (3.0f - 2.0f * t); }

static float o_octave_value(Uint64 seed, int octave, int period, int i, int j)
{
    const int cells = O_LAND_CELLS / period;
    const int li = i / period, lj = j / period;
    const float fx = o_smooth((float)(i % period) / (float)period);
    const float fz = o_smooth((float)(j % period) / (float)period);
    const float a = o_lattice(seed, octave, li, lj);
    const float b = o_lattice(seed, octave, (li + 1) % cells, lj);
    const float c = o_lattice(seed, octave, li, (lj + 1) % cells);
    const float d = o_lattice(seed, octave, (li + 1) % cells, (lj + 1) % cells);
    const float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
    return top + (bottom - top) * fz;
}

static int o_power_of_two_below(int n)
{
    int p = 1;
    while (p * 2 <= n && p * 2 <= O_LAND_CELLS) p *= 2;
    return p;
}

static float o_noise(Uint64 seed, int realm, int i, int j)
{
    int period = o_power_of_two_below(tune_o.land_base_period[realm]);
    float sum = 0.0f, amplitude = 1.0f, total = 0.0f;
    for (int o = 0; o < tune_o.land_octaves && period >= 1; o++) {
        sum += o_octave_value(seed, o, period, i, j) * amplitude;
        total += amplitude;
        amplitude *= tune_o.land_roughness[realm];
        period /= 2;
    }
    return total > 0.0f ? sum / total : 0.0f;
}

static void o_flatten(OLand *land, int ci, int cj, int radius, float height)
{
    const int ramp = radius + tune_o.land_pad_ramp;
    for (int dj = -ramp; dj <= ramp; dj++) {
        for (int di = -ramp; di <= ramp; di++) {
            const int d = SDL_max(SDL_abs(di), SDL_abs(dj));
            float *h = &land->height[o_land_wrap(cj + dj)][o_land_wrap(ci + di)];
            if (d <= radius) {
                *h = height;
            } else {
                const float t = (float)(d - radius) / (float)(ramp - radius + 1);
                *h = height + (*h - height) * o_smooth(t);
            }
        }
    }
}

static bool o_far_from_pads(const OLand *land, int i, int j)
{
    for (int p = 0; p < land->pad_count; p++) {
        const int d = SDL_max(SDL_abs(o_land_delta(land->pads_i[p], i)), SDL_abs(o_land_delta(land->pads_j[p], j)));
        if (d < tune_o.land_outpost_spacing) return false;
    }
    return true;
}

static void o_place_outposts(OLand *land, Uint64 seed)
{
    enum { O_SALT_OUTPOST = 40, O_TRIES = 64 };
    const int wanted = SDL_min(tune_o.land_outposts[land->realm], (int)O_LAND_PADS_MAX - 1);
    for (int t = 0; t < O_TRIES * wanted && land->pad_count < wanted + 1; t++) {
        const int i = (int)(o_lattice(seed, O_SALT_OUTPOST, t, 0) * (float)O_LAND_CELLS);
        const int j = (int)(o_lattice(seed, O_SALT_OUTPOST, t, 1) * (float)O_LAND_CELLS);
        const float h = land->height[j][i];
        if (h <= land->sea_level + 1.0f || !o_far_from_pads(land, i, j)) continue;
        o_flatten(land, i, j, tune_o.land_pad_radius, SDL_max(h, land->sea_level + tune_o.land_pad_height));
        land->pads_i[land->pad_count] = i;
        land->pads_j[land->pad_count] = j;
        land->pad_count++;
    }
}

static void o_land_generate(OLand *land, Uint64 seed, int realm)
{
    SDL_memset(land, 0, sizeof *land);
    land->realm = realm;
    land->height_max = tune_o.land_height_max[realm];
    float lo = 1.0f, hi = 0.0f;
    for (int j = 0; j < O_LAND_CELLS; j++) {
        for (int i = 0; i < O_LAND_CELLS; i++) {
            const float n = o_noise(seed, realm, i, j);
            land->height[j][i] = n;
            lo = SDL_min(lo, n);
            hi = SDL_max(hi, n);
        }
    }
    const float span = hi > lo ? hi - lo : 1.0f;
    land->sea_level = tune_o.land_sea_level[realm] * land->height_max;
    for (int j = 0; j < O_LAND_CELLS; j++) {
        for (int i = 0; i < O_LAND_CELLS; i++) {
            const float n = SDL_powf((land->height[j][i] - lo) / span, tune_o.land_shape[realm]);
            land->height[j][i] = SDL_max(n * land->height_max, land->sea_level);
        }
    }
    land->pad_i = O_LAND_CELLS / 2;
    land->pad_j = O_LAND_CELLS / 2;
    land->pad_count = 1;
    land->pads_i[0] = land->pad_i;
    land->pads_j[0] = land->pad_j;
    o_flatten(land, land->pad_i, land->pad_j, tune_o.land_pad_radius,
            SDL_max(land->height[land->pad_j][land->pad_i], land->sea_level + tune_o.land_pad_height));
    o_place_outposts(land, seed);
}

static float o_land_corner(const OLand *land, int i, int j) { return land->height[o_land_wrap(j)][o_land_wrap(i)]; }

static float o_land_height_at(const OLand *land, float x, float z)
{
    const float gx = x / tune_o.land_tile_size, gz = z / tune_o.land_tile_size;
    const float fi = SDL_floorf(gx), fj = SDL_floorf(gz);
    const int i = (int)fi, j = (int)fj;
    const float tx = gx - fi, tz = gz - fj;
    const float a = o_land_corner(land, i, j), b = o_land_corner(land, i + 1, j);
    const float c = o_land_corner(land, i, j + 1), d = o_land_corner(land, i + 1, j + 1);
    const float south = a + (b - a) * tx, north = c + (d - c) * tx;
    return south + (north - south) * tz;
}

static bool o_land_tile_is_sea(const OLand *land, int i, int j)
{
    const float s = land->sea_level;
    return o_land_corner(land, i, j) <= s && o_land_corner(land, i + 1, j) <= s
        && o_land_corner(land, i, j + 1) <= s && o_land_corner(land, i + 1, j + 1) <= s;
}

static float o_land_noise(Uint64 seed, int salt, int period, int i, int j)
{
    return o_octave_value(seed, salt, o_power_of_two_below(period), o_land_wrap(i), o_land_wrap(j));
}

static int o_land_pad_at(const OLand *land, int i, int j)
{
    const int r = tune_o.land_pad_radius;
    for (int p = 0; p < land->pad_count; p++) {
        const int di = o_land_delta(land->pads_i[p], i), dj = o_land_delta(land->pads_j[p], j);
        if (di >= -r && di < r && dj >= -r && dj < r) return p;
    }
    return -1;
}

static bool o_land_near_pad(const OLand *land, int i, int j, int margin)
{
    const int r = tune_o.land_pad_radius + margin;
    for (int p = 0; p < land->pad_count; p++) {
        const int di = o_land_delta(land->pads_i[p], i), dj = o_land_delta(land->pads_j[p], j);
        if (di >= -r && di < r && dj >= -r && dj < r) return true;
    }
    return false;
}

/* ---- a copy of the original trees.c (planting and hitting) ---------------------- */

enum { O_TREE_MAX = 6144 };
enum { O_SALT_FOREST = 20, O_SALT_CHANCE = 21, O_SALT_JITTER_X = 22, O_SALT_JITTER_Z = 23, O_SALT_SIZE = 24 };

typedef struct OTree {
    Vec3  base;
    float scale;
    bool  active;
} OTree;

static const float O_TREE_HIT_RADIUS = 45.0f, O_TREE_HEIGHT = 170.0f;

static bool o_fertile(const OLand *land, int i, int j)
{
    if (o_land_tile_is_sea(land, i, j)) return false;
    if (o_land_near_pad(land, i, j, tune_o.land_pad_ramp + 1)) return false;
    const float h[4] = { o_land_corner(land, i, j), o_land_corner(land, i + 1, j), o_land_corner(land, i, j + 1), o_land_corner(land, i + 1, j + 1) };
    float lo = h[0], hi = h[0];
    for (int k = 1; k < 4; k++) {
        lo = SDL_min(lo, h[k]);
        hi = SDL_max(hi, h[k]);
    }
    return (hi - lo) / tune_o.land_tile_size <= tune_o.tree_max_slope;
}

static int o_trees_plant(OTree *trees, const OLand *land, Uint64 seed)
{
    int count = 0;
    const float tile = tune_o.land_tile_size;
    const float density = tune_o.tree_density[land->realm];
    for (int j = 0; j < O_LAND_CELLS; j++) {
        for (int i = 0; i < O_LAND_CELLS; i++) {
            if (count >= O_TREE_MAX) return count;
            const float forest = o_land_noise(seed, O_SALT_FOREST, tune_o.tree_forest_period, i, j);
            const float woods = clampf((forest - tune_o.tree_forest_edge) / SDL_max(0.01f, 1.0f - tune_o.tree_forest_edge), 0.0f, 1.0f);
            if (o_lattice(seed, O_SALT_CHANCE, i, j) >= woods * density) continue;
            if (!o_fertile(land, i, j)) continue;
            const float x = ((float)i + 0.5f + (o_lattice(seed, O_SALT_JITTER_X, i, j) - 0.5f) * 0.6f) * tile;
            const float z = ((float)j + 0.5f + (o_lattice(seed, O_SALT_JITTER_Z, i, j) - 0.5f) * 0.6f) * tile;
            trees[count++] = (OTree){
                .base = vec3(x, o_land_height_at(land, x, z), z),
                .scale = 0.75f + 0.5f * o_lattice(seed, O_SALT_SIZE, i, j),
                .active = true,
            };
        }
    }
    return count;
}

static float o_tree_top(const OTree *tree) { return tree->base.y + O_TREE_HEIGHT * tree->scale; }

static int o_trees_hit(const OTree *trees, int count, Vec3 p)
{
    const float size = (float)O_LAND_CELLS * tune_o.land_tile_size;
    for (int n = 0; n < count; n++) {
        const OTree *tree = &trees[n];
        if (!tree->active || p.y < tree->base.y || p.y > o_tree_top(tree)) continue;
        const float dx = SDL_fmodf(p.x - tree->base.x + size * 1.5f, size) - size * 0.5f;
        const float dz = SDL_fmodf(p.z - tree->base.z + size * 1.5f, size) - size * 0.5f;
        const float reach = O_TREE_HIT_RADIUS * tree->scale;
        if (dx * dx + dz * dz <= reach * reach) return n;
    }
    return -1;
}

/* ---- the engine's side ---------------------------------------------------------- */

static OLand g_land;          /* static: 256 KB each */
static HeightMap g_map;
static OTree g_trees[O_TREE_MAX];
static ScatterSpot g_spots[O_TREE_MAX];
static ScatterGrid g_grid;

/* The original's numbers for world 'realm' as the engine's shape. */
static HeightMapShape shape_of(int realm)
{
    const OOrigTune *t = &O_WORLDS;
    return (HeightMapShape){
        .size = 256, .tile = t->land_tile_size, .octaves = t->land_octaves, .base_period = t->land_base_period[realm],
        .roughness = t->land_roughness[realm], .shape = t->land_shape[realm], .height_max = t->land_height_max[realm],
        .sea_share = t->land_sea_level[realm], .pad_radius = t->land_pad_radius, .pad_ramp = t->land_pad_ramp,
        .pad_height = t->land_pad_height, .outposts = t->land_outposts[realm], .outpost_spacing = t->land_outpost_spacing,
    };
}

static ScatterRules rules_of(int realm)
{
    const OOrigTune *t = &O_WORLDS;
    return (ScatterRules){
        .salt_density = O_SALT_FOREST, .salt_chance = O_SALT_CHANCE, .salt_jitter_x = O_SALT_JITTER_X, .salt_jitter_z = O_SALT_JITTER_Z,
        .period = t->tree_forest_period, .edge = t->tree_forest_edge, .density = t->tree_density[realm], .jitter = 0.6f,
        .max_slope = t->tree_max_slope, .pad_margin = t->land_pad_ramp + 1,
    };
}

/* Both lands for (seed, realm): the copy's into g_land, the engine's into g_map. */
static void make_both(Uint64 seed, int realm)
{
    tune_o = O_WORLDS;
    o_land_generate(&g_land, seed, realm);
    const HeightMapShape s = shape_of(realm);
    heightmap_generate(&g_map, seed, &s);
}

static const Uint64 O_SEEDS[3] = { 1u, 0xC0FFEEu, 0x9E3779B97F4A7C15ull };

static void test_heightmap(void)
{
    for (int s = 0; s < 3; s++) {
        for (int realm = 0; realm < O_REALMS; realm++) {
            make_both(O_SEEDS[s], realm);
            /* Every height, bit for bit (memcmp: a NaN or -0 would show too). */
            CHECK(same_bytes(g_land.height, g_map.height, sizeof g_land.height));
            CHECK(g_map.size == 256 && g_map.sea_level == g_land.sea_level && g_map.height_max == g_land.height_max);
            CHECK(g_map.pad_count == g_land.pad_count && g_map.pad_count >= 2);
            for (int p = 0; p < g_land.pad_count; p++) CHECK(g_map.pads_i[p] == g_land.pads_i[p] && g_map.pads_j[p] == g_land.pads_j[p]);
            /* The questions, at corners and points on and off the edges. */
            int bad = 0;
            for (int k = 0; k < 4000; k++) {
                const int i = (int)(o_lattice(7u, 1, k, s) * 300.0f) - 22, j = (int)(o_lattice(7u, 2, k, realm) * 300.0f) - 22;
                const float x = (o_lattice(7u, 3, k, 0) - 0.1f) * 33000.0f, z = (o_lattice(7u, 4, k, 0) - 0.1f) * 33000.0f;
                bad += heightmap_corner(&g_map, i, j) != o_land_corner(&g_land, i, j);
                bad += heightmap_height_at(&g_map, x, z) != o_land_height_at(&g_land, x, z);
                bad += heightmap_tile_is_sea(&g_map, i, j) != o_land_tile_is_sea(&g_land, i, j);
                bad += heightmap_pad_at(&g_map, i, j) != o_land_pad_at(&g_land, i, j);
                bad += heightmap_near_pad(&g_map, i, j, k % 6) != o_land_near_pad(&g_land, i, j, k % 6);
                bad += heightmap_delta(&g_map, i, j) != o_land_delta(i, j) || heightmap_wrap(&g_map, i) != o_land_wrap(i);
            }
            CHECK(bad == 0);
            /* Every pad is flat, on land. */
            for (int p = 0; p < g_map.pad_count; p++) {
                const float h = heightmap_corner(&g_map, g_map.pads_i[p], g_map.pads_j[p]);
                CHECK(h >= g_map.sea_level + 60.0f - 0.001f || p == 0);
                CHECK(heightmap_corner(&g_map, g_map.pads_i[p] + 2, g_map.pads_j[p] - 3) == h);
            }
        }
    }
    CHECK(heightmap_world_size(&g_map) == 256.0f * 120.0f);
    /* A smaller grid, and a size that is not a power of two (taken as the most). */
    HeightMapShape small = shape_of(0);
    small.size = 64;
    small.outposts = 3;
    small.outpost_spacing = 12;
    heightmap_generate(&g_map, 5u, &small);
    CHECK(g_map.size == 64 && heightmap_world_size(&g_map) == 64.0f * 120.0f);
    CHECK(heightmap_corner(&g_map, 64 + 5, -64 + 9) == g_map.height[9][5]);
    CHECK(g_map.pads_i[0] == 32 && g_map.pad_count >= 2 && g_map.pad_count <= 4);
    small.size = 100;
    heightmap_generate(&g_map, 5u, &small);
    CHECK(g_map.size == HEIGHTMAP_MAX);
}

/* The engine's question for the hit test: the copy's trees, by number. */
static bool tree_solid(const void *ctx, int n, float *radius, float *top)
{
    const OTree *trees = ctx;
    if (!trees[n].active) return false;
    *radius = O_TREE_HIT_RADIUS * trees[n].scale;
    *top = o_tree_top(&trees[n]);
    return true;
}

static bool avoid_column(const void *ctx, int i, int j)
{
    (void)j;
    return i == *(const int *)ctx;
}

static void test_scatter(void)
{
    for (int s = 0; s < 2; s++) {
        for (int realm = 0; realm < O_REALMS; realm++) {
            make_both(O_SEEDS[s], realm);
            const int want = o_trees_plant(g_trees, &g_land, O_SEEDS[s]);
            const ScatterRules rules = rules_of(realm);
            const int got = scatter_plant(g_spots, O_TREE_MAX, &g_map, O_SEEDS[s], &rules);
            CHECK(got == want && got > 0);
            int bad = 0;
            for (int n = 0; n < got && n < want; n++) {
                bad += !same_bytes(&g_spots[n].pos, &g_trees[n].base, sizeof(Vec3));
                bad += heightmap_tile_is_sea(&g_map, g_spots[n].i, g_spots[n].j) || heightmap_near_pad(&g_map, g_spots[n].i, g_spots[n].j, 0);
            }
            CHECK(bad == 0);
            /* A few burnt, then the same hits through the grid as the copy's scan of every tree. */
            for (int n = 0; n < want; n += 7) g_trees[n].active = false;
            scatter_grid_build(&g_grid, g_spots, got, &g_map, 4, O_TREE_HIT_RADIUS * 1.25f);
            int hits = 0;
            bad = 0;
            for (int k = 0; k < 3000; k++) {
                const ScatterSpot *near = &g_spots[k % got];
                const float x = near->pos.x + (o_lattice(9u, 1, k, s) - 0.5f) * 150.0f;
                const float z = near->pos.z + (o_lattice(9u, 2, k, s) - 0.5f) * 150.0f;
                const Vec3 p = vec3(x, near->pos.y + o_lattice(9u, 3, k, s) * 200.0f - 20.0f, z);
                const int orig = o_trees_hit(g_trees, want, p);
                bad += scatter_grid_hit(&g_grid, g_spots, p, tree_solid, g_trees) != orig;
                bad += scatter_hit_scan(g_spots, got, heightmap_world_size(&g_map), p, tree_solid, g_trees) != orig;
                hits += orig >= 0;
            }
            CHECK(bad == 0 && hits > 300);
            for (int n = 0; n < want; n += 7) g_trees[n].active = true;
        }
    }
    /* Full: planting stops at 'max'. The avoid test keeps a column clear. */
    ScatterRules rules = rules_of(2);
    CHECK(scatter_plant(g_spots, 10, &g_map, O_SEEDS[1], &rules) == 10);
    const int column = 140;
    rules.avoid = avoid_column;
    rules.avoid_ctx = &column;
    const int n = scatter_plant(g_spots, O_TREE_MAX, &g_map, O_SEEDS[1], &rules);
    int in_column = 0;
    for (int k = 0; k < n; k++) in_column += g_spots[k].i == column;
    CHECK(n > 0 && in_column == 0);
    /* The woods' share is 0..1. */
    for (int k = 0; k < 500; k++) {
        const float w = scatter_woods(&g_map, 3u, &rules, k, k * 7);
        CHECK(w >= 0.0f && w <= 1.0f);
    }
}

/* ---- a copy of the original land_draw.c (no blight; numbers made constants) ----- */

static const float O_VIEW_FOG_START = 0.55f, O_VIEW_FOG_END = 1.05f, O_LINE_WIDTH = 2.5f, O_LINE_BRIGHT = 0.9f, O_FILL_BRIGHT = 0.1f;
static const float O_TEXTURE_BRIGHT = 0.9f, O_SEA_SPEED = 1.3f, O_SEA_BRIGHT = 0.8f;
static float g_line_textured = 0.0f;   /* the original's tune.land_line_textured: 0 (pictures without the grid) or more */
enum { O_TILES_AHEAD = 28 };
static const Color O_PAD_LINE = { 1.00f, 0.72f, 0.20f, 1.0f };
static const Color O_LOOK_LOW = { 0.1f, 0.9f, 0.8f, 1.0f }, O_LOOK_MID = { 0.4f, 0.6f, 1.0f, 1.0f }, O_LOOK_HIGH = { 1.0f, 0.3f, 0.9f, 1.0f };
static const Color O_SEA_LINE = { 0.2f, 0.5f, 1.0f, 1.0f }, O_SEA_FILL = { 0.0f, 0.05f, 0.12f, 1.0f };
static const float O_LIGHT_X = -0.45f, O_LIGHT_Y = 0.80f, O_LIGHT_Z = 0.40f;

static float o_land_draw_reach(void) { return (float)O_TILES_AHEAD * tune_o.land_tile_size; }

static float o_land_fog(float depth)
{
    const float reach = o_land_draw_reach();
    const float t = (depth - reach * O_VIEW_FOG_START) / SDL_max(1.0f, reach * (O_VIEW_FOG_END - O_VIEW_FOG_START));
    return 1.0f - clampf(t, 0.0f, 1.0f);
}

static Color o_orig_color_lerp(Color a, Color b, float t)
{
    return (Color){ lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t), lerpf(a.a, b.a, t) };
}

static Color o_height_color(const OLand *land, float h)
{
    const float t = clampf((h - land->sea_level) / SDL_max(1.0f, land->height_max - land->sea_level), 0.0f, 1.0f);
    return t < 0.5f ? o_orig_color_lerp(O_LOOK_LOW, O_LOOK_MID, t * 2.0f) : o_orig_color_lerp(O_LOOK_MID, O_LOOK_HIGH, t * 2.0f - 1.0f);
}

static float o_slope_light(float h00, float h10, float h01, float h11)
{
    const float tile = tune_o.land_tile_size;
    const float sx = ((h10 - h00) + (h11 - h01)) * 0.5f / tile;
    const float sz = ((h01 - h00) + (h11 - h10)) * 0.5f / tile;
    const float len = SDL_sqrtf(sx * sx + 1.0f + sz * sz);
    const float d = (-sx * O_LIGHT_X + O_LIGHT_Y - sz * O_LIGHT_Z) / len;
    return clampf(d, 0.0f, 1.0f);
}

/* The picture's corners for a tile: the game's business, the same for both sides. */
static void o_test_uv(int i, int j, Vec2 uv[4])
{
    const float s = 0.125f, u0 = (float)(o_land_wrap(i) % 8) * s, v1 = 1.0f - (float)(o_land_wrap(j) % 8) * s;
    uv[0] = vec2(u0, v1);
    uv[1] = vec2(u0 + s, v1);
    uv[2] = vec2(u0, v1 - s);
    uv[3] = vec2(u0 + s, v1 - s);
}

static void o_draw_tile(Renderer *r, const OLand *land, const Texture *atlas, const View3 *v, int i, int j, float time)
{
    const float tile = tune_o.land_tile_size;
    const float x0 = (float)i * tile, x1 = x0 + tile, z0 = (float)j * tile, z1 = z0 + tile;
    const float h00 = o_land_corner(land, i, j), h10 = o_land_corner(land, i + 1, j);
    const float h01 = o_land_corner(land, i, j + 1), h11 = o_land_corner(land, i + 1, j + 1);
    Vec2 a, b, c, d;
    float depth = 0.0f;
    if (!view3_project(v, vec3(x0, h00, z0), &a, &depth)) return;
    if (!view3_project(v, vec3(x1, h10, z0), &b, NULL)) return;
    if (!view3_project(v, vec3(x0, h01, z1), &c, NULL)) return;
    if (!view3_project(v, vec3(x1, h11, z1), &d, NULL)) return;
    const float lit = o_land_fog(depth);
    if (lit <= 0.0f) return;
    Color line, fill;
    const int pad = o_land_pad_at(land, i, j);
    if (pad >= 0) {
        line = O_PAD_LINE;
        fill = color_scale(O_PAD_LINE, O_FILL_BRIGHT * (0.4f + 0.6f * o_slope_light(h00, h10, h01, h11)));
    } else if (o_land_tile_is_sea(land, i, j)) {
        const float wave = 0.55f + 0.45f * SDL_sinf(time * O_SEA_SPEED + (float)i * 0.7f + (float)j * 0.45f);
        line = color_scale(O_SEA_LINE, wave * O_SEA_BRIGHT);
        fill = O_SEA_FILL;
    } else {
        const float h = (h00 + h10 + h01 + h11) * 0.25f;
        line = o_height_color(land, h);
        fill = color_scale(line, O_FILL_BRIGHT * (0.25f + 0.75f * o_slope_light(h00, h10, h01, h11)));
    }
    fill = color_scale(fill, lit);
    fill.a = 1.0f;
    line = color_scale(line, lit * O_LINE_BRIGHT);
    if (atlas != NULL) {
        Vec2 uv[4];
        o_test_uv(i, j, uv);
        const float k = O_TEXTURE_BRIGHT * lit * (0.35f + 0.65f * o_slope_light(h00, h10, h01, h11));
        const Color tint = { k, k, k, 1.0f };
        renderer_textured_triangle(r, atlas, a, b, d, uv[0], uv[1], uv[3], tint);
        renderer_textured_triangle(r, atlas, a, d, c, uv[0], uv[3], uv[2], tint);
        line = color_scale(line, g_line_textured);
        if (g_line_textured <= 0.0f) return;
    } else {
        renderer_triangle(r, a, b, d, fill);
        renderer_triangle(r, a, d, c, fill);
    }
    const float wl = O_LINE_WIDTH * (0.5f + 0.5f * lit);
    renderer_line(r, a, b, wl, line);
    renderer_line(r, b, d, wl, line);
    renderer_line(r, d, c, wl, line);
    renderer_line(r, c, a, wl, line);
}

static Uint32 o_pack(int i, int j) { return ((Uint32)(Uint16)i << 16) | (Uint32)(Uint16)j; }

static void o_land_queue(Painter3 *p, const OLand *land, const View3 *v, Uint16 kind)
{
    const float tile = tune_o.land_tile_size, reach = o_land_draw_reach();
    const int ci = (int)SDL_floorf(v->eye.x / tile), cj = (int)SDL_floorf(v->eye.z / tile);
    const int n = O_TILES_AHEAD;
    for (int j = cj - n; j <= cj + n; j++) {
        for (int i = ci - n; i <= ci + n; i++) {
            const float h00 = o_land_corner(land, i, j), h10 = o_land_corner(land, i + 1, j);
            const float h01 = o_land_corner(land, i, j + 1), h11 = o_land_corner(land, i + 1, j + 1);
            const float lo = SDL_min(SDL_min(h00, h10), SDL_min(h01, h11)), hi = SDL_max(SDL_max(h00, h10), SDL_max(h01, h11));
            const Vec3 mid = vec3(((float)i + 0.5f) * tile, (lo + hi) * 0.5f, ((float)j + 0.5f) * tile);
            const float radius = tile * 0.71f + (hi - lo) * 0.5f;
            if (!view3_sphere_visible(v, mid, radius, reach)) continue;
            painter3_add(p, view3_depth(v, mid), kind, o_pack(i, j));
        }
    }
}

/* The original's shadow (world_draw.c), its size and fade passed in. */
static void o_draw_shadow(Renderer *r, const OLand *land, const View3 *v, Vec3 craft, float s, Color dark, Color rim)
{
    const Vec3 f = view3_forward_flat(v), side = vec3(f.z, 0.0f, -f.x);
    const float fwd[4] = { 1.4f, -0.7f, -0.9f, -0.7f }, across[4] = { 0.0f, -1.2f, 0.0f, 1.2f };
    Vec2 q[4];
    for (int n = 0; n < 4; n++) {
        const float x = craft.x + (f.x * fwd[n] + side.x * across[n]) * s, z = craft.z + (f.z * fwd[n] + side.z * across[n]) * s;
        if (!view3_project(v, vec3(x, o_land_height_at(land, x, z) + 1.0f, z), &q[n], NULL)) return;
    }
    renderer_triangle(r, q[0], q[1], q[2], dark);
    renderer_triangle(r, q[0], q[2], q[3], dark);
    neon_poly(r, q, 4, vec2(0.0f, 0.0f), O_LINE_WIDTH, rim);
}

/* The original's aim marker (world_draw.c), its size and colour passed in. */
static void o_draw_aim(Renderer *r, const OLand *land, const View3 *v, Vec3 at, float half, float width, Color c)
{
    const float lift = 4.0f;
    const float dx[5] = { -half, half, half, -half, -half }, dz[5] = { -half, -half, half, half, -half };
    Vec2 q[5];
    for (int k = 0; k < 5; k++) {
        const float x = at.x + dx[k], z = at.z + dz[k];
        if (!view3_project(v, vec3(x, o_land_height_at(land, x, z) + lift, z), &q[k], NULL)) return;
    }
    for (int k = 0; k < 4; k++) neon_line(r, q[k], q[k + 1], width, c);
    const float arm = half * 0.4f;
    const float ax[2][2] = { { -arm, arm }, { 0.0f, 0.0f } }, az[2][2] = { { 0.0f, 0.0f }, { -arm, arm } };
    for (int k = 0; k < 2; k++) {
        Vec2 a, b;
        const float x0 = at.x + ax[k][0], z0 = at.z + az[k][0], x1 = at.x + ax[k][1], z1 = at.z + az[k][1];
        if (view3_project(v, vec3(x0, o_land_height_at(land, x0, z0) + lift, z0), &a, NULL)
            && view3_project(v, vec3(x1, o_land_height_at(land, x1, z1) + lift, z1), &b, NULL)) {
            neon_line(r, a, b, width, c);
        }
    }
}

/* ---- drawing through the engine ------------------------------------------------- */

enum { O_BATCH = 1 << 17 };
static Renderer g_r;                        /* static: a Renderer is big */
static Vertex g_want[O_BATCH], g_got[O_BATCH];  /* the test owns these; the renderer borrows them */
static Painter3 g_pa, g_pb;

static void collect(Vertex *buffer) { renderer_begin_collect(&g_r, buffer, O_BATCH); }

static Uint32 collected(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

/* True if the two batches hold the same vertices, bit for bit. */
static bool same_batch(Uint32 want_count, Uint32 got_count)
{
    return want_count == got_count && want_count > 0 && SDL_memcmp(g_want, g_got, (size_t)want_count * sizeof g_want[0]) == 0;
}

/* The original's tile look, as a game's LandTileStyle. */
typedef struct OLookCtx {
    const HeightMap *map;
    const Texture   *atlas;
    float            time;
} OLookCtx;

static bool o_tile_look(const void *ctx, const LandTile *t, LandTileLook *look)
{
    const OLookCtx *c = ctx;
    const HeightMap *m = c->map;
    const float lit = fog3_linear_reach(t->depth, landdraw_reach(O_TILES_AHEAD, m->tile), O_VIEW_FOG_START, O_VIEW_FOG_END);
    if (lit <= 0.0f) return false;
    const Vec3 light = { O_LIGHT_X, O_LIGHT_Y, O_LIGHT_Z };
    const float sl = landdraw_slope_light(t, m->tile, light);
    Color line, fill;
    if (heightmap_pad_at(m, t->i, t->j) >= 0) {
        line = O_PAD_LINE;
        fill = color_scale(O_PAD_LINE, O_FILL_BRIGHT * (0.4f + 0.6f * sl));
    } else if (heightmap_tile_is_sea(m, t->i, t->j)) {
        const float wave = 0.55f + 0.45f * SDL_sinf(c->time * O_SEA_SPEED + (float)t->i * 0.7f + (float)t->j * 0.45f);
        line = color_scale(O_SEA_LINE, wave * O_SEA_BRIGHT);
        fill = O_SEA_FILL;
    } else {
        const float h = (t->h00 + t->h10 + t->h01 + t->h11) * 0.25f;
        const float k = clampf((h - m->sea_level) / SDL_max(1.0f, m->height_max - m->sea_level), 0.0f, 1.0f);
        line = k < 0.5f ? color_lerp(O_LOOK_LOW, O_LOOK_MID, k * 2.0f) : color_lerp(O_LOOK_MID, O_LOOK_HIGH, k * 2.0f - 1.0f);
        fill = color_scale(line, O_FILL_BRIGHT * (0.25f + 0.75f * sl));
    }
    look->fill = color_scale(fill, lit);
    look->fill.a = 1.0f;
    look->line = color_scale(line, lit * O_LINE_BRIGHT);
    look->line_width = O_LINE_WIDTH * (0.5f + 0.5f * lit);
    look->outline = true;
    if (c->atlas != NULL) {
        look->texture = c->atlas;
        o_test_uv(t->i, t->j, look->uv);
        const float k = O_TEXTURE_BRIGHT * lit * (0.35f + 0.65f * sl);
        look->tint = (Color){ k, k, k, 1.0f };
        look->line = color_scale(look->line, g_line_textured);
        look->outline = g_line_textured > 0.0f;
    }
    return true;
}

static View3 test_view(Vec3 eye, float yaw)
{
    View3 v;
    view3_init(&v, eye, yaw, 28.0f * SDL_PI_F / 180.0f, 62.0f * SDL_PI_F / 180.0f, vec2(1920.0f, 1080.0f), vec2(960.0f, 1080.0f * 0.42f), 50.0f);
    return v;
}

static void test_landdraw(void)
{
    make_both(O_SEEDS[1], 0);
    const float world = heightmap_world_size(&g_map);
    const Texture tex = renderer_test_texture(0, 64, 64);
    for (int c = 0; c < 4; c++) {
        /* Over the home pad, near an edge (the square wraps), and two more. */
        const Vec3 eyes[4] = { { 15400.0f, 1300.0f, 14200.0f }, { 300.0f, 1500.0f, 30500.0f }, { 9000.0f, 2500.0f, 21000.0f }, { 25000.0f, 1700.0f, 4000.0f } };
        const View3 v = test_view(eyes[c], 0.7f * (float)c - 0.4f);
        painter3_clear(&g_pa);
        painter3_clear(&g_pb);
        o_land_queue(&g_pa, &g_land, &v, 3);
        const int added = landdraw_queue(&g_pb, &g_map, &v, O_TILES_AHEAD, 3);
        CHECK(added == g_pb.count && g_pa.count == g_pb.count && g_pb.count > 200);
        int unlike = 0;
        for (int k = 0; k < g_pa.count && k < g_pb.count; k++) {
            const Painter3Item *a = &g_pa.items[k], *b = &g_pb.items[k];
            unlike += a->depth != b->depth || a->order != b->order || a->kind != b->kind || a->index != b->index;
        }
        CHECK(unlike == 0);
        /* Never a tile behind the camera: one whose four corners are all more
         * than two tiles behind it (the square round the camera has many). */
        int behind = 0;
        for (int k = 0; k < g_pb.count; k++) {
            int i = 0, j = 0;
            landdraw_unpack(g_pb.items[k].index, &i, &j);
            const float tile = g_map.tile, x0 = (float)i * tile, z0 = (float)j * tile;
            float most = -1e30f;
            for (int q = 0; q < 4; q++) {
                const Vec3 p = vec3(x0 + (float)(q & 1) * tile, heightmap_corner(&g_map, i + (q & 1), j + (q >> 1)), z0 + (float)(q >> 1) * tile);
                most = SDL_max(most, view3_depth(&v, p));
            }
            behind += most < -2.0f * tile;
        }
        CHECK(behind == 0);
        int candidates = 0;
        const int ci = (int)SDL_floorf(eyes[c].x / g_map.tile), cj = (int)SDL_floorf(eyes[c].z / g_map.tile);
        for (int dj = -O_TILES_AHEAD; dj <= O_TILES_AHEAD; dj++) {
            for (int di = -O_TILES_AHEAD; di <= O_TILES_AHEAD; di++) {
                const Vec3 mid = vec3(((float)(ci + di) + 0.5f) * g_map.tile, 0.0f, ((float)(cj + dj) + 0.5f) * g_map.tile);
                candidates += view3_depth(&v, mid) < -3.0f * g_map.tile;
            }
        }
        CHECK(candidates > 300);
        /* The same queue, wrapped, for the camera one world width east and north. */
        const View3 moved = test_view(vec3(eyes[c].x + world, eyes[c].y, eyes[c].z - world), 0.7f * (float)c - 0.4f);
        painter3_clear(&g_pa);
        landdraw_queue(&g_pa, &g_map, &moved, O_TILES_AHEAD, 3);
        int differ = g_pa.count != g_pb.count;
        for (int k = 0; !differ && k < g_pb.count; k++) {
            int ai = 0, aj = 0, bi = 0, bj = 0;
            landdraw_unpack(g_pa.items[k].index, &ai, &aj);
            landdraw_unpack(g_pb.items[k].index, &bi, &bj);
            differ = ai != bi + 256 || aj != bj - 256 || SDL_fabsf(g_pa.items[k].depth - g_pb.items[k].depth) > 0.05f;
        }
        CHECK(!differ);
        /* Every queued tile drawn the same, flat, textured, and textured with its grid. */
        painter3_sort(&g_pb);
        for (int pass = 0; pass < 3; pass++) {
            const Texture *atlas = pass == 0 ? NULL : &tex;
            g_line_textured = pass == 2 ? 0.5f : 0.0f;
            const OLookCtx ctx = { &g_map, atlas, 3.25f };
            /* In the atlas mode, as the original draws: flat shapes from its white
             * corner, so the batch is one run (no texture changes to run out of). */
            collect(g_want);
            if (atlas != NULL) renderer_set_atlas(&g_r, atlas, 0.99f, 0.99f);
            for (int k = 0; k < g_pb.count; k++) {
                int i = 0, j = 0;
                landdraw_unpack(g_pb.items[k].index, &i, &j);
                o_draw_tile(&g_r, &g_land, atlas, &v, i, j, 3.25f);
            }
            const Uint32 n_want = collected();
            collect(g_got);
            if (atlas != NULL) renderer_set_atlas(&g_r, atlas, 0.99f, 0.99f);
            for (int k = 0; k < g_pb.count; k++) landdraw_tile(&g_r, &g_map, &v, g_pb.items[k].index, o_tile_look, &ctx);
            CHECK(same_batch(n_want, collected()));
        }
        /* The shadow and the aim marker on the ground ahead. */
        const Vec3 f = view3_forward_flat(&v), side = vec3(f.z, 0.0f, -f.x);
        const Vec3 craft = vec3_add(eyes[c], vec3_scale(f, 1200.0f));
        const float s = 30.0f, fwd[4] = { 1.4f, -0.7f, -0.9f, -0.7f }, across[4] = { 0.0f, -1.2f, 0.0f, 1.2f };
        Vec2 xz[4];
        for (int n = 0; n < 4; n++) xz[n] = vec2(craft.x + (f.x * fwd[n] + side.x * across[n]) * s, craft.z + (f.z * fwd[n] + side.z * across[n]) * s);
        const Color dark = { 0.0f, 0.0f, 0.0f, 0.6f }, rim = { 0.2f, 0.5f, 0.4f, 0.5f }, aim = { 1.0f, 0.9f, 0.4f, 0.9f };
        collect(g_want);
        o_draw_shadow(&g_r, &g_land, &v, craft, s, dark, rim);
        o_draw_aim(&g_r, &g_land, &v, craft, 300.0f, 2.0f, aim);
        const Uint32 n_want = collected();
        collect(g_got);
        landdraw_ground_quad(&g_r, &g_map, &v, xz, 1.0f, dark, O_LINE_WIDTH, rim);
        landdraw_ground_marker(&g_r, &g_map, &v, craft, 300.0f, 300.0f * 0.4f, 4.0f, 2.0f, aim);
        CHECK(same_batch(n_want, collected()));
    }
    /* The pack survives negative numbers. */
    int i = 0, j = 0;
    landdraw_unpack(landdraw_pack(-3, 270), &i, &j);
    CHECK(i == -3 && j == 270);
    CHECK(landdraw_reach(28, 120.0f) == 3360.0f);
    /* A tile cut by the near plane (its first corner in front, a later one
     * not): false, its heights kept, its corners and depth 0. */
    const View3 low = test_view(vec3(15400.0f, 0.0f, 14200.0f), SDL_PI_F);   /* looking south: corner a is a tile's farthest */
    int refused = 0;
    for (int dj = -3; dj <= 3; dj++) {
        for (int di = -3; di <= 3; di++) {
            const int ti = (int)SDL_floorf(15400.0f / g_map.tile) + di, tj = (int)SDL_floorf(14200.0f / g_map.tile) + dj;
            Vec2 first;
            const bool first_seen = view3_project(&low, vec3((float)ti * g_map.tile, heightmap_corner(&g_map, ti, tj), (float)tj * g_map.tile), &first, NULL);
            LandTile t;
            SDL_memset(&t, 0x7f, sizeof t);   /* not zero: a field left alone shows */
            if (!first_seen || landdraw_project(&g_map, &low, landdraw_pack(ti, tj), &t)) continue;
            refused++;
            CHECK(t.i == ti && t.j == tj && t.h00 == heightmap_corner(&g_map, ti, tj) && t.depth == 0.0f);
            CHECK(t.a.x == 0.0f && t.a.y == 0.0f && t.b.x == 0.0f && t.c.y == 0.0f && t.d.x == 0.0f && t.d.y == 0.0f);
        }
    }
    CHECK(refused > 0);
}

/* The orbit example's fog (game/scene_draw.c), its numbers passed in. */
static float orbit_fog(float depth, float start, float end, float floor_level)
{
    return clampf(1.0f - (depth - start) / SDL_max(1.0f, end - start), floor_level, 1.0f);
}

static void test_fog(void)
{
    tune_o = O_WORLDS;
    int bad = 0;
    for (int k = -50; k < 3000; k++) {
        const float depth = (float)k * 2.37f;
        bad += fog3_linear(depth, 1800.0f, 5200.0f, 0.25f) != orbit_fog(depth, 1800.0f, 5200.0f, 0.25f);
        bad += fog3_linear(depth, 300.0f, 300.0f, 0.0f) != orbit_fog(depth, 300.0f, 300.0f, 0.0f);
        bad += fog3_linear_reach(depth, o_land_draw_reach(), O_VIEW_FOG_START, O_VIEW_FOG_END) != o_land_fog(depth);
    }
    CHECK(bad == 0);
    CHECK(fog3_linear(0.0f, 100.0f, 200.0f, 0.25f) == 1.0f && fog3_linear(1e6f, 100.0f, 200.0f, 0.25f) == 0.25f);
    CHECK(fog3_linear_reach(1e6f, 3000.0f, 0.5f, 1.0f) == 0.0f && fog3_linear_reach(10.0f, 3000.0f, 0.5f, 1.0f) == 1.0f);
}

/* ---- the HUD map: a copy of the original minimap.c's parts ---------------------- */

enum { O_MAP_BLOCK = 4, O_MAP_CELLS = O_LAND_CELLS / O_MAP_BLOCK };
static Uint8 g_age[O_LAND_CELLS][O_LAND_CELLS];   /* a blight's ages, as the original's Spread holds them */
static const Color O_MAP_FRAME = { 0.3f, 0.6f, 0.8f, 0.8f }, O_MAP_BLIGHT = { 1.0f, 0.12f, 0.3f, 1.0f }, O_MAP_PAD = { 1.0f, 0.72f, 0.2f, 1.0f };

static void orig_minimap(Renderer *r, const OLand *land, const Vec3 *dots, int dot_count, float right, float top, float size)
{
    const float cell = size / (float)O_MAP_CELLS, left = right - size;
    renderer_rect(r, vec2(left + size * 0.5f, top + size * 0.5f), size, size, (Color){ 0.0f, 0.0f, 0.0f, 0.92f });
    for (int bj = 0; bj < O_MAP_CELLS; bj++) {
        for (int bi = 0; bi < O_MAP_CELLS; bi++) {
            int taken = 0;
            for (int j = 0; j < O_MAP_BLOCK; j++) {
                for (int i = 0; i < O_MAP_BLOCK; i++) taken += g_age[bj * O_MAP_BLOCK + j][bi * O_MAP_BLOCK + i] != 0;
            }
            if (taken == 0) continue;
            const float k = 0.45f + 0.55f * (float)taken / (float)(O_MAP_BLOCK * O_MAP_BLOCK);
            renderer_rect(r, vec2(left + ((float)bi + 0.5f) * cell, top + size - ((float)bj + 0.5f) * cell), cell, cell, color_scale(O_MAP_BLIGHT, k));
        }
    }
    const float tile = size / (float)O_LAND_CELLS;
    for (int p = 0; p < land->pad_count; p++) {
        const Vec2 at = vec2(left + ((float)land->pads_i[p]) * tile, top + size - ((float)land->pads_j[p]) * tile);
        const float s = (float)(tune_o.land_pad_radius * 2) * tile + (p == 0 ? 3.0f : 1.0f);
        renderer_rect(r, at, s, s, O_MAP_PAD);
    }
    const float size_w = (float)O_LAND_CELLS * tune_o.land_tile_size;
    for (int i = 0; i < dot_count; i++) {
        const Vec2 at = vec2(left + SDL_fmodf(dots[i].x / size_w, 1.0f) * size, top + size - SDL_fmodf(dots[i].z / size_w, 1.0f) * size);
        renderer_rect(r, at, 6.0f, 6.0f, color_scale(O_MAP_BLIGHT, 1.6f));
    }
    const Vec2 frame[4] = { { left, top }, { right, top }, { right, top + size }, { left, top + size } };
    neon_poly(r, frame, 4, vec2(0.0f, 0.0f), 1.5f, O_MAP_FRAME);
}

static bool g_asked[O_MAP_CELLS][O_MAP_CELLS];   /* which blocks the query answered */

static bool blight_cell(const void *ctx, int x, int y, Color *color)
{
    (void)ctx;
    int taken = 0;
    for (int j = 0; j < O_MAP_BLOCK; j++) {
        for (int i = 0; i < O_MAP_BLOCK; i++) taken += g_age[y * O_MAP_BLOCK + j][x * O_MAP_BLOCK + i] != 0;
    }
    if (taken == 0) return false;
    g_asked[y][x] = true;
    *color = color_scale(O_MAP_BLIGHT, 0.45f + 0.55f * (float)taken / (float)(O_MAP_BLOCK * O_MAP_BLOCK));
    return true;
}

static void engine_minimap(Renderer *r, const HeightMap *m, const Vec3 *dots, int dot_count, float right, float top, float size)
{
    const Minimap map = minimap_place(right, top, size, m->size, heightmap_world_size(m));
    minimap_back(&map, r, (Color){ 0.0f, 0.0f, 0.0f, 0.92f });
    minimap_cells(&map, r, O_MAP_CELLS, blight_cell, NULL);
    const float tile = size / (float)m->size;
    for (int p = 0; p < m->pad_count; p++) {
        const float s = (float)(m->pad_radius * 2) * tile + (p == 0 ? 3.0f : 1.0f);
        renderer_rect(r, minimap_corner(&map, m->pads_i[p], m->pads_j[p]), s, s, O_MAP_PAD);
    }
    HudBlip blips[16];
    for (int i = 0; i < dot_count; i++) blips[i] = (HudBlip){ dots[i], color_scale(O_MAP_BLIGHT, 1.6f), 6.0f };
    minimap_blips(&map, r, blips, dot_count);
    minimap_frame(&map, r, 1.5f, O_MAP_FRAME);
}

static void test_minimap(void)
{
    make_both(O_SEEDS[0], 2);
    for (int j = 0; j < O_LAND_CELLS; j++) {
        for (int i = 0; i < O_LAND_CELLS; i++) g_age[j][i] = (Uint8)(o_lattice(11u, 5, i / 3, j / 5) < 0.2f ? 1 + (i + j) % 7 : 0);
    }
    const Vec3 dots[5] = { { 10.0f, 0.0f, 20.0f }, { 30000.0f, 9.0f, 15.5f }, { 12345.6f, 0.0f, 23456.7f }, { 0.0f, 0.0f, 0.0f }, { 30719.0f, 0.0f, 30719.0f } };
    const float sizes[2] = { 280.0f, 137.0f }, rights[2] = { 1890.0f, 700.0f }, tops[2] = { 92.0f, 400.5f };
    bool first[O_MAP_CELLS][O_MAP_CELLS];
    Uint32 counts[2] = { 0, 0 };
    for (int s = 0; s < 2; s++) {
        SDL_memset(g_asked, 0, sizeof g_asked);
        collect(g_want);
        orig_minimap(&g_r, &g_land, dots, 5, rights[s], tops[s], sizes[s]);
        const Uint32 n_want = collected();
        collect(g_got);
        engine_minimap(&g_r, &g_map, dots, 5, rights[s], tops[s], sizes[s]);
        counts[s] = collected();
        CHECK(same_batch(n_want, counts[s]));
        if (s == 0) SDL_memcpy(first, g_asked, sizeof first);
    }
    /* Two sizes on the screen: the same cells, and as many vertices. */
    CHECK(SDL_memcmp(first, g_asked, sizeof first) == 0 && counts[0] == counts[1]);
    const Minimap map = minimap_place(500.0f, 10.0f, 256.0f, 256, 30720.0f);
    const Vec2 mid = minimap_world(&map, 15360.0f, 15360.0f), corner = minimap_corner(&map, 0, 0);
    CHECK(mid.x == 372.0f && mid.y == 138.0f && corner.x == 244.0f && corner.y == 266.0f);
    /* No grid and no world: places that are numbers (no division by zero). */
    const Minimap none = minimap_place(500.0f, 10.0f, 256.0f, 0, 0.0f);
    const Vec2 a = minimap_corner(&none, 1, 1), b = minimap_world(&none, 0.5f, 0.5f);
    CHECK(SDL_isinff(a.x) == 0 && SDL_isnanf(a.y) == 0 && SDL_isnanf(b.x) == 0 && SDL_isnanf(b.y) == 0);
}

/* ---- the radar: a copy of the orbit example's draw_radar, its numbers passed in -- */

static const Color O_HUD_COLOR = { 0.3f, 0.9f, 1.0f, 1.0f }, O_HUD_DIM = { 0.3f, 0.6f, 0.8f, 0.8f };

typedef struct ORadarCase {
    Vec2 c;
    float rad, range, ring;
    Vec3 pos;
    Basis3 b;
    const Vec3 *at;
    const Color *col;
    const float *size;
    int count;
} ORadarCase;

static void orig_radar(Renderer *r, const ORadarCase *rc)
{
    const Vec2 c = rc->c;
    const float rad = rc->rad, k = rad / rc->range;
    renderer_glow(r, c, rad * 1.1f, (Color){ 0.0f, 0.05f, 0.1f, 0.6f });
    neon_ring_plain(r, c, rad, 40, 1.5f, O_HUD_DIM);
    neon_ring_plain(r, c, rad * 0.5f, 28, 1.0f, color_scale(O_HUD_DIM, 0.5f));
    const Vec3 pos = rc->pos;
    const Basis3 b = rc->b;
    for (int s = 0; s < 32; s++) {
        const float a0 = (float)s / 32.0f * 2.0f * SDL_PI_F, a1 = (float)(s + 1) / 32.0f * 2.0f * SDL_PI_F;
        const Vec3 l0 = basis3_to_local(&b, vec3_sub(vec3(rc->ring * SDL_cosf(a0), 0.0f, rc->ring * SDL_sinf(a0)), pos));
        const Vec3 l1 = basis3_to_local(&b, vec3_sub(vec3(rc->ring * SDL_cosf(a1), 0.0f, rc->ring * SDL_sinf(a1)), pos));
        const Vec2 p0 = vec2(c.x + l0.x * k, c.y - l0.z * k), p1 = vec2(c.x + l1.x * k, c.y - l1.z * k);
        if (vec2_length(vec2_sub(p0, c)) < rad && vec2_length(vec2_sub(p1, c)) < rad) renderer_line(r, p0, p1, 1.5f, color_scale(O_HUD_COLOR, 0.5f));
    }
    for (int i = 0; i < rc->count; i++) {
        const Vec3 l = basis3_to_local(&b, vec3_sub(rc->at[i], pos));
        Vec2 p = vec2(c.x + l.x * k, c.y - l.z * k);
        const Vec2 off = vec2_sub(p, c);
        const float len = vec2_length(off);
        if (len > rad) p = vec2_add(c, vec2_scale(off, rad / len));
        const Color col = rc->col[i];
        const float stalk = clampf(-l.y * k, -rad * 0.5f, rad * 0.5f);
        renderer_line(r, p, vec2(p.x, p.y + stalk), 1.5f, color_scale(col, 0.6f));
        renderer_rect(r, p, rc->size[i], rc->size[i], col);
    }
    renderer_line(r, vec2(c.x, c.y - 9.0f), vec2(c.x - 6.0f, c.y + 6.0f), 2.0f, O_HUD_COLOR);
    renderer_line(r, vec2(c.x, c.y - 9.0f), vec2(c.x + 6.0f, c.y + 6.0f), 2.0f, O_HUD_COLOR);
}

static RadarStyle orbit_radar_style(float rad, float range)
{
    return (RadarStyle){
        .radius = rad, .range = range, .back = { 0.0f, 0.05f, 0.1f, 0.6f }, .back_scale = 1.1f,
        .rim = O_HUD_DIM, .rim_width = 1.5f, .rim_segments = 40, .inner = color_scale(O_HUD_DIM, 0.5f), .inner_width = 1.0f, .inner_segments = 28,
        .stalk_width = 1.5f, .stalk_dim = 0.6f, .stalk_max = 0.5f, .marker = O_HUD_COLOR, .marker_width = 2.0f, .marker_nose = 9.0f, .marker_wing = 6.0f,
    };
}

static void engine_radar(Renderer *r, const ORadarCase *rc)
{
    const RadarStyle style = orbit_radar_style(rc->rad, rc->range);
    Radar radar;
    radar_begin(&radar, r, rc->c, rc->pos, &rc->b, &style);
    for (int s = 0; s < 32; s++) {
        const float a0 = (float)s / 32.0f * 2.0f * SDL_PI_F, a1 = (float)(s + 1) / 32.0f * 2.0f * SDL_PI_F;
        radar_segment(&radar, r, vec3(rc->ring * SDL_cosf(a0), 0.0f, rc->ring * SDL_sinf(a0)), vec3(rc->ring * SDL_cosf(a1), 0.0f, rc->ring * SDL_sinf(a1)), 1.5f, color_scale(O_HUD_COLOR, 0.5f));
    }
    HudBlip blips[8];
    for (int i = 0; i < rc->count; i++) blips[i] = (HudBlip){ rc->at[i], rc->col[i], rc->size[i] };
    radar_blips(&radar, r, blips, rc->count, &style);
    radar_marker(&radar, r, &style);
}

static void test_radar(void)
{
    const Vec3 at[6] = { { 100.0f, 50.0f, 300.0f }, { -900.0f, -200.0f, 1200.0f }, { 5000.0f, 3000.0f, -7000.0f }, { 40.0f, 0.0f, -60.0f }, { 0.0f, 900.0f, 0.0f }, { 2300.0f, -10.0f, 10.0f } };
    const Color col[6] = { { 1, 0.2f, 0.3f, 1 }, { 1, 0.6f, 0.1f, 1 }, { 0.4f, 1, 0.8f, 1 }, { 1, 1, 1, 1 }, { 0.2f, 0.2f, 1, 1 }, { 0.9f, 0.1f, 0.9f, 1 } };
    const float size[6] = { 7.0f, 7.0f, 5.0f, 7.0f, 5.0f, 5.0f };
    for (int k = 0; k < 3; k++) {
        const ORadarCase rc = { vec2(1700.0f + (float)k, 860.0f), 110.0f, 2400.0f, 1500.0f, vec3(1200.0f * (float)k, 40.0f, -800.0f),
                               basis3_from_yaw_pitch_roll(0.3f + (float)k, 0.2f - 0.1f * (float)k, 0.1f * (float)k), at, col, size, 6 };
        collect(g_want);
        orig_radar(&g_r, &rc);
        const Uint32 n_want = collected();
        collect(g_got);
        engine_radar(&g_r, &rc);
        CHECK(same_batch(n_want, collected()));
    }
    /* A blip far beyond the range sits on the rim, in its direction (ahead: straight up). */
    const RadarStyle style = orbit_radar_style(110.0f, 2400.0f);
    const Basis3 level = basis3_identity();
    Radar radar;
    collect(g_got);
    radar_begin(&radar, &g_r, vec2(500.0f, 500.0f), vec3(0.0f, 0.0f, 0.0f), &level, &style);
    const Uint32 before = collected();
    const HudBlip far = { vec3(0.0f, 0.0f, 50000.0f), O_HUD_COLOR, 6.0f };
    radar_blips(&radar, &g_r, &far, 1, &style);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_r, before, collected() - before, &lo, &hi));
    const Vec2 mid = vec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
    CHECK(SDL_fabsf(mid.x - 500.0f) < 0.5f && SDL_fabsf(mid.y - (500.0f - 110.0f)) < 0.5f);
    const Vec2 p = radar_point(&radar, far.pos, NULL);
    CHECK(p.y < 500.0f - 110.0f * 10.0f);   /* unclamped, it would be far off */
    /* A range of 0: no division by zero; a blip ahead still sits on the rim. */
    const RadarStyle zero = orbit_radar_style(110.0f, 0.0f);
    radar_begin(&radar, &g_r, vec2(500.0f, 500.0f), vec3(0.0f, 0.0f, 0.0f), &level, &zero);
    const Vec2 q = radar_point(&radar, vec3(0.0f, 0.0f, 3.0f), NULL);
    CHECK(SDL_isinff(q.y) == 0 && SDL_isnanf(q.y) == 0 && q.y < 500.0f - 110.0f);
}

/* ---- the lock sight: copies of the orbit example's and of a neon one ------------ */

static const Color O_LOCK_COLOR = { 1.0f, 0.25f, 0.2f, 1.0f };

/* The orbit example's draw_aim, from the lock on (screen points passed in). */
static void orig_orbit_lock(Renderer *r, const Aim3Lock *lock, Vec2 s, bool lead_shows, Vec2 lead, float lock_time)
{
    const float k = lock->locked ? 1.0f : clampf(lock->held / SDL_max(lock_time, 0.01f), 0.0f, 1.0f);
    const float half = lerpf(70.0f, 30.0f, k);
    const Color c = lock->locked ? O_LOCK_COLOR : color_scale(O_HUD_COLOR, 0.8f);
    for (int q = 0; q < 4; q++) {
        const float sx = (q & 1) ? 1.0f : -1.0f, sy = (q & 2) ? 1.0f : -1.0f;
        const Vec2 corner = vec2(s.x + sx * half, s.y + sy * half);
        renderer_line(r, corner, vec2(corner.x - sx * half * 0.45f, corner.y), 2.5f, c);
        renderer_line(r, corner, vec2(corner.x, corner.y - sy * half * 0.45f), 2.5f, c);
    }
    if (lock->locked && lock->solved && lead_shows) neon_ring_plain(r, lead, 12.0f, 16, 2.0f, O_LOCK_COLOR);
}

/* A neon sight's draw_lock brackets and its ring (the original world_draw.c). */
static void o_lead_ring(Renderer *r, Vec2 s, float radius, float width, Color c)
{
    enum { O_SIDES = 16 };
    for (int k = 0; k < O_SIDES; k++) {
        const float a0 = (float)k * 2.0f * SDL_PI_F / (float)O_SIDES, a1 = (float)(k + 1) * 2.0f * SDL_PI_F / (float)O_SIDES;
        neon_line(r, vec2(s.x + SDL_cosf(a0) * radius, s.y + SDL_sinf(a0) * radius), vec2(s.x + SDL_cosf(a1) * radius, s.y + SDL_sinf(a1) * radius), width, c);
    }
}

static void orig_neon_lock(Renderer *r, const Aim3Lock *lock, Vec2 s, float depth, float focal, float need_time, Color lead_color)
{
    const float need = SDL_max(need_time, 0.01f);
    const float p = clampf(lock->held / need, 0.0f, 1.0f);
    const Color c = lock->locked ? O_LOCK_COLOR : O_MAP_PAD;
    const float half = SDL_max(22.0f, 34.0f * 1.2f * focal / SDL_max(depth, 1.0f)) * (2.2f - 1.2f * p);
    const float arm = half * 0.4f, wl = 2.5f;
    for (int k = 0; k < 4; k++) {
        const float sx = (k & 1) ? 1.0f : -1.0f, sy = (k & 2) ? 1.0f : -1.0f;
        const Vec2 corner = vec2(s.x + sx * half, s.y + sy * half);
        neon_line(r, corner, vec2(corner.x - sx * arm, corner.y), wl, c);
        neon_line(r, corner, vec2(corner.x, corner.y - sy * arm), wl, c);
    }
    if (lock->solved) o_lead_ring(r, vec2(s.x + 40.0f, s.y - 12.0f), 14.0f, wl, color_scale(lead_color, 1.2f));
}

static void test_reticle(void)
{
    const ReticleStyle orbit = {
        .seeking = color_scale(O_HUD_COLOR, 0.8f), .locked = O_LOCK_COLOR, .width = 2.5f, .arm = 0.45f,
        .lead = O_LOCK_COLOR, .lead_radius = 12.0f, .lead_width = 2.0f, .lead_segments = 16,
    };
    const Color lead_color = { 0.5f, 1.0f, 0.3f, 1.0f };
    for (int k = 0; k < 12; k++) {
        Aim3Lock lock;
        aim3_lock_clear(&lock);
        lock.target = 2;
        lock.held = (float)k * 0.13f;
        lock.locked = lock.held >= 0.8f;
        lock.solved = k % 3 != 0;
        const Vec2 s = vec2(800.0f + (float)k * 17.0f, 400.0f - (float)k * 9.0f), lead = vec2(s.x + 33.0f, s.y + 5.0f);
        collect(g_want);
        orig_orbit_lock(&g_r, &lock, s, k % 4 != 1, lead, 0.8f);
        Uint32 n_want = collected();
        collect(g_got);
        const float p = lock.locked ? 1.0f : reticle_progress(&lock, 0.8f);
        reticle_brackets(&g_r, s, lerpf(70.0f, 30.0f, p), lock.locked, &orbit);
        if (lock.locked && lock.solved && k % 4 != 1) reticle_lead(&g_r, lead, &orbit);
        CHECK(same_batch(n_want, collected()));
        /* The neon sight: neon lines, its size by the target's depth, its own ring. */
        const float depth = 300.0f + (float)k * 250.0f, focal = 1500.0f;
        const ReticleStyle neon_sight = {
            .seeking = O_MAP_PAD, .locked = O_LOCK_COLOR, .width = 2.5f, .arm = 0.4f, .neon = true,
            .lead = color_scale(lead_color, 1.2f), .lead_radius = 14.0f, .lead_width = 2.5f, .lead_segments = 16, .lead_neon = true,
        };
        collect(g_want);
        orig_neon_lock(&g_r, &lock, s, depth, focal, 0.8f, lead_color);
        n_want = collected();
        collect(g_got);
        const float half = SDL_max(22.0f, 34.0f * 1.2f * focal / SDL_max(depth, 1.0f)) * (2.2f - 1.2f * reticle_progress(&lock, 0.8f));
        reticle_brackets(&g_r, s, half, lock.locked, &neon_sight);
        if (lock.solved) reticle_lead(&g_r, vec2(s.x + 40.0f, s.y - 12.0f), &neon_sight);
        CHECK(same_batch(n_want, collected()));
    }
    /* The word shows only once locked. */
    ReticleStyle worded = orbit;
    worded.word = "LOCK";
    worded.word_size = 20.0f;
    worded.word_gap = 8.0f;
    collect(g_got);
    reticle_brackets(&g_r, vec2(500.0f, 500.0f), 40.0f, false, &worded);
    const Uint32 seeking = collected();
    collect(g_got);
    reticle_brackets(&g_r, vec2(500.0f, 500.0f), 40.0f, true, &worded);
    CHECK(collected() > seeking);
    const Vec3 lp = reticle_lead_point(vec3(0.0f, 0.0f, 0.0f), vec3(30.0f, 40.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f));
    CHECK(lp.x == 0.0f && lp.y == 0.0f && lp.z == 50.0f);
}

int main(void)
{
    printf("test_world3d\n");
    test_heightmap();
    test_scatter();
    test_landdraw();
    test_fog();
    test_minimap();
    test_radar();
    test_reticle();
    return test_finish();
}
