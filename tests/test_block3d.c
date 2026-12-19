/* =============================================================================
 * tests/test_block3d.c: the block grid (physics/block3d.h), headless
 *
 * Cells read back what was written across every section and column border,
 * at the top and bottom of the height and at the far ends of the coordinate
 * range (with the sanitizers on, so an overflow there fails the test);
 * palettes grow through every width and shrink back, a section filled,
 * emptied and filled again returning to 0 bits and giving every page back;
 * a long run of random edits matches a plain array cell for cell, and the
 * hash kept on every edit matches one made from scratch; the same cells
 * reached in another order (loads or edits) give the same hash; pools refuse
 * when full, count it, change nothing and take slots and pages back; the
 * dirty record names exactly the sections an edit touches; boxes, copies and
 * the padded section agree with block3_get; the table survives thousands of
 * loads and unloads; a copied block is a working grid; the kinds table is
 * checked; the plain generator is a pure function. Blobs: test_block3d_blob.c.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_internal.h"
#include "physics/block3d_kinds.h"

static Block3Draft g_draft;   /* 512 KB: static, never on the stack */

/* A grid of this shape from the heap (the caller frees it), or NULL. */
static Block3Grid *make_grid(Sint32 y_min, Uint32 sections, Uint32 columns, Uint32 pages)
{
    const Block3Config cfg = block3_config(y_min, sections, columns, pages);
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g != NULL && !block3_init(g, block3_bytes(&cfg), &cfg)) {
        SDL_free(g);
        return NULL;
    }
    return g;
}

static bool load_empty(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    block3_draft_begin(&g_draft, &g->cfg, cx, cz);
    return block3_column_load_draft(g, &g_draft, false) == BLOCK3_LOADED;
}

/* A small deterministic number stream for the random tests. */
static Uint32 next(Uint64 *state)
{
    *state = *state * 6364136223846793005ull + 1442695040888963407ull;
    return (Uint32)(*state >> 33);
}

/* The world's hash made from scratch: every loaded column read out and
 * loaded into a fresh grid of the same shape. */
static Uint64 hash_from_scratch(const Block3Grid *g)
{
    Block3Grid *fresh = make_grid(g->cfg.y_min, g->cfg.sections, g->cfg.columns, g->cfg.pages);
    if (fresh == NULL) return 0;
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        const Block3Column *c = block3_column(g, slot);
        if (c == NULL) continue;
        block3_column_read(g, c->cx, c->cz, &g_draft);
        CHECK(block3_column_load_draft(fresh, &g_draft, false) == BLOCK3_LOADED);
    }
    const Uint64 h = block3_hash(fresh);
    SDL_free(fresh);
    return h;
}

static const Block3Layers LAND = {
    .top = 3, .under = 2, .deep = 1, .speck = 4, .water = 5, .ground_y = 2, .water_y = 0,
    .under_depth = 3, .hills = 6.0f, .hill_size = 40.0f, .speck_chance = 0.02f,
};

static void load_generated(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    block3_draft_begin(&g_draft, &g->cfg, cx, cz);
    block3_generate_layers(&LAND, 5, &g_draft);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_LOADED);
}

/* ---- Arithmetic and making ------------------------------------------------------------ */

static void test_floor_and_sums(void)
{
    const Sint32 v[] = { -17, -16, -15, -1, 0, 1, 15, 16, 17, SDL_MIN_SINT32, SDL_MAX_SINT32 };
    for (size_t k = 0; k < SDL_arraysize(v); k++) {
        const Sint64 f = (Sint64)SDL_floor((double)v[k] / 16.0);
        CHECK(block3_floor16(v[k]) == f);
        CHECK((Sint64)block3_mod16(v[k]) == (Sint64)v[k] - f * 16);
    }
    Uint64 sum = 0;
    for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) sum += b3_weight(i);
    CHECK(sum == B3_UNIFORM_SUM);
    CHECK(BLOCK3_CELL(4095, 15) == 0xFFFF && block3_kind_of(BLOCK3_CELL(7, 3)) == 7 && block3_state_of(BLOCK3_CELL(7, 3)) == 3);
    CHECK(BLOCK3_TABLE_SIZE(1) == 2 && BLOCK3_TABLE_SIZE(3) == 8 && BLOCK3_TABLE_SIZE(4) == 8 && BLOCK3_TABLE_SIZE(1089) == 4096);
}

