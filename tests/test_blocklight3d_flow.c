/* =============================================================================
 * tests/test_blocklight3d_flow.c: the block light's queues, joins and jobs
 * (physics/blocklight3d.h) against a brute-force reference, headless
 *
 * Thousands of seeded worlds, each loaded column by column in a random order
 * with a few ticks of small, random budgets between, edited at random cells
 * (across section and column borders), with a column unloaded and loaded
 * again: once the light is idle, every cell equals the reference (the rule
 * swept over the whole region until nothing changes:
 * test_blocklight3d_world.h). Then: the same world loaded in three orders
 * gives the same hash; a light mended through many edits equals one made
 * afresh from the same cells; a column unloaded takes its light away and
 * loaded again brings back the same bytes; while a mend is spread over
 * ticks no cell is brighter than the truth once the remove queue is empty;
 * the light at EVERY tick is the same with no jobs and with 0, 1, 4 and 8
 * workers (core/jobs.h runs at most 8) with jobs delayed at random; pages too
 * few put a column off (counted, not ready) until pages come back; a queue
 * too small for an edit overflows (counted) and still ends right; the worst
 * case, a deep shaft opened and closed, ends right.
 * ============================================================================= */

#include "test_common.h"

#include "physics/block3d_blob.h"
#include "physics/blocklight3d_internal.h"
#include "test_blocklight3d_world.h"

enum { BIG_QUEUE = 1 << 17 };

/* A small deterministic number stream. */
static Uint32 next(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (Uint32)(*state >> 33);
}

/* Some cell of the box of columns 0 .. side-1, inside the height. */
static Block3Pos some_cell(const TestLight *t, Uint64 *rng, Sint32 side)
{
    const Uint32 H = t->g->cfg.sections * 16u;
    return (Block3Pos){ (Sint32)(next(rng) % (Uint32)(side * 16)), t->g->cfg.y_min + (Sint32)(next(rng) % H),
                        (Sint32)(next(rng) % (Uint32)(side * 16)) };
}

/* A random kind to put somewhere: as often air (a hole) as anything. */
static Block3Cell some_kind(Uint64 *rng)
{
    const Uint32 u = next(rng) % (2u * K_COUNT);
    return (Block3Cell)(u >= K_COUNT ? K_AIR : u);
}

/* Ticks with a random small budget. */
static void some_ticks(TestLight *t, Uint64 *rng)
{
    const Uint32 n = next(rng) % 3u;
    for (Uint32 k = 0; k < n; k++) {
        t->L->cfg.budget = 1u + next(rng) % 600u;
        blocklight3_tick(t->L, &t->work, t->g);
    }
}

/* One world: columns side x side, loaded in a random order with ticks and
 * edits between, one unloaded and loaded again, more edits; then idle, and
 * compared with the reference. The count of cells that differ. */
static Uint32 one_world(Uint64 seed, Sint32 side, Uint32 sections)
{
    TestLight t;
    if (!tl_make(&t, -8 * (Sint32)sections, sections, 16, 16u * sections + 8u, 1u << 14, -1)) {
        tl_free(&t);
        return 1;
    }
    t.seed = seed;
    Uint64 rng = seed * 2654435761u + 1u;
    Sint32 order[16];
    const int n = side * side;
    for (int k = 0; k < n; k++) order[k] = k;
    for (int k = n - 1; k > 0; k--) {
        const int j = (int)(next(&rng) % (Uint32)(k + 1));
        const Sint32 tmp = order[k];
        order[k] = order[j];
        order[j] = tmp;
    }
    for (int k = 0; k < n; k++) {
        (void)tl_load(&t, tl_random_cell, order[k] % side, order[k] / side);
        some_ticks(&t, &rng);
        if (next(&rng) % 2u == 0) {
            const Block3Pos p = some_cell(&t, &rng, side);
            (void)blocklight3_set(t.L, &t.work, t.g, p.x, p.y, p.z, some_kind(&rng));
        }
    }
    const Sint32 gone = order[next(&rng) % (Uint32)n];
    tl_unload(&t, gone % side, gone / side);
    for (int k = 0; k < 6; k++) {
        const Block3Pos p = some_cell(&t, &rng, side);
        (void)blocklight3_set(t.L, &t.work, t.g, p.x, p.y, p.z, some_kind(&rng));
        some_ticks(&t, &rng);
    }
    (void)tl_load(&t, tl_random_cell, gone % side, gone / side);
    for (int k = 0; k < 6; k++) {
        const Block3Pos p = some_cell(&t, &rng, side);
        (void)blocklight3_set(t.L, &t.work, t.g, p.x, p.y, p.z, some_kind(&rng));
        some_ticks(&t, &rng);
    }
    t.L->cfg.budget = BLOCKLIGHT3_DEFAULT_BUDGET;
    blocklight3_settle(t.L, &t.work, t.g, 10000);
    const Uint32 bad = blocklight3_idle(t.L) ? tl_compare(&t, 0, 0, side - 1, side - 1, "random world") : 1u;
    if (bad != 0) fprintf(stderr, "  ... world seed %llu (%d x %d columns, %u sections)\n", (unsigned long long)seed, (int)side, (int)side, (unsigned)sections);
    tl_free(&t);
    return bad;
}

