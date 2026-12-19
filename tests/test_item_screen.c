/* =============================================================================
 * tests/test_item_screen.c: the item screen (ui/item_screen.h), its input
 * from a game's Input and its drawing (ui/item_draw.h), headless
 *
 * A bench like a game's: a pack of 36 (its first nine the hotbar's row), a
 * chest, a crafting table's grid and its result, a furnace's three slots.
 * Each control's rule with the pointer and with the keys; making a recipe
 * once and "as many as the inputs last" into a pack that fills up; closing
 * with a stack in hand. Then the rules that hold them all, over thousands of
 * random presses from a seeded generator, the furnace burning between them:
 * every kind's count, in every container and the hand, is what it was plus
 * what recipes made less what they used and what was dropped; and the same
 * presses give the same bench, byte for byte.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/describe.h"
#include "core/rng.h"
#include "input/input.h"
#include "render/renderer.h"
#include "systems/items.h"
#include "systems/recipes.h"
#include "ui/hotbar.h"
#include "ui/item_draw.h"
#include "ui/item_screen.h"

enum { LOG = 1, PLANK, STICK, COAL, ORE, INGOT, PICK, MILK, BUCKET, CAKE, GEM, KIND_COUNT };
enum { FUEL = 1u };   /* the kinds' flag a furnace's fuel slot takes */

#define KIND(name, stack, wear, flags) { name, name, stack, wear, 0, flags, { 0 }, ITEM_SHAPE_BLOCK, { 1, 1, 1, 1 }, { 1, 1, 1, 1 } }
static const ItemKind KINDS[KIND_COUNT] = {
    [LOG] = KIND("log", 64, 0, FUEL), [PLANK] = KIND("plank", 64, 0, FUEL), [STICK] = KIND("stick", 64, 0, 0),
    [COAL] = KIND("coal", 64, 0, FUEL), [ORE] = KIND("ore", 64, 0, 0), [INGOT] = KIND("ingot", 64, 0, 0),
    [PICK] = KIND("pick", 1, 9, 0), [MILK] = KIND("milk", 1, 0, 0), [BUCKET] = KIND("bucket", 16, 0, 0),
    [CAKE] = KIND("cake", 1, 0, 0), [GEM] = KIND("gem", 7, 0, 0),
};
static const ItemKinds K = { KINDS, KIND_COUNT };

static const char RECIPES[] =
    "station table 3\n"
    "station furnace timed\n"
    "shapeless table plank*4 log\n"
    "shaped table stick*4 P/P P=plank\n"
    "shaped table pick PPP/.S./.S. P=plank S=stick\n"
    "shapeless table cake milk>bucket gem\n"
    "timed furnace ingot ore 5\n"
    "fuel coal 40\n"
    "fuel plank 10\n";

static Recipes g_recipes;

/* What a game's World would hold. */
typedef struct Bench {
    Container    pack, chest, table, furnace;
    ItemScreen   screen;
    RecipeBurner burner;
} Bench;

enum { A_MAIN, A_HOT, A_GRID, A_RESULT, A_CHEST, A_IN, A_FUEL, A_OUT, AREAS };

static ItemArea area(Container *box, int first, int count, int columns, int role, float x, float y)
{
    ItemArea a;
    SDL_zero(a);
    a.box = box;
    a.first = first;
    a.count = count;
    a.columns = columns;
    a.role = role;
    a.at = vec2(x, y);
    return a;
}

