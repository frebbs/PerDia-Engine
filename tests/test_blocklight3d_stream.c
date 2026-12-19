/* =============================================================================
 * tests/test_blocklight3d_stream.c: the block light on a ring of columns, and
 * the spawner's light callback (physics/blocklight3d_stream.h), headless
 *
 *   - a STRICT ring (physics/block3d_stream.h) flown out, edited and back with
 *     the light attached gives the same light hash AND the same grid hash at
 *     every tick with no job queue, 1 worker and 4 workers, jobs slowed at
 *     random; no unload is put off by a pinned column;
 *   - blocklight3_ready is true for every column inside the point's 'must'
 *     disc after each step once the ring has filled, the point moving slower
 *     than the ring fills;
 *   - the light the ring made is the light of the world: every ready column's
 *     bytes equal those of a light made by loading the same columns at rest;
 *   - blocklight3_spawn_light answers { sky, block } as 0 to 1, the sky not
 *     multiplied by the hour, and as dark where the column is not lit.
 * The grid is 8 sections tall (128 cells) so a Debug build with the sanitizers
 * is fast enough.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_stream.h"
#include "physics/blocklight3d_stream.h"
#include "test_blocklight3d_world.h"

enum { SECTIONS = 8, Y_MIN = -64, COLUMNS = 220, FLIGHT_TICKS = 200, FILLED = 40, MUST = 2 };

static const Block3Layers LAND = {
    .top = 3, .under = 2, .deep = 1, .speck = 4, .water = 5, .ground_y = 2, .water_y = 0,
    .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.02f,
};

static SDL_AtomicInt g_delay_seed;

/* Sleeps a random 0 to 300 microseconds in the streamer's jobs. */
static void random_delay(Sint32 cx, Sint32 cz, int worker)
{
    Uint32 h = (Uint32)SDL_AddAtomicInt(&g_delay_seed, 1) * 2654435761u ^ (Uint32)cx * 40503u ^ (Uint32)cz * 9973u ^ (Uint32)worker;
    h ^= (Uint32)SDL_GetTicksNS();
    h = (h ^ (h >> 15)) * 2246822519u;
    SDL_DelayNS((Uint64)(h % 300u) * 1000u);
}

/* One flight: a point creeping east, then back (a column every 5 ticks), a
 * lamp put down and a block dug beside it now and then. Each tick's light
 * hash and grid hash into the two arrays. 'workers' < 0: no job queue at all.
 * After FILLED ticks, counts the columns of the must disc that were not ready
 * and the ticks on which there was one; 'pinned' is the streamer's count of
 * unloads put off. */
static void fly(int workers, bool slow, Uint64 light_hash[FLIGHT_TICKS], Uint64 grid_hash[FLIGHT_TICKS], Uint32 *not_ready, Uint32 *unready_ticks,
                Uint32 *pinned)
{
    static Jobs q;
    const Block3Config gc = block3_config(Y_MIN, SECTIONS, COLUMNS, COLUMNS * SECTIONS * 10u);
    Block3Grid *g = SDL_malloc(block3_bytes(&gc));
    REQUIRE(g != NULL && block3_init(g, block3_bytes(&gc), &gc));
    const BlockLight3Config lc = blocklight3_config(g, K_COUNT, COLUMNS * 12u, 1u << 16);
    BlockLight3 *L = SDL_malloc(blocklight3_bytes(&lc));
    REQUIRE(L != NULL && blocklight3_init(L, blocklight3_bytes(&lc), &lc, TL_KINDS));
    if (workers >= 0) REQUIRE(jobs_init(&q, workers, "light ring test"));
    const size_t scratch_bytes = BLOCKLIGHT3_SCRATCH_BYTES(SECTIONS) * (BLOCKLIGHT3_JOBS + 1u);
    void *scratch = SDL_malloc(scratch_bytes);
    BlockLight3Work work;
    REQUIRE(scratch != NULL && blocklight3_work_init(&work, workers >= 0 ? &q : NULL, scratch, scratch_bytes, SECTIONS));

    Block3Stream s;
    Block3StreamConfig cfg = block3_stream_config();
    cfg.generate = block3_generate_layers;
    cfg.params = &LAND;
    cfg.seed = 77;
    cfg.jobs = workers >= 0 ? &q : NULL;
    cfg.job_delay = slow ? random_delay : NULL;
    cfg.loads_per_tick = 8;
    cfg.lead = 2;
    cfg.works = 16;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    BlockLight3Ring ring;
    REQUIRE(blocklight3_stream_attach(&s, &ring, L, &work));

    *not_ready = 0;
    *unready_ticks = 0;
    for (int t = 0; t < FLIGHT_TICKS; t++) {
        const Sint32 col = t < FLIGHT_TICKS / 2 ? t / 5 : (FLIGHT_TICKS - t) / 5;   /* east, then back */
        const Sint32 x = col * 16 + 8, z = 8;
        block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = x, .z = z, .radius = 7, .keep = 1, .must = MUST });
        block3_stream_step(&s, g);
        if (t > FILLED && t % 9 == 0) {   /* in the must disc: always loaded and lit */
            const Block3Cell c = (t / 9) % 2 ? BLOCK3_CELL(K_LAMP, 0) : BLOCK3_CELL(K_AIR, 0);
            (void)blocklight3_set(L, &work, g, x + 3, 6, z + 2, c);
        }
        blocklight3_tick(L, &work, g);
        light_hash[t] = blocklight3_hash(L);
        grid_hash[t] = block3_hash(g);
        if (t > FILLED) {
            Uint32 bad = 0;
            for (Sint32 dz = -(Sint32)MUST; dz <= MUST; dz++) {
                for (Sint32 dx = -(Sint32)MUST; dx <= MUST; dx++) {
                    if (dx * dx + dz * dz <= MUST * MUST + MUST && !blocklight3_ready(L, g, col + dx, dz)) bad++;
                }
            }
            *not_ready += bad;
            *unready_ticks += bad > 0;
        }
    }
    *pinned = s.state.pinned_unloads;
    /* The light and the grid are in step: a loaded, lit column near the point has light, an unloaded one none. */
    CHECK(L->columns_lit + L->columns_waiting == g->columns_live || L->columns_lit + L->columns_waiting + 9u * 16u > g->columns_live);
    block3_stream_free(&s);
    blocklight3_work_finish(&work, g);
    if (workers >= 0) {
        CHECK(jobs_busy(&q) == 0);
        jobs_shutdown(&q);
    }
    SDL_free(scratch);
    SDL_free(L);
    SDL_free(g);
}

