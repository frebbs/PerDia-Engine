/* =============================================================================
 * systems/items.c: kinds of item, stacks and containers (see items.h)
 *
 * Every operation follows one shape: put the arguments in range (a slot
 * out of range, an unknown kind: nothing to do), work out how much can move,
 * move exactly that, and hand back the rest. The counts are whole numbers
 * that are only ever moved from one place to another, so a sum taken before
 * and after a call is the same (tests/test_items.c holds every call to it
 * over thousands of random steps).
 * ============================================================================= */
#include "systems/items.h"

#include <SDL3/SDL.h>

/* ---- Kinds and stacks ------------------------------------------------------------- */

const ItemKind *item_kind(const ItemKinds *kinds, int kind)
{
    if (kinds == NULL || kinds->kind == NULL || kind <= 0 || kind >= kinds->count) return NULL;
    return &kinds->kind[kind];
}

int item_kind_find(const ItemKinds *kinds, const char *name)
{
    if (kinds == NULL || kinds->kind == NULL || name == NULL) return 0;
    for (int k = 1; k < kinds->count; k++) {
        if (kinds->kind[k].name != NULL && SDL_strcmp(kinds->kind[k].name, name) == 0) return k;
    }
    return 0;
}

int item_stack_limit(const ItemKinds *kinds, int kind)
{
    const ItemKind *k = item_kind(kinds, kind);
    if (k == NULL) return 0;
    return SDL_clamp(k->stack, 1, (int)ITEM_STACK_LIMIT);
}

ItemStack item_stack(int kind, int count)
{
    ItemStack s = { 0 };
    if (kind > 0 && count > 0) {
        s.kind = kind;
        s.count = count;
    }
    return s;
}

bool item_stack_empty(ItemStack s)
{
    return s.kind <= 0 || s.count <= 0;
}

bool item_stack_same(ItemStack a, ItemStack b)
{
    return !item_stack_empty(a) && !item_stack_empty(b) && a.kind == b.kind && a.wear == b.wear && a.tag == b.tag;
}

ItemStack item_stack_with(ItemStack s, int n)
{
    if (item_stack_empty(s) || n <= 0) return (ItemStack){ 0 };
    s.count = n;
    return s;
}

/* True when 's' may lie in a slot: a known kind, at least one, and a wear
 * its kind allows (0 for a kind that does not wear). The count is not held
 * to the largest stack here: a caller hands in more than one slot's worth. */
static bool stack_ok(const ItemKinds *kinds, ItemStack s)
{
    const ItemKind *k = item_kind(kinds, s.kind);
    if (k == NULL || s.count <= 0 || s.wear < 0) return false;
    return k->wear > 0 ? s.wear < k->wear : s.wear == 0;
}

void item_ledger_add(ItemLedger *ledger, int kind, int delta)
{
    if (ledger == NULL || kind == 0 || delta == 0) return;
    for (int i = 0; i < ledger->kinds; i++) {
        if (ledger->kind[i] == kind) {
            ledger->delta[i] += delta;
            return;
        }
    }
    if (ledger->kinds < ITEM_LEDGER_KINDS) {
        ledger->kind[ledger->kinds] = kind;
        ledger->delta[ledger->kinds] = delta;
        ledger->kinds++;
        return;
    }
    ledger->other += delta;
}

int item_ledger_of(const ItemLedger *ledger, int kind)
{
    if (ledger == NULL) return 0;
    for (int i = 0; i < ledger->kinds; i++) {
        if (ledger->kind[i] == kind) return ledger->delta[i];
    }
    return 0;
}

void item_ledger_merge(ItemLedger *into, const ItemLedger *from)
{
    if (into == NULL || from == NULL) return;
    for (int i = 0; i < from->kinds; i++) item_ledger_add(into, from->kind[i], from->delta[i]);
    into->other += from->other;
}

/* ---- A container ------------------------------------------------------------------ */

