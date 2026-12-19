/* =============================================================================
 * tests/test_block3d_stream.c: a block world without an edge
 * (physics/block3d_stream.h, physics/block3d_store.h), headless
 *
 *   - the trusted load (block3_column_load_seen) gives the grid the bytes the
 *     full load gives, and a blob that is not the one checked is loaded the
 *     slow way;
 *   - the store in memory keeps, replaces, compacts and answers late;
 *   - a point's loaded set is exactly its disc; moving it loads and drops
 *     exactly the difference, with the keep's hysteresis;
 *   - columns load nearest first, 'loads_per_tick' a step, 'lead' after
 *     they were wanted, and the 'must' disc at once;
 *   - a full pool evicts the farthest column, never one nearer than the one
 *     wanted; a pinned one only through its hook (no deadlock), and a hook
 *     that never unpins is counted, not waited for;
 *   - an edited column unloaded and loaded again is the same cells, an
 *     unedited one is made again the same;
 *   - THE RULE: the same flight, with edits and a save point, with 0, 1, 4
 *     and 8 workers and jobs and store answers slowed at random, gives the
 *     same World hash and the same streamer state at every tick;
 *   - abandoned works leak nothing; a save point while jobs run writes every
 *     dirty column as it was when it began, and every edit is in the store;
 *     the steps allocate nothing.
 * The grid here is 8 sections tall (128 cells), so a Debug build with the
 * sanitizers makes columns fast enough.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_blob.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_store.h"
#include "physics/block3d_stream.h"

enum { SECTIONS = 8, Y_MIN = -64 };

static const Block3Layers LAND = {
    .top = 3, .under = 2, .deep = 1, .speck = 4, .water = 5, .ground_y = 2, .water_y = 0,
    .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.02f,
};

static Block3Draft g_draft;
static Uint8 g_blob[BLOCK3_BLOB_MAX(32)];

static Block3Grid *make_grid(Uint32 sections, Sint32 y_min, Uint32 columns, Uint32 pages)
{
    const Block3Config cfg = block3_config(y_min, sections, columns, pages);
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g != NULL && !block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    return g;
}

/* The disc rule of the header, written out again. */
static bool in_disc(Sint32 dx, Sint32 dz, Uint32 r)
{
    return (Sint64)dx * dx + (Sint64)dz * dz <= (Sint64)r * r + r;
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

/* ---- The trusted load and the store --------------------------------------------------- */

static void test_seen_load(void)
{
    Block3Grid *a = make_grid(32, -256, 4, 4 * 512), *b = make_grid(32, -256, 4, 4 * 512);
    REQUIRE(a != NULL && b != NULL);
    for (Sint32 i = 0; i < 3; i++) {
        block3_draft_begin(&g_draft, &a->cfg, i, -i);
        block3_generate_layers(&LAND, 5, &g_draft);
        for (Uint32 k = 0; k < 300; k++) block3_draft_set(&g_draft, k % 16, (Sint32)(k % 200) - 100, (k * 7) % 16, (Block3Cell)(k % 290));   /* an 8-bit section */
        const size_t n = block3_draft_pack(&g_draft, i == 1, g_blob, sizeof g_blob);
        Block3BlobSeen seen;
        REQUIRE(block3_blob_check_seen(g_blob, n, &seen) == BLOCK3_LOADED);
        const Block3Load la = block3_column_load(a, g_blob, n);
        CHECK(la == BLOCK3_LOADED);
        if (la != BLOCK3_LOADED) SDL_Log("load %d", (int)la);
        CHECK(block3_column_load_seen(b, g_blob, n, &seen) == BLOCK3_LOADED);
        CHECK(block3_column_load_seen(b, g_blob, n, &seen) == BLOCK3_ALREADY_LOADED);
    }
    CHECK(SDL_memcmp(a, b, block3_bytes(&a->cfg)) == 0 && block3_hash(a) == block3_hash(b));
    /* A record that does not match the blob: the slow, checking load refuses the damage. */
    Block3BlobSeen seen;
    block3_draft_begin(&g_draft, &a->cfg, 9, 9);
    block3_generate_layers(&LAND, 5, &g_draft);
    size_t n = block3_draft_pack(&g_draft, false, g_blob, sizeof g_blob);
    REQUIRE(block3_blob_check_seen(g_blob, n, &seen) == BLOCK3_LOADED);
    g_blob[33] ^= 1u;
    CHECK(block3_column_load_seen(b, g_blob, n, &seen) == BLOCK3_BAD_BLOB && block3_find(b, 9, 9) < 0);
    SDL_free(a);
    SDL_free(b);
}

static void test_memstore(void)
{
    Block3MemStore m;
    REQUIRE(block3_memstore_init(&m, 8, 64));
    const Block3Store st = block3_memstore(&m);
    const Uint8 one[24] = { 1 }, two[40] = { 2 };
    CHECK(st.put(st.self, 1, 2, one, sizeof one) == BLOCK3_STORE_QUEUED);
    CHECK(st.put(st.self, 3, 4, two, sizeof two) == BLOCK3_STORE_QUEUED);
    CHECK(st.put(st.self, 1, 2, two, sizeof two) == BLOCK3_STORE_BUSY);   /* 80 bytes > 64 even compacted */
    size_t len = 0;
    CHECK(block3_memstore_peek(&m, 1, 2, &len) != NULL && len == sizeof one);
    CHECK(st.put(st.self, 1, 2, one, 20) == BLOCK3_STORE_QUEUED);   /* compacts: 40 + 20 fit */
    CHECK(m.compactions == 1 && block3_memstore_peek(&m, 1, 2, &len)[0] == 1 && len == 20);
    CHECK(block3_memstore_peek(&m, 3, 4, &len)[0] == 2 && len == 40);
    m.delay = 2;   /* answers two answer() calls late */
    Uint8 dst[64];
    Block3StoreAnswer a;
    CHECK(st.ask(st.self, 3, 4, dst, sizeof dst, 7) == BLOCK3_STORE_QUEUED);
    CHECK(st.ask(st.self, 5, 5, dst, sizeof dst, 8) == BLOCK3_STORE_QUEUED);
    CHECK(!st.answer(st.self, &a) && !st.answer(st.self, &a));
    CHECK(st.answer(st.self, &a) && a.tag == 7 && a.found == BLOCK3_STORE_FOUND && a.len == 40 && dst[0] == 2);
    CHECK(st.flush(st.self) && st.answer(st.self, &a) && a.tag == 8 && a.found == BLOCK3_STORE_MISSING);
    CHECK(st.ask(st.self, 3, 4, dst, 10, 9) == BLOCK3_STORE_QUEUED && st.flush(st.self));
    CHECK(st.answer(st.self, &a) && a.found == BLOCK3_STORE_TOO_SMALL && a.len == 40);
    block3_memstore_free(&m);
}

/* ---- The ring ------------------------------------------------------------------------- */

/* Steps until settled (at most 'most' steps); the steps taken. */
static int settle(Block3Stream *s, Block3Grid *g, int most)
{
    int n = 0;
    do {
        block3_stream_step(s, g);
        n++;
    } while (!s->state.settled && n < most);
    return n;
}

/* Whether exactly the columns of 'expect' (over the square of side 2 * reach + 1 round 0) are loaded. */
typedef bool (*ExpectFn)(Sint32 cx, Sint32 cz);
static Sint32 g_px, g_pz, g_ox, g_oz;   /* the point now and before */
static Uint32 g_r, g_keep;

static bool expect_disc(Sint32 cx, Sint32 cz) { return in_disc(cx - g_px, cz - g_pz, g_r); }
static bool expect_moved(Sint32 cx, Sint32 cz)
{
    return in_disc(cx - g_px, cz - g_pz, g_r) || (in_disc(cx - g_ox, cz - g_oz, g_r) && in_disc(cx - g_px, cz - g_pz, g_r + g_keep));
}

static bool loaded_is(const Block3Grid *g, ExpectFn expect, Sint32 reach)
{
    Uint32 count = 0;
    for (Sint32 cz = -reach; cz <= reach; cz++) {
        for (Sint32 cx = -reach; cx <= reach; cx++) {
            const bool want = expect(cx, cz), have = block3_find(g, cx, cz) >= 0;
            if (want != have) return false;
            count += have;
        }
    }
    return count == g->columns_live;
}

static void test_ring(void)
{
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 160, 160 * 12);
    REQUIRE(g != NULL);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(NULL, NULL);
    cfg.lead = 0;
    cfg.loads_per_tick = 1000;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    g_px = g_pz = 0;
    g_r = 4;
    g_keep = 2;
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 4, .keep = 2, .must = 1 });
    CHECK(settle(&s, g, 10) == 1);
    CHECK(loaded_is(g, expect_disc, 12) && s.state.request_count == 0 && s.state.loaded == g->columns_live);
    CHECK(g->columns_live == 69);   /* the disc of radius 4: r^2 + r = 20 */
    /* One column east, then three more: the new edge loads, nothing within keep goes. */
    for (int step = 1; step <= 4; step++) {
        g_ox = g_px;
        g_px = step;
        block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 16 * step + 8, .z = 8, .radius = 4, .keep = 2, .must = 1 });
        settle(&s, g, 10);
        if (step == 1) CHECK(loaded_is(g, expect_moved, 12) && s.state.unloaded == 0);
    }
    /* After four steps the columns more than radius + keep behind are gone; the rest of the old ring stays. */
    Uint32 behind = 0;
    for (Sint32 cz = -8; cz <= 8; cz++) {
        for (Sint32 cx = -8; cx <= 12; cx++) {
            const bool have = block3_find(g, cx, cz) >= 0;
            const bool ever = in_disc(cx, cz, 4) || in_disc(cx - 1, cz, 4) || in_disc(cx - 2, cz, 4) || in_disc(cx - 3, cz, 4) || in_disc(cx - 4, cz, 4);
            CHECK(have == (in_disc(cx - 4, cz, 4) || (ever && in_disc(cx - 4, cz, 6))));
            behind += ever && !in_disc(cx - 4, cz, 6);
        }
    }
    CHECK(s.state.unloaded == behind && behind > 0);
    CHECK(block3_stream_ready(g, 4 * 16, 8, 4) && !block3_stream_ready(g, 4 * 16, 8, 7));
    block3_stream_free(&s);
    SDL_free(g);
}

