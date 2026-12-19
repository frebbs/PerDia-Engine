/* =============================================================================
 * ui/item_screen.h: the screen where items are moved between containers and
 * recipes are made: a pack, a chest, a crafting grid, a furnace's slots
 *
 * The rules of a screen of SLOTS, driven by one tick's input as a plain
 * ItemPress (made from a game's Input by item_press_from_input), so a
 * replayed tape, a bot and a person reach the same World. Drawn by
 * ui/item_draw.h. Every move goes through systems/items.h's container calls
 * and systems/recipes.h's matching, so nothing is made or lost but what a
 * recipe uses and makes and what is dropped on purpose.
 *
 * AREAS. A screen is up to ITEM_SCREEN_AREAS areas, each a run of slots of
 * one container laid out in columns at a point of the 1920 x 1080 picture:
 *   STORE    ordinary slots (the pack's rows, its hotbar row, a chest);
 *   GRID     a crafting grid: the whole of its container, its station's
 *            side squared; its items go back to the pack when the screen
 *            closes (unless 'keeps');
 *   RESULT   one slot that shows what its GRID area makes (derived, never
 *            stored): taken, the recipe is made;
 *   OUTPUT   slots things are taken from but never put in (a furnace's out).
 * An area may take only kinds with some of the 'accepts' flags (a fuel slot).
 * A shift-click sends a stack to the areas in its 'send' list, in order.
 *
 * THE CONTROLS (the press's fields; item_press_from_input fills them):
 *   pointer    PRIMARY on a slot: pick its stack up, or (holding one) put it
 *              down, onto the same item as much as fits, or swap with
 *              another; held and dragged across slots, then let go, it
 *              SPREADS the stack evenly over them. SECONDARY: pick up the
 *              bigger half, or (holding) put ONE down, and one more on each
 *              slot it is dragged across. SHIFT + PRIMARY: send the stack
 *              to the other areas ("shift-click"); on a RESULT, make the
 *              recipe as many times as the inputs last, into the pack.
 *              PRIMARY outside every area while holding: drop the stack.
 *   keys, pad  the directions move a CURSOR over the slots (to the nearest
 *              slot that way, across areas); CONFIRM acts as PRIMARY there,
 *              HALF as SECONDARY, TRANSFER as SHIFT + PRIMARY, DROP drops the
 *              held stack (or one item of the slot); CLOSE closes.
 *
 * WHAT IS WORLD STATE. The ItemScreen (open or not, the cursor, the HELD
 * stack on the cursor, a drag in progress) is plain data a World keeps, as
 * are the containers. The ItemScreenSetup (which containers, where, the
 * kinds and the recipes) is made anew for each call and BORROWS its
 * pointers for that call only. What the pointer is over is worked out from
 * the setup each time and kept in the ItemScreen only for the drawing.
 *
 * CLOSING WITH A STACK IN HAND (decided 2026-12-19): the held stack goes
 * back to the slot it came from (as much as fits), then into the pack;
 * what still does not fit is handed to the game in the result's 'drop'
 * list, to be put into the world. A GRID's items go the same way. Nothing
 * is lost and nothing is made twice: tests/test_item_screen.c holds the
 * count of every kind to account over thousands of random presses.
 *
 * Ownership: nothing is allocated; the ItemScreen and its result are plain
 * values; the setup's containers, kinds, recipes and words are BORROWED for
 * one call.
 *
 * Example (from labs/game/lab_items.c):
 *     static const ItemPressKeys KEYS = { ACTION_ITEM_HALF, ACTION_ITEM_SEND, ACTION_ITEM_DROP, ACTION_ITEMS };
 *     ...
 *     ItemPress press;
 *     item_press_from_input(&press, t->in, &KEYS);
 *     ItemScreenSetup set;
 *     lab_setup(&set, &s->pack, &s->chest, &s->table, &s->furnace, &s->recipes, s->station_table);   // the areas
 *     const ItemScreenResult res = item_screen_step(&s->screen, &set, &press);
 *     for (int i = 0; i < res.drops; i++) s->ground[res.drop[i].kind] += res.drop[i].count;   // into the world
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/describe.h"
#include "core/math.h"
#include "systems/items.h"
#include "systems/recipes.h"

/* Named only here (input/input.h is a game's): item_press_from_input reads it. */
struct Input;

/* The limits. */
enum {
    ITEM_SCREEN_AREAS = 8,     /* areas on one screen */
    ITEM_SCREEN_SENDS = 3,     /* areas a shift-click tries, in order */
    ITEM_SCREEN_DROPS = 80,    /* stacks dropped in one step: closing a screen of 8 full grids and a held stack fits */
    ITEM_SCREEN_MAKE_MAX = 999 /* the most a "make all" makes in one press */
};

/* What an area is for (ItemArea.role). */
typedef enum ItemAreaRole {
    ITEM_AREA_STORE,
    ITEM_AREA_GRID,
    ITEM_AREA_RESULT,
    ITEM_AREA_OUTPUT,
} ItemAreaRole;

/* One area of a screen. BORROWED pointers, for one call. */
typedef struct ItemArea {
    Container  *box;          /* its container (RESULT: none) */
    int         first;        /* its first slot in the container */
    int         count;        /* how many slots (RESULT: 1; GRID: its station's side squared) */
    int         columns;      /* slots to a row (at least 1) */
    int         role;         /* an ItemAreaRole */
    Uint32      accepts;      /* only kinds with one of these ItemKind.flags may be put here (0: any) */
    int         station;      /* GRID: the station of its recipes (recipes_station) */
    int         grid;         /* RESULT: the GRID area it shows the result of */
    bool        keeps;        /* GRID: its items stay when the screen closes (a crafter that keeps its work) */
    int         sends;        /* shift-click: how many of 'send' are used */
    int         send[ITEM_SCREEN_SENDS];   /* the areas a shift-click sends to, in order */
    Vec2        at;           /* the top-left corner of its first slot, picture units */
    const char *title;        /* the words over it (the game's), or NULL */
} ItemArea;

