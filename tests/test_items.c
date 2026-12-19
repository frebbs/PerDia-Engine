/* =============================================================================
 * tests/test_items.c: kinds, stacks and containers (systems/items.h) and the
 * hotbar (ui/hotbar.h), headless
 *
 * Each operation's own rules (what fits where, what comes back), then the
 * rule that holds them all: thousands of random operations from a seeded
 * generator over a pack and a chest, after each of which every kind's count
 * is what it was (nothing made, nothing lost), every slot keeps the
 * invariant, and a full pack refuses without changing.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/describe.h"
#include "core/rng.h"
#include "render/renderer.h"
#include "systems/items.h"
#include "ui/hotbar.h"
#include "ui/item_draw.h"

enum { LOG = 1, PLANK, STICK, PICK, KEY, GEM, KIND_COUNT };

static const ItemKind KINDS[KIND_COUNT] = {
    [LOG]   = { "log", "LOG", 64, 0, 1, 0, { 0 }, ITEM_SHAPE_BLOCK, { 0.5f, 0.3f, 0.1f, 1.0f }, { 0.7f, 0.5f, 0.2f, 1.0f } },
    [PLANK] = { "plank", "PLANK", 64, 0, 2, 0, { 0 }, ITEM_SHAPE_BLOCK, { 0.8f, 0.6f, 0.3f, 1.0f }, { 0.9f, 0.7f, 0.4f, 1.0f } },
    [STICK] = { "stick", "STICK", 16, 0, 0, 0, { 0 }, ITEM_SHAPE_ROD, { 0.6f, 0.4f, 0.2f, 1.0f }, { 0.7f, 0.5f, 0.3f, 1.0f } },
    [PICK]  = { "pick", "PICK", 1, 5, 0, 0, { 3 }, ITEM_SHAPE_TOOL, { 0.6f, 0.4f, 0.2f, 1.0f }, { 0.8f, 0.8f, 0.9f, 1.0f } },
    [KEY]   = { "key", "KEY", 1, 0, 0, 0, { 0 }, ITEM_SHAPE_DIAMOND, { 1.0f, 0.8f, 0.3f, 1.0f }, { 1.0f, 1.0f, 0.6f, 1.0f } },
    [GEM]   = { "gem", "GEM", 7, 0, 0, 0, { 0 }, ITEM_SHAPE_DIAMOND, { 0.3f, 0.9f, 1.0f, 1.0f }, { 0.8f, 1.0f, 1.0f, 1.0f } },
};
static const ItemKinds K = { KINDS, KIND_COUNT };

/* Every kind's count over a list of containers. */
static void count_all(const Container *const *c, int n, int out[KIND_COUNT])
{
    SDL_memset(out, 0, sizeof(int) * KIND_COUNT);
    for (int i = 0; i < n; i++) {
        for (int k = 1; k < KIND_COUNT; k++) out[k] += container_count(c[i], k);
    }
}

/* Kinds and stacks: the table's lookups, limits, sameness. */
static void test_kinds(void)
{
    CHECK(item_kind(&K, 0) == NULL && item_kind(&K, KIND_COUNT) == NULL && item_kind(&K, -3) == NULL);
    CHECK(item_kind(&K, LOG) == &KINDS[LOG] && item_kind_find(&K, "stick") == STICK && item_kind_find(&K, "nope") == 0);
    CHECK(item_stack_limit(&K, LOG) == 64 && item_stack_limit(&K, PICK) == 1 && item_stack_limit(&K, 99) == 0);
    CHECK(item_stack_empty(item_stack(LOG, 0)) && item_stack_empty(item_stack(0, 5)) && !item_stack_empty(item_stack(LOG, 1)));
    ItemStack worn = item_stack(PICK, 1);
    worn.wear = 2;
    CHECK(item_stack_same(item_stack(LOG, 3), item_stack(LOG, 9)) && !item_stack_same(worn, item_stack(PICK, 1)));
    CHECK(!item_stack_same(item_stack(0, 0), item_stack(0, 0)));
    ItemLedger l = { 0 };
    item_ledger_add(&l, LOG, 3);
    item_ledger_add(&l, LOG, -1);
    item_ledger_add(&l, 0, 5);
    CHECK(l.kinds == 1 && item_ledger_of(&l, LOG) == 2 && item_ledger_of(&l, GEM) == 0);
}