static void test_random_worlds(void)
{
    const char *env = SDL_getenv("BLOCKLIGHT3_WORLDS");   /* a longer run when asked: BLOCKLIGHT3_WORLDS=20000 */
    const Uint64 small = env != NULL ? SDL_strtoull(env, NULL, 10) : 1000u, large = small / 20u;
    Uint32 bad_worlds = 0;
    const double t0 = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
    for (Uint64 seed = 1; seed <= small && bad_worlds < 3; seed++) bad_worlds += one_world(seed, 2, 1) != 0;
    const double t1 = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
    for (Uint64 seed = 1; seed <= large && bad_worlds < 3; seed++) bad_worlds += one_world(seed + 1000000u, 3, 2) != 0;
    const double t2 = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
    printf("  %llu worlds of 2 x 2 columns (%.1f s) and %llu of 3 x 3 columns, 2 sections (%.1f s) equal the reference\n",
           (unsigned long long)small, t1 - t0, (unsigned long long)large, t2 - t1);
    CHECK(bad_worlds == 0);
}

/* Loads world 'seed' (4 x 4 columns) in the order given, ticking a little
 * between loads; settles; the light's hash. */
static Uint64 load_in_order(Uint64 seed, const Sint32 order[16], bool check)
{
    TestLight t;
    if (!tl_make(&t, -16, 2, 32, 160, BIG_QUEUE, -1)) {
        tl_free(&t);
        return 0;
    }
    t.seed = seed;
    for (int k = 0; k < 16; k++) {
        (void)tl_load(&t, tl_random_cell, order[k] % 4, order[k] / 4);
        t.L->cfg.budget = 97;
        blocklight3_tick(t.L, &t.work, t.g);
    }
    t.L->cfg.budget = BLOCKLIGHT3_DEFAULT_BUDGET;
    blocklight3_settle(t.L, &t.work, t.g, 10000);
    if (check) CHECK(tl_compare(&t, 0, 0, 3, 3, "orders") == 0);
    CHECK(blocklight3_ready(t.L, t.g, 1, 2) && !blocklight3_ready(t.L, t.g, 0, 2));
    const Uint64 h = blocklight3_hash(t.L);
    tl_free(&t);
    return h;
}