/* Records the order of loads. */
typedef struct Order {
    Sint32 cx[256], cz[256];
    int    n;
    int    whole, settled;
} Order;

static void on_loaded(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot, Uint32 near)
{
    Order *o = user;
    (void)g;
    (void)slot;
    CHECK((near & 0x10u) != 0);
    if (o->n < 256) {
        o->cx[o->n] = cx;
        o->cz[o->n] = cz;
        o->n++;
    }
}
static void on_whole(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    (void)g;
    (void)slot;
    (void)cx;
    (void)cz;
    ((Order *)user)->whole++;
}
static void on_settled(void *user, Block3Grid *g)
{
    (void)g;
    ((Order *)user)->settled++;
}

static void test_order(void)
{
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 100, 100 * 12);
    REQUIRE(g != NULL);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(NULL, NULL);
    cfg.lead = 3;
    cfg.loads_per_tick = 5;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    static Order o;
    SDL_zero(o);
    REQUIRE(block3_stream_hook(&s, &(Block3StreamHooks){ .user = &o, .loaded = on_loaded, .whole = on_whole, .settled = on_settled }));
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 4, .keep = 1, .must = 1 });
    block3_stream_step(&s, g);   /* tick 0: the must disc (radius 1, r^2 + r = 2: 9 columns) at once, nothing else (lead 3) */
    CHECK(g->columns_live == 9 && s.state.request_count == 69 - 9);
    block3_stream_step(&s, g);
    block3_stream_step(&s, g);
    CHECK(g->columns_live == 9);
    block3_stream_step(&s, g);   /* tick 3: due, five a step */
    CHECK(g->columns_live == 14);
    CHECK(settle(&s, g, 40) == (69 - 14 + 4) / 5 && g->columns_live == 69 && o.settled == 1);
    int bad = 0;
    for (int i = 1; i < o.n; i++) {   /* nearest first, ties by cz then cx */
        const Sint64 d0 = (Sint64)o.cx[i - 1] * o.cx[i - 1] + (Sint64)o.cz[i - 1] * o.cz[i - 1];
        const Sint64 d1 = (Sint64)o.cx[i] * o.cx[i] + (Sint64)o.cz[i] * o.cz[i];
        bad += d1 < d0 || (d1 == d0 && (o.cz[i] < o.cz[i - 1] || (o.cz[i] == o.cz[i - 1] && o.cx[i] < o.cx[i - 1])));
    }
    CHECK(o.n == 69 && bad == 0);
    int whole = 0;   /* the columns of the disc whose 8 neighbours are in it too: each made whole once */
    for (Sint32 cz = -4; cz <= 4; cz++) {
        for (Sint32 cx = -4; cx <= 4; cx++) {
            bool all = true;
            for (int k = 0; k < 9; k++) all = all && in_disc(cx + k % 3 - 1, cz + k / 3 - 1, 4);
            whole += all;
        }
    }
    CHECK(o.whole == whole && whole > 20);
    block3_stream_free(&s);
    SDL_free(g);
}

