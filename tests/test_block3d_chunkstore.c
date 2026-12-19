/* =============================================================================
 * tests/test_block3d_chunkstore.c: the block ring over region files
 * (physics/block3d_chunkstore.h, systems/chunkstore.h), headless
 *
 *   - a ring over a ChunkStore in a folder beside the test program: the
 *     point flies out, columns are scribbled on, the point flies away so
 *     they unload (saved on the way out), and flies back: every edited
 *     column is the same cells (the same hash) and the unedited ones are
 *     made again the same; jobs on 4 workers, the disk thread answering
 *     in its own time;
 *   - the store closed and opened again, and a new ring and grid over it:
 *     every edited column is still there, the same;
 *   - THE RULE over disk: the same flight, with edits and a save point,
 *     over the store in memory with no queue and over region files with
 *     0, 1 and 4 workers, gives the same World hash and the same
 *     streamer state at every tick.
 * The grid is 8 sections tall (128 cells) so a Debug build with the
 * sanitizers makes columns fast enough. The files are written without
 * waiting for the disk to sync (savefs_real_syncs(false)): the test never
 * cuts the power.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_chunkstore.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_store.h"
#include "physics/block3d_stream.h"
#include "regions_test_util.h"

enum { SECTIONS = 8, Y_MIN = -64, EDITS = 3 };

static const Block3Layers LAND = {
    .top = 3, .under = 2, .deep = 1, .speck = 4, .water = 5, .ground_y = 2, .water_y = 0,
    .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.02f,
};

static ChunkStore g_cs;
static Jobs       g_q;

static Block3Grid *make_grid(Uint32 columns, Uint32 pages)
{
    const Block3Config cfg = block3_config(Y_MIN, SECTIONS, columns, pages);
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g != NULL && !block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    return g;
}

static Block3StreamConfig config_for(const Block3Store *store, Jobs *jobs)
{
    Block3StreamConfig c = block3_stream_config();
    c.generate = block3_generate_layers;
    c.params = &LAND;
    c.seed = 77;
    c.store = store;
    c.jobs = jobs;
    return c;
}

static Uint64 column_hash(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    return slot < 0 ? 0 : block3_column(g, (Uint32)slot)->hash;
}

static void settle(Block3Stream *s, Block3Grid *g, int most)
{
    int n = 0;
    do {
        block3_stream_step(s, g);
        n++;
    } while (!s->state.settled && n < most);
}

static void put_point(Block3Stream *s, Sint32 x, Sint32 z)
{
    block3_stream_point(s, 0, &(Block3StreamPoint){ .x = x, .z = z, .radius = 3, .keep = 1, .must = 1 });
}

/* The three scribbles, in three columns round (8, 8). */
static const Sint32 SPOT[EDITS][3] = { { 0, 10, 0 }, { 40, -60, 9 }, { 20, 40, 35 } };
static const Block3Cell SPOT_KIND[EDITS] = { 6, 7, 6 };

/* ---- Flown away from and back, then the store closed and opened ------------------------- */

static void test_round_trip(void)
{
    SaveWhy why;
    const char *folder = fresh_folder("test_block3d_chunkstore_files", "round");
    REQUIRE(chunkstore_open(&g_cs, folder, "block-test", 1, true, &why));
    REQUIRE(jobs_init(&g_q, 4, "chunkstore test"));
    const Block3Store store = block3_chunkstore(&g_cs);
    Block3Grid *g = make_grid(160, 160 * 12);
    REQUIRE(g != NULL);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(&store, &g_q);
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    put_point(&s, 8, 8);
    settle(&s, g, 40);
    CHECK(s.state.settled);
    Uint64 want[EDITS], plain = column_hash(g, 3, 0);
    for (int i = 0; i < EDITS; i++) {
        CHECK(block3_set(g, SPOT[i][0], SPOT[i][1], SPOT[i][2], SPOT_KIND[i]));
        want[i] = column_hash(g, SPOT[i][0] >> 4, SPOT[i][2] >> 4);
    }
    put_point(&s, 40 * 16, 8);   /* away: the scribbled columns unload, saved on the way */
    settle(&s, g, 80);
    CHECK(s.state.settled && block3_find(g, 0, 0) < 0 && s.state.saved >= 2 && s.state.refused == 0);
    CHECK(chunkstore_stats(&g_cs).regions.written + chunkstore_stats(&g_cs).superseded >= 2);
    put_point(&s, 8, 8);   /* back: read from the disk thread's store, not made from the seed */
    settle(&s, g, 80);
    CHECK(s.state.settled && s.state.damaged == 0);
    for (int i = 0; i < EDITS; i++) {
        CHECK(column_hash(g, SPOT[i][0] >> 4, SPOT[i][2] >> 4) == want[i]);
        CHECK(block3_kind_of(block3_get(g, SPOT[i][0], SPOT[i][1], SPOT[i][2])) == SPOT_KIND[i]);
    }
    CHECK(column_hash(g, 3, 0) == plain);
    CHECK(block3_stream_save_all(&s, g));
    block3_stream_free(&s);
    SDL_free(g);
    chunkstore_close(&g_cs);

    /* Closed and opened again, a new grid and ring: the edits are still there. */
    REQUIRE(chunkstore_open(&g_cs, folder, "block-test", 1, true, &why));
    const Block3Store again = block3_chunkstore(&g_cs);
    g = make_grid(160, 160 * 12);
    REQUIRE(g != NULL);
    cfg = config_for(&again, &g_q);
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    put_point(&s, 8, 8);
    settle(&s, g, 80);
    CHECK(s.state.settled && s.state.damaged == 0);
    for (int i = 0; i < EDITS; i++) {
        CHECK(column_hash(g, SPOT[i][0] >> 4, SPOT[i][2] >> 4) == want[i]);
        CHECK(block3_kind_of(block3_get(g, SPOT[i][0], SPOT[i][1], SPOT[i][2])) == SPOT_KIND[i]);
    }
    CHECK(column_hash(g, 3, 0) == plain);
    block3_stream_free(&s);
    SDL_free(g);
    CHECK(jobs_busy(&g_q) == 0);
    jobs_shutdown(&g_q);
    chunkstore_close(&g_cs);
}

