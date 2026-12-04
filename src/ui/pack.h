/* =============================================================================
 * ui/pack.h: a pack of slots (kind, param, count) and the rules of its screen
 *
 * For games where the player carries things in a limited number of SLOTS:
 * a medkit that stacks to five in one slot, a key that takes a slot alone, a
 * charge that is told apart from another by its param. Two parts:
 *
 *   Pack         the slots themselves: each a KIND (the game's own number,
 *                0 = empty), a PARAM (which charge, which named thing) and a
 *                COUNT. Add, find, remove, one item as a single number.
 *   The screen   the cursor on the slots and what a player's push does:
 *                the cursor moves one slot for each NEW push of a direction
 *                (a held one does not repeat), and USE, DROP and CLOSE are
 *                reported to the game as a result (PackResult). The engine
 *                never decides what using an item DOES: a medkit healing, a
 *                charge starting a power-up and a mission item staying put
 *                are the game's, done when it sees PACK_USE.
 *
 * The drawing of the grid is ui/pack_draw.h.
 *
 * Nothing is moved between slots: an item goes onto the stack of its kind
 * or into the first empty slot, and a slot emptied stays where it is, so the
 * cursor always points at the same place. How many slots there are, how many
 * columns the screen has and how high a stack may be are PackRules: tuned by
 * the game and passed by value or by pointer to each call, never stored in
 * the Pack, so a changed tuning applies to a pack already carried.
 *
 * Ownership: a Pack is plain data (no pointers, no allocation) that lives in
 * the game's World (a field of its player), so copying the World copies it
 * and a snapshot may register it as a block of bytes. A PackNav is the
 * screen's memory of last tick's push; it is not worth saving.
 * Everything here is pure: no drawing, no clock, no files; a World's rules
 * may call it.
 *
 * AN ITEM AS ONE NUMBER. A thing lying on the ground (systems/pickups3d.h)
 * carries one number, its 'amount'. pack_code packs a kind and a param into
 * one int (the kind in the last base-16 "digit": kinds 1 .. 15) and
 * pack_code_kind / pack_code_param take it apart again.
 *
 * Example (from shooter's game/inventory.c, a game built on it):
 *     const PackRules rules = pack_rules(tune.pack_slots, 4, tune.item_stack);
 *     if (!pack_add(&p->pack, &rules, ITEM_MEDKIT, 0)) return;          // no room
 *     const PackPress press = { pack_way(in->move_x, left, right), pack_way(in->move_y, up, down), use, drop, close };
 *     switch (pack_screen_step(&p->pack, &rules, &w->pack_nav, &press)) {
 *     case PACK_USE:  use_item(w, p->pack.cursor); break;               // the game's meaning
 *     case PACK_DROP: drop_item(w, p->pack.cursor); break;
 *     case PACK_CLOSE: w->pack_open = false; break;
 *     case PACK_NONE: break;
 *     }
 * ============================================================================= */
#pragma once

#include <stdbool.h>

/* The most slots a pack has: the size of Pack.slots. */
enum { PACK_SLOTS_MAX = 12 };

/* The base of an item code: a kind is 1 .. PACK_KIND_LIMIT - 1 (0 is an empty slot). */
enum { PACK_KIND_LIMIT = 16 };

/* One slot: what it holds and how many. Empty: kind 0, param 0, count 0. */
typedef struct PackSlot {
    int kind;    /* the game's own number for a sort of item; 0: the slot is empty */
    int param;   /* what tells two items of one kind apart (a charge's power-up, a named thing's number); 0 if the kind has none */
    int count;   /* how many are stacked here (at least 1 while the slot is filled) */
} PackSlot;

/* The slots and the cursor on them. All zero is an empty pack with the cursor
 * on the first slot (pack_clear does the same). The slots past the rules'
 * count are never filled. */
typedef struct Pack {
    PackSlot slots[PACK_SLOTS_MAX];
    int      cursor;   /* the slot chosen on the screen, 0 .. slots-1 */
} Pack;

/* How big the pack is today: a plain value the game builds from its tuning
 * (pack_rules) and passes in; the Pack never keeps it. */
