/* =============================================================================
 * tests/test_neighbours.c: the prefix sum and the neighbour grid, against
 * known answers, with no GPU
 *
 * core/prefix_sum.h: small sums by hand, and the wrap at 2^32.
 * core/neighbours.h: which grids it takes; the cell of a point (on a cell's
 * edge, outside the box, far away and negative in a hashed grid); the hash
 * spreads a block of cells over a table about as evenly as chance; the
 * counting sort is a sort (every particle once, in its slot, stable); and
 * every particle's neighbours through the grid are exactly those found by
 * testing EVERY PAIR, uniform and hashed (a table small enough for many
 * collisions), for points inside, outside and on the edges, at several radii.
 * render/gpu_scan.h without a GPU: the levels of the plan for lengths that
 * reach one, two and three levels; a C copy of engine_scan.comp, fed the
 * dispatches and uniforms the GPU gets, against prefix_sum_exclusive (its
 * constants read from the shader's text).
 * render/gpu_neighbours.h without a GPU: the uniforms the GLSL reads, the
 * groups of each step, the shaders' constants and the hash's in the GLSL,
 * and every call refusing wrong input before recording. The real GPU against
 * the CPU is the NEIGHBOURS lab's check, run where there is a GPU
 * (labs/game/lab_neighbours.c).
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* INFINITY, NAN */
#include <SDL3/SDL.h>
#include "core/neighbours.h"
#include "core/prefix_sum.h"
#include "render/gpu_neighbours.h"
#include "render/gpu_scan.h"

/* A repeatable "random" float in 0..1 (a 64-bit LCG; the tests need no better). */
static float rand01(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (float)((double)(*state >> 11) / (double)(1ull << 53));
}

/* Sums by hand, nothing, and the wrap of unsigned sums. */
static void test_prefix_sum(void)
{
    const Uint32 in[5] = { 3, 0, 2, 7, 1 };
    Uint32 out[6];
    CHECK(prefix_sum_exclusive(in, out, 5) == 13);
    CHECK(out[0] == 0 && out[1] == 3 && out[2] == 3 && out[3] == 5 && out[4] == 12 && out[5] == 13);
    CHECK(prefix_sum_exclusive(in, out, 0) == 0 && out[0] == 0);
    const Uint32 big[2] = { 0xfffffff0u, 0x20u };
    CHECK(prefix_sum_exclusive(big, out, 2) == 0x10u && out[1] == 0xfffffff0u);   /* modulo 2^32, as the GPU */
}

/* Which grids are taken, and their slots. */
static void test_grid_ok(void)
{
    NeighbourGrid g = { .cell = 0.5f, .dims = { 4, 5, 6 } };
    CHECK(neighbour_grid_ok(&g) && neighbour_grid_slots(&g) == 120);
    CHECK(neighbour_grid_inverse(&g) == 2.0f);
    CHECK(!neighbour_grid_ok(NULL));
    g.dims[1] = 0;
    CHECK(!neighbour_grid_ok(&g) && neighbour_grid_slots(&g) == 0);
    g.dims[1] = NEIGHBOUR_MAX_SIDE + 1;
    CHECK(!neighbour_grid_ok(&g));
    g.dims[0] = g.dims[1] = g.dims[2] = 256;   /* 2^24 cells: the most */
    CHECK(neighbour_grid_ok(&g) && neighbour_grid_slots(&g) == NEIGHBOUR_MAX_SLOTS);
    g.dims[2] = 257;
    CHECK(!neighbour_grid_ok(&g));
    g.dims[2] = 6;
    const float bad_cells[4] = { 0.0f, -1.0f, INFINITY, NAN };
    for (int i = 0; i < 4; i++) {
        NeighbourGrid b = g;
        b.cell = bad_cells[i];
        CHECK(!neighbour_grid_ok(&b));
    }
    NeighbourGrid tiny = g;
    tiny.cell = 1e-40f;   /* a denormal: its inverse is infinite */
    CHECK(!neighbour_grid_ok(&tiny));
    NeighbourGrid far = g;
    far.origin[1] = NAN;
    CHECK(!neighbour_grid_ok(&far));
    NeighbourGrid h = { .cell = 1.0f, .hash_bits = 10 };   /* dims unused */
    CHECK(neighbour_grid_ok(&h) && neighbour_grid_slots(&h) == 1024);
    h.hash_bits = NEIGHBOUR_MAX_HASH_BITS + 1;
    CHECK(!neighbour_grid_ok(&h));
}

