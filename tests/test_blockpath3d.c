/* =============================================================================
 * tests/test_blockpath3d.c: paths through a block grid (systems/blockpath3d.h)
 *                           and walkers that walk them (systems/walker3d.h),
 *                           headless
 *
 * A flat stone yard, 3 x 3 columns (48 x 48 cells), its floor's top at y = 3
 * (a body stands in y = 4), with courses built on it for each case:
 *   - the RULES one move at a time: a tunnel one cell high refused and two
 *     high taken; a step up taken with a climb of 1 and refused with 0; a
 *     drop of 3 taken, of 4 refused, and one way; a corner never cut; water
 *     kept out of unless allowed; a floor of lava (a tag the rules avoid)
 *     never stood on;
 *   - PATHS: up stairs and off a ledge; round a wall through its gap; a goal
 *     walled in (PARTIAL, no way, to the cell nearest it); a node cap; a goal
 *     past the box; a goal in a column not loaded (the ring's edge); a way
 *     longer than a path keeps (its first cells);
 *   - the SAME path at a budget of 8 cells a step as with no budget, in a
 *     copied grid, and in the same yard two million cells from the origin;
 *   - MENDING: a block put on a path cuts it (STALE), the next search goes
 *     round; a block put and taken away again changes nothing; digging a way
 *     into a walled goal makes the "no way" stale and the next search finds
 *     it; a column unloaded under a path cuts it, loaded again it is found;
 *   - the pool: slots out of range refused and counted, requests served in
 *     turn;
 *   - WALKERS (pmove3d bodies, as a player's): one chases a target over
 *     stairs, a ledge and round a wall, and reaches it; a wall built across
 *     its way mid-chase is walked round; two runs give the same bytes;
 *   - FAR OUT: walkers chasing a moving target round a wall built mid-chase,
 *     with a floating origin that follows the first walker
 *     (physics/block3d_origin.h, walkers3_shift on each rebase), at home and
 *     10 000 km out: the same walkers, events and paths at every tick, bit
 *     for bit, the paths' cells exactly the yards' offset apart.
 * Names carry a bp_ prefix (this test is built with a game's headers).
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_origin.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_trace.h"
#include "systems/blockpath3d.h"
#include "systems/walker3d.h"

enum { BP_AIR, BP_STONE, BP_WATER, BP_LAVA, BP_COUNT };
enum { BP_TAG_HOT = 1 };

static const Block3Kind BP_KINDS[BP_COUNT] = {
    [BP_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [BP_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15 },
    [BP_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2 },
    [BP_LAVA] = { .name = "lava", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15, .tags = BP_TAG_HOT },
};

static const Block3Cell BP_ROCK = BLOCK3_CELL(BP_STONE, 0);
enum { BP_SIDE = 3, BP_FLOOR = 4 };   /* columns a side; the y a body stands at */

static BlockPaths3 bp_paths;   /* about 150 KB: static, not on the stack */
static Walkers3 bp_walkers;

/* A yard of BP_SIDE x BP_SIDE columns from column (cx0, cz0), solid up to y = 3. */
static Block3Grid *bp_yard(Sint32 cx0, Sint32 cz0)
{
    const Block3Config cfg = block3_config(0, 2, 16, 512);
    Block3Grid *g = SDL_malloc(block3_bytes(&cfg));
    if (g == NULL || !block3_init(g, block3_bytes(&cfg), &cfg)) return NULL;
    static Block3Draft draft;   /* 512 KB */
    for (Sint32 i = 0; i < BP_SIDE * BP_SIDE; i++) {
        block3_draft_begin(&draft, &cfg, cx0 + i % BP_SIDE, cz0 + i / BP_SIDE);
        for (Uint32 lz = 0; lz < 16; lz++)
            for (Uint32 lx = 0; lx < 16; lx++)
                for (Sint32 y = 0; y < BP_FLOOR; y++) block3_draft_set(&draft, lx, y, lz, BP_ROCK);
        block3_column_load_draft(g, &draft, false);
    }
    return g;
}

static Block3Frame bp_frame(const Block3Grid *g)
{
    return (Block3Frame){ g, BP_KINDS, BP_COUNT, { 0, 0, 0 } };
}

static Block3Pos bp_at(Sint32 x, Sint32 y, Sint32 z)
{
    return (Block3Pos){ x, y, z };
}

