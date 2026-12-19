/* =============================================================================
 * tests/test_blocklight3d.c: the block light (physics/blocklight3d.h): its
 * rule in plain cases, its storage and its reads, headless
 *
 * Open sky is 15 down to the ground; under a roof the sky's light falls by
 * one a cell from the roof's edge; through water (dims 2) by three, through
 * leaves (dims 1) by two, through glass not at all; a lamp of 14 in clear air
 * lights a diamond out to 13 cells, across column borders, and less through
 * water. Open sky and solid rock keep no page; the light read as 0 .. 1 and
 * combined with a daylight is what a spawner reckons; the padded read
 * agrees with the cell reads; a lamp placed two sections away from a
 * section stamps that section's light as changed (for a mesher) when its
 * light reaches it; the hash kept on every write equals one made afresh; a
 * copied block is a working light. Last, a measurement (printed, not
 * checked): a column lit at load (open land, a forest, a cave system), a
 * mend, and the memory of a ring. The queues, the order of loads, the jobs
 * and the brute-force reference over thousands of worlds:
 * test_blocklight3d_flow.c.
 * ============================================================================= */

#include "test_common.h"

#include "physics/block3d_gen.h"
#include "physics/blocklight3d_internal.h"
#include "test_blocklight3d_world.h"

enum { BIG_QUEUE = 1 << 16 };

/* A world: stone up to y = 3, air above; and what each test adds. */
typedef enum Shape { FLAT, ROOF, CAVITY, POND, CANOPY } Shape;
static Shape g_shape;

static Block3Cell shaped(Uint64 seed, Sint32 y_min, Uint32 height, Sint32 x, Sint32 y, Sint32 z)
{
    (void)seed;
    (void)y_min;
    (void)height;
    switch (g_shape) {
    case ROOF: if (y == 10 && z >= 16) return K_STONE; break;
    case CAVITY:   /* stone everywhere but a cavity; a lamp of 14 (a torch) at its middle, water beyond z = 30 */
        if (x < 1 || x > 46 || z < 1 || z > 46 || y < 1 || y > 30) return K_STONE;
        if (x == 24 && y == 15 && z == 24) return K_TORCH;
        return z > 30 ? K_WATER : K_AIR;
    case POND: if (y >= 4 && y <= 8) return K_WATER; break;
    case CANOPY:
        if (y == 12) return K_LEAVES;
        if (y == 20) return K_GLASS;
        break;
    default: break;
    }
    return y <= 3 ? K_STONE : K_AIR;
}

/* A 3 x 3 patch of world 'shape', 32 cells tall (y 0 .. 31), lit and settled. */
static bool make_patch(TestLight *t, Shape shape)
{
    g_shape = shape;
    if (!tl_make(t, 0, 2, 16, 64, BIG_QUEUE, -1)) return false;
    for (Sint32 cz = 0; cz < 3; cz++) {
        for (Sint32 cx = 0; cx < 3; cx++) {
            if (!tl_load(t, shaped, cx, cz)) return false;
        }
    }
    blocklight3_settle(t->L, &t->work, t->g, 1000);
    return blocklight3_idle(t->L);
}

static Uint32 sky_at(const TestLight *t, Sint32 x, Sint32 y, Sint32 z) { return blocklight3_get(t->L, t->g, x, y, z).sky; }
static Uint32 block_at(const TestLight *t, Sint32 x, Sint32 y, Sint32 z) { return blocklight3_get(t->L, t->g, x, y, z).block; }

static void test_open_sky_and_roof(void)
{
    TestLight t;
    REQUIRE(make_patch(&t, FLAT));
    bool open = true;
    for (Sint32 y = 4; y < 32; y++) open = open && sky_at(&t, 5, y, 40) == 15 && sky_at(&t, 47, y, 0) == 15;
    CHECK(open && sky_at(&t, 5, 3, 40) == 0 && block_at(&t, 5, 10, 5) == 0);
    CHECK(sky_at(&t, 5, 40, 5) == 15 && sky_at(&t, 5, -1, 5) == 0);   /* above the world: open; below: dark */
    CHECK(tl_compare(&t, 0, 0, 2, 2, "flat") == 0);
    tl_free(&t);

    REQUIRE(make_patch(&t, ROOF));
    bool falls = true;
    for (Sint32 d = 0; d < 16; d++) {
        const Uint32 want = d < 14 ? 14u - (Uint32)d : 0u;
        for (Sint32 y = 4; y < 10; y++) falls = falls && sky_at(&t, 20, y, 16 + d) == want;
    }
    CHECK(falls && sky_at(&t, 20, 5, 15) == 15 && sky_at(&t, 20, 11, 30) == 15);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "roof") == 0);
    tl_free(&t);
}