/* The cell of a point: on an edge, outside the box (clamped), far and negative (hashed). */
static void test_cells(void)
{
    const NeighbourGrid g = { .origin = { -1.0f, 0.0f, 2.0f }, .cell = 0.25f, .dims = { 8, 4, 2 } };
    Sint32 c[3];
    neighbour_cell_of(&g, (const float[3]){ -1.0f, 0.0f, 2.0f }, c);
    CHECK(c[0] == 0 && c[1] == 0 && c[2] == 0);
    neighbour_cell_of(&g, (const float[3]){ -0.5f, 0.2499f, 2.25f }, c);   /* on edges: the cell above; just under one */
    CHECK(c[0] == 2 && c[1] == 0 && c[2] == 1);
    neighbour_cell_of(&g, (const float[3]){ -50.0f, 7.0f, 2.3f }, c);     /* outside: into the edge cells */
    CHECK(c[0] == 0 && c[1] == 3 && c[2] == 1);
    CHECK(neighbour_slot(&g, c) == 0u + 8u * (3u + 4u * 1u));
    const Sint32 out_low[3] = { -1, 0, 0 }, out_high[3] = { 0, 4, 0 }, in[3] = { 7, 3, 1 };
    CHECK(!neighbour_cell_inside(&g, out_low) && !neighbour_cell_inside(&g, out_high) && neighbour_cell_inside(&g, in));
    CHECK(neighbour_slot(&g, in) == 63);

    const NeighbourGrid h = { .cell = 2.0f, .hash_bits = 6 };
    neighbour_cell_of(&h, (const float[3]){ -0.1f, -4.0f, 5.9f }, c);
    CHECK(c[0] == -1 && c[1] == -2 && c[2] == 2);
    CHECK(neighbour_cell_inside(&h, c) && neighbour_slot(&h, c) == (neighbour_hash(-1, -2, 2) & 63u));
    neighbour_cell_of(&h, (const float[3]){ 1e30f, -1e30f, 0.0f }, c);   /* held to +-2^30 */
    CHECK(c[0] == 1073741824 && c[1] == -1073741824 && c[2] == 0);
    CHECK(neighbour_hash(1, 0, 0) != neighbour_hash(0, 1, 0) && neighbour_hash(0, 1, 0) != neighbour_hash(0, 0, 1));
    CHECK(neighbour_hash(-1, 0, 0) != neighbour_hash(1, 0, 0));
}

/* 32 x 32 x 32 cells side by side into 2^15 slots (an average of one a slot):
 * as even as throwing them at random. By chance a share e^-1 = 0.368 of the
 * slots stays empty, and the fullest holds about 8. */
static void test_hash_spread(void)
{
    enum { SIDE = 32, BITS = 15, SLOTS = 1 << BITS };
    static Uint32 load[SLOTS];
    SDL_memset(load, 0, sizeof load);
    for (Sint32 z = 0; z < SIDE; z++) {
        for (Sint32 y = 0; y < SIDE; y++) {
            for (Sint32 x = 0; x < SIDE; x++) load[neighbour_hash(x - 7, y - 20, z + 3) & (SLOTS - 1)]++;
        }
    }
    Uint32 empty = 0, most = 0;
    for (Uint32 s = 0; s < SLOTS; s++) {
        empty += load[s] == 0 ? 1u : 0u;
        most = SDL_max(most, load[s]);
    }
    const double share = (double)empty / (double)SLOTS;
    CHECK(share > 0.35 && share < 0.39);
    CHECK(most <= 10);
}

/* Particles for the sort tests: 'n' vec4s in the box -0.1 .. 1.1 (some
 * outside 0..1), every 5th on a cell's edge exactly (a multiple of 'edge'),
 * every 7th crowded round (0.5, 0.5, 0.5). */
static void make_particles(float *pos, Uint32 n, float edge, Uint64 seed)
{
    for (Uint32 i = 0; i < n; i++) {
        for (int a = 0; a < 3; a++) {
            float v = rand01(&seed) * 1.2f - 0.1f;
            if (i % 5 == 0) v = SDL_floorf(v / edge) * edge;
            if (i % 7 == 0) v = 0.5f + (v - 0.5f) * 0.05f;
            pos[4 * i + a] = v;
        }
        pos[4 * i + 3] = (float)i;
    }
}

/* The particles within r of particle p by testing every one (the definition). */
static Uint32 brute(const float *pos, Uint32 n, const float *p, float r, Uint32 *out)
{
    Uint32 found = 0;
    for (Uint32 j = 0; j < n; j++) {
        const float dx = pos[4 * j] - p[0], dy = pos[4 * j + 1] - p[1], dz = pos[4 * j + 2] - p[2];
        if ((dx * dx + dy * dy) + dz * dz < r * r) out[found++] = j;
    }
    return found;
}