static bool bp_same(Block3Pos a, Block3Pos b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

/* A box of cells, in world cells (both corners in). */
static void bp_fill(Block3Grid *g, Block3Pos lo, Block3Pos hi, Block3Cell c)
{
    block3_fill(g, lo, hi, c);
}

/* Asks slot 0 for a path and steps until it is answered; the path. */
static const BlockPath3 *bp_search(BlockPaths3 *p, const Block3Frame *f, Block3Pos from, Block3Pos to)
{
    blockpath3_request(p, 0, from, to, NULL);
    for (int i = 0; i < 100000 && blockpath3_waiting(p, 0); i++) blockpath3_step(p, f);
    return blockpath3_get(p, 0);
}

/* True when every move of the path is one the rules give (the search's own check, done again by hand). */
static bool bp_moves_hold(const Block3Frame *f, const BlockPath3 *path)
{
    Block3Pos cells[BLOCKPATH3_CELLS];
    const int n = blockpath3_cells(path, 0, cells, BLOCKPATH3_CELLS);
    if (n != path->count || n == 0 || !blockpath3_standable(f, &path->rules, cells[0])) return false;
    for (int i = 0; i + 1 < n; i++) {
        bool ok = false;
        for (int d = 0; d < BLOCKPATH3_DIRS && !ok; d++) {
            Block3Pos to;
            ok = blockpath3_move(f, &path->rules, cells[i], d, &to, NULL) && bp_same(to, cells[i + 1]);
        }
        if (!ok) return false;
    }
    return bp_same(cells[n - 1], path->end);
}

/* ---- The rules --------------------------------------------------------------------------- */

static void test_rules(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = bp_frame(g);
    BlockPath3Rules r = blockpath3_config_default().rules;
    CHECK(blockpath3_standable(&f, &r, bp_at(5, BP_FLOOR, 5)));
    CHECK(!blockpath3_standable(&f, &r, bp_at(5, BP_FLOOR + 1, 5)));   /* nothing under it */
    CHECK(!blockpath3_standable(&f, &r, bp_at(5, BP_FLOOR - 1, 5)));   /* in the floor */
    Block3Pos to;
    int cost = 0;
    /* A tunnel one cell high (a roof at y = 5 over x = 6) refused; two high taken. */
    bp_fill(g, bp_at(6, BP_FLOOR + 1, 5), bp_at(6, BP_FLOOR + 1, 5), BP_ROCK);
    CHECK(!blockpath3_move(&f, &r, bp_at(5, BP_FLOOR, 5), 0, &to, &cost));
    r.height = 1;
    CHECK(blockpath3_move(&f, &r, bp_at(5, BP_FLOOR, 5), 0, &to, &cost) && bp_same(to, bp_at(6, BP_FLOOR, 5)) && cost == 10);
    r.height = 2;
    bp_fill(g, bp_at(6, BP_FLOOR + 1, 5), bp_at(6, BP_FLOOR + 1, 5), 0);
    bp_fill(g, bp_at(6, BP_FLOOR + 2, 5), bp_at(6, BP_FLOOR + 2, 5), BP_ROCK);
    CHECK(blockpath3_move(&f, &r, bp_at(5, BP_FLOOR, 5), 0, &to, &cost) && bp_same(to, bp_at(6, BP_FLOOR, 5)));
    bp_fill(g, bp_at(6, BP_FLOOR + 2, 5), bp_at(6, BP_FLOOR + 2, 5), 0);
    /* A step up of one block: taken with a climb of 1, refused with 0, and refused under a low roof. */
    bp_fill(g, bp_at(11, BP_FLOOR, 5), bp_at(11, BP_FLOOR, 5), BP_ROCK);
    CHECK(blockpath3_move(&f, &r, bp_at(10, BP_FLOOR, 5), 0, &to, &cost) && bp_same(to, bp_at(11, BP_FLOOR + 1, 5)) && cost == 20);
    r.climb = 0;
    CHECK(!blockpath3_move(&f, &r, bp_at(10, BP_FLOOR, 5), 0, &to, &cost));
    r.climb = 1;
    bp_fill(g, bp_at(10, BP_FLOOR + 2, 5), bp_at(10, BP_FLOOR + 2, 5), BP_ROCK);   /* a roof over the start */
    CHECK(!blockpath3_move(&f, &r, bp_at(10, BP_FLOOR, 5), 0, &to, &cost));
    bp_fill(g, bp_at(10, BP_FLOOR + 2, 5), bp_at(10, BP_FLOOR + 2, 5), 0);
    /* Drops: a pit 3 deep taken (and one way back), 4 deep refused. */
    bp_fill(g, bp_at(16, 1, 5), bp_at(16, BP_FLOOR - 1, 5), 0);   /* the pit's floor is y = 0: a body lands at y = 1 */
    CHECK(blockpath3_move(&f, &r, bp_at(15, BP_FLOOR, 5), 0, &to, &cost) && bp_same(to, bp_at(16, 1, 5)) && cost == 16);
    CHECK(!blockpath3_move(&f, &r, bp_at(16, 1, 5), 4, &to, &cost));   /* back up: 3 blocks, the climb is 1 */
    bp_fill(g, bp_at(16, 0, 5), bp_at(16, 0, 5), 0);                    /* 4 deep: the world's floor (below y = 0) is no landing */
    CHECK(!blockpath3_move(&f, &r, bp_at(15, BP_FLOOR, 5), 0, &to, &cost));
    /* A corner: a pillar beside the diagonal; the diagonal refused, the two straight steps taken. */
    bp_fill(g, bp_at(21, BP_FLOOR, 5), bp_at(21, BP_FLOOR + 3, 5), BP_ROCK);
    CHECK(!blockpath3_move(&f, &r, bp_at(20, BP_FLOOR, 5), 1, &to, &cost));   /* NE past the pillar's corner */
    CHECK(blockpath3_move(&f, &r, bp_at(20, BP_FLOOR, 5), 2, &to, &cost) && bp_same(to, bp_at(20, BP_FLOOR, 6)));
    CHECK(blockpath3_move(&f, &r, bp_at(20, BP_FLOOR, 6), 1, &to, &cost) && cost == 14);   /* in the open */
    /* Water: kept out of by the default rules, walked through without them. */
    bp_fill(g, bp_at(26, BP_FLOOR, 5), bp_at(26, BP_FLOOR + 1, 5), BLOCK3_CELL(BP_WATER, 0));
    CHECK(!blockpath3_move(&f, &r, bp_at(25, BP_FLOOR, 5), 0, &to, &cost));
    BlockPath3Rules swim = r;
    swim.avoid_flags = 0;
    CHECK(blockpath3_move(&f, &swim, bp_at(25, BP_FLOOR, 5), 0, &to, &cost) && bp_same(to, bp_at(26, BP_FLOOR, 5)));
    /* Lava under the next cell: never stood on when its tag is avoided. */
    bp_fill(g, bp_at(31, BP_FLOOR - 1, 5), bp_at(31, BP_FLOOR - 1, 5), BLOCK3_CELL(BP_LAVA, 0));
    CHECK(blockpath3_move(&f, &r, bp_at(30, BP_FLOOR, 5), 0, &to, &cost));
    r.avoid_tags = BP_TAG_HOT;
    CHECK(!blockpath3_move(&f, &r, bp_at(30, BP_FLOOR, 5), 0, &to, &cost));
    CHECK(!blockpath3_standable(&f, &r, bp_at(31, BP_FLOOR, 5)));
    /* Out of the grid (a column not loaded) and a bad direction: no move. */
    CHECK(!blockpath3_move(&f, &r, bp_at(47, BP_FLOOR, 5), 0, &to, &cost));
    CHECK(!blockpath3_move(&f, &r, bp_at(5, BP_FLOOR, 5), 8, &to, &cost));
    /* Cells and floats. */
    const Block3Frame far = { g, BP_KINDS, BP_COUNT, { 2000000000, 0, -2000000000 } };
    const Block3Pos c = bp_at(2000000005, 4, -1999999990);
    CHECK(bp_same(blockpath3_cell_at(&far, blockpath3_feet(&far, c)), c));
    SDL_free(g);
}

/* ---- Paths --------------------------------------------------------------------------------- */

/* Stairs of single blocks up to a platform 3 high, the goal beyond its far edge, 3 down. */
static void test_steps_and_drops(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    for (Sint32 i = 0; i < 3; i++) bp_fill(g, bp_at(10 + i, BP_FLOOR, 4), bp_at(10 + i, BP_FLOOR + i, 30), BP_ROCK);
    bp_fill(g, bp_at(13, BP_FLOOR, 4), bp_at(20, BP_FLOOR + 2, 30), BP_ROCK);   /* the platform, its top y = 6 */
    const Block3Frame f = bp_frame(g);
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 *p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 17), bp_at(25, BP_FLOOR, 17));
    CHECK(p->state == BLOCKPATH3_FOUND && bp_same(p->end, bp_at(25, BP_FLOOR, 17)));
    CHECK(bp_moves_hold(&f, p));
    int highest = 0;
    Block3Pos cells[BLOCKPATH3_CELLS];
    const int n = blockpath3_cells(p, 0, cells, BLOCKPATH3_CELLS);
    for (int i = 0; i < n; i++) highest = SDL_max(highest, cells[i].y);
    CHECK(highest == BP_FLOOR + 3);   /* over the platform, not round its ends (27 cells long) */
    CHECK(n == 21);                   /* straight over: 20 steps east */
    /* With no climb the walker must go round the platform's end (z 4 .. 30). */
    BlockPaths3Config flat = blockpath3_config_default();
    flat.rules.climb = 0;
    blockpath3_init(&bp_paths, &flat);
    p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 17), bp_at(25, BP_FLOOR, 17));
    CHECK(p->state == BLOCKPATH3_FOUND && bp_moves_hold(&f, p) && p->count > 21);
    for (int i = 0; i < p->count; i++) CHECK(blockpath3_cell(p, i).y == BP_FLOOR);
    SDL_free(g);
}