static void test_lamp_diamond(void)
{
    TestLight t;
    REQUIRE(make_patch(&t, CAVITY));
    bool diamond = true;
    for (Sint32 z = 18; z <= 30; z++) {
        for (Sint32 y = 2; y <= 29; y++) {
            for (Sint32 x = 1; x <= 46; x++) {
                const Sint32 d = SDL_abs(x - 24) + SDL_abs(y - 15) + SDL_abs(z - 24);
                const Uint32 want = d == 0 ? 14u : d < 14 ? 14u - (Uint32)d : 0u;
                diamond = diamond && block_at(&t, x, y, z) == want && sky_at(&t, x, y, z) == 0;
            }
        }
    }
    CHECK(diamond);   /* across the column borders at x = 16 and x = 32 */
    /* Into the water beyond z = 30: 14 - 6 = 8 at z = 30, then 3 a cell. */
    CHECK(block_at(&t, 24, 15, 30) == 8 && block_at(&t, 24, 15, 31) == 5 && block_at(&t, 24, 15, 32) == 2 &&
          block_at(&t, 24, 15, 33) == 0);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "cavity") == 0);
    tl_free(&t);
}

static void test_dimming_kinds(void)
{
    TestLight t;
    REQUIRE(make_patch(&t, POND));
    CHECK(sky_at(&t, 20, 9, 20) == 15 && sky_at(&t, 20, 8, 20) == 12 && sky_at(&t, 20, 7, 20) == 9 && sky_at(&t, 20, 6, 20) == 6 &&
          sky_at(&t, 20, 5, 20) == 3 && sky_at(&t, 20, 4, 20) == 0);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "pond") == 0);
    tl_free(&t);
    REQUIRE(make_patch(&t, CANOPY));
    CHECK(sky_at(&t, 20, 21, 20) == 15 && sky_at(&t, 20, 20, 20) == 15 && sky_at(&t, 20, 13, 20) == 15);   /* glass: straight through */
    CHECK(sky_at(&t, 20, 12, 20) == 13 && sky_at(&t, 20, 11, 20) == 12 && sky_at(&t, 20, 4, 20) == 5);     /* leaves: 2, then 1 a cell */
    CHECK(tl_compare(&t, 0, 0, 2, 2, "canopy") == 0);
    tl_free(&t);
}

static void test_storage_and_reads(void)
{
    TestLight t;
    REQUIRE(make_patch(&t, FLAT));
    const BlockLight3Usage u = blocklight3_usage(t.L);
    CHECK(u.columns_lit == 9 && u.sections == 18 && u.uniform == 9 && u.pages == 9);   /* the upper half all sky: no page */
    /* 0 .. 1, a point, and the daylight. */
    const BlockLight3Level lv = blocklight3_level_at(t.L, t.g, vec3(20.5f, 8.2f, 20.5f));
    CHECK(lv.sky == 1.0f && lv.block == 0.0f && blocklight3_seen(lv, 0.25f) == 0.25f);
    CHECK(blocklight3_seen((BlockLight3Level){ 0.2f, 0.6f }, 1.0f) == 0.6f && blocklight3_seen((BlockLight3Level){ 1.0f, 0.0f }, 2.0f) == 1.0f);
    CHECK(blocklight3_ready(t.L, t.g, 1, 1) && !blocklight3_ready(t.L, t.g, 0, 0));   /* the corner has unloaded neighbours */
    /* The padded read agrees with the cell reads, borders and outside included. */
    static Uint8 pad[BLOCK3_PADDED_CELLS];
    for (Uint32 sy = 0; sy < 2; sy++) {
        const Block3Near near = block3_near(t.g, 0, 1);
        blocklight3_near_padded(t.L, &near, sy, pad);
        bool same = true;
        for (int y = -1; y <= 16; y++) {
            for (int z = -1; z <= 16; z++) {
                for (int x = -1; x <= 16; x++) {
                    const BlockLight3Value v = blocklight3_get(t.L, t.g, x, (Sint32)sy * 16 + y, 16 + z);
                    same = same && pad[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)] == BLOCKLIGHT3_BYTE(v.sky, v.block);
                }
            }
        }
        CHECK(same);
    }
    tl_free(&t);
}

/* A lamp placed in one section changes the light two sections away: that
 * section is listed as changed (for the mesher), though none of its cells is. */
