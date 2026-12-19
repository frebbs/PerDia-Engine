/* =============================================================================
 * tests/test_recipes.c: recipe files read, grids matched, results taken and a
 * timed station burnt (systems/recipes.h), headless
 *
 * The reader: a file of every kind of line read, and each mistake refused
 * with its own line's number. The match: a pattern anywhere in the grid,
 * mirrored when it says so (and not when it does not), groups, shapeless
 * counts, an input a group and a kind both want, the file's order, a
 * station that also makes a smaller one's recipes; and the NEAREST WRONG
 * grids, one cell off, that must not match. Hundreds of recipes, each
 * found. Taking: one of every input used, what is left behind kept. The
 * timed station: fuel, time, a full output, what a fuel leaves.
 * ============================================================================= */

#include "test_common.h"

#include <stdio.h>
#include <SDL3/SDL.h>
#include "core/describe.h"
#include "systems/items.h"
#include "systems/recipes.h"

enum { LOG = 1, OAK, BIRCH, STICK, COAL, ORE, INGOT, PICK, HOE, AXE, MILK, BUCKET, SUGAR, EGG, CAKE, TORCH, RED, BLUE, PURPLE,
       LAVA, GEM, DOOR, CHEST, KIND_COUNT };

#define KIND(name, words, stack) { name, words, stack, 0, 0, 0, { 0 }, ITEM_SHAPE_BLOCK, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } }
static const ItemKind KINDS[KIND_COUNT] = {
    [LOG] = KIND("log", "LOG", 64), [OAK] = KIND("oak_plank", "OAK PLANK", 64), [BIRCH] = KIND("birch_plank", "BIRCH PLANK", 64),
    [STICK] = KIND("stick", "STICK", 64), [COAL] = KIND("coal", "COAL", 64), [ORE] = KIND("iron_ore", "IRON ORE", 64),
    [INGOT] = KIND("iron_ingot", "IRON INGOT", 64), [PICK] = KIND("pickaxe", "PICKAXE", 1), [HOE] = KIND("hoe", "HOE", 1),
    [AXE] = KIND("axe", "AXE", 1), [MILK] = KIND("milk", "MILK", 1), [BUCKET] = KIND("bucket", "BUCKET", 16),
    [SUGAR] = KIND("sugar", "SUGAR", 64), [EGG] = KIND("egg", "EGG", 16), [CAKE] = KIND("cake", "CAKE", 1),
    [TORCH] = KIND("torch", "TORCH", 64), [RED] = KIND("red", "RED", 64), [BLUE] = KIND("blue", "BLUE", 64),
    [PURPLE] = KIND("purple", "PURPLE", 64), [LAVA] = KIND("lava", "LAVA", 1), [GEM] = KIND("gem", "GEM", 64),
    [DOOR] = KIND("door", "DOOR", 8), [CHEST] = KIND("chest", "CHEST", 8),
};
static const ItemKinds K = { KINDS, KIND_COUNT };

static const char FILE_TEXT[] =
    "# a station is named before it is used\n"
    "station hand 2\n"
    "station table 3 hand\n"
    "station furnace timed\n"
    "group plank oak_plank birch_plank\n"
    "\n"
    "shapeless hand oak_plank*4 log\n"
    "shaped hand stick*4 P/P P=@plank\n"
    "shaped table pickaxe PPP/.S./.S. P=@plank S=stick\n"
    "shaped table hoe mirror PP/.S/.S P=@plank S=stick\n"
    "shaped table axe PP/PS/.S P=@plank S=stick   # not mirrored\n"
    "shapeless hand torch*4 coal stick\n"
    "shapeless hand purple*2 red blue\n"
    "shapeless table cake milk>bucket*3 sugar*2 egg log*3\n"
    "shaped hand gem G./.G G=coal\n"
    "shaped table chest PP/PP P=@plank\n"
    "shapeless table door @plank oak_plank\n"
    "shapeless table bucket oak_plank*2   # never made: the door comes first\n"
    "timed furnace iron_ingot iron_ore 20\n"
    "fuel coal 100\n"
    "fuel @plank 30\n"
    "fuel lava>bucket 500\n";