/* A wall across the yard with one gap; a goal walled in; a node cap; the box. */
static void test_round_and_short(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = bp_frame(g);
    bp_fill(g, bp_at(0, BP_FLOOR, 20), bp_at(47, BP_FLOOR + 3, 20), BP_ROCK);
    bp_fill(g, bp_at(40, BP_FLOOR, 20), bp_at(40, BP_FLOOR + 1, 20), 0);   /* the gap, near the east end */
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 *p = bp_search(&bp_paths, &f, bp_at(10, BP_FLOOR, 15), bp_at(10, BP_FLOOR, 25));
    CHECK(p->state == BLOCKPATH3_FOUND && bp_moves_hold(&f, p));
    bool through = false;
    for (int i = 0; i < p->count; i++) through |= bp_same(blockpath3_cell(p, i), bp_at(40, BP_FLOOR, 20));
    CHECK(through && p->count > 30);
    /* Walled in: a ring round (10, 25); the answer goes as near as it can. */
    bp_fill(g, bp_at(8, BP_FLOOR, 23), bp_at(12, BP_FLOOR + 3, 27), BP_ROCK);
    bp_fill(g, bp_at(9, BP_FLOOR, 24), bp_at(11, BP_FLOOR + 3, 26), 0);
    p = bp_search(&bp_paths, &f, bp_at(10, BP_FLOOR, 15), bp_at(10, BP_FLOOR, 25));
    CHECK(p->state == BLOCKPATH3_PARTIAL && (p->why == BLOCKPATH3_WHY_SHUT || p->why == BLOCKPATH3_WHY_EDGE));
    CHECK(bp_same(p->end, bp_at(13, BP_FLOOR, 25)) && bp_moves_hold(&f, p));   /* beside the ring, on the way's side (cheaper than its far side) */
    /* A cap of 64 cells: stopped, with the way to the nearest it met. */
    BlockPaths3Config small = blockpath3_config_default();
    small.nodes = 64;
    blockpath3_init(&bp_paths, &small);
    p = bp_search(&bp_paths, &f, bp_at(10, BP_FLOOR, 15), bp_at(10, BP_FLOOR, 22));
    CHECK(p->state == BLOCKPATH3_PARTIAL && p->why == BLOCKPATH3_WHY_CAP && bp_moves_hold(&f, p));
    CHECK(bp_paths.search.count <= 64);
    /* The box: reach 8, the goal 30 away in the open. */
    BlockPaths3Config near = blockpath3_config_default();
    near.reach = 8;
    blockpath3_init(&bp_paths, &near);
    p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 5), bp_at(35, BP_FLOOR, 5));
    CHECK(p->state == BLOCKPATH3_PARTIAL && p->why == BLOCKPATH3_WHY_BOX && bp_same(p->end, bp_at(13, BP_FLOOR, 5)));
    /* A start nobody can stand in. */
    p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR + 3, 5), bp_at(6, BP_FLOOR, 5));
    CHECK(p->state == BLOCKPATH3_NO_START && p->count == 0);
    /* The goal where it starts: a path of one cell. */
    p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 5), bp_at(5, BP_FLOOR, 5));
    CHECK(p->state == BLOCKPATH3_FOUND && p->count == 1);
    SDL_free(g);
}