/* Ascending Uint32s, for SDL_qsort. */
static int by_value(const void *a, const void *b)
{
    const Uint32 x = *(const Uint32 *)a, y = *(const Uint32 *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

enum { N = 3000, MAX_FOUND = N };

/* Grid 'g' over N particles: the sort is a sort, and every particle's
 * neighbours at each radius are every pair's. */
static void check_grid(const NeighbourGrid *g, Uint64 seed)
{
    static float pos[4 * N];
    static Uint32 count[1 << 12], start[(1 << 12) + 1], order[N], slot[N], a[MAX_FOUND], b[MAX_FOUND];
    REQUIRE(neighbour_grid_slots(g) <= (1u << 12));
    make_particles(pos, N, g->cell, seed);
    const NeighbourSort s = { count, start, order, slot };
    REQUIRE(neighbour_sort_cpu(g, pos, 4, N, &s));
    const Uint32 slots = neighbour_grid_slots(g);
    CHECK(start[0] == 0 && start[slots] == N);
    bool sorted = true, stable = true;
    for (Uint32 k = 0; k < slots; k++) {
        sorted = sorted && start[k] + count[k] == start[k + 1];
        for (Uint32 e = start[k]; e < start[k + 1]; e++) {
            sorted = sorted && slot[order[e]] == k;
            stable = stable && (e == start[k] || order[e - 1] < order[e]);
        }
    }
    CHECK(sorted && stable);
    const float radii[3] = { neighbour_grid_reach(g), g->cell * 0.6f, g->cell * 0.05f };
    Uint32 wrong = 0, pairs = 0;
    for (int r = 0; r < 3; r++) {
        for (Uint32 i = 0; i < N; i++) {
            const Uint32 fa = neighbour_find_cpu(g, &s, pos, 4, &pos[4 * i], radii[r], a, MAX_FOUND);
            const Uint32 fb = brute(pos, N, &pos[4 * i], radii[r], b);
            pairs += fb;
            SDL_qsort(a, fa, sizeof(Uint32), by_value);
            wrong += fa != fb || SDL_memcmp(a, b, fa * sizeof(Uint32)) != 0 ? 1u : 0u;
        }
    }
    CHECK(wrong == 0);
    CHECK(pairs > 3u * N);   /* more than each particle finding itself */
    CHECK(neighbour_find_cpu(g, &s, pos, 4, pos, g->cell * 1.01f, a, MAX_FOUND) == 0);   /* past the cell: refused */
    CHECK(neighbour_find_cpu(g, &s, pos, 4, pos, g->cell, a, MAX_FOUND) == 0);           /* the cell itself: past the reach */
}

/* A uniform grid (some particles outside it), a hashed one with room, and a
 * hashed one of 16 slots for some 1700 occupied cells (collisions everywhere). */
static void test_sort_and_find(void)
{
    const NeighbourGrid uniform = { .cell = 0.08f, .dims = { 13, 12, 13 } };
    check_grid(&uniform, 1);
    const NeighbourGrid offset = { .origin = { 0.2f, -0.05f, 0.1f }, .cell = 0.1f, .dims = { 7, 9, 3 } };
    check_grid(&offset, 2);
    const NeighbourGrid hashed = { .origin = { 0.01f, 0.02f, 0.03f }, .cell = 0.08f, .hash_bits = 12 };
    check_grid(&hashed, 3);
    const NeighbourGrid crowded = { .cell = 0.1f, .hash_bits = 4 };
    check_grid(&crowded, 4);
    const NeighbourGrid small = { .cell = 0.5f, .dims = { 4, 4, 4 } };
    static float pos[8 * 4];
    static Uint32 count[64], start[65], order[4], slot[4];
    const NeighbourSort s = { count, start, order, slot };
    CHECK(neighbour_sort_cpu(&small, pos, 8, 4, &s));   /* a stride of 8: Depth3Points */
    CHECK(!neighbour_sort_cpu(&small, pos, 2, 4, &s));  /* a stride too short for x, y, z */
    const NeighbourSort missing = { count, start, NULL, slot };
    CHECK(!neighbour_sort_cpu(&small, pos, 4, 4, &missing));
}

/* THE REACH (core/neighbours.h): two points a hair closer than the cell can
 * land two cells apart, so a search's radius stops a little short of it.
 * The pair that showed it, then a million pairs just inside the reach at
 * the far end of the largest uniform grid and as far out as a hashed grid's
 * guarantee goes: none two cells apart. */
static void test_reach(void)
{
    const NeighbourGrid g = { .cell = 0.013f, .dims = { 20, 1, 1 } };
    const float p[3] = { 0.208000004f, 0.0f, 0.0f }, q[3] = { 0.221000001f, 0.0f, 0.0f };
    Sint32 cp[3], cq[3];
    neighbour_cell_of(&g, p, cp);
    neighbour_cell_of(&g, q, cq);
    const float d = q[0] - p[0];
    CHECK(cp[0] == 15 && cq[0] == 17 && d * d < g.cell * g.cell);   /* closer than the cell, two cells apart */
    const float reach = neighbour_grid_reach(&g);
    CHECK(reach < d && reach > g.cell * 0.9999f);   /* the reach leaves that pair out */
    float pos[8] = { p[0], p[1], p[2], 0.0f, q[0], q[1], q[2], 0.0f };
    Uint32 count[20], start[21], order[2], slot[2], found[2];
    const NeighbourSort s = { count, start, order, slot };
    REQUIRE(neighbour_sort_cpu(&g, pos, 4, 2, &s));
    CHECK(neighbour_find_cpu(&g, &s, pos, 4, p, g.cell, found, 2) == 0);   /* the cell itself is refused */
    CHECK(neighbour_find_cpu(&g, &s, pos, 4, p, reach, found, 2) == 1);    /* only itself, as every pair finds */
    const NeighbourGrid four = { .cell = 0.5f, .dims = { 4, 5, 6 } };
    CHECK(neighbour_grid_reach(&four) == (float)(0.5 * (1.0 - 8.0 / 2097152.0)));
    const NeighbourGrid hashed = { .cell = 2.0f, .hash_bits = 10 };
    CHECK(neighbour_grid_reach(&hashed) == (float)(2.0 * (1.0 - (NEIGHBOUR_HASH_REACH + 2.0) / 2097152.0)));
    const NeighbourGrid bad = { .cell = 0.0f, .dims = { 1, 1, 1 } };
    CHECK(neighbour_grid_reach(&bad) == 0.0f);

    const NeighbourGrid wide = { .origin = { -3.0f, 0.0f, 0.0f }, .cell = 0.37f, .dims = { NEIGHBOUR_MAX_SIDE, 1, 1 } };
    const NeighbourGrid far = { .origin = { 5.0f, 0.0f, 0.0f }, .cell = 0.37f, .hash_bits = 20 };
    const NeighbourGrid *grids[2] = { &wide, &far };
    Uint64 seed = 77;
    Uint32 apart = 0;
    for (int k = 0; k < 2; k++) {
        const NeighbourGrid *G = grids[k];
        const float r = neighbour_grid_reach(G);
        const double span = G->hash_bits > 0 ? NEIGHBOUR_HASH_REACH : (double)NEIGHBOUR_MAX_SIDE;
        for (int i = 0; i < 200000; i++) {
            /* a just past a cell's edge (where rounding can move it on), then
             * the farthest b above it that the distance test still takes */
            const double u = SDL_floor((rand01(&seed) * 2.0 - (G->hash_bits > 0 ? 1.0 : 0.0)) * span) +
                             rand01(&seed) * 1e-4;
            const float a[3] = { (float)(G->origin[0] + u * G->cell), 0.0f, 0.0f };
            float b[3] = { a[0] + r, 0.0f, 0.0f };
            for (int step = 0; step < 64 && !((b[0] - a[0]) * (b[0] - a[0]) < r * r); step++) b[0] = nextafterf(b[0], -INFINITY);
            const float gap = b[0] - a[0];
            if (!(gap * gap < r * r)) continue;
            Sint32 ca[3], cb[3];
            neighbour_cell_of(G, a, ca);
            neighbour_cell_of(G, b, cb);
            apart += cb[0] - ca[0] > 1 || ca[0] - cb[0] > 1 ? 1u : 0u;
        }
    }
    CHECK(apart == 0);
}

/* The levels of a scan: one block, two levels, three. */
static void test_scan_plan(void)
{
    GpuScanPlan p;
    CHECK(gpu_scan_plan(0, &p) && p.levels == 1 && p.size[0] == 1 && p.scratch == 1);
    CHECK(gpu_scan_plan(1023, &p) && p.levels == 1 && p.size[0] == 1024);
    CHECK(gpu_scan_plan(1024, &p) && p.levels == 2 && p.size[1] == 2 && p.offset[1] == 0 && p.scratch == 2);
    CHECK(gpu_scan_plan(1u << 20, &p) && p.levels == 3 && p.size[1] == 1025 && p.size[2] == 2 && p.offset[2] == 1025);
    CHECK(gpu_scan_plan(GPU_SCAN_MAX_COUNT, &p) && p.levels == 3 && p.size[2] <= GPU_SCAN_BLOCK);
    CHECK(!gpu_scan_plan(GPU_SCAN_MAX_COUNT + 1, &p) && p.levels == 0);
    GpuScanPass passes[GPU_SCAN_MAX_PASSES];
    CHECK(gpu_scan_passes(1000, passes) == 1 && passes[0].uniforms.job[0] == GPU_SCAN_SCAN &&
          passes[0].uniforms.where[2] == GPU_SCAN_FLAG_ARRAY);
    CHECK(gpu_scan_passes(5000, passes) == 3);
    CHECK(passes[0].uniforms.job[0] == GPU_SCAN_REDUCE && passes[0].uniforms.where[2] == GPU_SCAN_FLAG_ARRAY);
    CHECK(passes[1].uniforms.job[0] == GPU_SCAN_SCAN && passes[1].uniforms.where[2] == 0);   /* the top: from 0 */
    CHECK(passes[2].uniforms.where[2] == (GPU_SCAN_FLAG_ARRAY | GPU_SCAN_FLAG_ABOVE) && passes[2].groups_x == 5);
    CHECK(gpu_scan_passes(GPU_SCAN_MAX_COUNT, passes) == 5 && passes[0].groups_x == GPU_COMPUTE_ROW_GROUPS &&
          passes[0].groups_y == 3);   /* 65537 blocks in rows */
    CHECK(gpu_scan_passes(GPU_SCAN_MAX_COUNT + 1, passes) == 0);
}

/* ---- A C copy of engine_scan.comp -------------------------------------------------
 * Run group by group in the shader's own steps (the tile read side by side,
 * four neighbouring numbers a thread, Hillis and Steele across the 256
 * sums, the reduce's halving tree), on the dispatches gpu_scan_passes lists:
 * what would go wrong on the GPU in the levels, the offsets, the flags or
 * the rows goes wrong here. Only the shader's constants are tied to its text
 * (test_shader_text); its steps are copied by hand and must be kept in step
 * with it by hand. The real GPU's scan is the NEIGHBOURS lab's check. */
typedef struct EmuBuffers {
    const Uint32 *src;
    Uint32       *dst, *scratch;
} EmuBuffers;

static Uint32 emu_load(const GpuScanUniforms *u, const EmuBuffers *b, Uint32 i)
{
    if (i >= u->job[1]) return 0;
    if ((u->where[2] & GPU_SCAN_FLAG_ARRAY) != 0) return i < u->job[3] ? b->src[i] : 0u;
    return b->scratch[u->where[0] + i];
}

static void emu_store(const GpuScanUniforms *u, const EmuBuffers *b, Uint32 i, Uint32 v)
{
    if (i >= u->job[1]) return;
    if ((u->where[2] & GPU_SCAN_FLAG_ARRAY) != 0) {
        b->dst[i] = v;
    } else {
        b->scratch[u->where[0] + i] = v;
    }
}

/* One group, number 'block', of one pass. */
static void emu_group(const GpuScanUniforms *u, const EmuBuffers *b, Uint32 block)
{
    enum { T = GPU_SCAN_THREADS, P = GPU_SCAN_PER_THREAD };
    static Uint32 tile[GPU_SCAN_BLOCK], sums[T], next[T];
    const Uint32 base = block * GPU_SCAN_BLOCK;
    if (base >= u->job[1]) return;
    if (u->job[0] == GPU_SCAN_REDUCE) {
        for (Uint32 me = 0; me < T; me++) {
            sums[me] = emu_load(u, b, base + me) + emu_load(u, b, base + me + T) + emu_load(u, b, base + me + 2 * T) +
                       emu_load(u, b, base + me + 3 * T);
        }
        for (Uint32 width = T / 2; width > 0; width >>= 1) {
            for (Uint32 me = 0; me < width; me++) sums[me] += sums[me + width];
        }
        b->scratch[u->where[1] + block] = sums[0];
        return;
    }
    for (Uint32 k = 0; k < P; k++) {
        for (Uint32 me = 0; me < T; me++) tile[k * T + me] = emu_load(u, b, base + k * T + me);
    }
    for (Uint32 me = 0; me < T; me++) {
        sums[me] = 0;
        for (Uint32 k = 0; k < P; k++) sums[me] += tile[me * P + k];
    }
    Uint32 own[T];
    SDL_memcpy(own, sums, sizeof own);
    for (Uint32 gap = 1; gap < T; gap <<= 1) {   /* every thread reads, then every thread writes */
        for (Uint32 me = 0; me < T; me++) next[me] = sums[me] + (me >= gap ? sums[me - gap] : 0u);
        SDL_memcpy(sums, next, sizeof next);
    }
    for (Uint32 me = 0; me < T; me++) {
        Uint32 run = sums[me] - own[me];
        if ((u->where[2] & GPU_SCAN_FLAG_ABOVE) != 0) run += b->scratch[u->where[1] + block];
        Uint32 mine[P];
        for (Uint32 k = 0; k < P; k++) mine[k] = tile[me * P + k];
        for (Uint32 k = 0; k < P; k++) {
            tile[me * P + k] = run;
            run += mine[k];
        }
    }
    for (Uint32 k = 0; k < P; k++) {
        for (Uint32 me = 0; me < T; me++) emu_store(u, b, base + k * T + me, tile[k * T + me]);
    }
}

/* The whole scan of n numbers through the copy; true if it equals the CPU's. */
static bool emu_scan(const Uint32 *in, Uint32 n, Uint32 *out, Uint32 *want, Uint32 *scratch)
{
    GpuScanPass passes[GPU_SCAN_MAX_PASSES];
    const Uint32 count = gpu_scan_passes(n, passes);
    const EmuBuffers b = { in, out, scratch };
    for (Uint32 p = 0; p < count; p++) {
        for (Uint32 y = 0; y < passes[p].groups_y; y++) {
            for (Uint32 x = 0; x < passes[p].groups_x; x++) emu_group(&passes[p].uniforms, &b, x + y * passes[p].uniforms.job[2]);
        }
    }
    (void)prefix_sum_exclusive(in, want, n);
    return count > 0 && SDL_memcmp(out, want, ((size_t)n + 1) * sizeof(Uint32)) == 0;
}

static void test_scan_copy(void)
{
    enum { MOST = 3000000 };   /* three levels */
    Uint32 *in = SDL_malloc(sizeof(Uint32) * MOST), *out = SDL_malloc(sizeof(Uint32) * (MOST + 1));
    Uint32 *want = SDL_malloc(sizeof(Uint32) * (MOST + 1)), *scratch = SDL_malloc(sizeof(Uint32) * 8192);
    REQUIRE(in != NULL && out != NULL && want != NULL && scratch != NULL);
    Uint64 seed = 9;
    for (Uint32 i = 0; i < MOST; i++) {
        const float r = rand01(&seed);
        in[i] = r < 0.001f ? 0xfffff000u : (Uint32)(r * 9.0f);   /* now and then huge: the sums wrap */
    }
    static const Uint32 sizes[] = { 0, 1, 255, 1023, 1024, 1025, 4097, 100000, (1u << 20) - 1, 1u << 20, (1u << 20) + 5, MOST };
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        SDL_memset(out, 0xab, sizeof(Uint32) * (sizes[i] + 1));
        CHECK(emu_scan(in, sizes[i], out, want, scratch));
    }
    SDL_free(in);
    SDL_free(out);
    SDL_free(want);
    SDL_free(scratch);
}

/* The shaders' text holds the numbers the C side uses. */
static void test_shader_text(void)
{
    char *scan = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_scan.comp", NULL);
    char *build = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_neighbours.comp", NULL);
    char *list = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_neighbours_list.comp", NULL);
    char *glsl = SDL_LoadFile(PERDIA_SOURCE_DIR "/assets/shaders/engine_neighbours.glsl", NULL);
    CHECK(scan != NULL && build != NULL && list != NULL && glsl != NULL);
    if (scan != NULL && build != NULL && list != NULL && glsl != NULL) {
        char want[96];
        SDL_snprintf(want, sizeof want, "const uint THREADS = %uu;", (unsigned)GPU_SCAN_THREADS);
        CHECK(SDL_strstr(scan, want) != NULL);
        SDL_snprintf(want, sizeof want, "const uint PER_THREAD = %uu;", (unsigned)GPU_SCAN_PER_THREAD);
        CHECK(SDL_strstr(scan, want) != NULL);
        SDL_snprintf(want, sizeof want, "const uint BLOCK = %uu;", (unsigned)GPU_SCAN_BLOCK);
        CHECK(SDL_strstr(scan, want) != NULL);
        SDL_snprintf(want, sizeof want, "const uint FLAG_ARRAY = %uu;", (unsigned)GPU_SCAN_FLAG_ARRAY);
        CHECK(SDL_strstr(scan, want) != NULL);
        SDL_snprintf(want, sizeof want, "const uint FLAG_ABOVE = %uu;", (unsigned)GPU_SCAN_FLAG_ABOVE);
        CHECK(SDL_strstr(scan, want) != NULL);
        SDL_snprintf(want, sizeof want, "layout(local_size_x = %u) in;", (unsigned)GPU_SCAN_THREADS);
        CHECK(SDL_strstr(scan, want) != NULL);
        const char *job = SDL_strstr(scan, "uvec4 job;"), *where = SDL_strstr(scan, "uvec4 where;");
        CHECK(job != NULL && where != NULL && job < where && sizeof(GpuScanUniforms) == 32);
        SDL_snprintf(want, sizeof want, "layout(local_size_x = %u) in;", (unsigned)GPU_NEIGHBOURS_THREADS);
        CHECK(SDL_strstr(build, want) != NULL && SDL_strstr(list, want) != NULL);
        SDL_snprintf(want, sizeof want, "const uint THREADS = %uu;", (unsigned)GPU_NEIGHBOURS_THREADS);
        CHECK(SDL_strstr(build, want) != NULL && SDL_strstr(list, want) != NULL);
        const char *grid = SDL_strstr(build, "NeighbourGrid grid;"), *job2 = SDL_strstr(build, "uvec4 job;");
        const char *source = SDL_strstr(build, "uvec4 source;");
        CHECK(grid != NULL && job2 != NULL && source != NULL && grid < job2 && job2 < source);
        CHECK(sizeof(GpuNeighbourUniforms) == 48 && sizeof(GpuNeighboursBuildUniforms) == 80);
        const char *o = SDL_strstr(glsl, "vec4  origin;"), *d = SDL_strstr(glsl, "ivec4 dims;"), *in = SDL_strstr(glsl, "uvec4 info;");
        CHECK(o != NULL && d != NULL && in != NULL && o < d && d < in);
        CHECK(SDL_strstr(glsl, "const float NB_COORD_LIMIT = 1073741824.0;") != NULL && NEIGHBOUR_COORD_LIMIT == 1073741824.0f);
        /* The hash: the mix's steps and the order the coordinates go in, as core/neighbours.c. */
        const char *s1 = SDL_strstr(glsl, "h ^= h >> 16u;"), *f1 = SDL_strstr(glsl, "h *= 0x7feb352du;");
        const char *s2 = SDL_strstr(glsl, "h ^= h >> 15u;"), *f2 = SDL_strstr(glsl, "h *= 0x846ca68bu;");
        CHECK(s1 != NULL && f1 != NULL && s2 != NULL && f2 != NULL && s1 < f1 && f1 < s2 && s2 < f2);
        CHECK(SDL_strstr(glsl, "return nb_mix(uint(c.x) + nb_mix(uint(c.y) + nb_mix(uint(c.z))));") != NULL);
        CHECK(SDL_strstr(glsl, "precise vec3 f = floor((p - g.origin.xyz) * g.origin.w);") != NULL);
        CHECK(SDL_strstr(list, "precise float d2 = (d.x * d.x + d.y * d.y) + d.z * d.z;") != NULL);
    }
    SDL_free(scan);
    SDL_free(build);
    SDL_free(list);
    SDL_free(glsl);
}

/* The uniforms the GLSL reads and each build step's groups. */
static void test_gpu_uniforms(void)
{
    const NeighbourGrid g = { .origin = { 1.0f, 2.0f, 3.0f }, .cell = 0.5f, .dims = { 10, 20, 30 } };
    GpuNeighbourUniforms u;
    gpu_neighbours_uniforms(&g, 777, &u);
    CHECK(u.origin[0] == 1.0f && u.origin[2] == 3.0f && u.origin[3] == 2.0f);
    CHECK(u.dims[0] == 10 && u.dims[2] == 30 && u.dims[3] == 0 && u.info[0] == 6000 && u.info[1] == 5999 && u.info[2] == 777);
    const NeighbourGrid h = { .cell = 0.25f, .hash_bits = 20 };
    gpu_neighbours_uniforms(&h, 5, &u);
    CHECK(u.dims[3] == 1 && u.info[0] == 1u << 20 && u.info[1] == (1u << 20) - 1u && u.origin[3] == 4.0f);
    const NeighbourGrid bad = { .cell = 0.0f, .dims = { 1, 1, 1 } };
    gpu_neighbours_uniforms(&bad, 5, &u);
    CHECK(u.info[0] == 0 && u.origin[3] == 0.0f);
    GpuNeighboursBuildUniforms b;
    Uint32 gx, gy;
    gpu_neighbours_build_uniforms(&h, 3000000, GPU_NEIGHBOURS_CLEAR, 7, 2, &b, &gx, &gy);   /* over the slots */
    CHECK(b.job[0] == GPU_NEIGHBOURS_CLEAR && b.job[1] == 1u << 20 && gx == 4096 && gy == 1 && b.job[2] == gx);
    CHECK(b.source[0] == 7 && b.source[1] == 2 && b.grid.info[2] == 3000000);
    gpu_neighbours_build_uniforms(&h, 16u << 20, GPU_NEIGHBOURS_SCATTER, 0, 1, &b, &gx, &gy);   /* over the particles, in rows */
    CHECK(b.job[1] == 16u << 20 && gx == GPU_COMPUTE_ROW_GROUPS && gy == 2 && gx * gy * GPU_NEIGHBOURS_THREADS >= b.job[1]);
}

/* Every call refuses wrong input before it records anything; a command
 * buffer is "given" (a made-up address, never used) so the checks, not the
 * missing GPU, are what refuses. */
static void test_gpu_refusals(void)
{
    int fake[4];
    SDL_GPUCommandBuffer *cmd = (SDL_GPUCommandBuffer *)(void *)&fake[0];
    SDL_GPUBuffer *a = (SDL_GPUBuffer *)(void *)&fake[1], *b = (SDL_GPUBuffer *)(void *)&fake[2];
    GpuScan scan;
    SDL_zero(scan);
    CHECK(!gpu_scan_init(&scan, NULL, 100) && scan.shader.pipeline == NULL);
    CHECK(!gpu_scan_run(&scan, NULL, a, b, 10));   /* no GPU this frame */
    CHECK(!gpu_scan_run(&scan, cmd, a, b, 10));    /* not made */
    scan.shader.pipeline = (SDL_GPUComputePipeline *)(void *)&fake[3];   /* "made", for the checks after it */
    scan.capacity = 100;
    CHECK(!gpu_scan_run(&scan, cmd, a, a, 10));    /* one buffer as both */
    CHECK(!gpu_scan_run(&scan, cmd, NULL, b, 10));
    CHECK(!gpu_scan_run(&scan, cmd, a, b, 101));   /* past its capacity */
    GpuScanCheck sc;
    CHECK(!gpu_scan_check(&scan, NULL, 10, 1, &sc) && !sc.passed && gpu_scan_time(&scan, NULL, 10, 1) < 0.0);

    GpuNeighbours nb;
    SDL_zero(nb);
    CHECK(!gpu_neighbours_init(&nb, NULL, 100, 100));
    const NeighbourGrid g = { .cell = 1.0f, .dims = { 4, 4, 4 } };
    CHECK(!gpu_neighbours_supports(&nb, &g, 10));   /* not made */
    nb.build.pipeline = nb.list.pipeline = (SDL_GPUComputePipeline *)(void *)&fake[3];
    nb.max_particles = 100;
    nb.max_slots = 64;
    CHECK(gpu_neighbours_supports(&nb, &g, 100) && !gpu_neighbours_supports(&nb, &g, 101) && !gpu_neighbours_supports(&nb, &g, 0));
    const NeighbourGrid big = { .cell = 1.0f, .dims = { 4, 4, 5 } };   /* 80 slots */
    CHECK(!gpu_neighbours_supports(&nb, &big, 10));
    CHECK(!gpu_neighbours_build(&nb, NULL, &g, a, 0, 1, 10));
    CHECK(!gpu_neighbours_build(&nb, cmd, &g, NULL, 0, 1, 10));
    CHECK(!gpu_neighbours_build(&nb, cmd, &g, a, 0, 0, 10));     /* a stride of 0 */
    CHECK(!gpu_neighbours_build(&nb, cmd, &big, a, 0, 1, 10));
    CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 1.5f, a, b, 0));   /* a radius past the cell */
    CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 1.0f, a, b, 0));   /* the cell itself: past the reach */
    CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 0.5f, a, a, 0));   /* one buffer as counts and list */
    int own[5];
    nb.count = (SDL_GPUBuffer *)(void *)&own[0];
    nb.start = (SDL_GPUBuffer *)(void *)&own[1];
    nb.slot_rank = (SDL_GPUBuffer *)(void *)&own[2];
    nb.order = (SDL_GPUBuffer *)(void *)&own[3];
    nb.sorted = (SDL_GPUBuffer *)(void *)&own[4];
    SDL_GPUBuffer *const owned[5] = { nb.count, nb.start, nb.slot_rank, nb.order, nb.sorted };
    for (int i = 0; i < 5; i++) {   /* a grid's own buffer as the positions, the counts or the list */
        CHECK(!gpu_neighbours_build(&nb, cmd, &g, owned[i], 0, 1, 10));
        CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 0.5f, owned[i], b, 0));
        CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 0.5f, a, owned[i], 0));
    }
    CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 0.0f, a, b, 0));
    CHECK(!gpu_neighbours_search(&nb, cmd, &g, 10, 0.5f, NULL, b, 0));
    const GpuNeighboursTrial trial = { .grid = g, .particles = 10, .radius = 1.0f, .hi = { 1, 1, 1 } };
    GpuNeighboursCheck nc;
    GpuNeighboursTiming nt;
    CHECK(!gpu_neighbours_check(NULL, &trial, &nc) && !nc.passed);
    GpuNeighboursTrial huge = trial;   /* more than a check takes (its positions past one guaranteed binding) */
    huge.particles = GPU_NEIGHBOURS_CHECK_MOST + 1;
    huge.radius = 0.5f;
    int dev;
    CHECK(!gpu_neighbours_check((SDL_GPUDevice *)(void *)&dev, &huge, &nc) && !nc.passed);
    CHECK(!gpu_neighbours_time(NULL, &trial, 3, &nt) && nt.build_ms < 0.0 && nt.search_ms < 0.0);
}

int main(void)
{
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);   /* the refusals log; the test needs only its checks */
    printf("test_neighbours\n");
    test_prefix_sum();
    test_grid_ok();
    test_cells();
    test_hash_spread();
    test_sort_and_find();
    test_reach();
    test_scan_plan();
    test_scan_copy();
    test_shader_text();
    test_gpu_uniforms();
    test_gpu_refusals();
    return test_finish();
}
