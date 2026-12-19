/* =============================================================================
 * systems/items.h: kinds of item, stacks of them, and containers of slots
 *
 * For games where things are carried, stored and made: a pack, a chest, a
 * furnace's three slots, the cells of a crafting grid. Three parts:
 *
 *   ItemKinds   the GAME's table of what can be carried: one ItemKind a row
 *               (its name in a recipe file, the words a screen prints, the
 *               largest stack, how much wear a tool takes, the block it
 *               places, the game's own numbers, its look). Kind 0 is
 *               "nothing": row 0 of the table is never read. The table is
 *               the game's static data, BORROWED by every call that needs
 *               it and never kept, so a game may fill it from its tuning at
 *               start.
 *   ItemStack   a kind, a count and two numbers of state: WEAR (uses taken
 *               so far: a tool's) and TAG (the game's: a charge's sort, a
 *               named thing's number). Two stacks are the SAME ITEM when
 *               kind, wear and tag are all equal; only the same item
 *               stacks, so a worn tool never merges with a new one.
 *   Container   a fixed array of slots (CONTAINER_SLOTS_MAX) of which the
 *               first 'size' are in use: plain World state, no pointer, so a
 *               copy is a save. A pack of 36 is one; so is a chest of 27, a
 *               furnace's 3 and a 3 x 3 grid's 9.
 *
 * THE OPERATIONS ARE TOTAL AND EXACT. Every call accepts any arguments (a
 * slot out of range, an unknown kind, a count of nothing) and does nothing
 * it cannot do whole; what did not fit is RETURNED, never lost. No
 * operation here makes or destroys an item: what goes in is what was
 * handed in, what comes out is handed back (the one exception says so:
 * container_wear, a tool that breaks). The invariant every call keeps: a
 * slot is either all zero (empty) or holds a known kind with 1 .. its
 * largest stack (container_valid checks it).
 *
 * A RANGE. A screen shows a pack as two parts (the hotbar's row, the rest):
 * the calls that look for room take a range of slots, 'first' and 'count'
 * (container_add_range); the plain forms use every slot.
 *
 * ITEMS AND BLOCKS (decided 2026-12-19). A block that can be carried names
 * its item: ItemKind.block is the block kind the item PLACES, and a block
 * world's table of block kinds says which item kind a block DROPS when
 * dug. Each table points at the other by number, neither owns the other,
 * and an item with no block (a stick, a tool) has block 0.
 *
 * WHAT A WORLD HOLDS. Containers (and ui/hotbar.h's Hotbar, ui/item_screen.h's
 * ItemScreen) are World state; ItemKinds and systems/recipes.h's Recipes are
 * set-up data, made at start and handed in. A pickup lying on the ground
 * (systems/pickups3d.h) carries an item as its kind (the item kind) and its
 * amount (the count).
 *
 * Ownership: nothing is allocated; every pointer handed in is BORROWED for
 * the call. Pure functions: no clock, no files, no drawing (that is
 * ui/item_screen.h's).
 *
 * Example (from labs/game/lab_items.c):
 *     static const ItemKind LAB_KINDS[LAB_ITEM_COUNT] = { LAB_ITEMS(LAB_ITEM_ROW) };   // row 0: nothing
 *     static const ItemKinds KINDS = { LAB_KINDS, LAB_ITEM_COUNT };
 *     container_init(&s->pack, PACK_SLOTS);
 *     ...
 *     const ItemStack held = container_get(&s->pack, slot);
 *     const ItemKind *k = item_kind(&KINDS, held.kind);
 *     if (k->wear > 0) {
 *         if (container_wear(&s->pack, &KINDS, slot, 25, &l)) s->broke++;
 *     } else if (k->block != 0) {
 *         s->ground[held.kind] += container_take(&s->pack, slot, 1).count;   // placed in the world
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/describe.h"
#include "render/color.h"

/* The sizes: slots a container holds, the largest stack any kind may have,
 * the game's own numbers on a kind, and the kinds a ledger keeps apart. */
enum {
    CONTAINER_SLOTS_MAX = 64,   /* a pack of 36, a large chest of 54: one Uint64 of bits covers a container */
    ITEM_STACK_LIMIT = 9999,    /* ItemKind.stack above this counts as this */
    ITEM_KIND_VALUES = 4,       /* ItemKind.value: a tool's strength, food's worth ... the game's */
    ITEM_LEDGER_KINDS = 32,     /* the kinds one ItemLedger counts apart */
};

/* How a kind is drawn in a slot when the game draws nothing of its own: a
 * vector shape in its colours (ui/item_screen.h, item_shape_draw). */