/* A goal in a column not loaded: the edge; loaded, it is found. And a way too long to keep. */
static void test_edge_and_long(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = bp_frame(g);
    REQUIRE(block3_column_unload(g, 2, 1));   /* the east column of the middle row */
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 *p = bp_search(&bp_paths, &f, bp_at(20, BP_FLOOR, 24), bp_at(40, BP_FLOOR, 24));
    CHECK(p->state == BLOCKPATH3_PARTIAL && p->why == BLOCKPATH3_WHY_EDGE && bp_same(p->end, bp_at(40, BP_FLOOR, 32)));   /* the loaded cell nearest */
    /* The column comes back: the "no way" goes stale at the next step, and asked again it is found. */
    static Block3Draft draft;
    block3_draft_begin(&draft, &g->cfg, 2, 1);
    for (Uint32 lz = 0; lz < 16; lz++)
        for (Uint32 lx = 0; lx < 16; lx++)
            for (Sint32 y = 0; y < BP_FLOOR; y++) block3_draft_set(&draft, lx, y, lz, BP_ROCK);
    REQUIRE(block3_column_load_draft(g, &draft, false) == BLOCK3_LOADED);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CHANGED);
    p = bp_search(&bp_paths, &f, bp_at(20, BP_FLOOR, 24), bp_at(40, BP_FLOOR, 24));
    CHECK(p->state == BLOCKPATH3_FOUND);
    /* A column unloaded under a found path cuts it there. */
    REQUIRE(block3_column_unload(g, 2, 1));
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CUT && p->end.x == 31 && bp_moves_hold(&f, p));
    SDL_free(g);
    /* A zigzag: walls across the yard every 2 cells, their gaps at alternate ends. */
    g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame zf = bp_frame(g);
    for (Sint32 k = 0; k < 10; k++) {
        const Sint32 z = 2 + 2 * k;
        bp_fill(g, bp_at(0, BP_FLOOR, z), bp_at(47, BP_FLOOR + 2, z), BP_ROCK);
        const Sint32 gap = (k & 1) ? 0 : 47;
        bp_fill(g, bp_at(gap, BP_FLOOR, z), bp_at(gap, BP_FLOOR + 1, z), 0);
    }
    BlockPaths3Config wide = blockpath3_config_default();
    wide.reach = BLOCKPATH3_MAX_REACH;
    blockpath3_init(&bp_paths, &wide);
    p = bp_search(&bp_paths, &zf, bp_at(1, BP_FLOOR, 0), bp_at(1, BP_FLOOR, 23));
    CHECK(p->state == BLOCKPATH3_PARTIAL && p->why == BLOCKPATH3_WHY_LONG && p->count == BLOCKPATH3_CELLS && bp_moves_hold(&zf, p));
    SDL_free(g);
}

/* The same path cut into ticks of 8 cells, on a copied grid, and far out. */
static void test_same_path(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    bp_fill(g, bp_at(0, BP_FLOOR, 20), bp_at(40, BP_FLOOR + 3, 20), BP_ROCK);
    for (Sint32 i = 0; i < 3; i++) bp_fill(g, bp_at(30 + i, BP_FLOOR, 25), bp_at(30 + i, BP_FLOOR + i, 30), BP_ROCK);
    const Block3Frame f = bp_frame(g);
    const Block3Pos from = bp_at(10, BP_FLOOR, 12), to = bp_at(32, BP_FLOOR + 3, 28);
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 whole = *bp_search(&bp_paths, &f, from, to);
    CHECK(whole.state == BLOCKPATH3_FOUND);
    BlockPaths3Config slow = blockpath3_config_default();
    slow.budget = 8;
    blockpath3_init(&bp_paths, &slow);
    blockpath3_request(&bp_paths, 0, from, to, NULL);
    int steps = 0;
    while (blockpath3_waiting(&bp_paths, 0) && steps < 100000) {
        blockpath3_step(&bp_paths, &f);
        CHECK(bp_paths.spent <= 8);
        steps++;
    }
    const BlockPath3 *cut = blockpath3_get(&bp_paths, 0);
    CHECK(steps > 10 && cut->count == whole.count && SDL_memcmp(cut->step, whole.step, sizeof whole.step) == 0);
    /* A copy of the grid's bytes is the same world. */
    Block3Grid *copy = SDL_malloc(g->bytes);
    REQUIRE(copy != NULL);
    SDL_memcpy(copy, g, g->bytes);
    const Block3Frame cf = bp_frame(copy);
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 *again = bp_search(&bp_paths, &cf, from, to);
    CHECK(again->count == whole.count && SDL_memcmp(again->step, whole.step, sizeof whole.step) == 0);
    /* The same yard 125000 columns out (two million cells): the same steps from the moved start. */
    Block3Grid *out = bp_yard(125000, -125000);
    REQUIRE(out != NULL);
    const Sint32 ox = 125000 * 16, oz = -125000 * 16;
    bp_fill(out, bp_at(ox, BP_FLOOR, oz + 20), bp_at(ox + 40, BP_FLOOR + 3, oz + 20), BP_ROCK);
    for (Sint32 i = 0; i < 3; i++) bp_fill(out, bp_at(ox + 30 + i, BP_FLOOR, oz + 25), bp_at(ox + 30 + i, BP_FLOOR + i, oz + 30), BP_ROCK);
    const Block3Frame of = { out, BP_KINDS, BP_COUNT, { ox, 0, oz } };
    const BlockPath3 *far = bp_search(&bp_paths, &of, bp_at(ox + 10, BP_FLOOR, oz + 12), bp_at(ox + 32, BP_FLOOR + 3, oz + 28));
    CHECK(far->count == whole.count && SDL_memcmp(far->step, whole.step, sizeof whole.step) == 0);
    SDL_free(out);
    SDL_free(copy);
    SDL_free(g);
}

