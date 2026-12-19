/* =============================================================================
 * ui/hotbar.c: a row of a pack's slots and the one in hand (see hotbar.h;
 * its press is made from a game's Input in item_screen_input.c)
 * ============================================================================= */
#include "ui/hotbar.h"

#include <SDL3/SDL.h>
#include "render/layer.h"

void hotbar_init(Hotbar *h, int first, int count)
{
    SDL_zerop(h);
    h->first = SDL_max(first, 0);
    h->count = SDL_clamp(count, 1, (int)HOTBAR_MAX);
}

/* 'v' wrapped into 0 .. n-1. */
static int wrap(int v, int n)
{
    return ((v % n) + n) % n;
}

void hotbar_step(Hotbar *h, const HotbarPress *p)
{
    const int n = SDL_clamp(h->count, 1, (int)HOTBAR_MAX);
    h->selected = wrap(h->selected, n);
    if (p->number >= 1 && p->number <= n) {
        h->selected = p->number - 1;
        h->wheel = 0.0f;
        return;
    }
    h->wheel += p->wheel;
    int steps = p->step;
    while (h->wheel >= 1.0f) { h->wheel -= 1.0f; steps--; }   /* away from the player: the slot before */
    while (h->wheel <= -1.0f) { h->wheel += 1.0f; steps++; }
    h->selected = wrap(h->selected + steps, n);
}

int hotbar_slot(const Hotbar *h)
{
    return h->first + wrap(h->selected, SDL_clamp(h->count, 1, (int)HOTBAR_MAX));
}

ItemStack hotbar_held(const Hotbar *h, const Container *pack)
{
    return container_get(pack, hotbar_slot(h));
}

Vec2 hotbar_slot_corner(const Hotbar *h, HudAnchor anchor, float margin_x, float margin_y, float side, float gap, int i)
{
    const int n = SDL_clamp(h->count, 1, (int)HOTBAR_MAX);
    const float width = (float)n * side + (float)(n - 1) * gap;
    const Vec2 at = hud_place(anchor, margin_x, margin_y);
    const float x0 = at.x - width * 0.5f * (float)hud_column(anchor);   /* the row grows into the screen from its anchor */
    const float y0 = at.y - side * 0.5f * (float)hud_row(anchor);
    return vec2(x0 + (float)i * (side + gap), y0);
}

void hotbar_draw(Renderer *r, const Hotbar *h, const Container *pack, const ItemKinds *kinds, const ItemDrawStyle *style,
                 HudAnchor anchor, float margin_x, float margin_y, float side, float gap)
{
    const RenderLayer before = renderer_set_layer(r, style->in_scene ? RENDER_LAYER_SCENE : RENDER_LAYER_UI);
    const int n = SDL_clamp(h->count, 1, (int)HOTBAR_MAX);
    for (int i = 0; i < n; i++) {
        const Vec2 c = hotbar_slot_corner(h, anchor, margin_x, margin_y, side, gap, i);
        item_slot_draw(r, style, kinds, container_get(pack, h->first + i), c, side, i == wrap(h->selected, n));
    }
    renderer_set_layer(r, before);
}

/* ---- Descriptions ---------------------------------------------------------------------- */

static const DescField HOTBAR_FIELDS[] = {
    DESC_FIELD(Hotbar, first),
    DESC_FIELD(Hotbar, count),
    DESC_FIELD(Hotbar, selected),
    DESC_FIELD(Hotbar, wheel),
};
const DescType desc_hotbar = DESC_TYPE(Hotbar, HOTBAR_FIELDS);