typedef enum ItemShape {
    ITEM_SHAPE_BLOCK,     /* a square with a lighter face: a block that can be placed */
    ITEM_SHAPE_DISC,      /* a round lump: ore, food, a ball */
    ITEM_SHAPE_DIAMOND,   /* a gem, a crystal */
    ITEM_SHAPE_ROD,       /* a stick, a bar, an ingot laid slanting */
    ITEM_SHAPE_TOOL,      /* a handle with a head across it */
    ITEM_SHAPE_BLADE,     /* a handle with a long blade */
    ITEM_SHAPE_POT,       /* a bucket, a jar */
    ITEM_SHAPE_COUNT
} ItemShape;

/* One row of the game's table of kinds. Its strings are the game's, BORROWED
 * for as long as the table is used (string literals: they live for the run). */
typedef struct ItemKind {
    const char *name;     /* the word a recipe file names it by: lower case, digits and '_' ("oak_plank") */
    const char *words;    /* what a screen prints for it ("OAK PLANK") */
    int    stack;         /* the largest stack, 1 .. ITEM_STACK_LIMIT (1: one to a slot, as a tool; 0 counts as 1) */
    int    wear;          /* uses before it breaks (container_wear); 0: it never wears */
    int    block;         /* the block kind it places in a block world; 0: none (ITEMS AND BLOCKS above) */
    Uint32 flags;         /* the game's own bits ("fuel", "food"); a screen's area may take only kinds with some of them */
    int    value[ITEM_KIND_VALUES];   /* the game's own numbers: a tool's strength, the hunger food fills; the engine never reads them */
    int    shape;         /* an ItemShape */
    Color  color;         /* its main colour */
    Color  accent;        /* its second colour: a block's face, a tool's head */
} ItemKind;

/* The table: 'kind[k]' for k in 1 .. count - 1 (row 0 is never read). A
 * plain value round a BORROWED array; build it where it is used. */
typedef struct ItemKinds {
    const ItemKind *kind;
    int             count;   /* rows, row 0 included */
} ItemKinds;

/* A stack: all zero is "nothing". */
typedef struct ItemStack {
    int kind;    /* 1 .. kinds - 1; 0: nothing */
    int count;   /* how many, 1 .. the kind's largest stack */
    int wear;    /* uses taken (a tool's), 0 .. its kind's wear - 1 */
    int tag;     /* the game's own number for what tells two of a kind apart; 0 if none */
} ItemStack;

/* A container of slots: plain data with no pointer, World state. All zero
 * is a container of size 0; container_init gives it its size. */
typedef struct Container {
    int       size;                        /* slots in use: 0 .. CONTAINER_SLOTS_MAX */
    ItemStack slot[CONTAINER_SLOTS_MAX];   /* slot[0 .. size-1]; the rest stay empty */
} Container;

/* What a step made and destroyed, by kind: a craft's result (+), its inputs
 * (-), what it left behind (+), a fuel burnt (-), a tool broken (-). Every
 * count that leaves the world's slots or comes into them without being
 * handed in is written here, so a caller (a test, a lab's readout) can hold
 * the totals to account. Kinds past ITEM_LEDGER_KINDS are summed in
 * 'other'. Zero it to start. */
typedef struct ItemLedger {
    int kinds;                        /* entries used */
    int kind[ITEM_LEDGER_KINDS];
    int delta[ITEM_LEDGER_KINDS];     /* + made, - destroyed */
    int other;                        /* the deltas of kinds that found no entry */
} ItemLedger;

/* ---- Kinds and stacks ------------------------------------------------------------- */

/* The row for 'kind', or NULL for 0, a negative kind or one past the table. */
const ItemKind *item_kind(const ItemKinds *kinds, int kind);

/* The kind whose name is 'name' (exact), or 0. */
int item_kind_find(const ItemKinds *kinds, const char *name);

/* The largest stack of 'kind': 1 .. ITEM_STACK_LIMIT, or 0 for an unknown kind. */
int item_stack_limit(const ItemKinds *kinds, int kind);

/* A new stack: 'count' of 'kind', no wear, no tag. A count of 0 or less is nothing. */
ItemStack item_stack(int kind, int count);

/* True for nothing (no kind or no count). */
bool item_stack_empty(ItemStack s);

/* True when two stacks are the same item (kind, wear and tag), so they may
 * stack. Two empties are not: there is nothing to merge. */
bool item_stack_same(ItemStack a, ItemStack b);

/* 'n' of the same item as 's' (its kind, wear and tag); n of 0 or less: nothing. */
ItemStack item_stack_with(ItemStack s, int n);

/* Adds 'delta' of 'kind' to the ledger (nothing for kind 0 or delta 0). */
void item_ledger_add(ItemLedger *ledger, int kind, int delta);

/* The ledger's count for 'kind' (0 if it has none). */
int item_ledger_of(const ItemLedger *ledger, int kind);

/* Adds every count of 'from' to 'into' (its 'other' too). */
void item_ledger_merge(ItemLedger *into, const ItemLedger *from);

/* ---- A container ------------------------------------------------------------------ */