static void test_flight(void)
{
    static Uint64 ref_l[FLIGHT_TICKS], ref_g[FLIGHT_TICKS], run_l[FLIGHT_TICKS], run_g[FLIGHT_TICKS];
    Uint32 ref_bad, ref_ticks, ref_pinned;
    fly(-1, false, ref_l, ref_g, &ref_bad, &ref_ticks, &ref_pinned);
    CHECK(ref_pinned == 0);
    CHECK(ref_l[FLIGHT_TICKS - 1] != ref_l[10]);   /* the light changed during the flight */
    printf("  the must disc was not ready on %u of %d ticks (no queue)\n", (unsigned)ref_ticks, FLIGHT_TICKS - FILLED - 1);
    CHECK(ref_ticks == 0);
    const int counts[] = { 0, 1, 4 };
    for (int i = 0; i < 3; i++) {
        for (int slow = 0; slow < 2; slow++) {
            Uint32 bad, ticks, pinned;
            fly(counts[i], slow != 0, run_l, run_g, &bad, &ticks, &pinned);
            int first_l = -1, first_g = -1;
            for (int t = 0; t < FLIGHT_TICKS; t++) {
                if (first_l < 0 && run_l[t] != ref_l[t]) first_l = t;
                if (first_g < 0 && run_g[t] != ref_g[t]) first_g = t;
            }
            if (first_l >= 0 || first_g >= 0) printf("  %d workers%s: light parts at tick %d, grid at %d\n", counts[i], slow ? " slowed" : "", first_l, first_g);
            CHECK(first_l < 0 && first_g < 0);
            CHECK(pinned == 0 && ticks == 0);
        }
    }
}

/* A ring left to settle holds the light of the world: the same bytes as the
 * same columns loaded at rest in a light of their own. */