static void test_stamps(void)
{
    TestLight t;
    REQUIRE(make_patch(&t, CAVITY));
    const Uint32 mark = block3_mark(t.g);
    CHECK(blocklight3_set(t.L, &t.work, t.g, 2, 15, 4, BLOCK3_CELL(K_LAMP, 0)));   /* column 0, far from the torch; its light reaches x = 16 */
    blocklight3_settle(t.L, &t.work, t.g, 100);
    Uint32 cursor = 0;
    Block3Change c;
    bool far_cells = false, far_near = false, listed_grid = false;
    while (blocklight3_next_change(t.L, mark, &cursor, &c)) {
        far_cells = far_cells || (c.cx == 1 && c.cells);
        far_near = far_near || (c.cx == 2 && c.near);
    }
    cursor = 0;
    while (block3_next_change(t.g, mark, &cursor, &c)) listed_grid = listed_grid || c.cx == 1;
    CHECK(far_cells && !far_near && !listed_grid && block_at(&t, 16, 15, 4) == 1);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "stamps") == 0);
    tl_free(&t);
}

/* The hash kept on every write equals the light's bytes hashed afresh, and
 * a copy of the block is a working light. */
static void test_hash_and_copy(void)
{
    TestLight t;
    t.seed = 7;
    REQUIRE(tl_make(&t, -16, 2, 16, 96, BIG_QUEUE, -1));
    for (Sint32 cz = 0; cz < 3; cz++) {
        for (Sint32 cx = 0; cx < 3; cx++) REQUIRE(tl_load(&t, tl_random_cell, cx, cz));
    }
    blocklight3_settle(t.L, &t.work, t.g, 1000);
    Uint64 fresh = 0;
    for (Uint32 slot = 0; slot < 16; slot++) {
        const BlockLight3Column *c = &bl3_ccolumns(t.L)[slot];
        if (c->state != BLOCKLIGHT3_LIT) continue;
        for (Uint32 sy = 0; sy < 2; sy++) {
            const BlockLight3Section *s = bl3_csection(t.L, slot, sy);
            const Uint64 w = bl3_section_weight(c->cx, c->cz, sy);
            fresh += s->page == BLOCKLIGHT3_UNIFORM ? bl3_uniform_hash(s->uniform, w) : bl3_page_hash(bl3_cpage(t.L, s->page), w);
        }
    }
    CHECK(fresh == blocklight3_hash(t.L) && fresh != 0);
    BlockLight3 *copy = SDL_malloc(t.L->bytes);
    REQUIRE(copy != NULL);
    SDL_memcpy(copy, t.L, t.L->bytes);
    BlockLight3 *orig = t.L;
    t.L = copy;   /* the copy mends an edit as the original would */
    CHECK(blocklight3_set(t.L, &t.work, t.g, 20, 2, 20, BLOCK3_CELL(K_LAMP, 0)));
    blocklight3_settle(t.L, &t.work, t.g, 100);
    CHECK(tl_compare(&t, 0, 0, 2, 2, "copy") == 0 && blocklight3_hash(copy) != blocklight3_hash(orig));
    t.L = orig;
    SDL_free(copy);
    tl_free(&t);
}

static void test_init_limits(void)
{
    TestLight t;
    REQUIRE(tl_make(&t, 0, 2, 16, 8, BIG_QUEUE, -1));
    BlockLight3Config c = blocklight3_config(t.g, K_COUNT, 8, BLOCKLIGHT3_MIN_QUEUE - 1u);
    static Uint64 block[1 << 16];
    CHECK(!blocklight3_init((BlockLight3 *)(void *)block, sizeof block, &c, TL_KINDS));   /* queue too small */
    c.queue = BLOCKLIGHT3_MIN_QUEUE;
    CHECK(blocklight3_bytes(&c) > sizeof block || blocklight3_init((BlockLight3 *)(void *)block, sizeof block, &c, TL_KINDS));
    CHECK(!blocklight3_init((BlockLight3 *)(void *)block, 64, &c, TL_KINDS));   /* block too small */
    Block3Kind bad[2] = { TL_KINDS[0], TL_KINDS[1] };
    bad[0].light = 3;   /* air may give no light */
    c.kinds = 2;
    CHECK(!blocklight3_init((BlockLight3 *)(void *)block, sizeof block, &c, bad));
    BlockLight3Work w;
    CHECK(!blocklight3_work_init(&w, NULL, t.scratch, 100, 2));
    tl_free(&t);
}

#include "test_blocklight3d_measure.h"

int main(void)
{
    test_open_sky_and_roof();
    test_lamp_diamond();
    test_dimming_kinds();
    test_storage_and_reads();
    test_stamps();
    test_hash_and_copy();
    test_init_limits();
    measure();
    return test_finish();
}