/* Empties it and gives it 'size' slots (put in 0 .. CONTAINER_SLOTS_MAX). */
void container_init(Container *c, int size);

/* True when every slot keeps the invariant (empty and all zero, or a known
 * kind with 1 .. its largest stack and wear below the kind's), and the
 * slots past 'size' are empty: what a test checks after every call. */
bool container_valid(const Container *c, const ItemKinds *kinds);

/* The stack in slot 'slot' (a copy; nothing for a slot out of range). */
ItemStack container_get(const Container *c, int slot);

/* How many of 'kind' it holds (any wear, any tag). */
int container_count(const Container *c, int kind);

/* How many items of every kind it holds. */
int container_total(const Container *c);

/* How many slots are filled. */
int container_used(const Container *c);

/* How many of 's' would fit in slots first .. first+count-1 (the ones in
 * range): the room on stacks of the same item and in empty slots. */
int container_room(const Container *c, const ItemKinds *kinds, ItemStack s, int first, int count);

/* Puts 's' into slots first .. first+count-1: onto stacks of the same item
 * first (in slot order, up to the largest stack), then into empty slots in
 * order. Returns what did NOT fit (nothing: all went in). An unknown kind
 * goes nowhere: all of it comes back. */
ItemStack container_add_range(Container *c, const ItemKinds *kinds, ItemStack s, int first, int count);

/* The same over every slot. */
ItemStack container_add(Container *c, const ItemKinds *kinds, ItemStack s);

/* Takes up to 'count' out of slot 'slot' and returns what was taken (the
 * slot is emptied at 0). Nothing for a slot out of range or a count of 0. */
ItemStack container_take(Container *c, int slot, int count);

/* Takes up to 'count' of 'kind' (any wear, any tag) from the slots, last
 * slot first (so the hotbar's front row is spent last), and returns how
 * many were taken. What is taken is the caller's: it was handed out. */
int container_take_kind(Container *c, int kind, int count);

/* Puts as much of 's' as fits into slot 'slot': into an empty slot (up to
 * the largest stack) or onto the same item. Returns the rest; all of 's'
 * when the slot holds another item. */
ItemStack container_put(Container *c, const ItemKinds *kinds, int slot, ItemStack s);

/* Puts ONE of 's' into slot 'slot' (empty, or the same item with room) and
 * returns 's' less that one; 's' unchanged when it could not. */
ItemStack container_put_one(Container *c, const ItemKinds *kinds, int slot, ItemStack s);

/* Lays 's' in slot 'slot' and returns what lay there (the two change
 * places). Refused (returns 's', nothing changed) for a slot out of range,
 * an unknown kind, or more than its largest stack. 's' empty: takes the
 * slot's stack out. */
ItemStack container_swap(Container *c, const ItemKinds *kinds, int slot, ItemStack s);

/* Takes the bigger half of slot 'slot' out (5 of 9, 1 of 1) and returns it. */
ItemStack container_split(Container *c, int slot);

/* Moves the stack of 'from' slot 'fs' onto 'to' slot 'ts' (the two may be
 * one container): onto the same item as much as fits (the rest stays), into
 * an empty slot all of it, and with another item there the two change
 * places. False when nothing changed. */
bool container_move(Container *from, int fs, Container *to, int ts, const ItemKinds *kinds);

/* "Shift-click": moves the stack of 'from' slot 'slot' into 'to' slots
 * first .. first+count-1 by container_add_range's rule (onto the same item,
 * then the first empty slot). What does not fit stays where it was.
 * Returns how many moved. 'from' and 'to' may be one container (from the
 * hotbar to the rest of the pack): the slot itself is never a target. */
int container_transfer(Container *from, int slot, Container *to, const ItemKinds *kinds, int first, int count);

/* Tops up the stacks in slots first .. first+count-1 from later stacks of
 * the same item, so at most one stack of each item is not full. */
void container_merge(Container *c, const ItemKinds *kinds, int first, int count);

/* Merges, then orders slots first .. first+count-1 by kind (then wear, then
 * tag, then the bigger stack first), the empty slots last. */
void container_sort(Container *c, const ItemKinds *kinds, int first, int count);

/* A tool used: adds 'uses' to the wear of slot 'slot' (a kind with wear 0
 * does not wear). When the wear reaches its kind's, the tool BREAKS: the
 * slot is emptied (one item destroyed, the stated exception) and true is
 * returned; 'ledger' (may be NULL) is told. */
bool container_wear(Container *c, const ItemKinds *kinds, int slot, int uses, ItemLedger *ledger);

/* ---- Descriptions (core/describe.h) ------------------------------------------------- */

extern const DescType desc_item_stack;    /* ItemStack */
extern const DescType desc_container;     /* Container: its first 'size' slots */
extern const DescType desc_item_ledger;   /* ItemLedger */
