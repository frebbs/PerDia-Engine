/* =============================================================================
 * ui/pack_draw.h: the grid of a pack's slots, drawn with the cursor on one
 *
 * Draws a Pack (ui/pack.h) as rows of square slots: a dark box with an
 * outline (brighter when filled), the item drawn by the GAME in its box,
 * "X3" in the corner of a stack, and four bright corner marks round the slot
 * the cursor is on:
 *
 *     +------+  +------+  +------+  +------+
 *     | icon |  | icon |  | icon |  |      |      The GAME draws each icon
 *     |   X2 |  |      |  |      |  |      |      (draw_item): it knows what
 *     +------+  +------+  +------+  +------+      a medkit looks like.
 *     +------+  ...
 *
 * The engine draws only the grid, so a game puts it wherever its own screen
 * wants it (one column of a panel, a whole screen of its own) and draws the
 * rest round it: headings, what the chosen slot is, the keys. The slots are
 * spread over a width the caller gives (the gaps between columns follow from
 * it), from a top-left corner the caller gives.
 *
 * The look is a PackStyle (pack_style_default: cyan outlines and gold on
 * dark glass, the engine's menus' look); a game changes the fields it wants,
 * its colours and the sizes in its own text unit. Drawing only reads the
 * Pack, the rules and the style; nothing is kept between frames, nothing is
 * allocated. The words are the engine's vector font (render/font.h); the one
 * thing printed here is the stack count.
 *
 * Example (as a game's inventory HUD would draw it):
 *     PackStyle style = pack_style_default();
 *     style.slot = tune.pack_slot_size * s;
 *     style.draw_item = draw_slot_icon;
 *     pack_draw(r, &p->pack, &rules, &style, vec2(x, y), width);
 *     y += pack_grid_height(&rules, &style);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"
#include "ui/pack.h"

/* Draws one filled slot's item in its box. 'centre' is the box's middle and
 * 'side' its width; 'user' is PackStyle.user. A callback of the game, called
 * during pack_draw only (never kept). */
typedef void (*PackItemDraw)(Renderer *r, const PackSlot *slot, Vec2 centre, float side, void *user);

/* How the grid looks: sizes in game units (1920 x 1080 screen), colours, and
 * the game's drawing of an item. A plain value, copied by assignment. */
typedef struct PackStyle {
    float slot;            /* a slot's side */
    float row_gap;         /* between two rows */
    float line;            /* the outline's width */
    float cursor_out;      /* how far outside the slot the cursor's marks sit */
    float cursor_len;      /* each corner mark's length */
    float cursor_line;     /* and its width */
    float count_size;      /* the stack count's letter height */
    float count_inset_x;   /* the count's right edge, in from the slot's right edge */
    float count_inset_y;   /* the count's top, up from the slot's bottom edge */
    bool  show_cursor;     /* false: no marks (a screen with no cursor) */
    Color fill;            /* the box */
    Color outline_filled;  /* the outline of a slot with something in it */
    Color outline_empty;   /* and of an empty one */
    Color cursor;          /* the corner marks */
    Color count;           /* the stack count */
    PackItemDraw draw_item;   /* NULL: the kind's number in the middle of the box */
    void *user;               /* handed to draw_item; not owned by the style */
} PackStyle;

/* The engine's look: 96-unit slots, cyan outlines, gold marks, no item drawing. */
PackStyle pack_style_default(void);

/* How tall the grid is: the rows of slots and the gaps between them. */
float pack_grid_height(const PackRules *rules, const PackStyle *style);

/* The middle of slot 'index' when the grid's top-left is 'origin' and it is
 * spread over 'width'. The index is not checked (one past the last gives the
 * place a further slot would have). */
Vec2 pack_slot_center(const PackRules *rules, const PackStyle *style, Vec2 origin, float width, int index);

/* The slot the point 'p' (the mouse, in game units) is on, or -1. */
int pack_slot_at(const PackRules *rules, const PackStyle *style, Vec2 origin, float width, Vec2 p);

/* Draws every slot of the rules' count, and the cursor on Pack.cursor. */
void pack_draw(Renderer *r, const Pack *pack, const PackRules *rules, const PackStyle *style, Vec2 origin, float width);
