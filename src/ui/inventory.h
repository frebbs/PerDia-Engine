/* =============================================================================
 * ui/inventory.h: the things a player carries, and the bar that shows them
 *
 * For games where things are picked up and used (a key, a rope, a rubber
 * chicken). Two parts:
 *
 *   Inventory     the list itself: small whole numbers the GAME gives
 *                 meaning to (its own enum of items). Add, remove, ask.
 *                 One item may be "in hand" (selected): the one the next
 *                 click will be used with.
 *   InventoryBar  where a row of slots sits on the screen (a HUD anchor,
 *                 ui/hud.h) and how big they are. From it: where slot i
 *                 is, and which slot the mouse is on.
 *
 * The engine draws the empty slots; the game draws each item in its slot
 * (it knows what a key looks like). No allocation: an Inventory is a small
 * fixed array, embedded in the World, so copying the struct copies all of
 * it. An InventoryBar is a plain value the game builds (rooms builds one
 * from its tuning each time it needs it). Used by rooms (the things carried)
 * and orbit (the cargo bay).
 *
 * Example (from rooms/game/world.c and world_draw.c):
 *     inventory_clear(&w->carried);
 *     if (!inventory_add(&w->carried, ITEM_KEY)) return;   // hands full
 *     const InventoryBar bar = world_inventory_bar();
 *     const int slot = inventory_slot_at(&bar, vec2(in->mouse_x, in->mouse_y));
 *     inventory_draw_slots(&w->carried, &bar, r, (Color){ 0.3f, 0.9f, 1.0f, 1.0f }, 2.0f);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "ui/hud.h"

/* The most slots any inventory has: the size of Inventory.items. */
enum { INVENTORY_MAX = 12 };

/* The list of things carried: a fixed array and how much of it is used.
 * Owned by the game (a field of its World); no pointers inside. */
typedef struct Inventory {
    int items[INVENTORY_MAX];   /* items[0 .. count-1]: the game's own item numbers, in the order they were picked up */
    int count;
    int selected;               /* the slot "in hand", or -1 */
    /* Added in engine 0.23; both are 0 after inventory_clear (or in a
     * zeroed Inventory), which behaves as before. Set them with
     * inventory_setup, after any clear. */
    int  capacity;              /* how many it can hold, 1 .. INVENTORY_MAX (0, or out of range: INVENTORY_MAX) */
    bool keep_in_hand;          /* true: while anything is carried one of the items is always in hand (see below) */
} Inventory;

/* Where the row of slots is drawn and how big the slots are. A plain value,
 * filled by the game (inventory_bar_default gives one to start from);
 * every function only reads it. */
typedef struct InventoryBar {
    HudAnchor anchor;           /* which corner or edge the row sits at */
    float margin_x, margin_y;   /* how far in from the screen's edges */
    float slot;                 /* a slot's side, game units */
    float gap;                  /* between slots */
    int   slots;                /* how many slots are shown (up to INVENTORY_MAX) */
} InventoryBar;

/* The rooms example's bar (its world_inventory_bar and data/tuning.cfg),
 * returned by value: 4 slots 72 units square, 10.8 apart (0.15 of a slot),
 * at the bottom left, 24 in from the edges. A game changes what it needs:
 *     InventoryBar bar = inventory_bar_default();
 *     bar.anchor = HUD_BOTTOM_RIGHT;
 *     bar.slots = tune.cargo_max; */
InventoryBar inventory_bar_default(void);

/* Empties it: nothing carried, nothing in hand, and every field set
 * (capacity 0: the full INVENTORY_MAX; keep_in_hand off), so it may be
 * called on an Inventory just declared. A game with a capacity or
 * keep_in_hand calls inventory_setup instead. */
void inventory_clear(Inventory *inv);

/* Empties it and sets how many it can hold and whether one item is always
 * in hand. A row of special slots that the player cycles through and uses
 * (3 slots, the first one caught already in hand) is
 * inventory_setup(&inv, 3, true); a game may raise the capacity later
 * (an upgrade) with inventory_set_capacity. */
void inventory_setup(Inventory *inv, int capacity, bool keep_in_hand);

/* Changes how many it can hold (1 .. INVENTORY_MAX; 0 or out of range:
 * INVENTORY_MAX). Items already carried beyond a smaller capacity are
 * kept; nothing more is added until the count is below it. */
void inventory_set_capacity(Inventory *inv, int capacity);

/* How many it can hold: the capacity, or INVENTORY_MAX if that is unset. */
int inventory_capacity(const Inventory *inv);

/* Adds 'item' at the end. False (nothing added) when full. The same item
 * may be carried more than once. With keep_in_hand, the first item into
 * an empty inventory goes into the hand. */
bool inventory_add(Inventory *inv, int item);

/* Takes one 'item' out (the first found); the rest close up. False if
 * there was none. Whatever was in hand is put down, even if it was another
 * item (with keep_in_hand, the first slot is in hand instead, if anything
 * is left). */
bool inventory_remove(Inventory *inv, int item);

/* ---- Choosing and using what is in hand ---------------------------------------
 * The selection moves along the filled slots and wraps round at the ends.
 * With keep_in_hand the selection is never "nothing" while anything is
 * carried, which is how a row of special slots works: the player picks a
 * slot with two keys and uses it with a third. */

/* Moves the hand one slot right ('dir' +1) or left (-1), wrapping round.
 * With nothing in hand it takes the first slot (dir >= 0) or the last.
 * False (nothing changed) when nothing is carried, or when one item is
 * carried and it is already in hand. */
bool inventory_cycle(Inventory *inv, int dir);

/* The item in hand, written to '*out'. False (and '*out' untouched) when
 * nothing is in hand. */
bool inventory_selected_item(const Inventory *inv, int *out);

/* Takes the item in hand out; the slots after it close up. False if
 * nothing was in hand. Afterwards the hand is empty (-1), or, with
 * keep_in_hand, holds the item that slid into its slot (or the last one
 * if it was the last slot). */
bool inventory_remove_selected(Inventory *inv);

/* How many of 'item' are carried (0: none). */
int inventory_count_of(const Inventory *inv, int item);

/* The middle of slot 'index' on the screen, in game units. The row grows
 * into the screen from the bar's anchor. On purpose, 'index' is not
 * checked: it reads no array, and one past the shown slots gives the place
 * a further slot would have (where a new item can fly to). */
Vec2 inventory_slot_center(const InventoryBar *bar, int index);

/* The slot the point 'p' (the mouse, in game units) is on, or -1. */
int inventory_slot_at(const InventoryBar *bar, Vec2 p);

/* Draws the bar's slots as dark boxes with neon outlines: the one in hand
 * brightest, filled ones dimmer, empty ones dimmest. The items themselves
 * are the game's to draw (at inventory_slot_center). Both structs are only
 * read. */
void inventory_draw_slots(const Inventory *inv, const InventoryBar *bar, Renderer *r, Color color, float line_width);
