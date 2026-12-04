/* =============================================================================
 * ui/inventory.c: the things a player carries (see inventory.h)
 *
 * Plain data and loops: an Inventory is a fixed array inside the World, so
 * nothing here allocates, and copying the struct copies everything.
 * ============================================================================= */

#include "ui/inventory.h"

#include <SDL3/SDL.h>
#include "render/neon.h"

void inventory_clear(Inventory *inv)
{
    /* Every field, as before the capacity was added: a game may clear an
     * Inventory it has just declared (its memory holds anything), and
     * reading a field the clear left alone would read that rubbish. */
    SDL_memset(inv, 0, sizeof *inv);
    inv->selected = -1;
}

void inventory_setup(Inventory *inv, int capacity, bool keep_in_hand)
{
    inventory_clear(inv);
    inventory_set_capacity(inv, capacity);
    inv->keep_in_hand = keep_in_hand;
}

void inventory_set_capacity(Inventory *inv, int capacity)
{
    inv->capacity = (capacity >= 1 && capacity <= INVENTORY_MAX) ? capacity : 0;
}

int inventory_capacity(const Inventory *inv)
{
    return (inv->capacity >= 1 && inv->capacity <= INVENTORY_MAX) ? inv->capacity : INVENTORY_MAX;
}

bool inventory_add(Inventory *inv, int item)
{
    if (inv->count >= inventory_capacity(inv)) return false;
    inv->items[inv->count++] = item;   /* store, THEN count up (post-increment) */
    if (inv->keep_in_hand && inv->count == 1) inv->selected = 0;
    return true;
}

bool inventory_remove(Inventory *inv, int item)
{
    for (int i = 0; i < inv->count; i++) {
        if (inv->items[i] != item) continue;
        /* Close the gap: every later item moves down one place. */
        for (int k = i; k < inv->count - 1; k++) inv->items[k] = inv->items[k + 1];
        inv->count--;
        inv->selected = (inv->keep_in_hand && inv->count > 0) ? 0 : -1;
        return true;
    }
    return false;
}

bool inventory_cycle(Inventory *inv, int dir)
{
    if (inv->count == 0) return false;
    if (inv->selected < 0 || inv->selected >= inv->count) {
        inv->selected = dir >= 0 ? 0 : inv->count - 1;
        return true;
    }
    if (inv->count < 2) return false;
    /* '+ count' before '%' keeps the result positive when going left from
     * slot 0: in C, -1 % 3 is -1, not 2. */
    inv->selected = (inv->selected + dir + inv->count) % inv->count;
    return true;
}

bool inventory_selected_item(const Inventory *inv, int *out)
{
    if (inv->selected < 0 || inv->selected >= inv->count) return false;
    *out = inv->items[inv->selected];
    return true;
}

bool inventory_remove_selected(Inventory *inv)
{
    const int s = inv->selected;
    if (s < 0 || s >= inv->count) return false;
    /* Every item after the hand moves down one place. */
    for (int k = s; k < inv->count - 1; k++) inv->items[k] = inv->items[k + 1];
    inv->count--;
    if (!inv->keep_in_hand || inv->count == 0) inv->selected = -1;
    else if (s >= inv->count) inv->selected = inv->count - 1;
    return true;
}

int inventory_count_of(const Inventory *inv, int item)
{
    int n = 0;
    for (int i = 0; i < inv->count; i++) n += inv->items[i] == item;
    return n;
}

Vec2 inventory_slot_center(const InventoryBar *bar, int index)
{
    const int slots = SDL_clamp(bar->slots, 1, INVENTORY_MAX);
    const float step = bar->slot + bar->gap, total = (float)slots * step - bar->gap;
    const Vec2 base = hud_place(bar->anchor, bar->margin_x, bar->margin_y);
    /* The anchor's column (left, centre, right) and row (top, middle,
     * bottom), from the same two helpers hud_place uses: an anchor out of
     * range is the top-left for both, so the slots stay on the screen.
     * The row of slots grows INTO the screen from its anchor. */
    const int column = hud_column(bar->anchor), row = hud_row(bar->anchor);
    const float left = column == 0 ? base.x : column == 1 ? base.x - total * 0.5f : base.x - total;
    const float y = row == 0 ? base.y + bar->slot * 0.5f : row == 1 ? base.y : base.y - bar->slot * 0.5f;
    return vec2(left + bar->slot * 0.5f + (float)index * step, y);
}

int inventory_slot_at(const InventoryBar *bar, Vec2 p)
{
    const int slots = SDL_clamp(bar->slots, 1, INVENTORY_MAX);
    for (int i = 0; i < slots; i++) {
        const Vec2 c = inventory_slot_center(bar, i);
        if (SDL_fabsf(p.x - c.x) <= bar->slot * 0.5f && SDL_fabsf(p.y - c.y) <= bar->slot * 0.5f) return i;
    }
    return -1;
}

void inventory_draw_slots(const Inventory *inv, const InventoryBar *bar, Renderer *r, Color color, float line_width)
{
    const int slots = SDL_clamp(bar->slots, 1, INVENTORY_MAX);
    const float h = bar->slot * 0.5f;
    for (int i = 0; i < slots; i++) {
        const Vec2 c = inventory_slot_center(bar, i);
        const Color line = color_scale(color, i == inv->selected ? 1.0f : i < inv->count ? 0.6f : 0.3f);
        renderer_rect(r, c, bar->slot, bar->slot, (Color){ 0.0f, 0.0f, 0.02f, 0.8f });
        neon_line(r, vec2(c.x - h, c.y - h), vec2(c.x + h, c.y - h), line_width, line);
        neon_line(r, vec2(c.x + h, c.y - h), vec2(c.x + h, c.y + h), line_width, line);
        neon_line(r, vec2(c.x + h, c.y + h), vec2(c.x - h, c.y + h), line_width, line);
        neon_line(r, vec2(c.x - h, c.y + h), vec2(c.x - h, c.y - h), line_width, line);
    }
}

InventoryBar inventory_bar_default(void)
{
    return (InventoryBar){ .anchor = HUD_BOTTOM_LEFT, .margin_x = 24.0f, .margin_y = 24.0f, .slot = 72.0f, .gap = 10.8f, .slots = 4 };
}