static void test_init_limits(void)
{
    static Uint64 small[64];
    Block3Config cfg = block3_config(0, 0, 4, 4);
    CHECK(!block3_init((Block3Grid *)(void *)small, sizeof small, &cfg));   /* no sections */
    cfg = block3_config(0, BLOCK3_MAX_SECTIONS + 1, 4, 4);
    CHECK(!block3_init((Block3Grid *)(void *)small, sizeof small, &cfg));
    cfg = block3_config(SDL_MAX_SINT32 - 100, 32, 4, 4);                 /* the top past the range */
    CHECK(!block3_init((Block3Grid *)(void *)small, sizeof small, &cfg));
    cfg = block3_config(-256, 32, 4, 4);
    CHECK(block3_bytes(&cfg) == BLOCK3_BYTES(4, 32, 4));
    CHECK(!block3_init((Block3Grid *)(void *)small, sizeof small, &cfg));   /* too small a block */
    Block3Grid *g = make_grid(-256, 32, 4, 4);
    REQUIRE(g != NULL);
    CHECK(g->table_size == 8 && g->pages_free == 4 && block3_hash(g) == 0);
    CHECK(block3_get(g, 0, 0, 0) == 0 && !block3_has(g, 0, 0, 0));
    SDL_free(g);
}

/* ---- Cells across borders and at the extremes ------------------------------------------------ */

static void test_borders(void)
{
    Block3Grid *g = make_grid(-256, 32, 16, 512);   /* 96 sections touched, at 4 bits: 384 pages */
    REQUIRE(g != NULL);
    g->cfg.below = BLOCK3_CELL(9, 0);
    g->cfg.above = BLOCK3_CELL(10, 0);
    g->cfg.unloaded = BLOCK3_CELL(11, 0);
    for (Sint32 cz = -2; cz <= 1; cz++)
        for (Sint32 cx = -2; cx <= 1; cx++) CHECK(load_empty(g, cx, cz));
    const Sint32 xs[] = { -32, -17, -16, -1, 0, 15, 16, 31 };
    const Sint32 ys[] = { -256, -241, -240, -1, 0, 15, 16, 255 };
    Uint32 n = 1;
    for (int a = 0; a < 8; a++)
        for (int b = 0; b < 8; b++)
            for (int c = 0; c < 8; c++) CHECK(block3_set(g, xs[a], ys[b], xs[c], (Block3Cell)(n++)));
    n = 1;
    for (int a = 0; a < 8; a++)
        for (int b = 0; b < 8; b++)
            for (int c = 0; c < 8; c++) CHECK(block3_get(g, xs[a], ys[b], xs[c]) == (Block3Cell)(n++));
    Block3Cell six[6];
    block3_neighbours(g, -1, -1, 0, six);   /* (-1, -1, 0) is xs[3], ys[3], xs[4] */
    CHECK(six[1] == block3_get(g, 0, -1, 0) && six[3] == block3_get(g, -1, 0, 0) && six[4] == block3_get(g, -1, -1, -1));
    CHECK(six[1] == (Block3Cell)(1 + (4 * 8 + 3) * 8 + 4) && six[3] == (Block3Cell)(1 + (3 * 8 + 4) * 8 + 4));
    CHECK(block3_get(g, 0, -257, 0) == g->cfg.below && block3_get(g, 0, 256, 0) == g->cfg.above);
    CHECK(block3_get(g, 32, 0, 0) == g->cfg.unloaded && !block3_set(g, 32, 0, 0, 1) && !block3_set(g, 0, 256, 0, 1));
    block3_neighbours(g, 0, 255, 0, six);
    CHECK(six[3] == g->cfg.above);
    CHECK(hash_from_scratch(g) == block3_hash(g));
    SDL_free(g);
}

/* A world taller than 512: bedrock at -256, sky up to +511 (48 sections). The
 * sky's sections cost a header each and no page. */