/* ---- A full pool, and pins ------------------------------------------------------------ */

/* A consumer that pins every column it is told of and unpins it in its unloading hook ('honest'), or never. */
typedef struct Pinner {
    bool honest;
    int  unpins;
} Pinner;

static void pin_loaded(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot, Uint32 near)
{
    (void)user;
    (void)cx;
    (void)cz;
    (void)near;
    block3_pin(g, slot);
}
static void pin_unloading(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    Pinner *p = user;
    (void)cx;
    (void)cz;
    if (!p->honest) return;
    block3_unpin(g, slot);
    p->unpins++;
}

static void test_full_pool(bool honest)
{
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 30, 30 * 12);
    REQUIRE(g != NULL);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(NULL, NULL);
    cfg.lead = 0;
    cfg.loads_per_tick = 1000;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    static Pinner p;
    p = (Pinner){ .honest = honest };
    REQUIRE(block3_stream_hook(&s, &(Block3StreamHooks){ .user = &p, .loaded = pin_loaded, .unloading = pin_unloading }));
    /* A ring of 69 in a pool of 30: the 30 nearest load, the rest are refused (nothing is farther). */
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 4, .keep = 40, .must = 0 });
    block3_stream_step(&s, g);
    CHECK(g->columns_live == 30 && s.state.refused > 0 && s.state.evicted == 0);
    for (Sint32 cz = -4; cz <= 4; cz++) {
        for (Sint32 cx = -4; cx <= 4; cx++) {   /* every column loaded is at least as near as every one missing */
            if (block3_find(g, cx, cz) >= 0 || !in_disc(cx, cz, 4)) continue;
            for (Uint32 k = 0; k < 30; k++) {
                const Block3Column *c = block3_column(g, k);
                CHECK(c != NULL && c->cx * c->cx + c->cz * c->cz <= cx * cx + cz * cz);
            }
        }
    }
    /* Far east (keep holds the old ones): the new ring evicts the old, farthest first. */
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 20 * 16 + 8, .z = 8, .radius = 4, .keep = 40, .must = 0 });
    for (int t = 0; t < 4; t++) block3_stream_step(&s, g);
    if (honest) {
        CHECK(s.state.evicted >= 30 && s.state.pinned_unloads == 0 && p.unpins == (int)s.state.evicted);
        CHECK(block3_find(g, 20, 0) >= 0 && block3_find(g, 0, 0) < 0);
    } else {
        CHECK(s.state.pinned_unloads > 0 && s.state.evicted == 0 && g->columns_live == 30);   /* counted, not waited for */
    }
    for (Uint32 k = 0; k < g->cfg.columns; k++) {
        if (block3_column(g, k) != NULL) block3_unpin(g, k);
    }
    block3_stream_free(&s);
    SDL_free(g);
}

