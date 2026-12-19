/* =============================================================================
 * tests/test_block3d_blob.c: a block grid's column as bytes
 * (physics/block3d_blob.h), headless, and the grid's speed
 *
 * A column with sections at every width (0 to 16 bits) is saved, unloaded,
 * loaded from its blob and saved again: the same bytes, the same cells, its
 * flags kept. Two histories that end on the same cells give the same bytes,
 * and a generator's draft packed on its own gives the bytes of the same
 * column saved from a grid. An empty column of 32 sections is 232 bytes. A
 * blob with any byte changed, cut short, of another version or another
 * height is refused and changes nothing; so is one for a column already
 * loaded or with no room. Last, a small measurement (printed, not checked:
 * a Debug build's numbers, with the sanitizers on).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_blob.h"
#include "physics/block3d_gen.h"

static Block3Draft g_draft;
static Uint8 blob[BLOCK3_BLOB_MAX(32)], blob2[BLOCK3_BLOB_MAX(32)];

static const Block3Layers LAND = {
    .top = 3, .under = 2, .deep = 1, .speck = 4, .water = 5, .ground_y = 2, .water_y = 0,
    .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.02f,
};

static Block3Grid *make_grid(Uint32 columns, Uint32 pages)
{
    const Block3Config cfg = block3_config(-256, 32, columns, pages);
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g != NULL && !block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    return g;
}

static void generate(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    block3_draft_begin(&g_draft, &g->cfg, cx, cz);
    block3_generate_layers(&LAND, 9, &g_draft);
}

/* Column (3, -2): generated, then sections made busy at 4, 8 and 16 bits. */
static void make_busy(Block3Grid *g)
{
    generate(g, 3, -2);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_LOADED);
    for (Uint32 i = 0; i < 300; i++) CHECK(block3_set(g, 48 + (Sint32)(i % 16), 100 + (Sint32)(i / 256), -32 + (Sint32)((i / 16) % 16), (Block3Cell)(i + 1)));
    for (Uint32 i = 0; i < 100; i++) CHECK(block3_set(g, 48 + (Sint32)(i % 16), 140, -32 + (Sint32)(i / 16), (Block3Cell)(i + 1)));
    for (Uint32 i = 0; i < 10; i++) CHECK(block3_set(g, 48 + (Sint32)i, 180, -32, (Block3Cell)(i + 1)));
}

static void test_round_trip(void)
{
    Block3Grid *g = make_grid(4, 200);
    REQUIRE(g != NULL);
    make_busy(g);
    const Block3Usage u = block3_usage(g);
    CHECK(u.by_bits[3] >= 1 && u.by_bits[4] >= 1 && u.by_bits[5] >= 1 && u.by_bits[0] >= 1);
    const Uint64 hash = block3_hash(g);
    static Block3Draft before;
    CHECK(block3_column_read(g, 3, -2, &before));
    const size_t n = block3_column_save(g, 3, -2, blob, sizeof blob);
    REQUIRE(n > BLOCK3_BLOB_HEADER);
    Block3BlobInfo info;
    CHECK(block3_blob_check(blob, n, &info) == BLOCK3_LOADED && info.cx == 3 && info.cz == -2 && info.flags == BLOCK3_EDITED);
    CHECK(info.bytes == n && info.hash == block3_column(g, (Uint32)block3_find(g, 3, -2))->hash);
    CHECK(block3_column_unload(g, 3, -2) && block3_hash(g) == 0 && g->pages_free == 200);
    CHECK(block3_column_load(g, blob, n) == BLOCK3_LOADED && block3_hash(g) == hash);
    CHECK(block3_usage(g).pages == u.pages);
    CHECK(block3_column_read(g, 3, -2, &g_draft) && SDL_memcmp(before.cell, g_draft.cell, sizeof before.cell[0] * 32) == 0);
    CHECK((block3_column(g, (Uint32)block3_find(g, 3, -2))->flags & BLOCK3_EDITED) != 0);
    CHECK(block3_column_save(g, 3, -2, blob2, sizeof blob2) == n && SDL_memcmp(blob, blob2, n) == 0);
    SDL_memset(blob2, 0, n);
    CHECK(block3_column_save_slot(g, (Uint32)block3_find(g, 3, -2), blob2, sizeof blob2) == n && SDL_memcmp(blob, blob2, n) == 0);
    CHECK(block3_column_save_slot(g, 3, blob2, sizeof blob2) == 0);   /* a free slot */
    CHECK(block3_column_save(g, 3, -2, blob2, n - 1) == 0 && block3_column_save(g, 4, -2, blob2, sizeof blob2) == 0);
    SDL_free(g);
}