static Recipes g_r;   /* about 100 KB: static, off the stack */
static int g_hand, g_table, g_furnace;

/* A grid of 'side' x 'side' laid out from rows of letters: '.' empty, else
 * the kind KEYS gives that letter. */
static void lay(Container *grid, int side, const char *rows)
{
    container_init(grid, side * side);
    static const struct { char c; int kind; } KEYS[] = {
        { 'L', LOG }, { 'O', OAK }, { 'B', BIRCH }, { 'S', STICK }, { 'C', COAL }, { 'I', ORE }, { 'M', MILK },
        { 'U', SUGAR }, { 'E', EGG }, { 'R', RED }, { 'b', BLUE }, { 'G', GEM },
    };
    for (int i = 0; i < side * side && rows[i] != '\0'; i++) {
        for (int k = 0; k < (int)SDL_arraysize(KEYS); k++) {
            if (rows[i] == KEYS[k].c) grid->slot[i] = item_stack(KEYS[k].kind, 1);
        }
    }
}

/* The result kind a grid makes at a station (0: nothing). */
static int makes(int station, int side, const char *rows)
{
    Container grid;
    lay(&grid, side, rows);
    const RecipeMatch m = recipes_match(&g_r, &K, station, &grid);
    return m.recipe >= 0 ? g_r.recipe[m.recipe].result.kind : 0;
}

static void test_read(void)
{
    char error[160];
    const bool ok = recipes_read(&g_r, &K, FILE_TEXT, error, sizeof error);
    if (!ok) fprintf(stderr, "%s\n", error);
    REQUIRE(ok);
    g_hand = recipes_station(&g_r, "hand");
    g_table = recipes_station(&g_r, "table");
    g_furnace = recipes_station(&g_r, "furnace");
    CHECK(g_hand == 0 && g_table == 1 && g_furnace == 2 && recipes_station(&g_r, "oven") == -1);
    CHECK(g_r.recipes == 13 && g_r.groups == 1 && g_r.fuels == 3 && g_r.keys == 13);   /* 12 indexed, one mirrored twice */
    const Recipe *stick = &g_r.recipe[1];
    CHECK(stick->type == RECIPE_SHAPED && stick->w == 1 && stick->h == 2 && stick->result.count == 4 && stick->line == 8);
    CHECK(stick->in[0] == -1 && recipes_accepts(&g_r, stick->in[0], BIRCH) && !recipes_accepts(&g_r, stick->in[0], LOG));
    const Recipe *cake = &g_r.recipe[7];
    CHECK(cake->type == RECIPE_SHAPELESS && cake->w == 9 && cake->in[0] == MILK && cake->leave[0] == BUCKET && cake->leave[3] == 0);
    CHECK(g_r.recipe[12].type == RECIPE_TIMED && g_r.recipe[12].ticks == 20 && recipes_timed_for(&g_r, g_furnace, ORE) == 12);
    CHECK(recipes_fuel_ticks(&g_r, OAK) == 30 && recipes_fuel_ticks(&g_r, COAL) == 100 && recipes_fuel_ticks(&g_r, LOG) == 0);
}

/* One mistake a file: refused, with the line it is on and what is wrong. */
static void refuses(const char *bad_line, const char *want)
{
    char text[1024], error[200];
    snprintf(text, sizeof text, "station hand 2\nstation table 3 hand\nstation furnace timed\ngroup plank oak_plank birch_plank\n"
                                "shaped hand stick*4 P/P P=@plank\n%s\n", bad_line);
    static Recipes r;
    const bool ok = recipes_read(&r, &K, text, error, sizeof error);
    const bool right = !ok && SDL_strstr(error, "line 6: ") == error && SDL_strstr(error, want) != NULL && r.recipes == 0;
    if (!right) fprintf(stderr, "'%s' gave '%s', not 'line 6: ...%s...'\n", bad_line, ok ? "(read)" : error, want);
    CHECK(right);
}