/* ---- Edits kept ------------------------------------------------------------------------ */

static Uint64 column_hash(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    return slot < 0 ? 0 : block3_column(g, (Uint32)slot)->hash;
}

static void test_edits_kept(void)
{
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 160, 160 * 12);
    REQUIRE(g != NULL);
    static Block3MemStore m;
    REQUIRE(block3_memstore_init(&m, 256, 8u << 20));
    const Block3Store store = block3_memstore(&m);
    Block3Stream s;
    Block3StreamConfig cfg = config_for(&store, NULL);
    cfg.lead = 0;
    cfg.loads_per_tick = 1000;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 3, .keep = 1, .must = 1 });
    settle(&s, g, 5);
    const Uint64 plain = column_hash(g, 2, 0);
    CHECK(block3_set(g, 0, 10, 0, 6) && block3_set(g, 5, -60, 9, 0) && block3_set(g, 15, 40, 15, 7));
    const Uint64 edited = column_hash(g, 0, 0);
    CHECK(block3_stream_dirty(&s, g, (Uint32)block3_find(g, 0, 0)) && !block3_stream_dirty(&s, g, (Uint32)block3_find(g, 2, 0)));
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 40 * 16, .z = 8, .radius = 3, .keep = 1, .must = 1 });
    settle(&s, g, 5);
    CHECK(block3_find(g, 0, 0) < 0 && s.state.saved == 1 && m.count == 1 && block3_memstore_peek(&m, 0, 0, NULL) != NULL);
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 3, .keep = 1, .must = 1 });
    settle(&s, g, 5);
    CHECK(column_hash(g, 0, 0) == edited && column_hash(g, 2, 0) == plain);
    CHECK(block3_kind_of(block3_get(g, 0, 10, 0)) == 6 && m.found == 1);
    /* Loaded from the store and not touched since: not dirty, not written again. */
    CHECK(!block3_stream_dirty(&s, g, (Uint32)block3_find(g, 0, 0)));
    CHECK(block3_set(g, 1, 11, 1, 6) && block3_stream_dirty(&s, g, (Uint32)block3_find(g, 0, 0)));
    CHECK(block3_stream_save_all(&s, g) && s.state.saved == 2 && !block3_stream_dirty(&s, g, (Uint32)block3_find(g, 0, 0)));
    /* A damaged blob in the store: made from the seed, counted. */
    size_t len = 0;
    Uint8 *kept = (Uint8 *)(uintptr_t)block3_memstore_peek(&m, 0, 0, &len);
    kept[len / 2] ^= 0x40u;
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 40 * 16, .z = 8, .radius = 3, .keep = 1, .must = 1 });
    settle(&s, g, 5);
    block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = 8, .z = 8, .radius = 3, .keep = 1, .must = 1 });
    settle(&s, g, 5);
    CHECK(s.state.damaged == 1 && block3_find(g, 0, 0) >= 0 && block3_kind_of(block3_get(g, 0, 10, 0)) != 6);
    block3_stream_free(&s);
    block3_memstore_free(&m);
    SDL_free(g);
}