/* Edits: a block on the path cuts it; put and taken away changes nothing; a dug way opens a "no way". */
static void test_mending(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = bp_frame(g);
    blockpath3_init(&bp_paths, NULL);
    const BlockPath3 *p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 10), bp_at(25, BP_FLOOR, 10));
    REQUIRE(p->state == BLOCKPATH3_FOUND && p->count == 21);
    const Uint32 serial = p->serial;
    /* Put and taken away again before the step: the same cells, nothing to mend. */
    block3_set(g, 15, BP_FLOOR, 10, BP_ROCK);
    block3_set(g, 15, BP_FLOOR, 10, 0);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_FOUND && p->serial == serial && bp_paths.cut == 0);
    /* An edit beside it (not on it): checked, kept. */
    block3_set(g, 15, BP_FLOOR, 12, BP_ROCK);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_FOUND && p->count == 21);
    /* A wall on it: cut at the cell before. */
    bp_fill(g, bp_at(15, BP_FLOOR, 8), bp_at(15, BP_FLOOR + 3, 11), BP_ROCK);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CUT && p->count == 10 && bp_same(p->end, bp_at(14, BP_FLOOR, 10)));
    CHECK(bp_paths.cut == 1);
    p = bp_search(&bp_paths, &f, bp_at(5, BP_FLOOR, 10), bp_at(25, BP_FLOOR, 10));
    CHECK(p->state == BLOCKPATH3_FOUND && bp_moves_hold(&f, p));
    for (int i = 0; i < p->count; i++) CHECK(blockpath3_cell(p, i).x != 15 || blockpath3_cell(p, i).z > 11);   /* round the wall */
    /* A floor dug from under it cuts it too (the cell would be a drop now). */
    const int half = p->count / 2;
    const Block3Pos mid = blockpath3_cell(p, half);
    block3_set(g, mid.x, mid.y - 1, mid.z, 0);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CUT && p->count == half);   /* the move onto it broke */
    /* Walled in: no way; the wall dug through: stale, and found next time. */
    blockpath3_init(&bp_paths, NULL);
    bp_fill(g, bp_at(30, BP_FLOOR, 30), bp_at(34, BP_FLOOR + 3, 34), BP_ROCK);
    bp_fill(g, bp_at(31, BP_FLOOR, 31), bp_at(33, BP_FLOOR + 3, 33), 0);
    p = bp_search(&bp_paths, &f, bp_at(20, BP_FLOOR, 32), bp_at(32, BP_FLOOR, 32));
    CHECK(p->state == BLOCKPATH3_PARTIAL);
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_PARTIAL);   /* nothing changed: the answer stands */
    bp_fill(g, bp_at(30, BP_FLOOR, 32), bp_at(30, BP_FLOOR + 1, 32), 0);   /* a door dug in the west wall */
    blockpath3_step(&bp_paths, &f);
    CHECK(p->state == BLOCKPATH3_STALE && p->why == BLOCKPATH3_WHY_CHANGED);
    p = bp_search(&bp_paths, &f, bp_at(20, BP_FLOOR, 32), bp_at(32, BP_FLOOR, 32));
    CHECK(p->state == BLOCKPATH3_FOUND && p->count == 13);
    SDL_free(g);
}

/* The pool: refusals counted, every slot's request served in turn, forget. */
static void test_pool(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    const Block3Frame f = bp_frame(g);
    blockpath3_init(&bp_paths, NULL);
    CHECK(!blockpath3_request(&bp_paths, -1, bp_at(1, BP_FLOOR, 1), bp_at(2, BP_FLOOR, 2), NULL));
    CHECK(!blockpath3_request(&bp_paths, BLOCKPATH3_SLOTS, bp_at(1, BP_FLOOR, 1), bp_at(2, BP_FLOOR, 2), NULL));
    CHECK(bp_paths.refused == 2 && blockpath3_get(&bp_paths, BLOCKPATH3_SLOTS) == NULL);
    for (int s = 0; s < BLOCKPATH3_SLOTS; s++)
        blockpath3_request(&bp_paths, s, bp_at(1 + s % 40, BP_FLOOR, 2), bp_at(1 + s % 40, BP_FLOOR, 30), NULL);
    int steps = 0;
    while (steps < 1000) {
        blockpath3_step(&bp_paths, &f);
        steps++;
        bool any = false;
        for (int s = 0; s < BLOCKPATH3_SLOTS; s++) any |= blockpath3_waiting(&bp_paths, s);
        if (!any) break;
    }
    int found = 0;
    for (int s = 0; s < BLOCKPATH3_SLOTS; s++) found += blockpath3_get(&bp_paths, s)->state == BLOCKPATH3_FOUND;
    CHECK(found == BLOCKPATH3_SLOTS && bp_paths.searches == BLOCKPATH3_SLOTS);
    /* 256 searches of 28 cells' walk, about 30 cells taken each: a few steps of 2048. */
    CHECK(steps >= 3 && steps < 20);
    blockpath3_forget(&bp_paths, 3);
    CHECK(blockpath3_get(&bp_paths, 3)->state == BLOCKPATH3_NONE && !blockpath3_waiting(&bp_paths, 3));
    SDL_free(g);
}

/* ---- Walkers ----------------------------------------------------------------------------------- */

/* The walkers' world: the yard through its trace, a step of 1.05 m (whole blocks walked up). */
static Walker3World bp_world(const Block3Frame *f, PmoveTuning *t)
{
    *t = pmove3_default_tuning();
    t->step_height = 1.05f;
    return (Walker3World){ .move = { block3_pmove_trace, (void *)f }, .tuning = t, .paths = &bp_paths, .blocks = f };
}