static void test_load_orders(void)
{
    static const Sint32 A[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    static const Sint32 B[16] = { 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0 };
    static const Sint32 C[16] = { 5, 10, 0, 15, 3, 12, 6, 9, 1, 14, 2, 13, 4, 11, 7, 8 };
    const Uint64 a = load_in_order(3, A, true), b = load_in_order(3, B, false), c = load_in_order(3, C, false);
    CHECK(a != 0 && a == b && a == c);
}

/* A light mended through many edits equals one made afresh from the cells;
 * a column unloaded and loaded again brings back the same bytes. */
static void test_mend_and_reload(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -16, 2, 32, 200, BIG_QUEUE, -1));
    t.seed = 77;
    for (Sint32 c = 0; c < 16; c++) REQUIRE(tl_load(&t, tl_random_cell, c % 4, c / 4));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    Uint64 rng = 99;
    for (int k = 0; k < 300; k++) {
        const Block3Pos p = some_cell(&t, &rng, 4);
        (void)blocklight3_set(t.L, &t.work, t.g, p.x, p.y, p.z, some_kind(&rng));
        if (k % 7 == 0) blocklight3_tick(t.L, &t.work, t.g);
    }
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    const BlockLight3Config lc = t.L->cfg;
    BlockLight3 *fresh = SDL_malloc(blocklight3_bytes(&lc));
    REQUIRE(fresh != NULL && blocklight3_init(fresh, blocklight3_bytes(&lc), &lc, TL_KINDS));
    for (Sint32 c = 0; c < 16; c++) blocklight3_column_loaded(fresh, &t.work, t.g, c % 4, c / 4);
    blocklight3_settle(fresh, &t.work, t.g, 1000);
    CHECK(blocklight3_hash(fresh) == blocklight3_hash(t.L));
    SDL_free(fresh);
    CHECK(tl_compare(&t, 0, 0, 3, 3, "mended") == 0);

    const Uint64 before = blocklight3_hash(t.L);
    Uint8 saved[BLOCK3_PADDED_CELLS];
    const Block3Near near = block3_near(t.g, 2, 1);
    blocklight3_near_padded(t.L, &near, 1, saved);
    static Uint8 blob[BLOCK3_BLOB_MAX(2)];
    const size_t n = block3_column_save(t.g, 1, 1, blob, sizeof blob);
    tl_unload(&t, 1, 1);
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(tl_compare(&t, 0, 0, 3, 3, "unloaded") == 0 && blocklight3_get(t.L, t.g, 20, 0, 20).sky == 0);
    CHECK(!blocklight3_ready(t.L, t.g, 2, 2) && blocklight3_usage(t.L).columns_lit == 15);
    REQUIRE(n > 0 && block3_column_load(t.g, blob, n) == BLOCK3_LOADED);
    blocklight3_column_loaded(t.L, &t.work, t.g, 1, 1);
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    Uint8 again[BLOCK3_PADDED_CELLS];
    blocklight3_near_padded(t.L, &near, 1, again);
    CHECK(blocklight3_hash(t.L) == before && SDL_memcmp(saved, again, sizeof saved) == 0);
    tl_free(&t);
}

/* While a mend is spread over ticks, once the remove queue is empty no cell
 * is brighter than the truth. */
static void test_spread_never_brighter(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -16, 2, 32, 200, BIG_QUEUE, -1));
    t.seed = 5;
    for (Sint32 c = 0; c < 9; c++) REQUIRE(tl_load(&t, tl_random_cell, c % 3, c / 3));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(blocklight3_set(t.L, &t.work, t.g, 24, 0, 24, BLOCK3_CELL(K_LAMP, 0)));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(blocklight3_set(t.L, &t.work, t.g, 24, 0, 24, BLOCK3_CELL(K_STONE, 0)));   /* the lamp goes */
    static Uint8 truth[48 * 48 * 32];
    tl_reference(t.g, 0, 0, 2, 2, truth);
    t.L->cfg.budget = 50;
    int ticks = 0, brighter = 0, not_ready = 0;
    while (!blocklight3_idle(t.L) && ticks < 10000) {
        blocklight3_tick(t.L, &t.work, t.g);
        ticks++;
        not_ready += !blocklight3_ready(t.L, t.g, 1, 1);
        if (t.L->drop_count > 0) continue;
        for (Uint32 i = 0; i < 48 * 48 * 32; i++) {
            const Sint32 x = (Sint32)(i % 48), z = (Sint32)((i / 48) % 48), y = -16 + (Sint32)(i / (48 * 48));
            const BlockLight3Value v = blocklight3_get(t.L, t.g, x, y, z);
            brighter += v.sky > (truth[i] >> 4) || v.block > (truth[i] & 15u);
        }
    }
    CHECK(ticks > 5 && brighter == 0 && not_ready > 0 && blocklight3_ready(t.L, t.g, 1, 1));
    CHECK(tl_compare(&t, 0, 0, 2, 2, "spread") == 0);
    tl_free(&t);
}

/* ---- Jobs: the same light at every tick with any number of workers ---------------------- */

enum { SCRIPT_TICKS = 70 };