static void test_tall_world(void)
{
    Block3Grid *g = make_grid(-256, 48, 4, 64);
    REQUIRE(g != NULL);
    load_generated(g, 0, 0);
    CHECK(block3_set(g, 1, -256, 1, 7) && block3_set(g, 1, 511, 1, 8) && block3_set(g, 1, 300, 1, 9));
    CHECK(block3_get(g, 1, -256, 1) == 7 && block3_get(g, 1, 511, 1) == 8 && block3_get(g, 1, 300, 1) == 9);
    CHECK(!block3_has(g, 1, 512, 1) && !block3_has(g, 1, -257, 1));
    CHECK(block3_set(g, 1, 511, 1, 0) && block3_set(g, 1, 300, 1, 0));
    const Block3Usage u = block3_usage(g);
    int sky_pages = 0;
    for (Uint32 sy = 18; sy < 48; sy++) sky_pages += (int)block3_section_pages(block3_section(g, 0, sy)->bits);
    CHECK(u.sections == 48 && sky_pages == 0 && u.by_bits[0] >= 30);
    CHECK(block3_hash(g) == hash_from_scratch(g));
    SDL_free(g);
}

static void test_extremes(void)
{
    Block3Grid *g = make_grid(SDL_MAX_SINT32 - 32 * 16 + 1, 32, 8, 64);   /* a height that ends at the top of the range */
    REQUIRE(g != NULL);
    const Sint32 lo = BLOCK3_COLUMN_MIN, hi = BLOCK3_COLUMN_MAX;
    CHECK(load_empty(g, lo, lo) && load_empty(g, hi, hi) && load_empty(g, lo, hi));
    CHECK(!load_empty(g, lo - 1, 0) && !load_empty(g, 0, hi + 1));   /* outside the range: refused */
    block3_draft_begin(&g_draft, &g->cfg, hi + 1, 0);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_OUT_OF_RANGE);
    const Sint32 x0 = lo * 16, x1 = hi * 16 + 15, ytop = SDL_MAX_SINT32;
    CHECK(block3_set(g, x0, ytop, x0, 5) && block3_get(g, x0, ytop, x0) == 5);
    CHECK(block3_set(g, x1, ytop, x1, 6) && block3_get(g, x1, ytop, x1) == 6);
    CHECK(block3_set(g, x0, g->cfg.y_min, x1, 7) && block3_get(g, x0, g->cfg.y_min, x1) == 7);
    Block3Cell six[6];
    block3_neighbours(g, x1, ytop, x1, six);   /* +x, +y and +z are past the range: no overflow */
    CHECK(six[1] == 0 && six[3] == 0 && six[5] == 0 && six[2] == 0);
    CHECK(block3_get(g, SDL_MIN_SINT32, 0, SDL_MAX_SINT32) == 0 && !block3_has(g, SDL_MAX_SINT32, ytop, SDL_MIN_SINT32));
    Block3Cell box[8];
    CHECK(block3_copy_out(g, (Block3Pos){ x1 - 1, ytop - 1, x1 - 1 }, (Block3Pos){ x1, ytop, x1 }, box, 8) && box[7] == 6);
    CHECK(block3_fill(g, (Block3Pos){ x1, ytop, x1 }, (Block3Pos){ x1 - 3, ytop - 3, x1 - 3 }, 8) == 64);
    CHECK(hash_from_scratch(g) == block3_hash(g));
    SDL_free(g);
}

/* ---- Palettes ------------------------------------------------------------------------------ */

/* Sets the cell at section index 'i' of column (0, 0), whose single section starts at y = 0. */
static bool set_index(Block3Grid *g, Uint32 i, Block3Cell v)
{
    return block3_set(g, (Sint32)(i & 15u), (Sint32)(i >> 8), (Sint32)((i >> 4) & 15u), v);
}