/* The bench's screen: made anew for each call, as a game makes it. */
static void bench_setup(Bench *b, ItemScreenSetup *set)
{
    SDL_zerop(set);
    set->area[A_MAIN] = area(&b->pack, 9, 27, 9, ITEM_AREA_STORE, 600.0f, 600.0f);
    set->area[A_HOT] = area(&b->pack, 0, 9, 9, ITEM_AREA_STORE, 600.0f, 840.0f);
    set->area[A_GRID] = area(&b->table, 0, 9, 3, ITEM_AREA_GRID, 100.0f, 150.0f);
    set->area[A_RESULT] = area(NULL, 0, 1, 1, ITEM_AREA_RESULT, 420.0f, 222.0f);
    set->area[A_CHEST] = area(&b->chest, 0, 27, 9, ITEM_AREA_STORE, 1000.0f, 150.0f);
    set->area[A_IN] = area(&b->furnace, 0, 1, 1, ITEM_AREA_STORE, 600.0f, 150.0f);
    set->area[A_FUEL] = area(&b->furnace, 1, 1, 1, ITEM_AREA_STORE, 600.0f, 294.0f);
    set->area[A_OUT] = area(&b->furnace, 2, 1, 1, ITEM_AREA_OUTPUT, 720.0f, 222.0f);
    set->area[A_FUEL].accepts = FUEL;
    set->area[A_GRID].station = recipes_station(&g_recipes, "table");
    set->area[A_RESULT].grid = A_GRID;
    const int sends[AREAS][2] = { { A_CHEST, A_HOT }, { A_CHEST, A_MAIN }, { A_MAIN, A_HOT }, { 0 }, { A_HOT, A_MAIN },
                                  { A_MAIN, A_HOT }, { A_MAIN, A_HOT }, { A_HOT, A_MAIN } };
    for (int a = 0; a < AREAS; a++) {
        set->area[a].sends = a == A_RESULT ? 0 : 2;
        set->area[a].send[0] = sends[a][0];
        set->area[a].send[1] = sends[a][1];
    }
    set->areas = AREAS;
    set->kinds = &K;
    set->recipes = &g_recipes;
    set->pack = &b->pack;
    set->slot = 64.0f;
    set->gap = 8.0f;
}

static void bench_init(Bench *b)
{
    SDL_zerop(b);
    container_init(&b->pack, 36);
    container_init(&b->chest, 27);
    container_init(&b->table, 9);
    container_init(&b->furnace, RECIPE_BURNER_SLOTS);
}

/* A kind's count everywhere: every container and the hand. */
static int count_kind(const Bench *b, int kind)
{
    int n = container_count(&b->pack, kind) + container_count(&b->chest, kind) + container_count(&b->table, kind) +
            container_count(&b->furnace, kind);
    return n + (b->screen.held.kind == kind ? b->screen.held.count : 0);
}

/* What the steps made, used and dropped, by kind: the account the counts must keep. */
static int g_delta[KIND_COUNT];

static void account(const ItemScreenResult *r)
{
    for (int i = 0; i < r->ledger.kinds; i++) g_delta[r->ledger.kind[i]] += r->ledger.delta[i];
    for (int i = 0; i < r->drops; i++) g_delta[r->drop[i].kind] -= r->drop[i].count;
}

/* One step of the screen. */
static ItemScreenResult step(Bench *b, const ItemPress *p)
{
    ItemScreenSetup set;
    bench_setup(b, &set);
    const ItemScreenResult r = item_screen_step(&b->screen, &set, p);
    account(&r);
    return r;
}

/* A click on a slot (button 1 primary, 2 secondary): pressed one tick, let go the next. */
static void click(Bench *b, int a, int i, int button, bool shift)
{
    ItemScreenSetup set;
    bench_setup(b, &set);
    const Vec2 c = item_area_slot(&set, a, i);
    ItemPress p = { .x = c.x + 30.0f, .y = c.y + 30.0f, .pointer = true, .moved = true, .shift = shift };
    if (button == 1) p.primary_pressed = p.primary_held = true;
    else p.secondary_pressed = p.secondary_held = true;
    (void)step(b, &p);
    ItemPress up = { .x = p.x, .y = p.y, .pointer = true, .shift = shift };
    if (button == 1) up.primary_released = true; else up.secondary_released = true;
    (void)step(b, &up);
}

static void open_bench(Bench *b)
{
    ItemScreenSetup set;
    bench_setup(b, &set);
    item_screen_open(&b->screen, &set);
}