void container_init(Container *c, int size)
{
    SDL_zerop(c);
    c->size = SDL_clamp(size, 0, (int)CONTAINER_SLOTS_MAX);
}

/* The slots of a range that are really there: [*lo, *hi). */
static void clip_range(const Container *c, int first, int count, int *lo, int *hi)
{
    *lo = SDL_max(first, 0);
    *hi = (count <= 0) ? *lo : SDL_min(c->size, first + SDL_min(count, (int)CONTAINER_SLOTS_MAX));
    if (*hi < *lo) *hi = *lo;
}

static bool slot_in(const Container *c, int slot)
{
    return c != NULL && slot >= 0 && slot < c->size;
}

bool container_valid(const Container *c, const ItemKinds *kinds)
{
    if (c == NULL || c->size < 0 || c->size > CONTAINER_SLOTS_MAX) return false;
    for (int i = 0; i < CONTAINER_SLOTS_MAX; i++) {
        const ItemStack s = c->slot[i];
        const bool zero = s.kind == 0 && s.count == 0 && s.wear == 0 && s.tag == 0;
        if (zero) continue;
        if (i >= c->size || !stack_ok(kinds, s) || s.count > item_stack_limit(kinds, s.kind)) return false;
    }
    return true;
}

ItemStack container_get(const Container *c, int slot)
{
    return slot_in(c, slot) ? c->slot[slot] : (ItemStack){ 0 };
}

int container_count(const Container *c, int kind)
{
    int n = 0;
    for (int i = 0; i < c->size; i++) {
        if (kind > 0 && c->slot[i].kind == kind) n += c->slot[i].count;
    }
    return n;
}

int container_total(const Container *c)
{
    int n = 0;
    for (int i = 0; i < c->size; i++) n += c->slot[i].count;
    return n;
}

int container_used(const Container *c)
{
    int n = 0;
    for (int i = 0; i < c->size; i++) n += c->slot[i].count > 0 ? 1 : 0;
    return n;
}

/* The room for the item 's' in slot 'i': its largest stack in an empty
 * slot, what the same item's stack lacks, 0 for another item. */
static int room_in(const Container *c, int i, ItemStack s, int limit)
{
    const ItemStack at = c->slot[i];
    if (item_stack_empty(at)) return limit;
    return item_stack_same(at, s) ? SDL_max(limit - at.count, 0) : 0;
}

int container_room(const Container *c, const ItemKinds *kinds, ItemStack s, int first, int count)
{
    if (c == NULL || !stack_ok(kinds, s)) return 0;
    const int limit = item_stack_limit(kinds, s.kind);
    int lo, hi, room = 0;
    clip_range(c, first, count, &lo, &hi);
    for (int i = lo; i < hi; i++) room += room_in(c, i, s, limit);
    return room;
}

/* container_add_range with one slot left out ('skip': -1 for none): the
 * slot a stack is being moved out of is never its own target. */
static ItemStack add_skipping(Container *c, const ItemKinds *kinds, ItemStack s, int first, int count, int skip)
{
    if (item_stack_empty(s)) return (ItemStack){ 0 };
    if (c == NULL || !stack_ok(kinds, s)) return s;
    const int limit = item_stack_limit(kinds, s.kind);
    int lo, hi;
    clip_range(c, first, count, &lo, &hi);
    for (int pass = 0; pass < 2 && s.count > 0; pass++) {   /* 0: onto the same item; 1: into empty slots */
        for (int i = lo; i < hi && s.count > 0; i++) {
            if (i == skip) continue;
            const bool empty = item_stack_empty(c->slot[i]);
            if ((pass == 0 && empty) || (pass == 1 && !empty)) continue;
            const int n = SDL_min(room_in(c, i, s, limit), s.count);
            if (n <= 0) continue;
            if (empty) c->slot[i] = item_stack_with(s, n);
            else c->slot[i].count += n;
            s.count -= n;
        }
    }
    return item_stack_with(s, s.count);
}