static void test_palette_ladder(void)
{
    Block3Grid *g = make_grid(0, 1, 1, 64);
    REQUIRE(g != NULL && load_empty(g, 0, 0));
    const Block3Section *s = block3_section(g, 0, 0);
    REQUIRE(s != NULL);
    static Block3Cell shadow[BLOCK3_SECTION_CELLS];
    SDL_memset(shadow, 0, sizeof shadow);
    const Uint32 widths[] = { 1, 2, 4, 8, 16 }, at_values[] = { 2, 3, 5, 17, 257 };   /* distinct values (air too) that need each */
    Uint32 values = 1;
    for (int step = 0; step < 5; step++) {
        while (values < at_values[step]) {
            const Uint32 i = values * 13u % BLOCK3_SECTION_CELLS;   /* 13 and 4096 share no factor: every i differs */
            CHECK(set_index(g, i, (Block3Cell)values));
            shadow[i] = (Block3Cell)values++;
        }
        CHECK(s->bits == widths[step] && block3_usage(g).pages == block3_section_pages(widths[step]));
        Block3Cell now[BLOCK3_SECTION_CELLS];
        block3_section_read(g, 0, 0, now);
        CHECK(SDL_memcmp(now, shadow, sizeof now) == 0);
    }
    CHECK(s->filled == 256);
    /* At 16 bits the values are counted after 512 changes: 224 cells cleared,
     * one cell set back and forth 288 times, and 33 values are left: 8 bits. */
    for (Uint32 v = 256; v > 32; v--) CHECK(set_index(g, v * 13u % BLOCK3_SECTION_CELLS, 0));
    CHECK(s->bits == 16);
    for (int k = 0; k < 288; k++) CHECK(set_index(g, 13u, (Block3Cell)(2 - (k % 2))));
    CHECK(s->bits == 8 && block3_get(g, 13, 0, 0) == 1);
    /* Down the ladder as values die (air is one): 16 left -> 4 bits; 4 -> 2 bits; 2 stay at 2 bits; 1 -> 0 bits. */
    for (Uint32 v = 32; v >= 16; v--) CHECK(set_index(g, v * 13u % BLOCK3_SECTION_CELLS, 0));
    CHECK(s->bits == 4 && s->used == 16);
    for (Uint32 v = 15; v >= 4; v--) CHECK(set_index(g, v * 13u % BLOCK3_SECTION_CELLS, 0));
    CHECK(s->bits == 2 && s->used == 4);
    CHECK(set_index(g, 3u * 13u, 0) && s->bits == 2 && s->used == 3);
    CHECK(set_index(g, 2u * 13u, 0) && s->bits == 2 && s->used == 2);
    CHECK(set_index(g, 1u * 13u, 0) && s->bits == 0 && s->hash == 0 && s->filled == 0);
    CHECK(g->pages_free == 64 && block3_hash(g) == hash_from_scratch(g));
    SDL_free(g);
}

static void test_fill_empty_refill(void)
{
    Block3Grid *g = make_grid(0, 2, 2, 32);
    REQUIRE(g != NULL && load_empty(g, 0, 0));
    const Block3Section *s = block3_section(g, 0, 1);
    REQUIRE(s != NULL);
    const Uint64 empty_hash = block3_hash(g);
    for (int round = 0; round < 2; round++) {
        for (Sint32 y = 16; y < 32; y++)
            for (Sint32 z = 0; z < 16; z++)
                for (Sint32 x = 0; x < 16; x++) CHECK(block3_set(g, x, y, z, 3));
        CHECK(s->bits == 0 && s->palette[0] == 3 && s->filled == BLOCK3_SECTION_CELLS && g->pages_free == 32);
        for (Sint32 y = 16; y < 32; y++)
            for (Sint32 z = 0; z < 16; z++)
                for (Sint32 x = 0; x < 16; x++) CHECK(block3_set(g, x, y, z, 0));
        CHECK(s->bits == 0 && s->palette[0] == 0 && g->pages_free == 32 && block3_hash(g) == empty_hash);
    }
    CHECK(block3_fill(g, (Block3Pos){ 0, 16, 0 }, (Block3Pos){ 15, 31, 15 }, 4) == BLOCK3_SECTION_CELLS && s->bits == 0);
    CHECK(block3_fill(g, (Block3Pos){ 0, 16, 0 }, (Block3Pos){ 15, 31, 15 }, 0) == BLOCK3_SECTION_CELLS && block3_hash(g) == empty_hash);
    SDL_free(g);
}