/* Add fills partial stacks first, then empty slots in order, and hands back
 * exactly what did not fit; take, put, swap, split, one, move. */
static void test_add_take(void)
{
    Container c;
    container_init(&c, 4);
    CHECK(c.size == 4 && container_valid(&c, &K));
    ItemStack left = container_add(&c, &K, item_stack(LOG, 100));
    CHECK(item_stack_empty(left) && c.slot[0].count == 64 && c.slot[1].count == 36);
    left = container_add(&c, &K, item_stack(LOG, 30));
    CHECK(item_stack_empty(left) && c.slot[1].count == 64 && c.slot[2].count == 2);
    left = container_add(&c, &K, item_stack(GEM, 20));   /* 7 a stack: one slot left */
    CHECK(left.kind == GEM && left.count == 13 && c.slot[3].count == 7);
    left = container_add(&c, &K, item_stack(KEY, 1));
    CHECK(left.count == 1 && container_room(&c, &K, item_stack(LOG, 1), 0, 4) == 62);
    CHECK(container_add(&c, &K, item_stack(99, 4)).count == 4);   /* an unknown kind goes nowhere */
    CHECK(container_total(&c) == 64 + 64 + 2 + 7 && container_used(&c) == 4 && container_valid(&c, &K));

    const ItemStack t = container_take(&c, 2, 5);
    CHECK(t.kind == LOG && t.count == 2 && item_stack_empty(c.slot[2]) && c.slot[2].kind == 0);
    CHECK(item_stack_empty(container_take(&c, 9, 1)) && item_stack_empty(container_take(&c, 2, 1)));
    CHECK(container_take_kind(&c, LOG, 70) == 70 && c.slot[0].count == 58 && item_stack_empty(c.slot[1]));
    CHECK(container_put(&c, &K, 0, item_stack(LOG, 10)).count == 4 && c.slot[0].count == 64);
    CHECK(container_put(&c, &K, 3, item_stack(LOG, 1)).count == 1);   /* another item: refused */
    const ItemStack half = container_split(&c, 3);
    CHECK(half.count == 4 && c.slot[3].count == 3);
    const ItemStack one = container_put_one(&c, &K, 3, half);
    CHECK(one.count == 3 && c.slot[3].count == 4);
    const ItemStack old = container_swap(&c, &K, 3, item_stack(KEY, 1));
    CHECK(old.kind == GEM && old.count == 4 && c.slot[3].kind == KEY);
    CHECK(container_swap(&c, &K, 3, item_stack(GEM, 8)).count == 8 && c.slot[3].kind == KEY);   /* past its largest stack: refused */
    CHECK(container_move(&c, 3, &c, 1, &K) && c.slot[1].kind == KEY && item_stack_empty(c.slot[3]));
    CHECK(container_move(&c, 1, &c, 0, &K) && c.slot[0].kind == KEY && c.slot[1].kind == LOG);   /* two items change places */
    CHECK(!container_move(&c, 2, &c, 0, &K) && !container_move(&c, 0, &c, 0, &K));
    CHECK(container_valid(&c, &K));
}

/* Shift-click, merge, sort, wear. */
static void test_transfer_sort_wear(void)
{
    Container pack, chest;
    container_init(&pack, 9);
    container_init(&chest, 3);
    (void)container_add(&chest, &K, item_stack(STICK, 10));
    pack.slot[4] = item_stack(STICK, 12);
    CHECK(container_transfer(&pack, 4, &chest, &K, 0, 3) == 12 && chest.slot[0].count == 16 && chest.slot[1].count == 6);
    CHECK(item_stack_empty(pack.slot[4]));
    pack.slot[0] = item_stack(GEM, 3);   /* within one container: never into its own slot */
    CHECK(container_transfer(&pack, 0, &pack, &K, 0, 9) == 3 && item_stack_empty(pack.slot[0]) && pack.slot[1].count == 3);
    CHECK(container_transfer(&pack, 1, &pack, &K, 1, 1) == 0 && pack.slot[1].count == 3);

    container_init(&pack, 6);
    pack.slot[0] = item_stack(GEM, 2);
    pack.slot[1] = item_stack(LOG, 1);
    pack.slot[3] = item_stack(GEM, 6);
    pack.slot[5] = item_stack(GEM, 4);
    container_sort(&pack, &K, 0, 6);
    CHECK(pack.slot[0].kind == LOG && pack.slot[1].kind == GEM && pack.slot[1].count == 7 && pack.slot[2].count == 5);
    CHECK(item_stack_empty(pack.slot[3]) && container_count(&pack, GEM) == 12 && container_valid(&pack, &K));

    ItemLedger l = { 0 };
    pack.slot[4] = item_stack(PICK, 1);
    CHECK(!container_wear(&pack, &K, 4, 3, &l) && pack.slot[4].wear == 3);
    CHECK(container_wear(&pack, &K, 4, 2, &l) && item_stack_empty(pack.slot[4]) && item_ledger_of(&l, PICK) == -1);
    CHECK(!container_wear(&pack, &K, 0, 9, &l) && pack.slot[0].count == 1);   /* a log does not wear */
}