static void test_settled_ring(void)
{
    const Block3Config gc = block3_config(Y_MIN, SECTIONS, COLUMNS, COLUMNS * SECTIONS * 10u);
    Block3Grid *g = SDL_malloc(block3_bytes(&gc));
    REQUIRE(g != NULL && block3_init(g, block3_bytes(&gc), &gc));
    const BlockLight3Config lc = blocklight3_config(g, K_COUNT, COLUMNS * 12u, 1u << 16);
    BlockLight3 *L = SDL_malloc(blocklight3_bytes(&lc));
    REQUIRE(L != NULL && blocklight3_init(L, blocklight3_bytes(&lc), &lc, TL_KINDS));
    const size_t scratch_bytes = BLOCKLIGHT3_SCRATCH_BYTES(SECTIONS);
    void *scratch = SDL_malloc(scratch_bytes);
    BlockLight3Work work;
    REQUIRE(scratch != NULL && blocklight3_work_init(&work, NULL, scratch, scratch_bytes, SECTIONS));
    Block3Stream s;
    Block3StreamConfig cfg = block3_stream_config();
    cfg.generate = block3_generate_layers;
    cfg.params = &LAND;
    cfg.seed = 5;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    BlockLight3Ring ring;
    REQUIRE(blocklight3_stream_attach(&s, &ring, L, &work));
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 5, .keep = 1, .must = 1 });
    for (int t = 0; t < 40; t++) {
        block3_stream_step(&s, g);
        blocklight3_tick(L, &work, g);
    }
    CHECK(s.state.settled);
    blocklight3_settle(L, &work, g, 100);

    /* The rule swept by brute force over the ring's box: every READY column has exactly its bytes. */
    enum { R = 5, SIDE = 2 * R + 1 };
    const Uint32 W = SIDE * 16u, D = SIDE * 16u, H = SECTIONS * 16u;
    Uint8 *ref = SDL_malloc((size_t)W * D * H);
    REQUIRE(ref != NULL);
    tl_reference(g, -R, -R, R, R, ref);
    Uint32 compared = 0, wrong = 0;
    for (Sint32 cz = -R; cz <= R; cz++) {
        for (Sint32 cx = -R; cx <= R; cx++) {
            const Sint32 slot = block3_find(g, cx, cz);
            if (slot < 0 || !blocklight3_ready(L, g, cx, cz)) continue;
            compared++;
            for (Uint32 idx = 0; idx < H * 256u; idx++) {
                const Uint32 xx = (Uint32)(cx + R) * 16u + (idx & 15u), zz = (Uint32)(cz + R) * 16u + ((idx >> 4) & 15u), Y = idx >> 8;
                wrong += bl3_get(L, (Uint32)slot, idx) != ref[((size_t)Y * D + zz) * W + xx];
            }
        }
    }
    SDL_free(ref);
    printf("  settled ring: %u ready columns compared with the rule, %u cells differ\n", (unsigned)compared, (unsigned)wrong);
    CHECK(compared >= 20 && wrong == 0);
    block3_stream_free(&s);
    blocklight3_work_finish(&work, g);
    SDL_free(scratch);
    SDL_free(L);
    SDL_free(g);
}

/* The spawner's callback: both lights 0 to 1, the sky not times the hour, dark in a column not lit. */
static void test_spawn_light(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, Y_MIN, SECTIONS, 16, 16 * 12, 1u << 14, -1));
    /* A column of air with a lamp on the floor and a roof over half of it. */
    block3_draft_begin(&g_tl_draft, &t.g->cfg, 0, 0);
    for (Sint32 z = 0; z < 16; z++) {
        for (Sint32 x = 0; x < 16; x++) {
            block3_draft_set(&g_tl_draft, x, Y_MIN, z, BLOCK3_CELL(K_STONE, 0));
            if (x < 8) block3_draft_set(&g_tl_draft, x, Y_MIN + 8, z, BLOCK3_CELL(K_STONE, 0));
        }
    }
    block3_draft_set(&g_tl_draft, 3, Y_MIN + 1, 3, BLOCK3_CELL(K_LAMP, 0));
    REQUIRE(block3_column_load_draft(t.g, &g_tl_draft, false) == BLOCK3_LOADED);
    BlockLight3SpawnSource src = { .light = t.L, .grid = t.g };
    /* Not lit yet: dark. */
    Spawn3Light l = blocklight3_spawn_light(&src, vec3(12.0f, (float)Y_MIN + 3.5f, 12.0f));
    CHECK(l.sky == 0.0f && l.block == 0.0f);
    blocklight3_column_loaded(t.L, &t.work, t.g, 0, 0);
    blocklight3_settle(t.L, &t.work, t.g, 100);
    l = blocklight3_spawn_light(&src, vec3(12.0f, (float)Y_MIN + 3.5f, 12.0f));   /* open sky */
    CHECK(l.sky == 1.0f && l.block == 0.0f);
    l = blocklight3_spawn_light(&src, vec3(3.5f, (float)Y_MIN + 2.5f, 3.5f));   /* beside the lamp (14 from a lamp of 15) */
    CHECK(l.block > 0.9f && l.block <= 1.0f && l.sky < 1.0f);
    l = blocklight3_spawn_light(&src, vec3(3.5f, (float)Y_MIN + 3.5f, 3.5f));   /* two cells up from the lamp */
    CHECK(SDL_fabsf(l.block - 13.0f / 15.0f) < 1e-5f);
    /* Under the roof the sky falls off from its edge: the cell's sky level over 15. */
    const BlockLight3Level lv = blocklight3_level_at(t.L, t.g, vec3(6.5f, (float)Y_MIN + 4.5f, 8.5f));
    l = blocklight3_spawn_light(&src, vec3(6.5f, (float)Y_MIN + 4.5f, 8.5f));
    CHECK(l.sky == lv.sky && l.block == lv.block && l.sky > 0.0f && l.sky < 1.0f);
    /* A column that is not loaded: dark. */
    l = blocklight3_spawn_light(&src, vec3(100.0f, (float)Y_MIN + 3.5f, 100.0f));
    CHECK(l.sky == 0.0f && l.block == 0.0f);
    tl_free(&t);
}

int main(void)
{
    test_flight();
    test_settled_ring();
    test_spawn_light();
    return test_finish();
}