static void test_mistakes(void)
{
    refuses("shaped hand torch*4 C/S C=coal S=stik", "unknown kind 'stik'");
    refuses("shaped table pickaxe PPP/.S/.S. P=@plank S=stick", "ragged pattern: row 2 has 2 cells, row 1 has 3");
    refuses("shaped hand stick*2 P/P P=@plank", "the same recipe as line 5");
    refuses("shaped hand stick*4 P/P P=@wood", "unknown group '@wood'");
    refuses("shapeless oven torch coal", "unknown station 'oven'");
    refuses("shaped hand gem G./.G G=coal Q=log", "the key 'Q' is not in the pattern");
    refuses("shaped hand gem G./.H G=coal", "'H' in the pattern has no key");
    refuses("shaped hand gem GGG G=coal", "bigger than the station's 2 x 2");
    refuses("shapeless hand pickaxe*2 log", "more than its largest stack");
    refuses("shapless hand torch coal", "unknown word 'shapless'");
    refuses("timed table iron_ingot iron_ore 20", "'table' is a grid, not a timed station");
    refuses("shapeless hand torch coal*5", "more inputs than the station's 4 cells");
    /* A recipe and its own mirror image are one recipe: the second is refused, on ITS line. */
    char error[200];
    static Recipes r;
    CHECK(!recipes_read(&r, &K, "station table 3\ngroup plank oak_plank\nshaped table hoe mirror PP/.S/.S P=@plank S=stick\n"
                                    "\nshaped table hoe PP/S./S. P=@plank S=stick\n", error, sizeof error));
    CHECK(SDL_strcmp(error, "line 5: the same recipe as line 3") == 0);
    /* A pattern with empty rows round it is cut to its cells: the same as the plain one. */
    CHECK(!recipes_read(&r, &K, "station table 3\nshaped table gem .../.C./... C=coal\nshaped table gem C C=coal\n", error, sizeof error));
    CHECK(SDL_strcmp(error, "line 3: the same recipe as line 2") == 0);
    CHECK(recipes_read(&r, &K, "", error, sizeof error) && r.recipes == 0 && error[0] == '\0');
}

/* A pattern anywhere it fits; groups; mirrored only when it says so; the
 * nearest wrong grids. */
static void test_shaped(void)
{
    CHECK(makes(g_hand, 2, "O.O.") == STICK && makes(g_hand, 2, ".B.O") == STICK);   /* either column, mixed planks */
    CHECK(makes(g_table, 3, "....O..B.") == STICK && makes(g_table, 3, "..O..O...") == STICK);   /* in a table, anywhere */
    CHECK(makes(g_hand, 2, "L.L.") == 0 && makes(g_hand, 2, "OO..") == 0 && makes(g_hand, 2, "O...") == 0);
    CHECK(makes(g_table, 3, "O.O.O....") == 0);   /* two apart is not one under the other */
    CHECK(makes(g_table, 3, "OOO.S..S.") == PICK && makes(g_table, 3, "OBO.S..S.") == PICK);
    CHECK(makes(g_table, 3, "OOO.S..SS") == 0 && makes(g_table, 3, "OOO.S....") == 0 && makes(g_table, 3, "OOOS...S.") == 0);
    CHECK(makes(g_table, 3, "OO..S..S.") == HOE && makes(g_table, 3, ".OO..S..S") == HOE);   /* as written, either side */
    CHECK(makes(g_table, 3, "OO.S..S..") == HOE && makes(g_table, 3, ".OO.S..S.") == HOE);   /* and its mirror image */
    Container grid;
    lay(&grid, 3, ".OO.S..S.");
    CHECK(recipes_match(&g_r, &K, g_table, &grid).mirrored);
    lay(&grid, 3, ".OO..S..S");
    CHECK(!recipes_match(&g_r, &K, g_table, &grid).mirrored);
    CHECK(makes(g_table, 3, "OO.OS..S.") == AXE && makes(g_table, 3, "OO.SO.S..") == 0);   /* not mirrored: its mirror is nothing */
    CHECK(makes(g_hand, 2, "C..C") == GEM && makes(g_hand, 2, ".CC.") == 0 && makes(g_table, 3, "...C...C.") == GEM);
    CHECK(makes(g_table, 3, "OO.OO....") == CHEST && makes(g_hand, 2, "OOOO") == 0);   /* a table's recipe is not the hand's */
    CHECK(makes(g_furnace, 2, "O.O.") == 0 && makes(99, 2, "O.O.") == 0);   /* no grid there */
    container_init(&grid, 2);
    CHECK(recipes_match(&g_r, &K, g_table, &grid).recipe == -1);   /* a grid smaller than its station */
}