/* A screen's areas and what they need: made anew for each call. */
typedef struct ItemScreenSetup {
    ItemArea         area[ITEM_SCREEN_AREAS];
    int              areas;
    const ItemKinds *kinds;     /* BORROWED */
    const Recipes   *recipes;   /* BORROWED; may be NULL (no GRID or RESULT area then) */
    Container       *pack;      /* BORROWED: where a closing screen's held stack and grids go, and "make all" makes into */
    float            slot;      /* a slot's side, picture units */
    float            gap;       /* between two slots */
} ItemScreenSetup;

/* One tick's input, as the screen reads it. Zeroed: nothing pressed, no pointer. */
typedef struct ItemPress {
    float x, y;                    /* the pointer, picture units */
    bool  pointer;                 /* there is a pointer (it has been seen) */
    bool  moved;                   /* it moved this tick: the cursor follows it */
    bool  primary_pressed, primary_held, primary_released;
    bool  secondary_pressed, secondary_held, secondary_released;
    bool  shift;                   /* held: a primary press sends instead */
    int   nav_x, nav_y;            /* the direction HELD this tick, -1 / 0 / +1: a new push moves the cursor one slot */
    bool  confirm, half, transfer, drop, close;   /* NEW presses this tick (the keys' and a pad's) */
} ItemPress;

/* Which of a game's actions the keys and a pad use (item_press_from_input):
 * an Action of the game's list, or -1 for none. CONFIRM is the engine's own
 * (Enter, a pad's A) and the directions its menu ones. */
typedef struct ItemPressKeys {
    int half;       /* SECONDARY at the cursor */
    int transfer;   /* SHIFT + PRIMARY at the cursor */
    int drop;       /* drop the held stack, or one of the slot */
    int close;      /* close the screen */
} ItemPressKeys;

/* The screen's state: World state, plain data. Zeroed is closed. */
typedef struct ItemScreen {
    bool      open;
    int       area, slot;             /* the cursor: an area and a slot of it */
    ItemStack held;                   /* the stack on the cursor (nothing: count 0) */
    int       held_area, held_slot;   /* where it was picked up (-1: made, or none) */
    int       drag;                   /* 0: none; 1: a primary spread; 2: a secondary "one each" */
    Uint64    dragged[ITEM_SCREEN_AREAS];   /* the slots the drag has crossed, a bit each, by area */
    int       nav_x, nav_y;           /* the direction held last tick */
    float     pointer_x, pointer_y;   /* where the pointer was last tick (the held stack is drawn there) */
    bool      pointer_on;             /* ...and that it is there and was used last (not the keys) */
} ItemScreen;

/* What a step asks of the game. */
typedef struct ItemScreenResult {
    bool       closed;                       /* the screen closed this tick */
    int        made;                         /* recipes made this tick */
    int        drops;                        /* stacks to put into the world */
    ItemStack  drop[ITEM_SCREEN_DROPS];
    ItemLedger ledger;                       /* what recipes used (-) and made (+) this tick */
} ItemScreenResult;

/* ---- Opening and stepping ------------------------------------------------------------ */

/* Opens the screen: nothing held, the cursor kept on a slot that is there. */
void item_screen_open(ItemScreen *s, const ItemScreenSetup *set);

/* Closes it by the rule above (a no-op on a closed screen): the held stack
 * back, the grids emptied into the pack, the rest into res->drop. */
void item_screen_close(ItemScreen *s, const ItemScreenSetup *set, ItemScreenResult *res);

/* One tick of an open screen (nothing on a closed one): CLOSE first, then
 * the pointer's place, the cursor, the pointer's buttons, the keys' presses. */
ItemScreenResult item_screen_step(ItemScreen *s, const ItemScreenSetup *set, const ItemPress *p);

/* ---- The layout ---------------------------------------------------------------------- */

/* How many slots area 'a' shows (its count put in range of its container). */
int item_area_count(const ItemScreenSetup *set, int a);

/* The top-left corner of slot 'i' of area 'a'. */
Vec2 item_area_slot(const ItemScreenSetup *set, int a, int i);

/* The area and slot under the point (x, y): true, with '*area' and '*slot'. */
bool item_screen_slot_at(const ItemScreenSetup *set, float x, float y, int *area, int *slot);

/* The box round area 'a''s slots, half a gap out: its x, y, width, height. */
void item_area_box(const ItemScreenSetup *set, int a, float out[4]);

/* What slot 'i' of area 'a' shows: a slot's stack, a RESULT's made-to-be. */
ItemStack item_area_stack(const ItemScreenSetup *set, int a, int i);

/* ---- Input ------------------------------------------------------------------------------ */

/* Fills '*out' from a game's Input: the pointer and its two buttons (read
 * as BUTTONS, with their edges worked out so a bot's Input clicks), Shift,
 * the menu directions, CONFIRM, and the game's actions named in 'keys'.
 * Everything comes from fields a tape records (input/agent.h). */
void item_press_from_input(ItemPress *out, const struct Input *in, const ItemPressKeys *keys);

/* ---- Descriptions (core/describe.h) ------------------------------------------------- */

extern const DescType desc_item_screen;   /* ItemScreen */