static void scripted(int workers, Uint32 delay_ns, Uint64 hashes[SCRIPT_TICKS])
{
    TestLight t;
    if (!tl_make(&t, -16, 2, 32, 220, BIG_QUEUE, workers)) {
        tl_free(&t);
        return;
    }
    t.seed = 21;
    t.work.test_delay_ns = delay_ns;
    t.L->cfg.budget = 1500;
    t.L->cfg.delay = 2;
    Uint64 rng = 4;
    for (int tick = 0; tick < SCRIPT_TICKS; tick++) {
        if (tick < 16) (void)tl_load(&t, tl_random_cell, tick % 4, tick / 4);
        if (tick < 16 && tick % 2 == 0) (void)tl_load(&t, tl_random_cell, 4, tick / 2);   /* two a tick, now and then */
        if (tick > 3 && tick % 3 == 1) {   /* edits, also in columns whose light is not in yet */
            const Block3Pos p = some_cell(&t, &rng, 4);
            (void)blocklight3_set(t.L, &t.work, t.g, p.x, p.y, p.z, some_kind(&rng));
        }
        if (tick == 30) tl_unload(&t, 1, 1);
        if (tick == 40) (void)tl_load(&t, tl_random_cell, 1, 1);
        blocklight3_tick(t.L, &t.work, t.g);
        hashes[tick] = blocklight3_hash(t.L) ^ ((Uint64)t.L->columns_lit << 48) ^ ((Uint64)t.L->raise_count << 32) ^ t.L->drop_count;
    }
    CHECK(t.L->job_columns + t.L->inline_columns >= 25);
    if (workers > 0) CHECK(t.L->job_columns > 0);
    tl_free(&t);
}

static void test_jobs_same_light(void)
{
    static Uint64 base[SCRIPT_TICKS], other[SCRIPT_TICKS];
    scripted(-1, 0, base);
    const struct { int workers; Uint32 delay_ns; } RUNS[] = { { 0, 0 }, { 1, 0 }, { 4, 0 }, { 8, 0 }, { 4, 3000000 }, { 8, 1500000 } };
    for (size_t r = 0; r < SDL_arraysize(RUNS); r++) {
        SDL_zeroa(other);
        scripted(RUNS[r].workers, RUNS[r].delay_ns, other);
        int first = -1;
        for (int k = 0; k < SCRIPT_TICKS && first < 0; k++) {
            if (other[k] != base[k]) first = k;
        }
        if (first >= 0) fprintf(stderr, "  %d workers, %u ns delays: the light differs first at tick %d\n", RUNS[r].workers, (unsigned)RUNS[r].delay_ns, first);
        CHECK(first < 0);
    }
}

/* ---- Pools and queues refuse cleanly ----------------------------------------------------- */

static void test_pages_put_off(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -16, 2, 16, 12, BIG_QUEUE, -1));   /* 12 pages, 1 kept back: too few for 9 busy columns */
    t.seed = 9;
    for (Sint32 c = 0; c < 9; c++) REQUIRE(tl_load(&t, tl_random_cell, c % 3, c / 3));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(t.L->refused_columns > 0 && t.L->columns_waiting > 0 && !blocklight3_ready(t.L, t.g, 1, 1));
    CHECK(t.L->starved == 0 && t.L->pages_free >= t.L->cfg.reserve);
    /* Pages come back: the columns put off light up on their next try. */
    for (Sint32 c = 0; c < 9; c++) {
        if (bl3_ccolumns(t.L)[block3_find(t.g, c % 3, c / 3)].state == BLOCKLIGHT3_LIT && c != 4) tl_unload(&t, c % 3, c / 3);
    }
    for (int k = 0; k < 200 && !blocklight3_idle(t.L); k++) blocklight3_tick(t.L, &t.work, t.g);
    CHECK(blocklight3_idle(t.L) && tl_compare(&t, 0, 0, 2, 2, "put off") == 0);
    tl_free(&t);
}

/* Stone up to y = 0, open air above: 3 sections, the top one all sky. */
static Block3Cell plain_cell(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z)
{
    (void)seed;
    (void)y_min;
    (void)height;
    (void)x;
    (void)z;
    return y <= 0 ? K_STONE : K_AIR;
}

/* Pages just enough for the patch, then a roof that needs more: writes are
 * starved, the columns that lost one are lit again (some put off), and no
 * cell is brighter than the truth; a ready column is exactly right. */