/* Pick up, put down, merge, swap, split, one, with the pointer. */
static void test_pointer(void)
{
    static Bench b;
    bench_init(&b);
    b.pack.slot[9] = item_stack(LOG, 40);
    b.pack.slot[10] = item_stack(LOG, 30);
    b.pack.slot[11] = item_stack(GEM, 5);
    open_bench(&b);
    click(&b, A_MAIN, 0, 1, false);
    CHECK(b.screen.held.kind == LOG && b.screen.held.count == 40 && item_stack_empty(b.pack.slot[9]));
    click(&b, A_MAIN, 1, 1, false);   /* onto the same item: 34 fit, 6 stay in hand */
    CHECK(b.pack.slot[10].count == 64 && b.screen.held.count == 6);
    click(&b, A_MAIN, 2, 1, false);   /* another item: they change places */
    CHECK(b.pack.slot[11].kind == LOG && b.pack.slot[11].count == 6 && b.screen.held.kind == GEM && b.screen.held.count == 5);
    click(&b, A_CHEST, 4, 2, false);   /* secondary while holding: one */
    CHECK(b.chest.slot[4].count == 1 && b.screen.held.count == 4);
    click(&b, A_CHEST, 4, 1, false);
    CHECK(b.chest.slot[4].count == 5 && item_stack_empty(b.screen.held));
    click(&b, A_CHEST, 4, 2, false);   /* secondary, empty-handed: the bigger half */
    CHECK(b.screen.held.count == 3 && b.chest.slot[4].count == 2);
    click(&b, A_OUT, 0, 1, false);   /* an output takes nothing in */
    CHECK(b.screen.held.count == 3 && item_stack_empty(b.furnace.slot[2]));
    click(&b, A_FUEL, 0, 1, false);   /* a fuel slot takes only fuel: a gem stays in hand */
    CHECK(b.screen.held.count == 3 && item_stack_empty(b.furnace.slot[1]));
    CHECK(container_valid(&b.pack, &K) && container_valid(&b.chest, &K));
}

/* A drag: the primary spreads evenly, the secondary puts one on each slot. */
static void test_drag(void)
{
    static Bench b;
    bench_init(&b);
    b.pack.slot[0] = item_stack(STICK, 20);
    open_bench(&b);
    click(&b, A_HOT, 0, 1, false);
    ItemScreenSetup set;
    bench_setup(&b, &set);
    for (int i = 0; i < 3; i++) {   /* pressed over chest slot 0, dragged over 1 and 2, let go */
        const Vec2 c = item_area_slot(&set, A_CHEST, i);
        const ItemPress p = { .x = c.x + 20.0f, .y = c.y + 20.0f, .pointer = true, .moved = true, .primary_pressed = i == 0, .primary_held = true };
        (void)step(&b, &p);
    }
    const ItemPress up = { .x = 0.0f, .y = 0.0f, .pointer = true, .primary_released = true };
    (void)step(&b, &up);
    CHECK(b.chest.slot[0].count == 6 && b.chest.slot[1].count == 6 && b.chest.slot[2].count == 6 && b.screen.held.count == 2);
    for (int i = 3; i < 6; i++) {
        const Vec2 c = item_area_slot(&set, A_CHEST, i);
        const ItemPress p = { .x = c.x + 20.0f, .y = c.y + 20.0f, .pointer = true, .moved = true, .secondary_pressed = i == 3, .secondary_held = true };
        (void)step(&b, &p);
    }
    CHECK(b.chest.slot[3].count == 1 && b.chest.slot[4].count == 1 && item_stack_empty(b.chest.slot[5]) && item_stack_empty(b.screen.held));
    const ItemPress up2 = { .pointer = true, .secondary_released = true };
    (void)step(&b, &up2);
    CHECK(b.screen.drag == 0);
}