/* By count; a group and a kind both wanting a cell; the file's order. */
static void test_shapeless(void)
{
    CHECK(makes(g_hand, 2, "R..b") == PURPLE && makes(g_table, 3, "b.......R") == PURPLE && makes(g_hand, 2, "L...") == OAK);
    CHECK(makes(g_hand, 2, "R.Rb") == 0 && makes(g_hand, 2, "R...") == 0 && makes(g_hand, 2, "RR..") == 0);
    CHECK(makes(g_hand, 2, "CS..") == TORCH && makes(g_hand, 2, "C...") == 0);
    CHECK(makes(g_table, 3, "MMMUULEL.") == 0 && makes(g_table, 3, "MMMUULELL") == CAKE);
    CHECK(makes(g_table, 3, "OB.......") == DOOR && makes(g_table, 3, "BO.......") == DOOR);   /* "@plank" must take the birch */
    CHECK(makes(g_table, 3, "BB.......") == 0);   /* no oak: the door's second input has none */
    CHECK(makes(g_table, 3, "OO.......") == DOOR);   /* oak and oak: the door and the bucket both; the door is first */
    CHECK(makes(g_table, 3, "O..O.....") == STICK);   /* one over the other: the stick's pattern, earlier still */
}

/* Taking: one of each input, the result, and what is left behind. */
static void test_take(void)
{
    Container grid;
    lay(&grid, 3, "MMMUULELL");
    grid.slot[3].count = 5;   /* five sugar in one cell: one is used */
    ItemLedger l = { 0 };
    RecipeTake t;
    CHECK(recipes_take(&g_r, &K, g_table, &grid, &t, &l));
    CHECK(t.result.kind == CAKE && t.result.count == 1 && t.lefts == 0);
    CHECK(grid.slot[0].kind == BUCKET && grid.slot[1].kind == BUCKET && grid.slot[2].kind == BUCKET);   /* the emptied buckets stay */
    CHECK(grid.slot[3].kind == SUGAR && grid.slot[3].count == 4 && item_stack_empty(grid.slot[4]) && item_stack_empty(grid.slot[8]));
    CHECK(item_ledger_of(&l, MILK) == -3 && item_ledger_of(&l, BUCKET) == 3 && item_ledger_of(&l, CAKE) == 1 && item_ledger_of(&l, SUGAR) == -2);
    CHECK(!recipes_take(&g_r, &K, g_table, &grid, &t, &l) && item_stack_empty(t.result));
    /* A milk in a cell that still holds more (a stack of them, were it allowed): its bucket is handed back. */
    lay(&grid, 3, "MMMUULELL");
    grid.slot[0] = (ItemStack){ MILK, 2, 0, 0 };
    CHECK(recipes_take(&g_r, &K, g_table, &grid, &t, NULL) && t.lefts == 1 && t.left[0].kind == BUCKET && grid.slot[0].count == 1);
    /* Repeated while the inputs last. */
    lay(&grid, 2, "O.O.");
    grid.slot[0].count = 3;
    grid.slot[2].count = 2;
    int made = 0;
    while (recipes_take(&g_r, &K, g_hand, &grid, &t, NULL)) made += t.result.count;
    CHECK(made == 8 && grid.slot[0].count == 1 && item_stack_empty(grid.slot[2]));
}

/* The timed station: fuel lit when there is work, the result every 20
 * ticks, nothing made into a full output, what a fuel leaves behind. */