static void test_pages_starved(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -16, 3, 16, 10, BIG_QUEUE, -1));   /* 9 columns x 1 page, and 1 kept back */
    for (Sint32 c = 0; c < 9; c++) REQUIRE(tl_load(&t, plain_cell, c % 3, c / 3));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    REQUIRE(blocklight3_idle(t.L) && t.L->pages_free == 1);
    REQUIRE(block3_fill(t.g, (Block3Pos){ 0, 24, 0 }, (Block3Pos){ 47, 24, 47 }, BLOCK3_CELL(K_STONE, 0)) > 0);
    blocklight3_changed(t.L, t.g, (Block3Pos){ 0, 24, 0 }, (Block3Pos){ 47, 24, 47 });
    blocklight3_settle(t.L, &t.work, t.g, 2000);
    CHECK(t.L->starved > 0 && t.L->refused_columns > 0);
    static Uint8 truth[48 * 48 * 48];
    tl_reference(t.g, 0, 0, 2, 2, truth);
    Uint32 brighter = 0, wrong_ready = 0;
    for (Uint32 i = 0; i < 48u * 48u * 48u; i++) {
        const Sint32 x = (Sint32)(i % 48), z = (Sint32)((i / 48) % 48), y = -16 + (Sint32)(i / (48 * 48));
        const BlockLight3Value v = blocklight3_get(t.L, t.g, x, y, z);
        brighter += v.sky > (truth[i] >> 4) || v.block > (truth[i] & 15u);
        wrong_ready += blocklight3_ready(t.L, t.g, x / 16, z / 16) && BLOCKLIGHT3_BYTE(v.sky, v.block) != truth[i];
    }
    CHECK(brighter == 0 && wrong_ready == 0);
    tl_free(&t);
}

static void test_queue_overflow(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -16, 2, 16, 200, BLOCKLIGHT3_MIN_QUEUE, -1));
    t.seed = 12;
    for (Sint32 c = 0; c < 9; c++) REQUIRE(tl_load(&t, tl_random_cell, c % 3, c / 3));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(t.L->overflows == 0);
    /* A roof of stone over the whole patch: every open cell under it at once. */
    REQUIRE(block3_fill(t.g, (Block3Pos){ 0, 14, 0 }, (Block3Pos){ 47, 14, 47 }, BLOCK3_CELL(K_STONE, 0)) > 0);
    blocklight3_changed(t.L, t.g, (Block3Pos){ 0, 14, 0 }, (Block3Pos){ 47, 14, 47 });
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(t.L->overflows > 0 && blocklight3_idle(t.L));
    CHECK(tl_compare(&t, 0, 0, 2, 2, "overflow") == 0);
    tl_free(&t);
}

/* Stone, a cavern at y -60 .. -50 across 3 x 3 columns, a shaft from it to
 * the top at (24, 24) closed by the top cell. */
static Block3Cell shaft_cell(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z)
{
    (void)seed;
    (void)y_min;
    (void)height;
    if (y >= -60 && y <= -50 && x >= 1 && x <= 46 && z >= 1 && z <= 46) return K_AIR;
    if (x == 24 && z == 24 && y > -50 && y < 63) return K_AIR;
    return K_STONE;
}

static void test_shaft(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, -64, 8, 16, 9 * 8 + 16, BIG_QUEUE, -1));
    for (Sint32 c = 0; c < 9; c++) REQUIRE(tl_load(&t, shaft_cell, c % 3, c / 3));
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    CHECK(blocklight3_get(t.L, t.g, 24, -55, 24).sky == 0);
    Uint64 steps = t.L->steps;
    CHECK(blocklight3_set(t.L, &t.work, t.g, 24, 63, 24, BLOCK3_CELL(K_AIR, 0)));   /* opened */
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    const Uint64 open_steps = t.L->steps - steps;
    CHECK(blocklight3_get(t.L, t.g, 24, -55, 24).sky == 15 && blocklight3_get(t.L, t.g, 30, -55, 24).sky == 9);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "shaft opened") == 0);
    steps = t.L->steps;
    CHECK(blocklight3_set(t.L, &t.work, t.g, 24, 63, 24, BLOCK3_CELL(K_STONE, 0)));   /* closed */
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    const Uint64 close_steps = t.L->steps - steps;
    CHECK(tl_compare(&t, 0, 0, 2, 2, "shaft closed") == 0 && blocklight3_get(t.L, t.g, 24, -55, 24).sky == 0);
    /* Bounded: about the cells within 14 of the shaft (112 deep plus the cavern), a few steps each. */
    CHECK(open_steps < 200000 && close_steps < 400000);
    printf("  a 112-cell shaft over a cavern: opened in %llu steps, closed in %llu\n", (unsigned long long)open_steps,
           (unsigned long long)close_steps);
    tl_free(&t);
}

int main(void)
{
    test_random_worlds();
    test_load_orders();
    test_mend_and_reload();
    test_spread_never_brighter();
    test_jobs_same_light();
    test_pages_put_off();
    test_pages_starved();
    test_queue_overflow();
    test_shaft();
    return test_finish();
}