/* ---- THE RULE: the same World however the jobs run --------------------------------------- */

enum { FLIGHT_TICKS = 150 };

static SDL_AtomicInt g_delay_seed;

/* Sleeps a random 0 to 400 microseconds (a slow machine, a busy core). */
static void random_delay(Sint32 cx, Sint32 cz, int worker)
{
    Uint32 h = (Uint32)SDL_AddAtomicInt(&g_delay_seed, 1) * 2654435761u ^ (Uint32)cx * 40503u ^ (Uint32)cz * 9973u ^ (Uint32)worker;
    h ^= (Uint32)SDL_GetTicksNS();
    h = (h ^ (h >> 15)) * 2246822519u;
    SDL_DelayNS((Uint64)(h % 400u) * 1000u);
}

/* One flight: a point flying east and back and round, edits every few ticks,
 * a save point half way; each tick's World hash (the grid's and the state's)
 * into 'out'. 'workers' < 0: no queue at all. */
static void fly(int workers, bool slow, Uint64 out[FLIGHT_TICKS], Block3StreamState *end)
{
    static Jobs q;
    static Block3MemStore m;
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 140, 140 * 14);
    REQUIRE(g != NULL);
    REQUIRE(block3_memstore_init(&m, 512, 16u << 20));
    m.delay = slow ? 3 : 0;
    const Block3Store store = block3_memstore(&m);
    if (workers >= 0) REQUIRE(jobs_init(&q, workers, "stream test"));
    Block3Stream s;
    Block3StreamConfig cfg = config_for(&store, workers >= 0 ? &q : NULL);
    cfg.job_delay = slow ? random_delay : NULL;
    cfg.loads_per_tick = 4;
    cfg.lead = 3;
    cfg.works = 12;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    for (int t = 0; t < FLIGHT_TICKS; t++) {
        const float a = (float)t * 0.05f;
        const Sint32 x = (Sint32)(SDL_sinf(a) * 120.0f), z = (Sint32)((float)t * 1.5f) - 60;   /* about 2 columns a second at 60 Hz ... and back */
        block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = x, .z = z, .ahead_x = 32, .radius = 4, .keep = 1, .must = 1 });
        if (t > 40) block3_stream_point(&s, 1, &(Block3StreamPoint){ .x = -x, .z = 40, .radius = 3, .keep = 2, .must = 0 });
        block3_stream_step(&s, g);
        if (t % 7 == 3) (void)block3_set(g, x, (t % 40) - 20, z, (Block3Cell)(6 + t % 3));   /* in the must disc: always loaded */
        if (t == FLIGHT_TICKS / 2) block3_stream_save_begin(&s, g);
        out[t] = block3_hash(g) ^ (Uint64)s.state.request_count << 48 ^ (Uint64)s.state.loaded << 32 ^ s.state.unloaded;
    }
    *end = s.state;
    if (workers >= 1) {
        SDL_Log("  flight, %d workers%s: %u loaded, %u unloaded, %u saved; %llu jobs on workers, %llu here, %llu waits (%.1f ms), "
                "%llu abandoned, %llu read from the store", workers, slow ? " (slowed)" : "", (unsigned)s.state.loaded, (unsigned)s.state.unloaded,
                (unsigned)s.state.saved, (unsigned long long)s.machinery.jobs_run, (unsigned long long)s.machinery.inline_runs,
                (unsigned long long)s.machinery.waits, (double)s.machinery.wait_ns / 1e6, (unsigned long long)s.machinery.cancelled,
                (unsigned long long)s.machinery.store_reads);
    }
    CHECK(block3_stream_save_all(&s, g));
    block3_stream_free(&s);
    if (workers >= 0) {
        CHECK(jobs_busy(&q) == 0);   /* nothing left behind in the queue */
        jobs_shutdown(&q);
    }
    block3_memstore_free(&m);
    SDL_free(g);
}

