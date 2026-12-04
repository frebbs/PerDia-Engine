/* =============================================================================
 * physics/scatter.c: planting props, and the coarse grid for hitting them
 * (see scatter.h)
 *
 * The planting follows a reference arithmetic with its fixed tuning values
 * replaced by the ScatterRules, operation for operation (tests/test_world3d.c).
 * ============================================================================= */

#include "physics/scatter.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "core/math.h"    /* clampf */
#include "core/noise.h"

float scatter_woods(const HeightMap *m, Uint64 seed, const ScatterRules *rules, int i, int j)
{
    const float forest = noise_wrap(seed, rules->salt_density, rules->period, m->size, i, j);
    return clampf((forest - rules->edge) / SDL_max(0.01f, 1.0f - rules->edge), 0.0f, 1.0f);
}

/* True if tile (i, j) may hold a prop: land, clear of the pads, not too
 * steep (the height change across the tile, per unit), and not refused by
 * the game. */
static bool fertile(const HeightMap *m, const ScatterRules *rules, int i, int j)
{
    if (heightmap_tile_is_sea(m, i, j)) return false;
    if (rules->pad_margin >= 0 && heightmap_near_pad(m, i, j, rules->pad_margin)) return false;
    const float h[4] = { heightmap_corner(m, i, j), heightmap_corner(m, i + 1, j), heightmap_corner(m, i, j + 1), heightmap_corner(m, i + 1, j + 1) };
    float lo = h[0], hi = h[0];
    for (int k = 1; k < 4; k++) {
        lo = SDL_min(lo, h[k]);
        hi = SDL_max(hi, h[k]);
    }
    if ((hi - lo) / m->tile > rules->max_slope) return false;
    return rules->avoid == NULL || !rules->avoid(rules->avoid_ctx, i, j);
}

int scatter_plant(ScatterSpot *out, int max, const HeightMap *m, Uint64 seed, const ScatterRules *rules)
{
    const float tile = m->tile;
    int count = 0;
    for (int j = 0; j < m->size; j++) {
        for (int i = 0; i < m->size; i++) {
            if (count >= max) return count;
            /* Within the woods, this tile holds one by the chance hash. */
            const float woods = scatter_woods(m, seed, rules, i, j);
            if (hash_lattice01(seed, rules->salt_chance, i, j) >= woods * rules->density) continue;
            if (!fertile(m, rules, i, j)) continue;
            const float x = ((float)i + 0.5f + (hash_lattice01(seed, rules->salt_jitter_x, i, j) - 0.5f) * rules->jitter) * tile;
            const float z = ((float)j + 0.5f + (hash_lattice01(seed, rules->salt_jitter_z, i, j) - 0.5f) * rules->jitter) * tile;
            out[count++] = (ScatterSpot){ .pos = vec3(x, heightmap_height_at(m, x, z), z), .i = i, .j = j };
        }
    }
    return count;
}

void scatter_grid_build(ScatterGrid *g, const ScatterSpot *spots, int count, const HeightMap *m, int bucket_tiles, float reach)
{
    SDL_memset(g, 0, sizeof *g);
    /* A power of two that divides the land, big enough that the buckets
     * fit the fixed array. */
    int b = noise_power_of_two_below(SDL_max(bucket_tiles, 1), m->size);
    while (m->size / b > SCATTER_GRID_MAX) b *= 2;
    g->bucket_tiles = b;
    g->cells = m->size / b;
    g->size = m->size;
    g->tile = m->tile;
    g->world = heightmap_world_size(m);
    /* A spot within 'reach' of a point is at most reach / tile + 1 tiles
     * away from the point's tile (it may stand anywhere in its own). */
    g->span = SDL_max(1, (int)SDL_ceilf((SDL_max(reach, 0.0f) / m->tile + 1.0f) / (float)b));
    g->count = SDL_min(count, (int)SCATTER_GRID_ITEMS);
    /* Counting sort: count each bucket, turn the counts into starts, then
     * place the spots in order, so each bucket's numbers keep rising. */
    const int buckets = g->cells * g->cells;
    for (int n = 0; n < g->count; n++) {
        const int bi = wrap_int_pow2(spots[n].i, m->size) / b, bj = wrap_int_pow2(spots[n].j, m->size) / b;
        g->first[bj * g->cells + bi + 1]++;
    }
    for (int k = 0; k < buckets; k++) g->first[k + 1] += g->first[k];
    int fill[SCATTER_GRID_MAX * SCATTER_GRID_MAX];   /* the next free place in each bucket: 16 KB on the stack, gone on return */
    SDL_memcpy(fill, g->first, sizeof(int) * (size_t)buckets);
    for (int n = 0; n < g->count; n++) {
        const int bi = wrap_int_pow2(spots[n].i, m->size) / b, bj = wrap_int_pow2(spots[n].j, m->size) / b;
        g->order[fill[bj * g->cells + bi]++] = (Uint16)n;
    }
}

/* True if spot 'n' holds 'p': inside its height and its circle, the short
 * way round (wrap_delta_fmod). */
static bool spot_holds(const ScatterSpot *s, int n, float world, Vec3 p, ScatterSolid solid, const void *ctx)
{
    float radius = 0.0f, top = 0.0f;
    if (!solid(ctx, n, &radius, &top)) return false;
    if (p.y < s->pos.y || p.y > top) return false;
    const float dx = wrap_delta_fmod(s->pos.x, p.x, world);
    const float dz = wrap_delta_fmod(s->pos.z, p.z, world);
    return dx * dx + dz * dz <= radius * radius;
}

int scatter_hit_scan(const ScatterSpot *spots, int count, float world, Vec3 p, ScatterSolid solid, const void *ctx)
{
    for (int n = 0; n < count; n++) {
        if (spot_holds(&spots[n], n, world, p, solid, ctx)) return n;
    }
    return -1;
}

int scatter_grid_hit(const ScatterGrid *g, const ScatterSpot *spots, Vec3 p, ScatterSolid solid, const void *ctx)
{
    if (g->cells <= 0) return -1;
    const int ti = wrap_int_pow2((int)SDL_floorf(p.x / g->tile), g->size), tj = wrap_int_pow2((int)SDL_floorf(p.z / g->tile), g->size);
    const int bi = ti / g->bucket_tiles, bj = tj / g->bucket_tiles;
    /* The buckets round the point; all of them, each once, when the reach
     * covers the whole world. */
    const int across = SDL_min(2 * g->span + 1, g->cells);
    const int si = across == g->cells ? 0 : bi - g->span, sj = across == g->cells ? 0 : bj - g->span;
    int best = -1;
    for (int y = 0; y < across; y++) {
        for (int x = 0; x < across; x++) {
            /* cells is a power of two, so wrap_int_pow2 wraps the bucket too */
            const int b = wrap_int_pow2(sj + y, g->cells) * g->cells + wrap_int_pow2(si + x, g->cells);
            for (int k = g->first[b]; k < g->first[b + 1]; k++) {
                const int n = g->order[k];
                if (best >= 0 && n >= best) break;   /* rising: nothing lower is left in this bucket */
                if (spot_holds(&spots[n], n, g->world, p, solid, ctx)) {
                    best = n;
                    break;
                }
            }
        }
    }
    return best;
}

ScatterRules scatter_rules_default(void)
{
    return (ScatterRules){
        .salt_density = 20, .salt_chance = 21, .salt_jitter_x = 22, .salt_jitter_z = 23,
        .period = 16, .edge = 0.55f, .density = 0.55f, .jitter = 0.6f, .max_slope = 1.0f, .pad_margin = 4,
        .avoid = NULL, .avoid_ctx = NULL,
    };
}