ItemStack container_add_range(Container *c, const ItemKinds *kinds, ItemStack s, int first, int count)
{
    return add_skipping(c, kinds, s, first, count, -1);
}

ItemStack container_add(Container *c, const ItemKinds *kinds, ItemStack s)
{
    return add_skipping(c, kinds, s, 0, CONTAINER_SLOTS_MAX, -1);
}

ItemStack container_take(Container *c, int slot, int count)
{
    if (!slot_in(c, slot) || count <= 0 || item_stack_empty(c->slot[slot])) return (ItemStack){ 0 };
    ItemStack *at = &c->slot[slot];
    const int n = SDL_min(count, at->count);
    const ItemStack out = item_stack_with(*at, n);
    at->count -= n;
    if (at->count <= 0) SDL_zerop(at);
    return out;
}

int container_take_kind(Container *c, int kind, int count)
{
    if (c == NULL || kind <= 0) return 0;
    int taken = 0;
    for (int i = c->size - 1; i >= 0 && taken < count; i--) {
        if (c->slot[i].kind == kind) taken += container_take(c, i, count - taken).count;
    }
    return taken;
}

ItemStack container_put(Container *c, const ItemKinds *kinds, int slot, ItemStack s)
{
    if (item_stack_empty(s)) return (ItemStack){ 0 };
    if (!slot_in(c, slot) || !stack_ok(kinds, s)) return s;
    const int n = SDL_min(room_in(c, slot, s, item_stack_limit(kinds, s.kind)), s.count);
    if (n <= 0) return s;
    if (item_stack_empty(c->slot[slot])) c->slot[slot] = item_stack_with(s, n);
    else c->slot[slot].count += n;
    return item_stack_with(s, s.count - n);
}

ItemStack container_put_one(Container *c, const ItemKinds *kinds, int slot, ItemStack s)
{
    if (item_stack_empty(s)) return (ItemStack){ 0 };
    const ItemStack left = container_put(c, kinds, slot, item_stack_with(s, 1));
    return item_stack_empty(left) ? item_stack_with(s, s.count - 1) : s;
}

ItemStack container_swap(Container *c, const ItemKinds *kinds, int slot, ItemStack s)
{
    if (!slot_in(c, slot)) return s;
    if (item_stack_empty(s)) return container_take(c, slot, ITEM_STACK_LIMIT);
    if (!stack_ok(kinds, s) || s.count > item_stack_limit(kinds, s.kind)) return s;
    const ItemStack old = c->slot[slot];
    c->slot[slot] = s;
    return old;
}

ItemStack container_split(Container *c, int slot)
{
    if (!slot_in(c, slot)) return (ItemStack){ 0 };
    return container_take(c, slot, (c->slot[slot].count + 1) / 2);
}

bool container_move(Container *from, int fs, Container *to, int ts, const ItemKinds *kinds)
{
    if (!slot_in(from, fs) || !slot_in(to, ts) || (from == to && fs == ts)) return false;
    const ItemStack src = from->slot[fs], dst = to->slot[ts];
    if (item_stack_empty(src)) return false;
    if (item_stack_empty(dst) || item_stack_same(src, dst)) {
        const int n = SDL_min(room_in(to, ts, src, item_stack_limit(kinds, src.kind)), src.count);
        if (n <= 0) return false;
        if (item_stack_empty(dst)) to->slot[ts] = item_stack_with(src, n);
        else to->slot[ts].count += n;
        (void)container_take(from, fs, n);
        return true;
    }
    from->slot[fs] = dst;   /* two different items: they change places (each is within its own largest stack) */
    to->slot[ts] = src;
    return true;
}

int container_transfer(Container *from, int slot, Container *to, const ItemKinds *kinds, int first, int count)
{
    if (!slot_in(from, slot) || to == NULL || item_stack_empty(from->slot[slot])) return 0;
    const ItemStack src = from->slot[slot];
    const ItemStack left = add_skipping(to, kinds, src, first, count, from == to ? slot : -1);
    const int moved = src.count - left.count;
    if (moved > 0) (void)container_take(from, slot, moved);
    return moved;
}