static void test_same_world(void)
{
    static Uint64 ref[FLIGHT_TICKS], run[FLIGHT_TICKS];
    Block3StreamState ref_end, end;
    fly(-1, false, ref, &ref_end);
    CHECK(ref_end.loaded > 100 && ref_end.unloaded > 50 && ref_end.saved > 0);
    const int counts[] = { 0, 1, 4, 8 };
    for (int i = 0; i < 4; i++) {
        for (int slow = 0; slow <= 1; slow++) {
            fly(counts[i], slow != 0, run, &end);
            int first = -1;
            for (int t = 0; t < FLIGHT_TICKS && first < 0; t++) {
                if (run[t] != ref[t]) first = t;
            }
            CHECK(first < 0 && SDL_memcmp(&end, &ref_end, sizeof end) == 0);
            if (first >= 0) SDL_Log("  %d workers%s: the World parts at tick %d", counts[i], slow ? " (slowed)" : "", first);
        }
    }
}

/* ---- Abandoned works, a save while jobs run, no allocation --------------------------------- */

/* One edit made, to look for afterwards. */
typedef struct Edit {
    Sint32 x, y, z;
    Block3Cell cell;
} Edit;

/* The saved bytes of the columns dirty when a save point began. */
typedef struct Snapshot {
    Sint32 cx[16], cz[16];
    Uint8  bytes[16][4096 * 3];
    size_t len[16];
    int    n;
} Snapshot;

/* At a save point's start: every dirty column's bytes as they are (no edits follow). */
static void snapshot_dirty(const Block3Stream *s, const Block3Grid *g, Snapshot *snap)
{
    snap->n = 0;
    for (Uint32 slot = 0; slot < g->cfg.columns && snap->n < 16; slot++) {
        if (!block3_stream_dirty(s, g, slot)) continue;
        const Block3Column *c = block3_column(g, slot);
        snap->cx[snap->n] = c->cx;
        snap->cz[snap->n] = c->cz;
        snap->len[snap->n] = block3_column_save_slot(g, slot, snap->bytes[snap->n], sizeof snap->bytes[0]);
        CHECK(snap->len[snap->n] > 0);
        snap->n++;
    }
}

