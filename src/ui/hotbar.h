/* =============================================================================
 * ui/hotbar.h: a row of a pack's slots, one of them in hand
 *
 * The slots a player reaches without opening the item screen: a run of a
 * pack's slots (usually its first nine), one SELECTED, whose stack is what
 * the player holds (systems/items.h). The selection is chosen by the
 * number keys (1 is the first slot, 0 the tenth), by the wheel (a notch
 * away from the player: the slot before, wrapping round) and by two of the
 * game's actions (a pad's shoulders, say), all read from a HotbarPress that
 * hotbar_press_from_input fills from a game's Input. So the selection is
 * World state changed only by input, and a replay selects the same slots.
 *
 * Each tick the game asks for the stack in hand (hotbar_held) and uses it:
 * places its block, swings its tool (container_wear), eats it
 * (container_take). What using an item DOES is the game's.
 *
 * Ownership: a Hotbar is plain World state (no pointer). The pack is the
 * game's, BORROWED by each call.
 *
 * Example (from labs/game/lab_items.c):
 *     hotbar_init(&s->hotbar, 0, HOT_SLOTS);
 *     ...
 *     HotbarPress hp;
 *     hotbar_press_from_input(&hp, t->in, -1, -1);   // the labs' shoulders change the lab: the hotbar has none
 *     hotbar_step(&s->hotbar, &hp);
 *     if (input_pressed(t->in, ACTION_FIRE)) use_held(s, t);   // hotbar_slot, container_get: what is in hand
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/describe.h"
#include "core/math.h"
#include "render/renderer.h"
#include "systems/items.h"
#include "ui/hud.h"
#include "ui/item_draw.h"

/* Named only here (input/input.h is a game's): hotbar_press_from_input reads it. */
struct Input;

/* The most slots a hotbar has. */
enum { HOTBAR_MAX = 10 };

/* The row and the slot in hand: World state. */
typedef struct Hotbar {
    int   first;      /* its first slot in the pack */
    int   count;      /* how many, 1 .. HOTBAR_MAX */
    int   selected;   /* the one in hand: 0 .. count-1 */
    float wheel;      /* the wheel's notches turned and not yet used (a smooth wheel gives parts of one) */
} Hotbar;

/* One tick's choosing, from a game's input. Zeroed: nothing. */
typedef struct HotbarPress {
    int   number;   /* a number key: 1 .. count picks that slot (0: none) */
    float wheel;    /* notches this tick, > 0 away from the player: the slots before */
    int   step;     /* -1 / +1: the slot before / after, wrapping (a pad's shoulders) */
} HotbarPress;

/* A hotbar over slots first .. first+count-1 (count put in 1 .. HOTBAR_MAX), the first in hand. */
void hotbar_init(Hotbar *h, int first, int count);

/* One tick: a number key first, else the steps and the wheel's whole notches. */
void hotbar_step(Hotbar *h, const HotbarPress *p);

/* The pack slot in hand. */
int hotbar_slot(const Hotbar *h);

/* The stack in hand (a copy; nothing for an empty slot). */
ItemStack hotbar_held(const Hotbar *h, const Container *pack);

/* Fills '*out' from a game's Input: the number keys typed this tick (by
 * place on the keyboard), the wheel, and two of the game's actions ('prev',
 * 'next': -1 for none). */
void hotbar_press_from_input(HotbarPress *out, const struct Input *in, int prev_action, int next_action);

/* The top-left corner of slot 'i', the row placed at a HUD anchor
 * (ui/hud.h) 'margin_x', 'margin_y' in from the screen's edges. */
Vec2 hotbar_slot_corner(const Hotbar *h, HudAnchor anchor, float margin_x, float margin_y, float side, float gap, int i);

/* The row drawn at that place, the slot in hand lit. */
void hotbar_draw(Renderer *r, const Hotbar *h, const Container *pack, const ItemKinds *kinds, const ItemDrawStyle *style,
                 HudAnchor anchor, float margin_x, float margin_y, float side, float gap);

/* ---- Descriptions (core/describe.h) ------------------------------------------------- */

extern const DescType desc_hotbar;   /* Hotbar */