/* Random edits of a small world against a plain array of its cells. */
static void test_random_against_shadow(void)
{
    enum { W = 32, H = 48, D = 16 };   /* two columns, three sections */
    static Block3Cell shadow[H][D][W];
    SDL_memset(shadow, 0, sizeof shadow);
    Block3Grid *g = make_grid(-16, 3, 2, 200);
    REQUIRE(g != NULL && load_empty(g, 0, 0) && load_empty(g, 1, 0));
    Uint64 rng = 77;
    for (int k = 0; k < 60000; k++) {
        const Uint32 r = next(&rng);
        const Sint32 x = (Sint32)(r % W), y = (Sint32)((r / W) % H), z = (Sint32)((r / (W * H)) % D);
        const Uint32 pick = next(&rng);
        const Block3Cell v = (pick % 4 == 0) ? 0 : (k < 30000 ? (Block3Cell)(pick % 6) : (Block3Cell)(pick % 400));
        CHECK(block3_set(g, x, y - 16, z, v));
        shadow[y][z][x] = v;
        if (k % 10000 == 9999) CHECK(block3_hash(g) == hash_from_scratch(g));
    }
    int wrong = 0;
    for (Sint32 y = 0; y < H; y++)
        for (Sint32 z = 0; z < D; z++)
            for (Sint32 x = 0; x < W; x++) wrong += block3_get(g, x, y - 16, z) != shadow[y][z][x];
    CHECK(wrong == 0);
    CHECK(g->refused_cells == 0 && g->repacks > 0);
    SDL_free(g);
}

/* ---- Order does not matter ------------------------------------------------------------------- */

static void test_hash_order(void)
{
    Block3Grid *a = make_grid(-64, 8, 8, 400), *b = make_grid(-64, 8, 8, 400);
    REQUIRE(a != NULL && b != NULL);
    const Sint32 at[4][2] = { { 0, 0 }, { 1, 0 }, { -1, 3 }, { 7, -9 } };
    for (int k = 0; k < 4; k++) load_generated(a, at[k][0], at[k][1]);
    for (int k = 3; k >= 0; k--) load_generated(b, at[(k + 2) % 4][0], at[(k + 2) % 4][1]);
    CHECK(block3_hash(a) == block3_hash(b) && block3_hash(a) != 0);
    /* The same cells by different edits: b takes a detour through other values. */
    CHECK(block3_set(a, 3, 1, 4, 9) && block3_set(a, 17, -2, 5, 8));
    CHECK(block3_set(b, 17, -2, 5, 300) && block3_set(b, 3, 1, 4, 7) && block3_set(b, 17, -2, 5, 8) && block3_set(b, 3, 1, 4, 9));
    CHECK(block3_hash(a) == block3_hash(b) && block3_hash(a) == hash_from_scratch(a));
    /* Unloaded and loaded again (the same column), the hash returns. */
    const Uint64 before = block3_hash(a);
    CHECK(block3_column_read(a, -1, 3, &g_draft) && block3_column_unload(a, -1, 3));
    CHECK(block3_hash(a) != before && block3_column_load_draft(a, &g_draft, true) == BLOCK3_LOADED && block3_hash(a) == before);
    /* A different cell gives a different hash. */
    CHECK(block3_set(b, 3, 1, 4, 10) && block3_hash(a) != block3_hash(b));
    SDL_free(a);
    SDL_free(b);
}

/* ---- Pools ---------------------------------------------------------------------------------- */