/* A full pack refuses cleanly: the whole stack comes back and nothing changes. */
static void test_full_pack(void)
{
    static Container pack, before;
    container_init(&pack, 36);
    for (int i = 0; i < 36; i++) pack.slot[i] = item_stack(LOG, 64);
    before = pack;
    CHECK(container_add(&pack, &K, item_stack(LOG, 5)).count == 5);
    CHECK(container_add(&pack, &K, item_stack(PLANK, 1)).count == 1);
    CHECK(container_room(&pack, &K, item_stack(LOG, 1), 0, 36) == 0);
    CHECK(same_bytes(&pack, &before, sizeof pack));
    Container big;
    container_init(&big, 64);
    CHECK(container_add(&big, &K, item_stack(LOG, 64 * 64 + 3)).count == 3 && container_total(&big) == 64 * 64);
}

/* One random operation on the pack and the chest (the hand holds what was
 * taken out and is put back by the next adds). */
static void random_op(Rng *rng, Container *c[2], ItemStack *hand)
{
    Container *a = c[rng_range(rng, 0, 2)], *b = c[rng_range(rng, 0, 2)];
    const int s1 = rng_range(rng, -2, a->size + 2), s2 = rng_range(rng, -2, b->size + 2), n = rng_range(rng, 0, 70);
    switch (rng_range(rng, 0, 10)) {
    case 0: *hand = container_add(a, &K, *hand); break;
    case 1: if (item_stack_empty(*hand)) *hand = container_take(a, s1, n); break;
    case 2: *hand = container_put(a, &K, s1, *hand); break;
    case 3: *hand = container_put_one(a, &K, s1, *hand); break;
    case 4: *hand = container_swap(a, &K, s1, *hand); break;
    case 5: if (item_stack_empty(*hand)) *hand = container_split(a, s1); break;
    case 6: (void)container_move(a, s1, b, s2, &K); break;
    case 7: (void)container_transfer(a, s1, b, &K, rng_range(rng, -3, 20), rng_range(rng, -1, 40)); break;
    case 8: container_sort(a, &K, rng_range(rng, -2, 10), rng_range(rng, 0, 40)); break;
    default: container_merge(a, &K, 0, a->size); break;
    }
}

/* Thousands of random operations: every kind's count (the hand's too) never changes. */
static void test_conservation(void)
{
    static Container pack, chest;
    container_init(&pack, 36);
    container_init(&chest, 27);
    Rng rng;
    rng_seed(&rng, 4242, 1u);
    for (int i = 0; i < 300; i++) {
        const int kind = rng_range(&rng, 1, KIND_COUNT);
        ItemStack s = item_stack(kind, rng_range(&rng, 1, 30));
        if (kind == PICK) s.wear = rng_range(&rng, 0, 5);
        (void)container_add(rng_range(&rng, 0, 2) ? &pack : &chest, &K, s);
    }
    Container *both[2] = { &pack, &chest };
    const Container *read[2] = { &pack, &chest };
    int before[KIND_COUNT], after[KIND_COUNT];
    count_all(read, 2, before);
    ItemStack hand = { 0 };
    int failed = 0;
    for (int step = 0; step < 20000 && failed == 0; step++) {
        random_op(&rng, both, &hand);
        count_all(read, 2, after);
        if (!item_stack_empty(hand)) after[hand.kind] += hand.count;
        for (int k = 1; k < KIND_COUNT; k++) failed += after[k] != before[k] ? 1 : 0;
        failed += container_valid(&pack, &K) && container_valid(&chest, &K) ? 0 : 1;
        if (failed != 0) fprintf(stderr, "conservation broken at step %d\n", step);
    }
    CHECK(failed == 0);
}

