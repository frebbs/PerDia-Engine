/* =============================================================================
 * tests/test_blocklight3d_world.h: what the two block light tests share: a
 * kinds table that has every way of passing light, worlds made from a hash
 * of each cell's place (so a column is the same whenever and in whatever
 * order it is loaded), a grid with its light and work on the heap, and the
 * REFERENCE: the rule of physics/blocklight3d.h swept over the whole region
 * until nothing changes, written as the rule reads and sharing no code with
 * the light's own.
 *
 * The reference states the sky's rule its own way: an open cell is one whose
 * cell above is open (or is the sky over the world) and which lets the sky
 * straight through (not opaque, dims 0); the light keeps a column height
 * instead. Both must give the same bytes.
 *
 * Ownership: a TestLight owns its three heap blocks (tl_free gives them back).
 * ============================================================================= */
#pragma once

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/blocklight3d_internal.h"

enum { K_AIR, K_STONE, K_DIRT, K_WATER, K_LEAVES, K_GLASS, K_LAMP, K_TORCH, K_GLOW, K_FOG, K_LOG, K_COUNT };

/* Every way of passing light: opaque, clear, dimming by 1, 2, 7, glowing
 * opaque (15) and see-through (14, and 9 through fog-like dims). */
static const Block3Kind TL_KINDS[K_COUNT] = {
    [K_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [K_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [K_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 3 },   /* opaque: dims ignored */
    [K_WATER] = { .name = "water", .flags = BLOCK3_LIQUID, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2 },
    [K_LEAVES] = { .name = "leaves", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT, .dims = 1 },
    [K_GLASS] = { .name = "glass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CLEAR, .dims = 0 },
    [K_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15 },
    [K_TORCH] = { .name = "torch", .sight = BLOCK3_SIGHT_CUTOUT, .light = 14 },
    [K_GLOW] = { .name = "glow", .sight = BLOCK3_SIGHT_CLEAR, .light = 9, .dims = 4 },
    [K_FOG] = { .name = "fog", .sight = BLOCK3_SIGHT_CLEAR, .dims = 7 },
    [K_LOG] = { .name = "log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
};

/* A small hash of a cell's place and a seed. */
static inline Uint32 tl_hash(Uint64 seed, Sint32 x, Sint32 y, Sint32 z)
{
    Uint64 h = seed * 0x9E3779B97F4A7C15ull ^ ((Uint64)(Uint32)x * 0xBF58476D1CE4E5B9ull) ^ ((Uint64)(Uint32)y * 0x94D049BB133111EBull) ^
               ((Uint64)(Uint32)z * 0xD6E8FEB86659FD93ull);
    h ^= h >> 31;
    h *= 0x9E3779B97F4A7C15ull;
    return (Uint32)(h >> 32);
}

/* A busy random world: hills over stone with caves (round holes from a
 * coarse hash), water, leaves, glass, fog, lamps and torches scattered, so
 * every rule and every border is crossed. A pure function of the place. */
static inline Block3Cell tl_random_cell(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z)
{
    const Sint32 ground = y_min + (Sint32)height / 2 + (Sint32)(tl_hash(seed, x >> 2, 0, z >> 2) % 7u) - 3;
    const Uint32 u = tl_hash(seed, x, y, z) % 1000u;
    const bool cave = tl_hash(seed + 1u, x >> 2, y >> 2, z >> 2) % 5u == 0;
    if (y > ground) {
        if (u < 25) return K_LEAVES;
        if (u < 35) return K_GLASS;
        if (u < 45) return K_FOG;
        if (u < 50) return K_STONE;
        if (u < 52) return K_TORCH;
        if (y < ground + 3 && u < 120) return K_WATER;
        return K_AIR;
    }
    if (cave) {
        if (u < 8) return K_TORCH;
        if (u < 14) return K_GLOW;
        if (u < 60) return K_WATER;
        if (u < 90) return K_FOG;
        return K_AIR;
    }
    if (u < 6) return K_LAMP;
    if (u < 30) return K_DIRT;
    return K_STONE;
}

/* A grid, its light and its work, on the heap. */
typedef struct TestLight {
    Block3Grid     *g;
    BlockLight3    *L;
    void           *scratch;
    BlockLight3Work work;
    Jobs            jobs;
    Uint64          seed;
} TestLight;

/* Makes a grid of 'columns' slots and 'sections' sections, its light with
 * 'pages' pages and queues of 'queue', and a work with 'workers' threads
 * (-1: no Jobs at all; 0: a Jobs that runs each job at once). */
static inline bool tl_make(TestLight *t, Sint32 y_min, Uint32 sections, Uint32 columns, Uint32 pages, Uint32 queue, int workers)
{
    SDL_zerop(t);
    const Block3Config gc = block3_config(y_min, sections, columns, columns * sections * 10u + 64u);
    t->g = SDL_malloc(block3_bytes(&gc));
    if (t->g == NULL || !block3_init(t->g, block3_bytes(&gc), &gc)) return false;
    const BlockLight3Config lc = blocklight3_config(t->g, K_COUNT, pages, queue);
    t->L = SDL_malloc(blocklight3_bytes(&lc));
    if (t->L == NULL || !blocklight3_init(t->L, blocklight3_bytes(&lc), &lc, TL_KINDS)) return false;
    if (workers >= 0 && !jobs_init(&t->jobs, workers, "tl_light")) return false;
    const size_t bytes = BLOCKLIGHT3_SCRATCH_BYTES(sections) * (BLOCKLIGHT3_JOBS + 1u);
    t->scratch = SDL_malloc(bytes);
    return t->scratch != NULL && blocklight3_work_init(&t->work, workers >= 0 ? &t->jobs : NULL, t->scratch, bytes, sections);
}

static inline void tl_free(TestLight *t)
{
    if (t->g != NULL) blocklight3_work_finish(&t->work, t->g);
    jobs_shutdown(&t->jobs);
    SDL_free(t->scratch);
    SDL_free(t->L);
    SDL_free(t->g);
    SDL_zerop(t);
}

static Block3Draft g_tl_draft;   /* 512 KB: static, never on the stack */

/* What cell (x, y, z) of a world is; a pure function of its place. */
typedef Block3Cell (*TlWorldFn)(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z);

/* Loads column (cx, cz) of world 'fn' into the grid and tells the light. */
static inline bool tl_load(TestLight *t, TlWorldFn fn, Sint32 cx, Sint32 cz)
{
    const Uint32 height = t->g->cfg.sections * 16u;
    block3_draft_begin(&g_tl_draft, &t->g->cfg, cx, cz);
    for (Uint32 Y = 0; Y < height; Y++) {
        const Sint32 y = t->g->cfg.y_min + (Sint32)Y;
        for (Uint32 z = 0; z < 16; z++) {
            for (Uint32 x = 0; x < 16; x++) block3_draft_set(&g_tl_draft, x, y, z, fn(t->seed, t->g->cfg.y_min, height, cx * 16 + (Sint32)x, y, cz * 16 + (Sint32)z));
        }
    }
    if (block3_column_load_draft(t->g, &g_tl_draft, false) != BLOCK3_LOADED) return false;
    blocklight3_column_loaded(t->L, &t->work, t->g, cx, cz);
    return true;
}

static inline void tl_unload(TestLight *t, Sint32 cx, Sint32 cz)
{
    blocklight3_column_unloading(t->L, &t->work, t->g, cx, cz);
    block3_column_unload(t->g, cx, cz);
}

/* ---- The reference ------------------------------------------------------------------- */

/* The light of every cell of the box of columns cx0..cx1, cz0..cz1 that the
 * grid has loaded, by the rule alone: each sweep sets every cell from its
 * neighbours, until a sweep changes nothing. out: a byte a cell, laid out
 * [((cz - cz0) * 16 + z) * W + (cx - cx0) * 16 + x] for each height Y, then
 * by Y: out[(Y * D + zz) * W + xx]. Columns not loaded hold 0 and give none. */
static inline void tl_reference(const Block3Grid *g, Sint32 cx0, Sint32 cz0, Sint32 cx1, Sint32 cz1, Uint8 *out)
{
    const Uint32 W = (Uint32)(cx1 - cx0 + 1) * 16u, D = (Uint32)(cz1 - cz0 + 1) * 16u, H = g->cfg.sections * 16u;
    const size_t N = (size_t)W * D * H;
    Uint8 *info_cost = SDL_malloc(N), *emit = SDL_malloc(N), *beam = SDL_malloc(N), *present = SDL_malloc(N);
    /* The cells in one copy (x fastest, then z, then y: the layout above). */
    Block3Cell *cells = SDL_malloc(N * sizeof(Block3Cell));
    (void)block3_copy_out(g, (Block3Pos){ cx0 * 16, g->cfg.y_min, cz0 * 16 },
                          (Block3Pos){ cx0 * 16 + (Sint32)W - 1, g->cfg.y_min + (Sint32)H - 1, cz0 * 16 + (Sint32)D - 1 }, cells, N);
    bool loaded[16 * 16];   /* which columns of the box are loaded (at most 16 x 16) */
    for (Uint32 c = 0; c < (W / 16u) * (D / 16u) && c < 256u; c++) loaded[c] = block3_find(g, cx0 + (Sint32)(c % (W / 16u)), cz0 + (Sint32)(c / (W / 16u))) >= 0;
    for (size_t i = 0; i < N; i++) {
        const Uint32 xx = (Uint32)(i % W), zz = (Uint32)((i / W) % D);
        present[i] = loaded[(zz / 16u) * (W / 16u) + xx / 16u];
        const Block3Kind *k = block3_kind(TL_KINDS, K_COUNT, cells[i]);
        const bool opaque = k->sight == BLOCK3_SIGHT_OPAQUE || k->dims >= 15;
        info_cost[i] = (Uint8)(opaque ? 16u : 1u + k->dims);
        emit[i] = (Uint8)k->light;
        beam[i] = !opaque && k->dims == 0;
        out[i] = 0;
    }
    SDL_free(cells);
    const int dx[6] = { -1, 1, 0, 0, 0, 0 }, dy[6] = { 0, 0, -1, 1, 0, 0 }, dz[6] = { 0, 0, 0, 0, -1, 1 };
    for (Uint32 sweep = 0, changed = 1; changed; sweep++) {
        changed = 0;
        const bool back = (sweep & 1u) != 0;   /* every other sweep runs backwards along x and z: light crosses faster */
        for (Uint32 Y = H; Y-- > 0;) {   /* top down: the sky falls in one sweep */
            for (Uint32 z0 = 0; z0 < D; z0++) {
                for (Uint32 x0 = 0; x0 < W; x0++) {
                    const Uint32 zz = back ? D - 1u - z0 : z0, xx = back ? W - 1u - x0 : x0;
                    const size_t i = ((size_t)Y * D + zz) * W + xx;
                    if (!present[i]) continue;
                    Uint32 sky = 0, blk = emit[i];
                    if (info_cost[i] < 16) {
                        const Uint32 cost = info_cost[i];
                        const Uint32 above = Y + 1 == H ? 15u : (out[i + (size_t)W * D] >> 4);
                        if (beam[i] && above == 15) sky = 15;
                        if (Y + 1 == H && 15 > cost) sky = SDL_max(sky, 15u - cost);
                        for (int d = 0; d < 6; d++) {
                            const Sint64 nx = (Sint64)xx + dx[d], ny = (Sint64)Y + dy[d], nz = (Sint64)zz + dz[d];
                            if (nx < 0 || nz < 0 || ny < 0 || nx >= W || nz >= D || ny >= H) continue;
                            const size_t n = ((size_t)ny * D + (size_t)nz) * W + (size_t)nx;
                            if (!present[n]) continue;
                            const Uint32 ns = out[n] >> 4, nb = out[n] & 15u;
                            if (ns > cost) sky = SDL_max(sky, ns - cost);
                            if (nb > cost) blk = SDL_max(blk, nb - cost);
                        }
                    }
                    const Uint8 b = BLOCKLIGHT3_BYTE(sky, blk);
                    if (b != out[i]) {
                        out[i] = b;
                        changed = 1;
                    }
                }
            }
        }
    }
    SDL_free(info_cost);
    SDL_free(emit);
    SDL_free(beam);
    SDL_free(present);
}

/* How many cells of the loaded columns in the box differ between the light
 * and the reference (the first few printed). */
static inline Uint32 tl_compare(const TestLight *t, Sint32 cx0, Sint32 cz0, Sint32 cx1, Sint32 cz1, const char *what)
{
    const Block3Grid *g = t->g;
    const Uint32 W = (Uint32)(cx1 - cx0 + 1) * 16u, D = (Uint32)(cz1 - cz0 + 1) * 16u, H = g->cfg.sections * 16u;
    Uint8 *ref = SDL_malloc((size_t)W * D * H);
    tl_reference(g, cx0, cz0, cx1, cz1, ref);
    Uint32 bad = 0;
    for (Sint32 cz = cz0; cz <= cz1; cz++) {
        for (Sint32 cx = cx0; cx <= cx1; cx++) {
            const Sint32 slot = block3_find(g, cx, cz);
            if (slot < 0) continue;
            const bool lit = bl3_ccolumns(t->L)[slot].state == BLOCKLIGHT3_LIT;
            for (Uint32 idx = 0; idx < H * 256u; idx++) {
                const Uint32 xx = (Uint32)(cx - cx0) * 16u + (idx & 15u), zz = (Uint32)(cz - cz0) * 16u + ((idx >> 4) & 15u), Y = idx >> 8;
                const Uint8 have = lit ? bl3_get(t->L, (Uint32)slot, idx) : 0, want = ref[((size_t)Y * D + zz) * W + xx];
                if (have == want) continue;
                if (bad++ < 4) {
                    const Sint32 x = cx * 16 + (Sint32)(idx & 15u), y = g->cfg.y_min + (Sint32)Y, z = cz * 16 + (Sint32)((idx >> 4) & 15u);
                    fprintf(stderr, "  %s: cell (%d %d %d) kind %u has sky %u block %u, the rule gives %u %u\n", what, (int)x, (int)y,
                            (int)z, (unsigned)block3_kind_of(block3_get(g, x, y, z)), (unsigned)(have >> 4), (unsigned)(have & 15u),
                            (unsigned)(want >> 4), (unsigned)(want & 15u));
                }
            }
        }
    }
    SDL_free(ref);
    return bad;
}