static void test_pools(void)
{
    Block3Grid *g = make_grid(0, 2, 2, 6);
    REQUIRE(g != NULL);
    CHECK(load_empty(g, 0, 0) && load_empty(g, 5, 5));
    CHECK(!load_empty(g, 1, 0) && g->refused_columns == 1 && g->columns_live == 2);
    CHECK(block3_column_unload(g, 0, 0) && load_empty(g, 1, 0) && block3_find(g, 1, 0) == 0);   /* slot 0 again */
    /* Pages: one section at 4 bits takes 4, a second section at 2 bits takes 2; the next re-pack is refused. */
    for (Block3Cell v = 1; v <= 5; v++) CHECK(block3_set(g, 16, 0, (Sint32)v, v));
    CHECK(block3_section(g, 0, 0)->bits == 4 && g->pages_free == 2);
    for (Block3Cell v = 1; v <= 3; v++) CHECK(block3_set(g, 16, 16, (Sint32)v, v));
    CHECK(g->pages_free == 0);
    const Uint64 h = block3_hash(g);
    CHECK(!block3_set(g, 16, 16, 9, 4) && g->refused_cells == 1 && block3_get(g, 16, 16, 9) == 0 && block3_hash(g) == h);
    CHECK(!block3_set(g, 80, 0, 80, 1) && g->refused_cells == 2);   /* the other column: no page for 1 bit */
    block3_draft_begin(&g_draft, &g->cfg, 2, 0);   /* beside column (1, 0): a failed load must not stamp it */
    g_draft.cell[0][0] = 1;
    CHECK(block3_column_unload(g, 5, 5));
    const Uint32 m = block3_mark(g);
    CHECK(block3_column_load_draft(g, &g_draft, false) == BLOCK3_NO_ROOM);
    CHECK(g->columns_live == 1 && block3_find(g, 2, 0) < 0 && g->pages_free == 0);
    Uint32 cursor = 0;
    Block3Change change;
    CHECK(!block3_next_change(g, m, &cursor, &change));
    /* Pinned: no unload; an edit is made but counted. */
    block3_pin(g, 0);
    CHECK(!block3_column_unload(g, 1, 0) && block3_set(g, 16, 0, 1, 2) && g->pinned_writes == 1);
    block3_unpin(g, 0);
    CHECK(block3_column_unload(g, 1, 0) && g->pages_free == 6 && g->columns_live == 0 && block3_hash(g) == 0);
    SDL_free(g);
}

/* ---- The dirty record ---------------------------------------------------------------------- */

/* How many sections changed since 'm', and how many of those for their own cells. */
static int changes(const Block3Grid *g, Uint32 m, int *own)
{
    Uint32 cursor = 0;
    Block3Change c;
    int n = 0;
    *own = 0;
    while (block3_next_change(g, m, &cursor, &c)) {
        n++;
        *own += c.cells;
    }
    return n;
}

static void test_dirty(void)
{
    Block3Grid *g = make_grid(0, 4, 9, 64);
    REQUIRE(g != NULL);
    for (Sint32 cz = -1; cz <= 1; cz++)
        for (Sint32 cx = -1; cx <= 1; cx++) CHECK(load_empty(g, cx, cz));
    int own;
    CHECK(changes(g, 0, &own) == 36 && own == 36);
    Uint32 m = block3_mark(g);
    CHECK(changes(g, m, &own) == 0);
    CHECK(block3_set(g, 5, 20, 7, 1));   /* inside section 1 of column (0, 0): only it */
    Uint32 cursor = 0;
    Block3Change c;
    CHECK(block3_next_change(g, m, &cursor, &c) && c.cx == 0 && c.cz == 0 && c.sy == 1 && c.cells && !c.near);
    CHECK(!block3_next_change(g, m, &cursor, &c));
    m = block3_mark(g);
    CHECK(block3_set(g, 0, 16, 0, 1));   /* a corner of section 1: 7 sections across it */
    CHECK(changes(g, m, &own) == 8 && own == 1);
    m = block3_mark(g);
    CHECK(block3_set(g, 15, 63, 15, 1));   /* the top corner: nothing above, so 3 across */
    CHECK(changes(g, m, &own) == 4 && own == 1);
    m = block3_mark(g);
    CHECK(block3_set(g, 15, 63, 15, 1) && changes(g, m, &own) == 0);   /* no change, no stamp */
    CHECK(block3_column_unload(g, 1, 1) && changes(g, m, &own) == 12 && own == 0);   /* its 3 neighbours, all 4 sections */
    m = block3_mark(g);
    CHECK(load_empty(g, 1, 1) && changes(g, m, &own) == 16 && own == 4);
    const Block3Column *col = block3_column(g, (Uint32)block3_find(g, 0, 0));
    CHECK(col != NULL && (col->flags & BLOCK3_EDITED) && col->edit_version > 0);
    CHECK(block3_column(g, (Uint32)block3_find(g, 1, 1))->flags == 0);
    SDL_free(g);
}

/* ---- Boxes and the padded section --------------------------------------------------------------- */