/* A walker from (5, 17) chases a target standing on a platform beyond stairs, a wall and a ledge; ticks to reach it. */
static int bp_chase(Block3Grid *g, bool wall_mid_chase, Uint64 *hash)
{
    const Block3Frame f = bp_frame(g);
    PmoveTuning t;
    const Walker3World w = bp_world(&f, &t);
    blockpath3_init(&bp_paths, NULL);
    walkers3_init(&bp_walkers, NULL);
    const int i = walkers3_spawn(&bp_walkers, 0, blockpath3_feet(&f, bp_at(5, BP_FLOOR, 17)), 0.0f, 7, &t);
    const Vec3 target = blockpath3_feet(&f, bp_at(30, BP_FLOOR + 2, 17));
    walkers3_wake(&bp_walkers, i);
    int reached = -1;
    for (int tick = 0; tick < 60 * 40 && reached < 0; tick++) {
        if (wall_mid_chase && tick == 120) bp_fill(g, bp_at(14, BP_FLOOR, 10), bp_at(14, BP_FLOOR + 3, 24), BP_ROCK);
        walkers3_tick(&bp_walkers, &w, target, true, 1.0f / 60.0f);
        const Walker3 *m = &bp_walkers.items[i];
        if (vec3_length(vec3_sub(m->body.pos, target)) < 1.6f) reached = tick;
    }
    *hash = 0;
    const unsigned char *b = (const unsigned char *)&bp_walkers.items[i].body;
    for (size_t k = 0; k < sizeof bp_walkers.items[i].body; k++) *hash = (*hash ^ b[k]) * 0x100000001B3ull;
    return reached;
}

static void test_walkers(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    /* Stairs up to a ridge 3 high and down 3 the far side (a drop), then a block 2 high to stand the target on. */
    for (Sint32 i = 0; i < 3; i++) bp_fill(g, bp_at(16 + i, BP_FLOOR, 12), bp_at(16 + i, BP_FLOOR + i, 22), BP_ROCK);
    bp_fill(g, bp_at(19, BP_FLOOR, 12), bp_at(21, BP_FLOOR + 2, 22), BP_ROCK);
    bp_fill(g, bp_at(29, BP_FLOOR, 14), bp_at(31, BP_FLOOR, 20), BP_ROCK);   /* a step 1 high ... */
    bp_fill(g, bp_at(30, BP_FLOOR + 1, 15), bp_at(31, BP_FLOOR + 1, 19), BP_ROCK);   /* ... and on it another: the target stands at y = 6 */
    const size_t bytes = g->bytes;
    Block3Grid *start = SDL_malloc(bytes);
    REQUIRE(start != NULL);
    SDL_memcpy(start, g, bytes);
    Uint64 h1 = 0, h2 = 0, h3 = 0;
    const int reached = bp_chase(g, false, &h1);
    CHECK(reached > 0);
    printf("block paths: a walker reached the target over stairs and a ridge in %.1f s\n", reached / 60.0);
    SDL_memcpy(g, start, bytes);
    CHECK(bp_chase(g, false, &h2) == reached && h1 == h2);   /* the same run twice */
    /* A wall built across the way (x = 14, z 10 .. 24) after two seconds: it goes round its end. */
    SDL_memcpy(g, start, bytes);
    const int round = bp_chase(g, true, &h3);
    CHECK(round > reached);
    CHECK(bp_paths.refused == 0);
    SDL_free(start);
    SDL_free(g);
}

/* Ticks of a walker pool in the yard (target_alive false: they wander); counts walker-ticks a body was in water or a wall. */
static int bp_run(Block3Grid *g, Vec3 target, bool alive, int ticks, bool moving, int *standing)
{
    const Block3Frame f = bp_frame(g);
    PmoveTuning t;
    const Walker3World w = bp_world(&f, &t);
    int bad = 0;
    *standing = 0;
    for (int tick = 0; tick < ticks; tick++) {
        Vec3 at = target;
        if (moving) at = vec3_add(target, vec3(8.0f * SDL_cosf((float)tick / 120.0f), 0.0f, 8.0f * SDL_sinf((float)tick / 120.0f)));
        walkers3_tick(&bp_walkers, &w, at, alive, 1.0f / 60.0f);
        walkers3_separate(&bp_walkers, &w, NULL);
        for (int i = 0; i < WALKERS3_MAX; i++) {
            const Walker3 *m = &bp_walkers.items[i];
            if (!m->active) continue;
            const Block3Pos c = blockpath3_cell_at(&f, vec3(m->body.pos.x, m->body.pos.y + 0.1f, m->body.pos.z));
            const Uint32 k = block3_kind_of(block3_get(g, c.x, c.y, c.z));
            if (k == BP_WATER || k == BP_STONE) bad++;
            const Vec3 v = vec3_sub(m->body.pos, m->body.prev_pos);
            if (v.x * v.x + v.z * v.z < 1.0e-6f) (*standing)++;
        }
    }
    return bad;
}

/* A target that hops across a moat after the walker reaches it: the walker never walks into the water. */
static void test_walker_moat(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    bp_fill(g, bp_at(20, BP_FLOOR - 1, 0), bp_at(21, BP_FLOOR - 1, 47), BLOCK3_CELL(BP_WATER, 0));   /* a moat, 2 wide, its water in the floor */
    bp_fill(g, bp_at(20, BP_FLOOR - 2, 0), bp_at(21, BP_FLOOR - 2, 47), BP_ROCK);
    const Block3Frame f = bp_frame(g);
    PmoveTuning t;
    (void)bp_world(&f, &t);
    blockpath3_init(&bp_paths, NULL);
    walkers3_init(&bp_walkers, NULL);
    walkers3_wake(&bp_walkers, walkers3_spawn(&bp_walkers, 0, blockpath3_feet(&f, bp_at(10, BP_FLOOR, 20)), 0.0f, 3, &t));
    int standing = 0;
    CHECK(bp_run(g, blockpath3_feet(&f, bp_at(17, BP_FLOOR, 20)), true, 300, false, &standing) == 0);
    CHECK(vec3_length(vec3_sub(bp_walkers.items[0].body.pos, blockpath3_feet(&f, bp_at(17, BP_FLOOR, 20)))) < 1.6f);
    /* Across the moat (no way round: it runs the yard's length) and a hop back: never in the water. */
    CHECK(bp_run(g, blockpath3_feet(&f, bp_at(25, BP_FLOOR, 20)), true, 300, false, &standing) == 0);
    CHECK(bp_walkers.items[0].body.pos.x < 20.0f);
    CHECK(bp_run(g, blockpath3_feet(&f, bp_at(16, BP_FLOOR, 30)), true, 300, false, &standing) == 0);
    CHECK(vec3_length(vec3_sub(bp_walkers.items[0].body.pos, blockpath3_feet(&f, bp_at(16, BP_FLOOR, 30)))) < 1.6f);
    SDL_free(g);
}