/* Shift-click, a recipe into the hand, "make all" into a pack that fills, what is left behind. */
static void test_making(void)
{
    static Bench b;
    bench_init(&b);
    b.pack.slot[9] = item_stack(LOG, 3);
    open_bench(&b);
    click(&b, A_MAIN, 0, 1, true);   /* shift: to the chest */
    CHECK(b.chest.slot[0].count == 3 && item_stack_empty(b.pack.slot[9]));
    click(&b, A_CHEST, 0, 1, true);   /* and back: the hotbar's row first */
    CHECK(b.pack.slot[0].count == 3);
    click(&b, A_HOT, 0, 1, false);
    click(&b, A_GRID, 4, 1, false);
    CHECK(b.table.slot[4].count == 3);
    click(&b, A_RESULT, 0, 1, false);   /* once, into the hand */
    CHECK(b.screen.held.kind == PLANK && b.screen.held.count == 4 && b.table.slot[4].count == 2 && g_delta[PLANK] >= 4);
    click(&b, A_RESULT, 0, 1, true);   /* shift: as many as last, into the pack (the hand keeps its four) */
    CHECK(container_count(&b.pack, PLANK) == 8 && item_stack_empty(b.table.slot[4]) && b.screen.held.count == 4);
    /* A full pack: "make all" stops before making what has nowhere to go. */
    for (int i = 0; i < 36; i++) b.pack.slot[i] = item_stack(GEM, 7);
    b.table.slot[0] = item_stack(LOG, 5);
    click(&b, A_RESULT, 0, 1, true);
    CHECK(b.table.slot[0].count == 5 && container_count(&b.pack, PLANK) == 0);
    /* The milk's bucket stays in its cell. */
    SDL_zeroa(b.table.slot);
    b.table.slot[0] = item_stack(MILK, 1);
    b.table.slot[5] = item_stack(GEM, 1);
    b.screen.held = (ItemStack){ 0 };
    click(&b, A_RESULT, 0, 1, false);
    CHECK(b.screen.held.kind == CAKE && b.table.slot[0].kind == BUCKET && item_stack_empty(b.table.slot[5]));
}

/* Closing with a stack in hand, and a grid with things in it. */
static void test_close(void)
{
    static Bench b;
    bench_init(&b);
    b.pack.slot[12] = item_stack(ORE, 10);
    open_bench(&b);
    click(&b, A_MAIN, 3, 1, false);
    b.table.slot[0] = item_stack(STICK, 2);
    ItemPress close = { .close = true };
    ItemScreenResult r = step(&b, &close);
    CHECK(r.closed && !b.screen.open && item_stack_empty(b.screen.held) && b.pack.slot[12].count == 10 && r.drops == 0);
    CHECK(container_count(&b.pack, STICK) == 2 && item_stack_empty(b.table.slot[0]));
    /* Its slot taken meanwhile, the pack full: dropped, never lost. */
    open_bench(&b);
    click(&b, A_MAIN, 3, 1, false);
    for (int i = 0; i < 36; i++) b.pack.slot[i] = item_stack(GEM, 7);
    b.table.slot[8] = item_stack(LOG, 2);
    r = step(&b, &close);
    CHECK(r.drops == 2 && r.drop[0].kind == ORE && r.drop[0].count == 10 && r.drop[1].kind == LOG && r.drop[1].count == 2);
    CHECK(step(&b, &close).drops == 0);   /* closed: nothing more */
    /* Dropped outside every area with the pointer. */
    b.pack.slot[0] = item_stack(STICK, 5);
    open_bench(&b);
    click(&b, A_HOT, 0, 1, false);
    const ItemPress out = { .x = 1800.0f, .y = 1000.0f, .pointer = true, .moved = true, .primary_pressed = true, .primary_held = true };
    r = step(&b, &out);
    CHECK(r.drops == 1 && r.drop[0].count == 5 && item_stack_empty(b.screen.held));
}

/* The keys alone: the cursor across areas, confirm, half, transfer, drop. */
static void test_keys(void)
{
    static Bench b;
    bench_init(&b);
    b.pack.slot[0] = item_stack(COAL, 9);
    open_bench(&b);
    b.screen.area = A_HOT;
    b.screen.slot = 0;
    ItemPress p = { .nav_y = -1 };
    (void)step(&b, &p);
    CHECK(b.screen.area == A_MAIN && b.screen.slot == 18);   /* up from the hotbar: the main rows' bottom */
    p = (ItemPress){ .nav_y = 0 };
    (void)step(&b, &p);
    p = (ItemPress){ .nav_y = 1 };
    (void)step(&b, &p);
    (void)step(&b, &p);   /* held: once */
    CHECK(b.screen.area == A_HOT && b.screen.slot == 0);
    p = (ItemPress){ .half = true };
    (void)step(&b, &p);
    CHECK(b.screen.held.count == 5 && b.pack.slot[0].count == 4);
    p = (ItemPress){ .nav_x = 1 };
    (void)step(&b, &p);
    p = (ItemPress){ .confirm = true };
    (void)step(&b, &p);
    CHECK(b.pack.slot[1].count == 5 && item_stack_empty(b.screen.held));
    p = (ItemPress){ .transfer = true };
    (void)step(&b, &p);
    CHECK(b.chest.slot[0].count == 5 && item_stack_empty(b.pack.slot[1]));
    p = (ItemPress){ .nav_x = -1 };
    (void)step(&b, &p);
    p = (ItemPress){ .drop = true };
    const ItemScreenResult r = step(&b, &p);
    CHECK(r.drops == 1 && r.drop[0].count == 1 && b.pack.slot[0].count == 3);
}