/* The hotbar: number keys, the wheel (whole notches, parts kept), the steps, wrapping. */
static void test_hotbar(void)
{
    Container pack;
    container_init(&pack, 36);
    pack.slot[2] = item_stack(STICK, 5);
    Hotbar h;
    hotbar_init(&h, 0, 9);
    HotbarPress p = { 3, 0.0f, 0 };
    hotbar_step(&h, &p);
    CHECK(h.selected == 2 && hotbar_slot(&h) == 2 && hotbar_held(&h, &pack).kind == STICK);
    p = (HotbarPress){ 0, 0.6f, 0 };
    hotbar_step(&h, &p);
    CHECK(h.selected == 2);   /* part of a notch: kept */
    hotbar_step(&h, &p);
    CHECK(h.selected == 1);   /* a whole notch away from the player: the slot before */
    p = (HotbarPress){ 0, -3.0f, 0 };   /* 0.2 kept and 3 the other way: two whole notches, 0.8 kept */
    hotbar_step(&h, &p);
    CHECK(h.selected == 3 && h.wheel < -0.79f && h.wheel > -0.81f);
    p = (HotbarPress){ 5, 0.0f, 0 };   /* a number key: that slot, the wheel's parts forgotten */
    hotbar_step(&h, &p);
    CHECK(h.selected == 4 && h.wheel == 0.0f);
    p = (HotbarPress){ 0, 0.0f, -1 };
    for (int i = 0; i < 5; i++) hotbar_step(&h, &p);
    CHECK(h.selected == 8);   /* wrapped round the front */
    p = (HotbarPress){ 10, 0.0f, 0 };
    hotbar_step(&h, &p);
    CHECK(h.selected == 8);   /* the tenth key on a bar of nine: nothing */
    hotbar_init(&h, 27, 99);
    CHECK(h.count == HOTBAR_MAX && hotbar_slot(&h) == 27);
    /* Placed at a HUD anchor: inside the picture, slot after slot; an anchor out of range is the top-left. */
    hotbar_init(&h, 0, 9);
    for (int i = 0; i < 9; i++) {
        const Vec2 c = hotbar_slot_corner(&h, HUD_BOTTOM_CENTRE, 0.0f, 40.0f, 72.0f, 8.0f, i);
        CHECK(c.x >= 0.0f && c.x + 72.0f <= 1920.0f && c.y > 900.0f && c.y + 72.0f <= 1080.0f);
    }
    /* NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): out of range on purpose */
    const Vec2 odd = hotbar_slot_corner(&h, (HudAnchor)42, 10.0f, 10.0f, 72.0f, 8.0f, 0);
    CHECK(odd.x == 10.0f && odd.y == 10.0f);
    static Renderer r;
    static Vertex buffer[16384];
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    const UiStyle ui = ui_style_clean();
    const ItemDrawStyle look = item_draw_style(&ui);
    hotbar_draw(&r, &h, &pack, &K, &look, HUD_BOTTOM_CENTRE, 0.0f, 40.0f, 72.0f, 8.0f);
    Uint32 count = 0;
    renderer_collected(&r, &count);
    CHECK(count > 9u * 6u && renderer_stats(&r).dropped == 0);
}

/* The descriptions hold to their structs. */
static void test_described(void)
{
    char why[256];
    CHECK(desc_check(&desc_item_stack, why, sizeof why));
    CHECK(desc_check(&desc_container, why, sizeof why));
    CHECK(desc_check(&desc_item_ledger, why, sizeof why));
    CHECK(desc_check(&desc_hotbar, why, sizeof why));
}

int main(void)
{
    test_kinds();
    test_add_take();
    test_transfer_sort_wear();
    test_full_pack();
    test_conservation();
    test_hotbar();
    test_described();
    return test_finish();
}