/* Wanderers with no target beside water and a pit, 30 s: never in water or a wall, and they wander. */
static void test_walker_wander(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    bp_fill(g, bp_at(14, BP_FLOOR - 1, 14), bp_at(18, BP_FLOOR - 1, 18), BLOCK3_CELL(BP_WATER, 0));   /* a pond */
    bp_fill(g, bp_at(28, 1, 14), bp_at(31, BP_FLOOR - 1, 18), 0);                                     /* a pit 3 deep */
    const Block3Frame f = bp_frame(g);
    PmoveTuning t;
    (void)bp_world(&f, &t);
    blockpath3_init(&bp_paths, NULL);
    walkers3_init(&bp_walkers, NULL);
    for (int i = 0; i < 8; i++) walkers3_spawn(&bp_walkers, 0, blockpath3_feet(&f, bp_at(12 + 3 * i, BP_FLOOR, 22)), 0.0f, 11 + (Uint64)i, &t);
    Vec3 start[8];
    for (int i = 0; i < 8; i++) start[i] = bp_walkers.items[i].body.pos;
    int standing = 0;
    CHECK(bp_run(g, vec3(0, 0, 0), false, 60 * 30, false, &standing) == 0);
    int moved = 0;
    for (int i = 0; i < 8; i++) moved += vec3_length(vec3_sub(bp_walkers.items[i].body.pos, start[i])) > 1.0f;
    CHECK(moved >= 6);
    printf("block paths: 8 wanderers, 30 s: %u searches, %u paths cut or stale\n", (unsigned)bp_paths.searches, (unsigned)bp_paths.cut);
    SDL_free(g);
}

/* A crowd of 64 chasing a target that circles: how long the bodies stand (a search not yet come, or the crowd's press). */
static void test_walker_crowd(void)
{
    Block3Grid *g = bp_yard(0, 0);
    REQUIRE(g != NULL);
    bp_fill(g, bp_at(10, BP_FLOOR, 30), bp_at(38, BP_FLOOR + 3, 30), BP_ROCK);   /* a wall to go round */
    const Block3Frame f = bp_frame(g);
    PmoveTuning t;
    (void)bp_world(&f, &t);
    blockpath3_init(&bp_paths, NULL);
    walkers3_init(&bp_walkers, NULL);
    for (int i = 0; i < 64; i++)
        walkers3_wake(&bp_walkers, walkers3_spawn(&bp_walkers, 0, blockpath3_feet(&f, bp_at(4 + (i % 16) * 2, BP_FLOOR, 4 + (i / 16) * 3)), 0.0f, (Uint64)i, &t));
    int standing = 0;
    const Uint64 at = SDL_GetPerformanceCounter();
    CHECK(bp_run(g, blockpath3_feet(&f, bp_at(24, BP_FLOOR, 38)), true, 600, true, &standing) == 0);
    const double ms = (double)(SDL_GetPerformanceCounter() - at) * 1000.0 / (double)SDL_GetPerformanceFrequency() / 600.0;
    printf("block paths: 64 chasers round a wall after a circling target, 10 s: %u searches, %.0f%% of walker-ticks standing, %.2f ms a tick\n",
           (unsigned)bp_paths.searches, 100.0 * standing / (64.0 * 600.0), ms);
    CHECK(standing < 64 * 600 / 2);
    SDL_free(g);
}

/* ---- Walkers far from the start ------------------------------------------------------------------------ */

static BlockPaths3 bp_paths_far;   /* the far run's pool and walkers (static: large) */
static Walkers3 bp_walkers_far;

/* One run: its yard, its pools, its floating origin and the yard's corner cell. */
typedef struct BpRun {
    Block3Grid  *grid;
    BlockPaths3 *paths;
    Walkers3    *walkers;
    Block3Pos    origin, corner;
    int          rebases;
} BpRun;

/* A place in the yard (metres from its corner) as floats from the run's origin: the corner's place is a whole
 * number (exact), so two runs whose origin is as far from their corner get the same bits. */
static Vec3 bp_local(const BpRun *r, Vec3 in_yard)
{
    return vec3_add(block3_origin_place(r->origin, r->corner.x, r->corner.y, r->corner.z), in_yard);
}

