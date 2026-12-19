/* =============================================================================
 * ui/item_draw.h: items, slots and the item screen drawn with vector shapes
 *
 * The look of ui/item_screen.h and ui/hotbar.h, kept apart from their rules
 * (which a World calls) because it draws: an item is its kind's vector shape
 * in its kind's colours (systems/items.h: ItemShape), or the game's own
 * drawing through a callback; a slot is a box with the item, its count and a
 * tool's wear as a bar; the screen is a panel round each area with its
 * title, the result's arrow, the cursor, the stack in the hand, and the
 * name of the item under the cursor. Every word is the game's: the areas'
 * titles and the kinds' words.
 *
 * THE LOOK comes from the interface kit's style (ui/ui.h: UiStyle) by
 * item_draw_style, so the screen sits with a game's other panels; a game
 * changes fields of the ItemDrawStyle it returns. Drawn in the interface's
 * layer (render/layer.h), sharp at the window's pixels, unless the style
 * says 'in_scene' (the arcade look, bloomed with the picture).
 *
 * Ownership: the drawing only READS the screen, the setup and the
 * containers; the Renderer is borrowed for the call; the style is a plain
 * value; its 'draw_item' callback and its 'user' pointer are the game's.
 *
 * Example (from labs/game/lab_items.c):
 *     const UiStyle ui = ui_style_holo();
 *     ItemDrawStyle look = item_draw_style(&ui);
 *     ...
 *     item_screen_draw(r, &s->screen, &set, &look);
 *     ...
 *     hotbar_draw(r, &s->hotbar, &s->pack, &KINDS, &look, HUD_BOTTOM_CENTRE, 0.0f, 190.0f, SLOT, GAP);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"
#include "systems/items.h"
#include "ui/item_screen.h"
#include "ui/ui.h"

/* A game's own picture of an item, drawn in a slot instead of its shape:
 * centred at 'centre', fitting a square of 'side'. 'user' is the style's. */
typedef void (*ItemDrawFn)(Renderer *r, const ItemKind *kind, ItemStack stack, Vec2 centre, float side, void *user);

/* How items, slots and the screen look. A plain value (item_draw_style). */
typedef struct ItemDrawStyle {
    Color slot;          /* a slot's box */
    Color slot_edge;     /* its line */
    Color panel;         /* the panel round an area */
    Color panel_edge;
    Color title;         /* an area's words */
    Color count;         /* a stack's count */
    Color cursor;        /* the frame round the slot under the cursor */
    Color wear;          /* a tool's wear bar, as good as new */
    Color worn;          /* ...nearly broken */
    Color text;          /* the name of the item under the cursor */
    float line;          /* lines' thickness */
    float title_size;    /* an area's words' height */
    float count_size;    /* as a share of the slot's side */
    float name_size;     /* the item's name under the screen */
    float padding;       /* from a panel's edge to its slots */
    bool  in_scene;      /* drawn in the scene (bloomed), not the interface's layer */
    ItemDrawFn draw_item;   /* the game's picture of an item, or NULL: its shape */
    void      *user;        /* handed to draw_item */
} ItemDrawStyle;

/* The look made from an interface style's colours and sizes. */
ItemDrawStyle item_draw_style(const UiStyle *ui);

/* The vector shape of 'kind' (its ItemShape, colour and accent) centred at
 * 'centre', fitting a square of 'side'. Nothing for NULL. */
void item_shape_draw(Renderer *r, const ItemKind *kind, Vec2 centre, float side);

/* One slot at 'corner' (its top-left), 'side' square: the box, the item (the
 * game's drawing or its shape), the count when above 1, and the wear bar of
 * a tool that has been used. 'lit': under the cursor. */
void item_slot_draw(Renderer *r, const ItemDrawStyle *style, const ItemKinds *kinds, ItemStack stack, Vec2 corner, float side, bool lit);

/* The whole screen, if open: each area's panel, title and slots, a
 * result's arrow, the cursor, the held stack (at the pointer, or over the
 * cursor's slot when the keys were used last) and the name of the item
 * under the cursor below the lowest area. */
void item_screen_draw(Renderer *r, const ItemScreen *s, const ItemScreenSetup *set, const ItemDrawStyle *style);