static void test_burner(void)
{
    Container f;
    container_init(&f, RECIPE_BURNER_SLOTS);
    f.slot[RECIPE_BURNER_IN] = item_stack(ORE, 3);
    f.slot[RECIPE_BURNER_FUEL] = item_stack(COAL, 2);
    RecipeBurner b = { 0 };
    ItemLedger l = { 0 };
    for (int i = 0; i < 59; i++) recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, &l);
    CHECK(f.slot[RECIPE_BURNER_OUT].count == 2 && f.slot[RECIPE_BURNER_FUEL].count == 1 && b.burn == 41 && b.progress == 19);
    recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, &l);
    CHECK(f.slot[RECIPE_BURNER_OUT].count == 3 && item_stack_empty(f.slot[RECIPE_BURNER_IN]));
    for (int i = 0; i < 100; i++) recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, &l);
    CHECK(f.slot[RECIPE_BURNER_FUEL].count == 1 && b.burn == 0);   /* no work: no more fuel lit */
    CHECK(item_ledger_of(&l, ORE) == -3 && item_ledger_of(&l, INGOT) == 3 && item_ledger_of(&l, COAL) == -1);
    /* A full output: the work waits, its progress at 0. */
    f.slot[RECIPE_BURNER_IN] = item_stack(ORE, 1);
    f.slot[RECIPE_BURNER_OUT] = item_stack(INGOT, 64);
    for (int i = 0; i < 30; i++) recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, &l);
    CHECK(b.progress == 0 && f.slot[RECIPE_BURNER_IN].count == 1 && f.slot[RECIPE_BURNER_FUEL].count == 1);
    /* Lava leaves its bucket in the fuel slot. */
    container_init(&f, RECIPE_BURNER_SLOTS);
    f.slot[RECIPE_BURNER_IN] = item_stack(ORE, 1);
    f.slot[RECIPE_BURNER_FUEL] = item_stack(LAVA, 1);
    SDL_zero(b);
    recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, NULL);
    CHECK(f.slot[RECIPE_BURNER_FUEL].kind == BUCKET && b.burn_full == 500 && b.burn == 499 && b.progress == 1);
    /* The input taken away: the work starts again from nothing. */
    f.slot[RECIPE_BURNER_IN] = (ItemStack){ 0 };
    recipes_burner_tick(&g_r, &K, g_furnace, &f, &b, NULL);
    CHECK(b.progress == 0 && b.recipe == -1);
    char why[256];
    CHECK(desc_check(&desc_recipe_burner, why, sizeof why));
}

/* Hundreds of recipes: every pair of 25 kinds a shapeless recipe of its own,
 * and every one found again from its grid, nothing else matching. */
static void test_many(void)
{
    enum { N = 25 };
    static ItemKind kinds[N + 1];
    static char names[N + 1][8];
    for (int k = 1; k <= N; k++) {
        snprintf(names[k], sizeof names[k], "k%d", k);
        kinds[k] = (ItemKind){ names[k], names[k], 64, 0, 0, 0, { 0 }, 0, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } };
    }
    const ItemKinds many = { kinds, N + 1 };
    static char text[32 * 1024];
    size_t at = (size_t)snprintf(text, sizeof text, "station table 3\n");
    for (int a = 1; a <= N; a++) {
        for (int b = a + 1; b <= N; b++) at += (size_t)snprintf(text + at, sizeof text - at, "shapeless table k%d k%d k%d\n", (a * 7 + b) % N + 1, a, b);
    }
    char error[160];
    static Recipes r;
    REQUIRE(recipes_read(&r, &many, text, error, sizeof error));
    CHECK(r.recipes == N * (N - 1) / 2);
    int found = 0;
    for (int a = 1; a <= N; a++) {
        for (int b = a + 1; b <= N; b++) {
            Container grid;
            container_init(&grid, 9);
            grid.slot[8] = item_stack(a, 1);
            grid.slot[(a + b) % 8] = item_stack(b, 1);
            const RecipeMatch m = recipes_match(&r, &many, 0, &grid);
            found += m.recipe >= 0 && r.recipe[m.recipe].result.kind == (a * 7 + b) % N + 1 ? 1 : 0;
        }
    }
    CHECK(found == N * (N - 1) / 2);
}

int main(void)
{
    test_read();
    test_mistakes();
    test_shaped();
    test_shapeless();
    test_take();
    test_burner();
    test_many();
    return test_finish();
}