void container_merge(Container *c, const ItemKinds *kinds, int first, int count)
{
    if (c == NULL) return;
    int lo, hi;
    clip_range(c, first, count, &lo, &hi);
    for (int i = lo; i < hi; i++) {
        if (item_stack_empty(c->slot[i])) continue;
        for (int j = i + 1; j < hi; j++) {
            if (!item_stack_same(c->slot[i], c->slot[j])) continue;
            const int n = SDL_min(room_in(c, i, c->slot[j], item_stack_limit(kinds, c->slot[j].kind)), c->slot[j].count);
            if (n <= 0) break;   /* slot i is full */
            c->slot[i].count += n;
            (void)container_take(c, j, n);
        }
    }
}

/* The sort's order: true when 'a' goes before 'b'. */
static bool sorts_before(ItemStack a, ItemStack b)
{
    if (item_stack_empty(a) != item_stack_empty(b)) return !item_stack_empty(a);
    if (a.kind != b.kind) return a.kind < b.kind;
    if (a.wear != b.wear) return a.wear < b.wear;
    if (a.tag != b.tag) return a.tag < b.tag;
    return a.count > b.count;
}

void container_sort(Container *c, const ItemKinds *kinds, int first, int count)
{
    if (c == NULL) return;
    container_merge(c, kinds, first, count);
    int lo, hi;
    clip_range(c, first, count, &lo, &hi);
    for (int i = lo + 1; i < hi; i++) {   /* insertion sort: at most 64 slots, and it keeps equal stacks in order */
        const ItemStack s = c->slot[i];
        int j = i - 1;
        while (j >= lo && sorts_before(s, c->slot[j])) {
            c->slot[j + 1] = c->slot[j];
            j--;
        }
        c->slot[j + 1] = s;
    }
}

bool container_wear(Container *c, const ItemKinds *kinds, int slot, int uses, ItemLedger *ledger)
{
    if (!slot_in(c, slot) || uses <= 0 || item_stack_empty(c->slot[slot])) return false;
    ItemStack *s = &c->slot[slot];
    const ItemKind *k = item_kind(kinds, s->kind);
    if (k == NULL || k->wear <= 0) return false;
    if (s->wear + uses < k->wear) {
        s->wear += uses;
        return false;
    }
    item_ledger_add(ledger, s->kind, -1);   /* one item breaks; the rest of a stack (if any) are fresh */
    s->count -= 1;
    s->wear = 0;
    if (s->count <= 0) SDL_zerop(s);
    return true;
}

/* ---- Descriptions ---------------------------------------------------------------------- */

static const DescField ITEM_STACK_FIELDS[] = {
    DESC_FIELD(ItemStack, kind),
    DESC_FIELD(ItemStack, count),
    DESC_FIELD(ItemStack, wear),
    DESC_FIELD(ItemStack, tag),
};
const DescType desc_item_stack = DESC_TYPE(ItemStack, ITEM_STACK_FIELDS);

static const DescField CONTAINER_FIELDS[] = {
    DESC_FIELD(Container, size),
    DESC_STRUCTS_COUNTED(Container, slot, ItemStack, &desc_item_stack, size),
};
const DescType desc_container = DESC_TYPE(Container, CONTAINER_FIELDS);

static const DescField ITEM_LEDGER_FIELDS[] = {
    DESC_FIELD(ItemLedger, kinds),
    DESC_ARRAY_COUNTED(ItemLedger, kind, kinds),
    DESC_ARRAY_COUNTED(ItemLedger, delta, kinds),
    DESC_FIELD(ItemLedger, other),
};
const DescType desc_item_ledger = DESC_TYPE(ItemLedger, ITEM_LEDGER_FIELDS);