typedef struct PackRules {
    int slots;         /* 1 .. PACK_SLOTS_MAX */
    int columns;       /* slots to a row on the screen, 1 .. PACK_SLOTS_MAX */
    int stack_limit;   /* the most items in one stacking slot, at least 1 */
} PackRules;

/* One tick's push on the screen, from the game's input (it knows its keys).
 * 'way_x' and 'way_y' are -1, 0 or 1: which way a direction is held (pack_way
 * makes one from an axis and two buttons). 'use', 'drop' and 'close' are
 * the NEW presses of this tick. */
typedef struct PackPress {
    int  way_x, way_y;
    bool use, drop, close;
} PackPress;

/* What a tick on the screen asks of the game. */
typedef enum PackResult {
    PACK_NONE,    /* only the cursor moved, or nothing happened */
    PACK_USE,     /* use the item in Pack.cursor (the game may refuse: nothing to use, not needed) */
    PACK_DROP,    /* put the item in Pack.cursor on the ground (the game may refuse: no room there) */
    PACK_CLOSE,   /* close the screen */
} PackResult;

/* The direction last tick, so that a held direction moves the cursor once.
 * Plain data in the game's World; zero is "nothing held". */
typedef struct PackNav {
    int x, y;
} PackNav;

/* ---- The rules --------------------------------------------------------------- */

/* The rules with every number put in range: 'slots' 1 .. PACK_SLOTS_MAX,
 * 'columns' 1 .. PACK_SLOTS_MAX, 'stack_limit' at least 1. Returned by value. */
PackRules pack_rules(int slots, int columns, int stack_limit);

/* ---- The slots ----------------------------------------------------------------- */

/* Empties every slot and puts the cursor on the first. */
void pack_clear(Pack *pack);

/* The slot 'index' if it is in the rules' range AND filled, or NULL. The
 * pointer is into the pack and is good until the pack next changes. */
const PackSlot *pack_get(const Pack *pack, const PackRules *rules, int index);

/* How many slots are filled. */
int pack_used(const Pack *pack, const PackRules *rules);

/* The first slot holding this kind and param (a stack with room or not), or -1. */
int pack_find(const Pack *pack, const PackRules *rules, int kind, int param);

/* Puts one item in: onto the first stack of the same kind and param that is
 * below the stack limit, else into the first empty slot. False (nothing
 * changed) when there is no room, or when 'kind' is not 1 .. PACK_KIND_LIMIT - 1. */
bool pack_add(Pack *pack, const PackRules *rules, int kind, int param);

/* The same, but the item never stacks: it takes an empty slot of its own
 * (a mission item, one at a time). */
bool pack_add_alone(Pack *pack, const PackRules *rules, int kind, int param);

/* Takes one item out of slot 'index': the count goes down, and a slot at 0
 * is emptied. Nothing happens for an index out of range or an empty slot. */
void pack_remove(Pack *pack, int index);

/* ---- An item as one number ---------------------------------------------------------- */

/* A kind and a param as one int (a negative param counts as 0). */
int pack_code(int kind, int param);

/* Its kind again; 0 for a negative code. */
int pack_code_kind(int code);

/* Its param again; 0 for a negative code. */
int pack_code_param(int code);

/* ---- The screen's cursor ------------------------------------------------------------- */

/* -1, 0 or 1: which way a direction is held, from an axis (past half way
 * either side counts) and two buttons (minus wins over plus). */
int pack_way(float axis, bool minus, bool plus);

/* Opens the screen's memory: the cursor kept in range, no direction held. */
void pack_screen_open(Pack *pack, const PackRules *rules, PackNav *nav);

/* Moves the cursor: a NEW push of a direction (not the one held last tick)
 * moves it one column or one row and stops at the edges; the result is kept
 * inside the slots. 'nav' remembers the push for the next call. */
void pack_cursor_move(Pack *pack, const PackRules *rules, PackNav *nav, int way_x, int way_y);

/* One tick of the open screen: close first (the cursor does not move that
 * tick), else the cursor moves, then USE, then DROP. Returns what the game
 * must do; at most one thing a tick. */
PackResult pack_screen_step(Pack *pack, const PackRules *rules, PackNav *nav, const PackPress *press);