static void test_regions(void)
{
    Block3Grid *g = make_grid(-32, 4, 9, 300);
    REQUIRE(g != NULL);
    for (Sint32 cz = -1; cz <= 1; cz++)
        for (Sint32 cx = -1; cx <= 1; cx++) load_generated(g, cx, cz);
    const Block3Pos lo = { -5, -20, -3 }, hi = { 20, 3, 18 };
    const Sint64 filled = block3_fill(g, hi, lo, 6);   /* corners either way round */
    CHECK(filled > 0 && filled <= 26 * 24 * 22 && block3_get(g, -5, -20, -3) == 6 && block3_get(g, 20, 3, 18) == 6);
    CHECK(block3_hash(g) == hash_from_scratch(g));
    static Block3Cell box[30 * 30 * 30], back[30 * 30 * 30];
    const Block3Pos a = { -20, -40, -10 }, b = { 5, -14, 12 };   /* past the bottom, into column -2 (not loaded) */
    REQUIRE(block3_copy_out(g, a, b, box, SDL_arraysize(box)));
    size_t k = 0, wrong = 0;
    for (Sint32 y = a.y; y <= b.y; y++)
        for (Sint32 z = a.z; z <= b.z; z++)
            for (Sint32 x = a.x; x <= b.x; x++) wrong += box[k++] != block3_get(g, x, y, z);
    CHECK(wrong == 0);
    CHECK(!block3_copy_out(g, a, b, box, 10));
    for (size_t i = 0; i < k; i++) box[i] = (Block3Cell)(i % 7);
    CHECK(block3_copy_in(g, a, b, box, k) > 0);
    REQUIRE(block3_copy_out(g, a, b, back, SDL_arraysize(back)));
    k = 0;
    wrong = 0;
    for (Sint32 y = a.y; y <= b.y; y++)
        for (Sint32 z = a.z; z <= b.z; z++)
            for (Sint32 x = a.x; x <= b.x; x++, k++) wrong += block3_has(g, x, y, z) && back[k] != box[k];
    CHECK(wrong == 0 && block3_hash(g) == hash_from_scratch(g));
    /* The padded section equals block3_get everywhere, borders and corners too. */
    static Block3Cell pad[BLOCK3_PADDED_CELLS];
    for (Uint32 sy = 0; sy < 4; sy += 3) {
        const Block3Near near = block3_near(g, 1, 0);   /* column (2, *) not loaded: its side reads 'unloaded' */
        block3_near_padded(g, &near, sy, pad);
        wrong = 0;
        for (int y = -1; y <= 16; y++)
            for (int z = -1; z <= 16; z++)
                for (int x = -1; x <= 16; x++)
                    wrong += pad[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)] != block3_get(g, 16 + x, -32 + (Sint32)sy * 16 + y, z);
        CHECK(wrong == 0);
    }
    SDL_free(g);
}

/* ---- The table, copies, kinds, the generator ---------------------------------------------------- */

static void test_table_churn(void)
{
    enum { POOL = 48, SPAN = 12 };
    Block3Grid *g = make_grid(0, 1, POOL, 0);
    REQUIRE(g != NULL);
    static bool in[SPAN][SPAN];
    SDL_memset(in, 0, sizeof in);
    Uint64 rng = 5;
    int wrong = 0;
    for (int k = 0; k < 4000; k++) {
        const Uint32 r = next(&rng);
        const Sint32 cx = (Sint32)(r % SPAN) - 6, cz = (Sint32)((r / SPAN) % SPAN) - 6;
        bool *was = &in[cz + 6][cx + 6];
        if (*was) {
            wrong += !block3_column_unload(g, cx, cz);
            *was = false;
        } else if (g->columns_live < POOL) {
            wrong += !load_empty(g, cx, cz);
            *was = true;
        }
        for (Sint32 z = 0; z < SPAN; z++)
            for (Sint32 x = 0; x < SPAN; x++) wrong += (block3_find(g, x - 6, z - 6) >= 0) != in[z][x];
    }
    CHECK(wrong == 0);
    SDL_free(g);
}