/* A random tick of presses: a pointer over or near the areas, the buttons'
 * edges kept honest by 'down' (the buttons held last tick), shift, keys. */
static void random_press(Rng *rng, ItemPress *p, bool down[2])
{
    SDL_zerop(p);
    p->pointer = true;
    p->moved = rng_range(rng, 0, 4) != 0;
    p->x = rng_float_range(rng, 60.0f, 1700.0f);
    p->y = rng_float_range(rng, 120.0f, 960.0f);
    for (int k = 0; k < 2; k++) {
        const bool now = rng_range(rng, 0, 3) == 0 ? !down[k] : down[k];
        const bool pressed = now && !down[k], released = down[k] && !now;
        if (k == 0) { p->primary_held = now; p->primary_pressed = pressed; p->primary_released = released; }
        else { p->secondary_held = now; p->secondary_pressed = pressed; p->secondary_released = released; }
        down[k] = now;
    }
    p->shift = rng_range(rng, 0, 4) == 0;
    p->nav_x = rng_range(rng, -1, 2) * (rng_range(rng, 0, 3) == 0 ? 1 : 0);
    p->nav_y = rng_range(rng, -1, 2) * (rng_range(rng, 0, 3) == 0 ? 1 : 0);
    const int key = rng_range(rng, 0, 14);
    p->confirm = key == 0;
    p->half = key == 1;
    p->transfer = key == 2;
    p->drop = key == 3;
    p->close = key == 4 && rng_range(rng, 0, 8) == 0;
}

/* A bench with things to move and make. */
static void bench_fill(Bench *b, Rng *rng)
{
    bench_init(b);
    const int kinds[] = { LOG, PLANK, STICK, COAL, ORE, MILK, GEM, PICK };
    for (int i = 0; i < 60; i++) {
        const int k = kinds[rng_range(rng, 0, (int)SDL_arraysize(kinds))];
        ItemStack s = item_stack(k, rng_range(rng, 1, 20));
        if (k == PICK) s.wear = rng_range(rng, 0, 9);
        (void)container_add(rng_range(rng, 0, 2) ? &b->pack : &b->chest, &K, s);
    }
}

/* Thousands of random presses: nothing made but what recipes say, nothing lost but what is dropped. */
static void run_random(Bench *b, Uint64 seed, int ticks, bool *kept)
{
    Rng rng;
    rng_seed(&rng, seed, 7u);
    bench_fill(b, &rng);
    SDL_zeroa(g_delta);
    int start[KIND_COUNT];
    for (int k = 1; k < KIND_COUNT; k++) start[k] = count_kind(b, k);
    bool down[2] = { false, false };
    *kept = true;
    const int furnace = recipes_station(&g_recipes, "furnace");
    for (int t = 0; t < ticks && *kept; t++) {
        if (!b->screen.open) open_bench(b);
        ItemPress p;
        random_press(&rng, &p, down);
        (void)step(b, &p);
        ItemLedger burnt = { 0 };
        recipes_burner_tick(&g_recipes, &K, furnace, &b->furnace, &b->burner, &burnt);
        for (int i = 0; i < burnt.kinds; i++) g_delta[burnt.kind[i]] += burnt.delta[i];
        for (int k = 1; k < KIND_COUNT; k++) {
            if (count_kind(b, k) != start[k] + g_delta[k]) *kept = false;
        }
        if (!container_valid(&b->pack, &K) || !container_valid(&b->chest, &K) || !container_valid(&b->table, &K) ||
            !container_valid(&b->furnace, &K)) *kept = false;
        if (!*kept) fprintf(stderr, "the account broke at tick %d\n", t);
    }
}