/* Every recorded edit (the last one at each cell) is in the store's blobs. */
static void check_edits_kept(const Block3MemStore *m, const Edit *edits, int count)
{
    Block3Grid *h = make_grid(SECTIONS, Y_MIN, 64, 64 * 14);
    REQUIRE(h != NULL);
    int missing = 0;
    for (int i = 0; i < count; i++) {
        const Sint32 cx = block3_floor16(edits[i].x), cz = block3_floor16(edits[i].z);
        size_t len = 0;
        const Uint8 *blob = block3_memstore_peek(m, cx, cz, &len);
        if (block3_find(h, cx, cz) < 0 && (blob == NULL || block3_column_load(h, blob, len) != BLOCK3_LOADED)) {
            missing++;
            continue;
        }
        bool later = false;   /* a later edit of the same cell decides */
        for (int j = i + 1; j < count; j++) later = later || (edits[j].x == edits[i].x && edits[j].y == edits[i].y && edits[j].z == edits[i].z);
        if (!later) missing += block3_get(h, edits[i].x, edits[i].y, edits[i].z) != edits[i].cell;
    }
    CHECK(missing == 0);
    SDL_free(h);
}

static void test_no_leaks(void)
{
    static Jobs q;
    static Block3MemStore m;
    static Snapshot snap;
    static Edit edits[64];
    Block3Grid *g = make_grid(SECTIONS, Y_MIN, 200, 200 * 14);
    REQUIRE(g != NULL);
    REQUIRE(block3_memstore_init(&m, 512, 16u << 20));
    m.delay = 2;
    const Block3Store store = block3_memstore(&m);
    REQUIRE(jobs_init(&q, 4, "stream test"));
    Block3Stream s;
    Block3StreamConfig cfg = config_for(&store, &q);
    cfg.job_delay = random_delay;
    cfg.lead = 20;   /* long enough that most works are abandoned before their columns are due */
    cfg.saves_per_tick = 1;
    REQUIRE(block3_stream_init(&s, &cfg, &g->cfg));
    const int before = SDL_GetNumAllocations();
    int count = 0, done_at = -1;
    for (int t = 0; t < 200; t++) {   /* back and forth across 40 columns, fast */
        const Sint32 x = ((t / 10) % 2 == 0 ? 1 : -1) * 20 * 16;
        block3_stream_point(&s, 0, &(Block3StreamPoint){ .x = x, .z = 0, .radius = 4, .keep = 0, .must = 1 });
        block3_stream_step(&s, g);
        if (t < 109 && t % 3 == 0 && count < 64) {
            const Edit e = { x - 16 + (t * 7) % 40, 5 + t % 7, (t * 5) % 16, (Block3Cell)(6 + t % 2) };   /* in the must disc's 3 columns */
            if (block3_set(g, e.x, e.y, e.z, e.cell)) edits[count++] = e;
        }
        if (t == 109) {   /* a save point while jobs run (requests and works in flight both ways) */
            snapshot_dirty(&s, g, &snap);
            block3_stream_save_begin(&s, g);
            CHECK(s.state.save_left == (Uint32)snap.n && snap.n >= 2 && s.machinery.works_busy > 0);
        }
        if (t > 109 && done_at < 0 && block3_stream_save_done(&s)) done_at = t;
    }
    CHECK(SDL_GetNumAllocations() == before);   /* nothing allocated in the steps */
    CHECK(s.machinery.cancelled > 0 && count > 20 && done_at > 109);
    for (int i = 0; i < snap.n; i++) {   /* the save point wrote each dirty column as it was when it began */
        size_t len = 0;
        const Uint8 *kept = block3_memstore_peek(&m, snap.cx[i], snap.cz[i], &len);
        CHECK(kept != NULL && len == snap.len[i] && SDL_memcmp(kept, snap.bytes[i], len) == 0);
    }
    check_edits_kept(&m, edits, count);
    block3_stream_point(&s, 0, NULL);   /* no point: everything goes */
    for (int t = 0; t < 5; t++) block3_stream_step(&s, g);
    CHECK(g->columns_live == 0 && s.state.request_count == 0);
    for (int t = 0; t < 10 && s.machinery.works_busy > 0; t++) {
        SDL_Delay(5);
        block3_stream_step(&s, g);
    }
    CHECK(s.machinery.works_busy == 0 && s.machinery.works_ready == 0);   /* every abandoned work came back */
    block3_stream_free(&s);
    CHECK(jobs_busy(&q) == 0);
    jobs_shutdown(&q);
    block3_memstore_free(&m);
    SDL_free(g);
}

int main(void)
{
    test_seen_load();
    test_memstore();
    test_ring();
    test_order();
    test_full_pool(true);
    test_full_pool(false);
    test_edits_kept();
    test_same_world();
    test_no_leaks();
    return test_finish();
}