/* ---- THE RULE over disk: the same World as over the store in memory ----------------------- */

enum { FLIGHT_TICKS = 120 };

/* One flight (a point flying east and back, a second one, edits, a save point): each tick's
 * World hash into 'out'. 'mem': over the store in memory with no queue; else over region
 * files in 'folder' with 'workers' workers. */
static void fly(bool mem, int workers, const char *folder, Uint64 out[FLIGHT_TICKS], Block3StreamState *end)
{
    static Block3MemStore m;
    SaveWhy why;
    Block3Store store;
    if (mem) {
        REQUIRE(block3_memstore_init(&m, 512, 16u << 20));
        store = block3_memstore(&m);
    } else {
        REQUIRE(chunkstore_open(&g_cs, folder, "block-test", 1, true, &why));
        store = block3_chunkstore(&g_cs);
    }
    if (!mem) REQUIRE(jobs_init(&g_q, workers, "chunkstore test"));
    Block3Grid *g = make_grid(140, 140 * 14);
    REQUIRE(g != NULL);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(&store, mem ? NULL : &g_q);
    cfg.loads_per_tick = 4;
    cfg.lead = 3;
    cfg.works = 12;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    for (int t = 0; t < FLIGHT_TICKS; t++) {
        const float a = (float)t * 0.05f;
        const Sint32 x = (Sint32)(SDL_sinf(a) * 120.0f), z = (Sint32)((float)t * 1.5f) - 60;
        block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = x, .z = z, .ahead_x = 32, .radius = 4, .keep = 1, .must = 1 });
        if (t > 40) block3_stream_point(&s, 1, &(Block3StreamPoint){ .x = -x, .z = 40, .radius = 3, .keep = 2, .must = 0 });
        block3_stream_step(&s, g);
        if (t % 7 == 3) (void)block3_set(g, x, (t % 40) - 20, z, (Block3Cell)(6 + t % 3));   /* in the must disc: always loaded */
        if (t == FLIGHT_TICKS / 2) block3_stream_save_begin(&s, g);
        out[t] = block3_hash(g) ^ (Uint64)s.state.request_count << 48 ^ (Uint64)s.state.loaded << 32 ^ s.state.unloaded;
    }
    *end = s.state;
    CHECK(block3_stream_save_all(&s, g));
    block3_stream_free(&s);
    SDL_free(g);
    if (mem) {
        block3_memstore_free(&m);
    } else {
        CHECK(jobs_busy(&g_q) == 0);
        jobs_shutdown(&g_q);
        chunkstore_close(&g_cs);
    }
}

static void test_same_world(void)
{
    static Uint64 ref[FLIGHT_TICKS], run[FLIGHT_TICKS];
    Block3StreamState ref_end, end;
    fly(true, -1, NULL, ref, &ref_end);
    CHECK(ref_end.loaded > 100 && ref_end.unloaded > 50 && ref_end.saved > 0);
    const int counts[] = { 0, 1, 4 };
    for (int i = 0; i < 3; i++) {
        char name[16];
        SDL_snprintf(name, sizeof name, "fly%d", counts[i]);
        fly(false, counts[i], fresh_folder("test_block3d_chunkstore_files", name), run, &end);
        int first = -1;
        for (int t = 0; t < FLIGHT_TICKS && first < 0; t++) {
            if (run[t] != ref[t]) first = t;
        }
        CHECK(first < 0 && SDL_memcmp(&end, &ref_end, sizeof end) == 0);
        if (first >= 0) SDL_Log("  %d workers over disk: the World parts at tick %d", counts[i], first);
    }
}

int main(void)
{
    (void)g_got;   /* regions_test_util.h's buffer: this test makes no region blobs by hand */
    savefs_real_syncs(false);   /* the files are dropped by hand, not by a power cut: no need to wait for the disk */
    test_round_trip();
    test_same_world();
    return test_finish();
}