static void test_conservation(void)
{
    static Bench a, b;
    bool kept_a = false, kept_b = false;
    run_random(&a, 99, 20000, &kept_a);
    CHECK(kept_a);
    run_random(&b, 99, 20000, &kept_b);
    CHECK(kept_b && same_bytes(&a, &b, sizeof a));   /* the same presses: the same bench */
    bool kept = false;
    for (Uint64 seed = 1; seed <= 6; seed++) {
        run_random(&a, seed, 3000, &kept);
        CHECK(kept);
    }
}

/* From a game's Input: the buttons' edges, Shift, the directions, the actions; the hotbar's keys. */
static void test_input(void)
{
    static Input in;
    SDL_zero(in);
    in.mouse_seen = in.mouse_moved = true;
    in.mouse_x = 100.0f;
    in.mouse_down[INPUT_MOUSE_LEFT] = true;
    in.mouse_was_down[INPUT_MOUSE_RIGHT] = true;
    in.shift = true;
    in.menu_x = 1.0f;
    in.pressed[ACTION_MENU_PAGE_NEXT] = true;
    const ItemPressKeys keys = { ACTION_MENU_PAGE_NEXT, -1, ACTION_COUNT + 5, -7 };
    ItemPress p;
    item_press_from_input(&p, &in, &keys);
    CHECK(p.pointer && p.moved && p.x == 100.0f && p.primary_pressed && p.primary_held && p.secondary_released && p.shift);
    CHECK(p.nav_x == 1 && p.nav_y == 0 && p.half && !p.transfer && !p.drop && !p.close);
    in.typed[0] = (Uint16)(SDL_SCANCODE_7 | INPUT_TYPED_REPEAT);
    in.typed[1] = SDL_SCANCODE_3;
    in.typed_count = 2;
    in.wheel = -1.5f;
    HotbarPress hp;
    hotbar_press_from_input(&hp, &in, -1, ACTION_MENU_PAGE_NEXT);
    CHECK(hp.number == 3 && hp.wheel == -1.5f && hp.step == 1);
    in.typed[1] = SDL_SCANCODE_0;
    hotbar_press_from_input(&hp, &in, -1, -1);
    CHECK(hp.number == 10 && hp.step == 0);
}

/* Drawn: the open screen's panels, slots, items and words; a closed one nothing. */
static void test_draw(void)
{
    static Bench b;
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    bench_init(&b);
    b.pack.slot[3] = item_stack(PICK, 1);
    b.pack.slot[3].wear = 4;
    b.table.slot[4] = item_stack(LOG, 2);
    ItemScreenSetup set;
    bench_setup(&b, &set);
    const UiStyle ui = ui_style_clean();
    const ItemDrawStyle look = item_draw_style(&ui);
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    item_screen_draw(&r, &b.screen, &set, &look);
    Uint32 closed = 0, open = 0;
    renderer_collected(&r, &closed);
    item_screen_open(&b.screen, &set);
    item_screen_draw(&r, &b.screen, &set, &look);
    renderer_collected(&r, &open);
    CHECK(closed == 0 && open > 500u && renderer_stats(&r).dropped == 0);
    for (int s = 0; s < ITEM_SHAPE_COUNT; s++) {   /* every shape draws something */
        ItemKind k = KINDS[LOG];
        k.shape = s;
        const Uint32 before = open;
        item_shape_draw(&r, &k, vec2(500.0f, 500.0f), 64.0f);
        renderer_collected(&r, &open);
        CHECK(open > before);
    }
    char why[256];
    CHECK(desc_check(&desc_item_screen, why, sizeof why));
}

int main(void)
{
    char error[160];
    if (!recipes_read(&g_recipes, &K, RECIPES, error, sizeof error)) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    test_pointer();
    test_drag();
    test_making();
    test_close();
    test_keys();
    test_conservation();
    test_input();
    test_draw();
    return test_finish();
}