/* Sets up a run in the yard at column (cx0, cz0): the stairs and ridge of test_walkers, three walkers awake. */
static bool bp_far_start(BpRun *r, Sint32 cx0, Sint32 cz0)
{
    r->grid = bp_yard(cx0, cz0);
    if (r->grid == NULL) return false;
    r->corner = (Block3Pos){ cx0 * 16, 0, cz0 * 16 };
    r->origin = r->corner;
    r->rebases = 0;
    const Sint32 x0 = r->corner.x, z0 = r->corner.z;
    for (Sint32 i = 0; i < 3; i++) bp_fill(r->grid, bp_at(x0 + 16 + i, BP_FLOOR, z0 + 12), bp_at(x0 + 16 + i, BP_FLOOR + i, z0 + 22), BP_ROCK);
    bp_fill(r->grid, bp_at(x0 + 19, BP_FLOOR, z0 + 12), bp_at(x0 + 21, BP_FLOOR + 2, z0 + 22), BP_ROCK);
    blockpath3_init(r->paths, NULL);
    walkers3_init(r->walkers, NULL);
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = 1.05f;
    const float spots[3][2] = { { 5.5f, 17.5f }, { 8.5f, 33.5f }, { 40.5f, 6.5f } };
    for (int k = 0; k < 3; k++) {
        const int i = walkers3_spawn(r->walkers, 0, bp_local(r, vec3(spots[k][0], (float)BP_FLOOR, spots[k][1])), 0.0f, 21 + (Uint64)k, &t);
        walkers3_wake(r->walkers, i);
    }
    return true;
}

/* One tick of a run: the rebase first (the origin follows walker 0), then the walkers chase the target. */
static void bp_far_tick(BpRun *r, int tick)
{
    Vec3 shift;
    if (block3_origin_follow(&r->origin, r->walkers->items[0].body.pos, 6.0f, &shift)) {
        walkers3_shift(r->walkers, shift);
        r->rebases++;
    }
    if (tick == 200) {   /* a wall across the yard: the paths are cut and searched again */
        bp_fill(r->grid, bp_at(r->corner.x + 28, BP_FLOOR, r->corner.z + 4), bp_at(r->corner.x + 28, BP_FLOOR + 3, r->corner.z + 40), BP_ROCK);
    }
    const Block3Frame f = { r->grid, BP_KINDS, BP_COUNT, r->origin };
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = 1.05f;
    const Walker3World w = { .move = { block3_pmove_trace, (void *)&f }, .tuning = &t, .paths = r->paths, .blocks = &f };
    const float a = (float)tick / 150.0f;
    const Vec3 target = bp_local(r, vec3(34.5f + 9.0f * SDL_cosf(a), (float)BP_FLOOR, 24.5f + 9.0f * SDL_sinf(a)));
    walkers3_tick(r->walkers, &w, target, true, 1.0f / 60.0f);
    walkers3_separate(r->walkers, &w, NULL);
}

/* The two runs' paths are the same, their cells the yards' offset apart. */
static bool bp_paths_match(const BpRun *a, const BpRun *b)
{
    const Sint32 dx = b->corner.x - a->corner.x, dz = b->corner.z - a->corner.z;
    for (int s = 0; s < 3; s++) {
        const BlockPath3 *p = blockpath3_get(a->paths, s), *q = blockpath3_get(b->paths, s);
        if (p == NULL || q == NULL) return p == q;
        if (p->serial != q->serial || p->state != q->state || p->count != q->count) return false;
        if (p->count == 0) continue;   /* no path held: its cells are not set */
        const Block3Pos ends[2][4] = { { p->from, p->to, p->start, p->end }, { q->from, q->to, q->start, q->end } };
        for (int k = 0; k < 4; k++) {
            if (ends[1][k].x != ends[0][k].x + dx || ends[1][k].y != ends[0][k].y || ends[1][k].z != ends[0][k].z + dz) return false;
        }
        if (p->count > 1 && SDL_memcmp(p->step, q->step, (size_t)(p->count - 1)) != 0) return false;
    }
    return true;
}

static void test_walkers_far(void)
{
    const Sint32 far_columns = 625000;   /* 10 000 km in columns of 16 m */
    BpRun home = { .paths = &bp_paths, .walkers = &bp_walkers }, out = { .paths = &bp_paths_far, .walkers = &bp_walkers_far };
    REQUIRE(bp_far_start(&home, 0, 0) && bp_far_start(&out, far_columns, -far_columns));
    int differ = 0, paths_differ = 0, walked = 0;
    for (int tick = 0; tick < 60 * 25; tick++) {
        bp_far_tick(&home, tick);
        bp_far_tick(&out, tick);
        differ += !same_bytes(home.walkers->items, out.walkers->items, sizeof home.walkers->items) ||
                  home.walkers->event_count != out.walkers->event_count ||
                  !same_bytes(home.walkers->events, out.walkers->events, sizeof home.walkers->events);
        differ += home.origin.x - home.corner.x != out.origin.x - out.corner.x || home.origin.z - home.corner.z != out.origin.z - out.corner.z;
        paths_differ += !bp_paths_match(&home, &out);
        const BlockPath3 *p0 = blockpath3_get(home.paths, 0);
        walked += p0 != NULL && p0->count > 1;   /* ticks the first walker held a path of cells to compare */
    }
    CHECK(differ == 0 && paths_differ == 0 && walked > 300);
    CHECK(home.rebases > 5 && home.rebases == out.rebases && bp_paths.searches > 3 && bp_paths.refused == 0);
    /* The walkers' world places: exactly the yards' offset apart, and every float near its origin. */
    for (int i = 0; i < 3; i++) {
        const DVec3 a = block3_origin_world(home.origin, home.walkers->items[i].body.pos);
        const DVec3 b = block3_origin_world(out.origin, out.walkers->items[i].body.pos);
        CHECK(b.x - a.x == (double)far_columns * 16.0 && b.z - a.z == -(double)far_columns * 16.0 && b.y == a.y);
    }
    CHECK(SDL_fabsf(out.walkers->items[0].body.pos.x) <= 7.0f && SDL_fabsf(out.walkers->items[0].body.pos.z) <= 7.0f);
    SDL_free(home.grid);
    SDL_free(out.grid);
}

int main(void)
{
    test_rules();
    test_steps_and_drops();
    test_round_and_short();
    test_edge_and_long();
    test_same_path();
    test_mending();
    test_pool();
    test_walkers();
    test_walker_moat();
    test_walker_wander();
    test_walker_crowd();
    test_walkers_far();
    return test_finish();
}