static void test_copy_is_a_grid(void)
{
    Block3Grid *a = make_grid(-16, 2, 4, 40), *b = make_grid(-16, 2, 4, 40);
    REQUIRE(a != NULL && b != NULL);
    for (int k = 0; k < 2; k++) {
        Block3Grid *g = k == 0 ? a : b;
        load_generated(g, 0, 0);
        load_generated(g, 0, 1);
        CHECK(block3_set(g, 3, 4, 5, 77) && block3_fill(g, (Block3Pos){ 0, -16, 0 }, (Block3Pos){ 15, -1, 15 }, 1) > 0);
    }
    CHECK(SDL_memcmp(a, b, a->bytes) == 0);   /* the same calls: the same bytes */
    SDL_memcpy(b, a, a->bytes);
    CHECK(block3_set(b, 3, 4, 20, 9) && block3_get(b, 3, 4, 20) == 9 && block3_get(a, 3, 4, 20) != 9 && block3_get(b, 3, 4, 5) == 77);
    SDL_free(a);
    SDL_free(b);
}

static void test_kinds(void)
{
    Block3Kind k[3];
    SDL_zeroa(k);
    SDL_strlcpy(k[0].name, "air", sizeof k[0].name);
    SDL_strlcpy(k[1].name, "stone", sizeof k[1].name);
    k[1].flags = BLOCK3_SOLID;
    k[1].sight = BLOCK3_SIGHT_OPAQUE;
    SDL_strlcpy(k[2].name, "lamp", sizeof k[2].name);
    k[2].light = 15;
    CHECK(block3_kinds_check(k, 3));
    CHECK(block3_is_solid(k, 3, BLOCK3_CELL(1, 4)) && !block3_is_solid(k, 3, 0) && block3_sight(k, 3, 1) == BLOCK3_SIGHT_OPAQUE);
    CHECK(block3_is_solid(k, 3, 3) && SDL_strcmp(block3_kind(k, 3, 3)->name, "unknown") == 0);   /* past the table */
    k[2].light = 16;
    CHECK(!block3_kinds_check(k, 3));
    k[2].light = 0;
    k[0].flags = BLOCK3_SOLID;
    CHECK(!block3_kinds_check(k, 3));
    k[0].flags = 0;
    k[1].name[0] = '\0';
    CHECK(!block3_kinds_check(k, 3) && !block3_kinds_check(k, 0));
}

static void test_generator(void)
{
    static Block3Draft again;
    const Block3Config cfg = block3_config(-64, 8, 1, 0);
    block3_draft_begin(&g_draft, &cfg, -3, 2);
    block3_generate_layers(&LAND, 11, &g_draft);
    block3_draft_begin(&again, &cfg, -3, 2);
    block3_generate_layers(&LAND, 11, &again);
    CHECK(SDL_memcmp(g_draft.cell, again.cell, sizeof g_draft.cell[0] * 8) == 0);
    const Sint32 top = block3_layers_top(&LAND, 11, -48 + 5, 32 + 6);
    CHECK(block3_draft_get(&g_draft, 5, top, 6) == LAND.top && block3_draft_get(&g_draft, 5, top - 2, 6) == LAND.under);
    CHECK(block3_draft_get(&g_draft, 5, top + 1, 6) == (top + 1 <= LAND.water_y ? LAND.water : 0));
    CHECK(block3_draft_get(&g_draft, 5, -64, 6) == LAND.deep || block3_draft_get(&g_draft, 5, -64, 6) == LAND.speck);
    int tops = 0;
    for (Sint32 x = 0; x < 64; x++) tops += block3_layers_top(&LAND, 11, x, 0) != block3_layers_top(&LAND, 11, 0, 0);
    CHECK(tops > 0);   /* hills, not a plain */
    block3_draft_begin(&again, &cfg, -3, 3);
    block3_generate_layers(&LAND, 11, &again);
    CHECK(SDL_memcmp(g_draft.cell, again.cell, sizeof g_draft.cell[0] * 8) != 0);
}

int main(void)
{
    test_floor_and_sums();
    test_init_limits();
    test_borders();
    test_tall_world();
    test_extremes();
    test_palette_ladder();
    test_fill_empty_refill();
    test_random_against_shadow();
    test_hash_order();
    test_pools();
    test_dirty();
    test_regions();
    test_table_churn();
    test_copy_is_a_grid();
    test_kinds();
    test_generator();
    return test_finish();
}