static void test_canonical(void)
{
    Block3Grid *a = make_grid(2, 100), *b = make_grid(2, 100);
    REQUIRE(a != NULL && b != NULL);
    generate(a, 0, 0);
    const size_t packed = block3_draft_pack(&g_draft, false, blob2, sizeof blob2);
    CHECK(block3_column_load_draft(a, &g_draft, false) == BLOCK3_LOADED && block3_column_load_draft(b, &g_draft, false) == BLOCK3_LOADED);
    const size_t n = block3_column_save(a, 0, 0, blob, sizeof blob);
    CHECK(n == packed && SDL_memcmp(blob, blob2, n) == 0);   /* a draft packed on a job: the same bytes */
    /* b goes the long way round to the same cells: many values, then back. */
    for (Uint32 i = 0; i < 400; i++) CHECK(block3_set(b, (Sint32)(i % 16), (Sint32)(i / 16) - 20, 7, (Block3Cell)(1000 + i)));
    CHECK(block3_set(a, 1, 1, 1, 6) && block3_set(b, 1, 1, 1, 6));
    for (Uint32 i = 0; i < 400; i++) {
        const Sint32 x = (Sint32)(i % 16), y = (Sint32)(i / 16) - 20;
        CHECK(block3_set(b, x, y, 7, block3_get(a, x, y, 7)));
    }
    CHECK(block3_hash(a) == block3_hash(b));
    const size_t na = block3_column_save(a, 0, 0, blob, sizeof blob), nb = block3_column_save(b, 0, 0, blob2, sizeof blob2);
    CHECK(na == nb && SDL_memcmp(blob, blob2, na) == 0);
    /* An empty column: 40 bytes of header and 6 a section. */
    block3_draft_begin(&g_draft, &a->cfg, 5, 5);
    CHECK(block3_draft_pack(&g_draft, false, blob, sizeof blob) == 232 && block3_draft_pack(&g_draft, false, blob, 231) == 0);
    SDL_free(a);
    SDL_free(b);
}

static void test_refused(void)
{
    Block3Grid *g = make_grid(2, 200);
    REQUIRE(g != NULL);
    make_busy(g);
    const size_t n = block3_column_save(g, 3, -2, blob, sizeof blob);
    CHECK(block3_column_unload(g, 3, -2));
    CHECK(block3_column_load(g, blob, n - 1) == BLOCK3_BAD_BLOB && block3_column_load(g, blob, 10) == BLOCK3_BAD_BLOB);
    /* Every byte of the header and every 5th byte after, changed one at a time: refused, nothing loaded. */
    int loaded = 0;
    for (size_t k = 0; k < n; k += (k < BLOCK3_BLOB_HEADER ? 1 : 5)) {
        SDL_memcpy(blob2, blob, n);
        blob2[k] ^= (Uint8)(1u << (k % 8));
        loaded += block3_column_load(g, blob2, n) == BLOCK3_LOADED;
    }
    CHECK(loaded == 0 && g->columns_live == 0 && g->pages_free == 200 && block3_hash(g) == 0);
    SDL_memcpy(blob2, blob, n);
    blob2[4] = 2;
    CHECK(block3_column_load(g, blob2, n) == BLOCK3_WRONG_VERSION);
    /* Another height. */
    const Block3Config tall = block3_config(-256, 48, 1, 0);
    block3_draft_begin(&g_draft, &tall, 0, 0);
    const size_t m = block3_draft_pack(&g_draft, false, blob2, sizeof blob2);
    CHECK(m > 0 && block3_blob_check(blob2, m, NULL) == BLOCK3_LOADED && block3_column_load(g, blob2, m) == BLOCK3_WRONG_SHAPE);
    /* Already loaded; no slot. */
    CHECK(block3_column_load(g, blob, n) == BLOCK3_LOADED && block3_column_load(g, blob, n) == BLOCK3_ALREADY_LOADED);
    generate(g, 0, 0);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_LOADED);
    CHECK(block3_column_unload(g, 3, -2) && block3_column_load_draft(g, &g_draft, false) == BLOCK3_ALREADY_LOADED);
    generate(g, 1, 0);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_LOADED && block3_column_load(g, blob, n) == BLOCK3_NO_ROOM);
    CHECK(g->columns_live == 2 && block3_find(g, 3, -2) < 0);
    SDL_free(g);
}

/* ---- A measurement (printed) ------------------------------------------------------------- */

static double seconds_since(Uint64 t0)
{
    return (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
}

static void measure(void)
{
    enum { R = 8, SIDE = 2 * R + 1 };
    Block3Grid *g = make_grid(SIDE * SIDE, SIDE * SIDE * 24);
    REQUIRE(g != NULL);
    Uint64 t0 = SDL_GetPerformanceCounter();
    double gen = 0.0;
    for (Sint32 cz = -R; cz <= R; cz++) {
        for (Sint32 cx = -R; cx <= R; cx++) {
            const Uint64 t1 = SDL_GetPerformanceCounter();
            generate(g, cx, cz);
            const size_t n = block3_draft_pack(&g_draft, false, blob, sizeof blob);
            gen += seconds_since(t1);
            CHECK(block3_column_load(g, blob, n) == BLOCK3_LOADED);
        }
    }
    const double load = seconds_since(t0) - gen;
    const Block3Usage u = block3_usage(g);
    t0 = SDL_GetPerformanceCounter();
    Uint32 sum = 0;
    for (Sint32 i = 0; i < 2000000; i++) sum += block3_get(g, (i * 7) % 200 - 100, (i % 64) - 32, (i * 13) % 200 - 100);
    const double get = seconds_since(t0);
    t0 = SDL_GetPerformanceCounter();
    for (Sint32 i = 0; i < 200000; i++) (void)block3_set(g, (i * 7) % 200 - 100, (i % 64) - 32, (i * 13) % 200 - 100, (Block3Cell)(i % 5));
    const double set = seconds_since(t0);
    SDL_Log("block3 (this build): ring radius %d (%d columns, 512 tall): %.2f MB in use (%u pages), %.0f us a column generated and packed, "
            "%.0f us loaded; %.1f M gets/s, %.2f M sets/s (%u)",
            R, SIDE * SIDE, (double)u.bytes / 1048576.0, (unsigned)u.pages, gen * 1e6 / (SIDE * SIDE), load * 1e6 / (SIDE * SIDE),
            2.0 / get, 0.2 / set, (unsigned)(sum & 1u));
    SDL_free(g);
}

int main(void)
{
    test_round_trip();
    test_canonical();
    test_refused();
    measure();
    return test_finish();
}
